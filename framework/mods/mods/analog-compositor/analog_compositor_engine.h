/*
 * analog_compositor_engine.h — plane lifecycle of the G3 analog compositor
 * (original MIT code).
 *
 * Drives framework/sdr/dji_vop_display.{c,h} to own one VOP 0
 * overlay plane while WTFG3 Analog is selected:
 *
 *   OFF          -> plane released (or hidden with release=hide)
 *   CANVAS       -> plane open, latest daemon canvas pushed, blending on
 *   PLACEHOLDER  -> plane open, placeholder frame pushed, blending on
 *   PEEK         -> plane kept, blending off so the stock GUI is usable
 *
 * The stock GUI keeps its own GRAPH0 plane; this engine never touches GRAPH0,
 * GRAPH1, timing or ports. Host tests inject a mock kernel through
 * dji_vop_ops_t.
 */
#ifndef WTFG3_ANALOG_COMPOSITOR_ENGINE_H
#define WTFG3_ANALOG_COMPOSITOR_ENGINE_H

#include "analog_compositor_pixels.h"
#include "../../../sdr/dji_vop_display.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define AC_OPEN_RETRY_MS 2000u      /* first retry; doubles per failed attempt */
#define AC_OPEN_RETRY_MAX_MS 30000u
#define AC_OPEN_MAX_ATTEMPTS 6u      /* per selection, then inert until re-created */
#define AC_ALPHA_OPAQUE  255u
#define AC_DIAG_BUDGET   30   /* VOP diag lines logged per selection (~4 open attempts) */

typedef void (*ac_log_fn)(void *user, const char *line);

struct ac_timing {
    uint64_t total_us;
    uint32_t max_us;
    uint32_t samples;
};

static inline void ac_timing_add(struct ac_timing *t, uint32_t us)
{
    t->total_us += us;
    if (us > t->max_us)
        t->max_us = us;
    ++t->samples;
}

static inline unsigned ac_timing_avg(const struct ac_timing *t)
{
    return t->samples ? (unsigned)(t->total_us / t->samples) : 0u;
}

struct ac_engine {
    dji_vop_ctx_t       vop;
    const dji_vop_ops_t *ops;        /* NULL = direct syscalls (device) */
    struct ac_conf      conf;
    bool                open;        /* plane acquired, ring allocated */
    bool                shown;       /* blending enabled */
    bool                upscale;     /* no HW scaler: 1920x1080 ring, CPU 3x */
    bool                have_frame;  /* a frame was pushed since open */
    bool                placeholder_on_plane;
    uint32_t            last_seq;
    enum ac_view        view;
    uint64_t            retry_at_ms;
    uint32_t            frames;
    uint32_t            push_errors;
    uint32_t            opens;
    uint32_t            open_failures;
    uint32_t            sel_failures; /* failed opens in this selection */
    bool                inert;        /* gave up; reset when analog-on goes away */
    int                 order_from;   /* requested order when a fallback was used, else -1 */
    int                 diag_budget;  /* remaining VOP diag lines (bounds log spam) */
    bool                want_nv12;    /* plane-punch: push NV12 to VIDEO0 (default ARGB) */
    uint32_t           *nv12_scratch; /* lazy 1920x1080 ARGB scratch for NV12 upscale */
    uint64_t          (*clock_us)(void);
    struct ac_timing    render_time;
    struct ac_timing    vop_time;    /* recycle/acquire (incl. VSYNC) + submit */
    bool                canvas_dirty; /* a new publication may reuse hdr.seq */
    ac_log_fn           log;
    void               *log_user;
    uint32_t            placeholder[AC_CANVAS_W * AC_CANVAS_H];
};

static void ac_logf(struct ac_engine *e, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void ac_logf(struct ac_engine *e, const char *fmt, ...)
{
    if (!e->log)
        return;
    char line[224];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0)
        e->log(e->log_user, line);
}

/* Relays dji_vop_open's per-step diagnostics into the mod log, bounded by
 * diag_budget so a stuck retry loop cannot flood it. */
static void ac_engine_vop_diag(void *user, const char *step, int32_t detail, int rc)
{
    struct ac_engine *e = (struct ac_engine *)user;
    if (e->diag_budget <= 0)
        return;
    e->diag_budget--;
    ac_logf(e, "vop: %s detail=%d rc=%d", step, (int)detail, rc);
}

static void ac_engine_init(struct ac_engine *e, const dji_vop_ops_t *ops,
                           ac_log_fn log, void *log_user)
{
    memset(e, 0, sizeof(*e));
    e->ops = ops;
    e->log = log;
    e->log_user = log_user;
    e->view = AC_VIEW_OFF;
    e->diag_budget = AC_DIAG_BUDGET;
    e->order_from = -1;
    ac_conf_default(&e->conf);
    ac_fill_placeholder(e->placeholder);
}

static void ac_engine_cfg(const struct ac_engine *e, dji_vop_cfg_t *cfg,
                          int32_t plane, bool full_panel)
{
    dji_vop_cfg_default(cfg);
    cfg->vop_id = DJI_VOP_LCDC0;
    cfg->preferred_plane = plane;
    cfg->pix_fmt = e->want_nv12 ? DJI_VOP_KAPI_NV12 : DJI_VOP_KAPI_ARGB8888;
    cfg->src_w = full_panel ? AC_PANEL_W : AC_CANVAS_W;
    cfg->src_h = full_panel ? AC_PANEL_H : AC_CANVAS_H;
    cfg->aspect = (!full_panel && e->conf.aspect_4_3) ? DJI_VOP_ASPECT_4_3
                                                      : DJI_VOP_ASPECT_16_9;
    cfg->z_order = (int8_t)e->conf.order;
    cfg->glb_alpha_val = AC_ALPHA_OPAQUE;
    cfg->per_pixel_alpha = 0;   /* opaque: the HUD bar alpha must not reveal the GUI */
    cfg->use_cached_ion = 0;
    cfg->tolerant_probe = 1;    /* G3: unknown caps -> no scaler; SET_SCALE reject -> degrade */
    cfg->ops = e->ops;
    cfg->diag = ac_engine_vop_diag;
    cfg->diag_user = (void *)e;
}

static void ac_engine_close(struct ac_engine *e, const char *why)
{
    if (!e->open)
        return;
    uint32_t pushed = e->vop.frames_pushed;
    dji_vop_close(&e->vop);
    if (e->nv12_scratch) {
        free(e->nv12_scratch);
        e->nv12_scratch = NULL;
    }
    e->open = false;
    e->shown = false;
    e->have_frame = false;
    e->placeholder_on_plane = false;
    ac_logf(e, "plane: released (%s) pushed=%u errors=%u", why, pushed, e->push_errors);
}

static int ac_engine_set_shown(struct ac_engine *e, bool on)
{
    if (!e->open || e->shown == on)
        return 0;
    /* dji_vop_set_blending stores the alpha it is given, so always pass the
     * opaque value; `enable` alone hides the plane. */
    int rc = dji_vop_set_blending(&e->vop, on ? 1u : 0u, e->vop.z_order,
                                  e->vop.glb_alpha_en, AC_ALPHA_OPAQUE,
                                  e->vop.dst_x, e->vop.dst_y);
    if (rc == 0)
        e->shown = on;
    else
        ac_logf(e, "plane: blending %s failed rc=%d", on ? "on" : "off", rc);
    return rc;
}

/* With tolerant_probe the kernel may reject the requested Z-order while the
 * plane stays acquired (ctx.blending_rc). Try the fallback list from
 * ac_order_candidates() and keep the first order the kernel accepts. */
static int ac_engine_resolve_order(struct ac_engine *e)
{
    e->order_from = -1;
    if (e->vop.blending_rc == 0)
        return 0;
    int requested = e->conf.order;
    if (e->conf.order_explicit) {
        ac_logf(e, "plane: order=%d rejected rc=%d (explicit in conf, no fallback)",
                requested, e->vop.blending_rc);
        return e->vop.blending_rc;
    }
    int cand[AC_ORDER_MAX_CANDIDATES];
    int n = ac_order_candidates(&e->conf, cand);
    for (int i = 1; i < n; ++i) { /* cand[0] = requested, already tried by open */
        int rc = dji_vop_set_blending(&e->vop, 1u, (int8_t)cand[i], e->vop.glb_alpha_en,
                                      AC_ALPHA_OPAQUE, e->vop.dst_x, e->vop.dst_y);
        ac_engine_vop_diag(e, "set_blending", cand[i], rc);
        if (rc == 0) {
            e->vop.blending_rc = 0;
            e->order_from = requested;
            return 0;
        }
    }
    char tried[48];
    size_t len = 0;
    tried[0] = '\0';
    for (int i = 0; i < n && len + 4 < sizeof(tried); ++i)
        len += (size_t)snprintf(tried + len, sizeof(tried) - len, i ? ",%d" : "%d", cand[i]);
    ac_logf(e, "plane: no Z-order accepted (tried %s)", tried);
    return e->vop.blending_rc;
}

static int ac_engine_open(struct ac_engine *e, uint64_t now_ms)
{
    if (e->open)
        return 0;
    if (e->inert)
        return DJI_VOP_ERR_EAGAIN;  /* until analog-on is re-created (view OFF) */
    if (e->retry_at_ms && now_ms < e->retry_at_ms)
        return DJI_VOP_ERR_EAGAIN;

    dji_vop_cfg_t cfg;
    ac_engine_cfg(e, &cfg, e->conf.plane, false);
    int rc = dji_vop_open(&e->vop, &cfg);
    if (rc == 0 && !e->vop.has_hw_scaler) {
        /* No scaler on this plane: reopen the same plane with a full-panel
         * ring and upscale 3x on the CPU (640x360 -> 1920x1080 exactly). */
        int32_t plane = e->vop.plane_id;
        dji_vop_close(&e->vop);
        ac_engine_cfg(e, &cfg, plane, true);
        rc = dji_vop_open(&e->vop, &cfg);
        e->upscale = true;
    } else {
        e->upscale = false;
    }
    if (rc == 0 && e->upscale && e->vop.kapi_fmt != DJI_VOP_KAPI_ARGB8888 &&
        e->vop.kapi_fmt != DJI_VOP_KAPI_NV12) {
        dji_vop_close(&e->vop);
        rc = DJI_VOP_ERR_ENOTSUP;
    }
    bool order_failed = false;
    if (rc == 0) {
        rc = ac_engine_resolve_order(e);
        if (rc != 0) {
            dji_vop_close(&e->vop);
            order_failed = true;
        }
    }
    if (rc != 0) {
        ++e->open_failures;
        ++e->sel_failures;
        if (order_failed) {
            /* Deterministic: retrying the same orders cannot succeed. */
            e->inert = true;
            ac_logf(e, "plane: released; compositor inert until analog-on is re-created");
            return rc;
        }
        if (e->sel_failures >= AC_OPEN_MAX_ATTEMPTS) {
            e->inert = true;
            ac_logf(e, "plane: open failed rc=%d; giving up after %u attempts, inert until "
                    "analog-on is re-created", rc, e->sel_failures);
            return rc;
        }
        uint32_t shift = e->sel_failures - 1u;
        uint32_t delay = AC_OPEN_RETRY_MS << (shift > 4u ? 4u : shift);
        if (delay > AC_OPEN_RETRY_MAX_MS)
            delay = AC_OPEN_RETRY_MAX_MS;
        e->retry_at_ms = now_ms + delay;
        ac_logf(e, "plane: open failed rc=%d plane=%d order=%d failures=%u; retry in %u ms",
                rc, e->conf.plane, e->conf.order, e->open_failures, delay);
        return rc;
    }
    e->retry_at_ms = 0;
    e->sel_failures = 0;
    e->open = true;
    e->opens++;
    /* Blending is on with the accepted order; hide until the first frame. */
    e->shown = true;
    (void)ac_engine_set_shown(e, false);
    e->have_frame = false;
    e->placeholder_on_plane = false;
    char from[32] = "";
    if (e->order_from >= 0)
        snprintf(from, sizeof(from), " (fallback from %d)", e->order_from);
    ac_logf(e, "plane: acquired %s fmt=%s scaler=%d upscale=%d order=%d%s dst=%ux%u@%u,%u",
            dji_vop_plane_name(e->vop.plane_id), dji_vop_fmt_name(e->vop.kapi_fmt),
            e->vop.has_hw_scaler, e->upscale, e->vop.z_order, from,
            e->vop.dst_w, e->vop.dst_h, e->vop.dst_x, e->vop.dst_y);
    return 0;
}

static void ac_log_nv12_frame(struct ac_engine *e, uint32_t slot)
{
    const dji_vop_ctx_t *vop = &e->vop;
    const dji_vop_ion_slot_t *buf = &vop->ring[slot];
    const dji_disp_ioctl_plane_t *y = &vop->planes[0], *uv = &vop->planes[1];
    const uint8_t *base = buf->vaddr;
    ac_logf(e, "nv12: submit plane=%d slot=%u frame=%u fmt=%u %ux%u planes=%u bytes=%u "
            "ion_alloc=%llu ion_size=%llu cached=%u rc=0", vop->plane_id, slot, vop->frame_seq,
            (unsigned)vop->kapi_fmt, vop->src_w, vop->src_h, vop->plane_count, vop->frame_bytes,
            (unsigned long long)buf->alloc_len, (unsigned long long)buf->mem_size,
            (unsigned)vop->use_cached_ion);
    ac_logf(e, "nv12: Y stride=%u off=%u rows=%u bytes=%u UV stride=%u off=%u rows=%u bytes=%u",
            y->stride, y->offset, y->height, y->size, uv->stride, uv->offset, uv->height, uv->size);

    const uint32_t xs[] = {0u, 32u, (vop->src_w / 2u) & ~1u};
    const uint32_t ys[] = {0u, 32u, (vop->src_h / 2u) & ~1u};
    for (size_t i = 0; i < sizeof(xs) / sizeof(xs[0]); ++i) {
        const size_t y_pos = y->offset + (size_t)ys[i] * y->stride + xs[i];
        const size_t uv_pos = uv->offset + (size_t)(ys[i] / 2u) * uv->stride + xs[i];
        ac_logf(e, "nv12: sample x=%u y=%u Y=%u U=%u V=%u", xs[i], ys[i],
                (unsigned)base[y_pos], (unsigned)base[uv_pos], (unsigned)base[uv_pos + 1u]);
    }
}

static int ac_engine_fill_nv12(struct ac_engine *e, const uint32_t *px, uint8_t *base)
{
    const dji_disp_ioctl_plane_t *y = &e->vop.planes[0], *uv = &e->vop.planes[1];
    if (e->upscale && e->conf.mode == AC_MODE_PLANE_PUNCH) {
        ac_argb_to_nv12_3x(px, base + y->offset, y->stride,
                          base + uv->offset, uv->stride, e->vop.swap_uv);
        return 0;
    }

    if (e->upscale) {
        if (!e->nv12_scratch)
            e->nv12_scratch = (uint32_t *)malloc((size_t)AC_PANEL_W * AC_PANEL_H * 4u);
        if (!e->nv12_scratch)
            return DJI_VOP_ERR_ENOMEM;
        ac_upscale3x(px, (uint8_t *)e->nv12_scratch, (size_t)AC_PANEL_W * 4u);
        px = e->nv12_scratch;
    }

    uint32_t w = e->vop.src_w, h = e->vop.src_h;
    dji_vop_argb_to_nv12(px, w, w, h, base + y->offset, y->stride,
                         base + uv->offset, uv->stride, e->vop.swap_uv);
    return 0;
}

static int ac_engine_push_slot(struct ac_engine *e, const uint32_t *px, uint64_t ts_us)
{
    const bool nv12 = e->vop.kapi_fmt == DJI_VOP_KAPI_NV12;
    uint64_t start = e->clock_us ? e->clock_us() : 0;
    uint32_t slot = 0;
    int rc = dji_vop_acquire_slot(&e->vop, &slot, 1);
    uint64_t acquired = e->clock_us ? e->clock_us() : 0;
    uint32_t vop_us = (uint32_t)(acquired - start);
    if (rc != 0) {
        if (e->clock_us)
            ac_timing_add(&e->vop_time, vop_us);
        return rc;
    }

    uint8_t *base = e->vop.ring[slot].vaddr;
    const dji_disp_ioctl_plane_t *p = &e->vop.planes[0];
    uint32_t w = e->vop.src_w, h = e->vop.src_h;
    if (nv12) {
        rc = ac_engine_fill_nv12(e, px, base);
    } else if (e->upscale) {
        if (e->conf.mode == AC_MODE_PLANE_PUNCH)
            ac_argb_upscale3x_cached_rows(px, base + p->offset, p->stride);
        else
            ac_upscale3x(px, base + p->offset, p->stride);
    } else if (e->vop.kapi_fmt == DJI_VOP_KAPI_ARGB8888) {
        dji_vop_argb_copy(px, AC_CANVAS_W, w, h, base + p->offset, p->stride);
    } else if (e->vop.kapi_fmt == DJI_VOP_KAPI_Y_ONLY) {
        dji_vop_argb_to_yonly(px, AC_CANVAS_W, w, h, base + p->offset, p->stride);
    } else {
        rc = DJI_VOP_ERR_ENOTSUP;
    }
    uint64_t rendered = e->clock_us ? e->clock_us() : 0;
    if (rc == 0)
        rc = dji_vop_submit_slot(&e->vop, slot, w, h, ts_us);
    if (e->clock_us) {
        ac_timing_add(&e->render_time, (uint32_t)(rendered - acquired));
        ac_timing_add(&e->vop_time, vop_us + (uint32_t)(e->clock_us() - rendered));
    }
    /* The worker owns the ring. Sample the first accepted slot while it is
     * still mapped, before enabling the plane or asking the GUI to punch. */
    if (rc == 0 && nv12 && !e->have_frame && e->log)
        ac_log_nv12_frame(e, slot);
    return rc;
}

static int ac_engine_push(struct ac_engine *e, const uint32_t *px, uint64_t ts_us)
{
    int rc;
    if (!e->upscale && !e->clock_us && e->vop.kapi_fmt != DJI_VOP_KAPI_NV12) {
        rc = dji_vop_push_argb(&e->vop, px, AC_CANVAS_W, AC_CANVAS_W, AC_CANVAS_H, ts_us);
    } else {
        rc = ac_engine_push_slot(e, px, ts_us);
    }
    if (rc == 0) {
        e->frames++;
        e->have_frame = true;
    } else if (++e->push_errors <= 5 || e->push_errors % 100 == 0) {
        ac_logf(e, "plane: push failed rc=%d errors=%u", rc, e->push_errors);
    }
    return rc;
}

/* Bring the plane to `view`. `canvas` may be NULL unless view == CANVAS.
 * Returns true if a frame was pushed. */
static bool ac_engine_apply(struct ac_engine *e, enum ac_view view,
                            const struct ac_canvas *canvas,
                            uint64_t now_ms, uint64_t ts_us)
{
    if (view != e->view)
        ac_logf(e, "view: %s -> %s", ac_view_name(e->view), ac_view_name(view));
    /* Re-arm VOP diagnostics each time a selection starts, so iterating on
     * plane= via the .conf (rm + touch analog-on) always yields fresh logs. */
    if (e->view == AC_VIEW_OFF && view != AC_VIEW_OFF)
        e->diag_budget = AC_DIAG_BUDGET;
    e->view = view;

    switch (view) {
    case AC_VIEW_OFF:
        e->retry_at_ms = 0;
        e->sel_failures = 0;
        e->inert = false;
        if (e->conf.release_hide)
            (void)ac_engine_set_shown(e, false);
        else
            ac_engine_close(e, "analog off");
        return false;
    case AC_VIEW_PEEK:
        (void)ac_engine_set_shown(e, false);
        return false;
    case AC_VIEW_CANVAS:
    case AC_VIEW_PLACEHOLDER:
        break;
    }

    if (ac_engine_open(e, now_ms) != 0)
        return false;

    bool pushed = false;
    if (view == AC_VIEW_CANVAS && canvas) {
        if (!e->have_frame || e->placeholder_on_plane || e->canvas_dirty ||
            canvas->hdr.seq != e->last_seq) {
            if (ac_engine_push(e, canvas->pixels, ts_us) == 0) {
                e->last_seq = canvas->hdr.seq;
                e->canvas_dirty = false;
                e->placeholder_on_plane = false;
                pushed = true;
            }
        }
    } else if (!e->have_frame || !e->placeholder_on_plane) {
        if (ac_engine_push(e, e->placeholder, ts_us) == 0) {
            e->placeholder_on_plane = true;
            pushed = true;
        }
    }
    if (e->have_frame)
        (void)ac_engine_set_shown(e, true);
    return pushed;
}

#endif /* WTFG3_ANALOG_COMPOSITOR_ENGINE_H */
