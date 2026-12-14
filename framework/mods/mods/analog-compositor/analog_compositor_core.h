/*
 * analog_compositor_core.h — device-independent logic of the G3 analog
 * compositor (original MIT code, see framework/mods/LICENSE).
 *
 * Everything here is pure C11 so the host tests can exercise it without the
 * goggles: canvas validation, view decision, configuration parsing, the 3x
 * upscale used when the acquired plane has no hardware scaler, the GNU build-id
 * note parser and the encoding of the ioctl request words probed in the stock
 * libduml_hal.so.
 */
#ifndef WTFG3_ANALOG_COMPOSITOR_CORE_H
#define WTFG3_ANALOG_COMPOSITOR_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---- Canvas produced by framework/sdr/s2_sdr_daemon.c ------------------- */

#define AC_CANVAS_MAGIC 0x5244534fu /* "OSDR" */
#define AC_CANVAS_W     640u
#define AC_CANVAS_H     360u
#define AC_PANEL_W      1920u
#define AC_PANEL_H      1080u

struct ac_canvas_hdr {
    uint32_t magic;
    uint32_t w;
    uint32_t h;
    uint32_t seq;
    uint32_t mode;        /* 0 digital, 1 analog, 2 scanning */
    uint32_t freq_mhz;
    int32_t  signal_db;
    uint32_t ant_sel;
    uint32_t hsync_score;
    uint32_t reserved[7];
};

struct ac_canvas {
    struct ac_canvas_hdr hdr;
    uint32_t pixels[AC_CANVAS_W * AC_CANVAS_H];
};

_Static_assert(sizeof(struct ac_canvas_hdr) == 64, "daemon canvas header is 16 words");
_Static_assert(sizeof(struct ac_canvas) == 64 + 640 * 360 * 4, "daemon canvas size");

#define AC_CANVAS_BYTES ((size_t)sizeof(struct ac_canvas))

/* The daemon writes exactly sizeof(g_canvas) through .tmp + rename. */
static inline bool ac_canvas_valid(const struct ac_canvas_hdr *h, size_t size)
{
    return h && size == AC_CANVAS_BYTES && h->magic == AC_CANVAS_MAGIC &&
           h->w == AC_CANVAS_W && h->h == AC_CANVAS_H;
}

/* ---- Runtime configuration (/data/local/tmp/wtfg3/analog-compositor.conf) */

enum { AC_PLANE_AUTO = -1 };

/* gui (default): draw into the frame the stock GUI pushes to GRAPH0.
 * plane: own VOP plane (stays under the GUI on G3; kept for diagnostics). */
enum ac_mode { AC_MODE_GUI = 0, AC_MODE_PLANE = 1, AC_MODE_PLANE_PUNCH = 2 };
/* VIDEO0 pixel format for the plane modes. auto = ARGB for plane, NV12 for
 * plane-punch (what the third-party analog host uses). */
enum ac_vopfmt { AC_VOPFMT_AUTO = 0, AC_VOPFMT_ARGB = 1, AC_VOPFMT_NV12 = 2 };
/* gui mode: window = 2x (1280x720) centred with a frame, GUI edges visible;
 * full = 3x (1920x1080), covers the whole GUI. */
enum ac_layout { AC_LAYOUT_WINDOW = 0, AC_LAYOUT_FULL = 1 };

struct ac_conf {
    int      mode;       /* enum ac_mode */
    int      layout;     /* enum ac_layout */
    int      vop_fmt;    /* enum ac_vopfmt (plane / plane-punch only) */
    int      order;      /* Z-order 0..8. GRAPH0 (stock GUI) uses 2, GRAPH1 (AR) 1. */
    bool     order_explicit; /* "order=" present in the .conf: no automatic fallback */
    int      plane;      /* AC_PLANE_AUTO or a plane id 0..4 (OSD0..3, VIDEO0) */
    bool     aspect_4_3; /* scaler path only: 1440x1080 at x=240 instead of 1920x1080 */
    bool     peek;       /* opt-in: read /dev/input to hide the overlay on a key press.
                          * Default off: the mod never opens /dev/input. Opening the
                          * stock evdev nodes from inside dji_glasses crashed the host
                          * (see docs/temas/ANALOG_COMPOSITOR_G3.md, stage A). */
    uint32_t peek_ms;    /* hide the overlay this long after a key press; 0 = off */
    bool     release_hide; /* on analog-on removal: hide only (keep plane) vs full close */
    uint32_t stale_ms;   /* canvas older than this shows the placeholder */
    uint32_t frame_ms;   /* poll period while active */
    bool     test_source; /* generate frames only in plane-punch */
    uint32_t test_fps;    /* 0 = uncapped */
};

static inline void ac_conf_default(struct ac_conf *c)
{
    c->mode = AC_MODE_GUI;
    c->layout = AC_LAYOUT_WINDOW;
    c->vop_fmt = AC_VOPFMT_AUTO;
    c->order = 3;          /* preferred: above GRAPH0 (2); the kernel may reject it */
    c->order_explicit = false;
    c->plane = AC_PLANE_AUTO;
    c->aspect_4_3 = false;
    c->peek = false;       /* fail-safe: /dev/input untouched unless explicitly enabled */
    c->peek_ms = 8000;
    c->release_hide = false;
    c->stale_ms = 3000;
    c->frame_ms = 33;
    c->test_source = false;
    c->test_fps = 60;
}

static inline bool ac_conf_equal(const struct ac_conf *a, const struct ac_conf *b)
{
    return a->mode == b->mode && a->layout == b->layout && a->vop_fmt == b->vop_fmt &&
           a->order == b->order && a->order_explicit == b->order_explicit &&
           a->plane == b->plane &&
           a->aspect_4_3 == b->aspect_4_3 && a->peek == b->peek &&
           a->peek_ms == b->peek_ms && a->release_hide == b->release_hide &&
           a->stale_ms == b->stale_ms && a->frame_ms == b->frame_ms &&
           a->test_source == b->test_source && a->test_fps == b->test_fps;
}

static inline bool ac_parse_u32(const char *s, size_t n, uint32_t max, uint32_t *out)
{
    if (n == 0 || n > 9)
        return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10u + (uint32_t)(s[i] - '0');
    }
    if (v > max)
        return false;
    *out = v;
    return true;
}

static inline bool ac_token_is(const char *s, size_t n, const char *word)
{
    return strlen(word) == n && memcmp(s, word, n) == 0;
}

/* Apply one "key=value" pair. Returns false and leaves c unchanged if the key
 * is unknown or the value is out of range. */
static inline bool ac_conf_set(struct ac_conf *c, const char *k, size_t kn,
                               const char *v, size_t vn)
{
    uint32_t n;
    if (ac_token_is(k, kn, "order")) {
        if (!ac_parse_u32(v, vn, 8, &n))
            return false;
        c->order = (int)n;
        c->order_explicit = true;
    } else if (ac_token_is(k, kn, "mode")) {
        if (ac_token_is(v, vn, "gui"))
            c->mode = AC_MODE_GUI;
        else if (ac_token_is(v, vn, "plane"))
            c->mode = AC_MODE_PLANE;
        else if (ac_token_is(v, vn, "plane-punch"))
            c->mode = AC_MODE_PLANE_PUNCH;
        else
            return false;
    } else if (ac_token_is(k, kn, "fmt")) {
        if (ac_token_is(v, vn, "auto"))
            c->vop_fmt = AC_VOPFMT_AUTO;
        else if (ac_token_is(v, vn, "argb"))
            c->vop_fmt = AC_VOPFMT_ARGB;
        else if (ac_token_is(v, vn, "nv12"))
            c->vop_fmt = AC_VOPFMT_NV12;
        else
            return false;
    } else if (ac_token_is(k, kn, "layout")) {
        if (ac_token_is(v, vn, "window"))
            c->layout = AC_LAYOUT_WINDOW;
        else if (ac_token_is(v, vn, "full"))
            c->layout = AC_LAYOUT_FULL;
        else
            return false;
    } else if (ac_token_is(k, kn, "plane")) {
        static const char *const names[] = {"osd0", "osd1", "osd2", "osd3", "video0"};
        if (ac_token_is(v, vn, "auto")) {
            c->plane = AC_PLANE_AUTO;
            return true;
        }
        for (int i = 0; i < 5; ++i) {
            if (ac_token_is(v, vn, names[i])) {
                c->plane = i;
                return true;
            }
        }
        return false;
    } else if (ac_token_is(k, kn, "aspect")) {
        if (ac_token_is(v, vn, "16:9"))
            c->aspect_4_3 = false;
        else if (ac_token_is(v, vn, "4:3"))
            c->aspect_4_3 = true;
        else
            return false;
    } else if (ac_token_is(k, kn, "peek")) {
        if (ac_token_is(v, vn, "on"))
            c->peek = true;
        else if (ac_token_is(v, vn, "off"))
            c->peek = false;
        else
            return false;
    } else if (ac_token_is(k, kn, "peek_ms")) {
        if (!ac_parse_u32(v, vn, 60000, &n))
            return false;
        c->peek_ms = n;
    } else if (ac_token_is(k, kn, "release")) {
        if (ac_token_is(v, vn, "close"))
            c->release_hide = false;
        else if (ac_token_is(v, vn, "hide"))
            c->release_hide = true;
        else
            return false;
    } else if (ac_token_is(k, kn, "stale_ms")) {
        if (!ac_parse_u32(v, vn, 600000, &n) || n < 100)
            return false;
        c->stale_ms = n;
    } else if (ac_token_is(k, kn, "frame_ms")) {
        if (!ac_parse_u32(v, vn, 1000, &n) || n < 10)
            return false;
        c->frame_ms = n;
    } else if (ac_token_is(k, kn, "source")) {
        if (ac_token_is(v, vn, "test"))
            c->test_source = true;
        else if (ac_token_is(v, vn, "file"))
            c->test_source = false;
        else
            return false;
    } else if (ac_token_is(k, kn, "test_fps")) {
        if (!ac_parse_u32(v, vn, 240, &n))
            return false;
        c->test_fps = n;
    } else {
        return false;
    }
    return true;
}

static inline bool ac_is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r';
}

/* Parse "key=value" lines; '#' starts a comment. Returns the number of
 * rejected non-empty lines (each keeps the previous value). */
static inline int ac_conf_parse(struct ac_conf *c, const char *text, size_t len)
{
    int rejected = 0;
    size_t i = 0;
    while (i < len) {
        size_t start = i;
        while (i < len && text[i] != '\n')
            ++i;
        size_t end = i;
        if (i < len)
            ++i; /* skip '\n' */
        for (size_t j = start; j < end; ++j) {
            if (text[j] == '#') {
                end = j;
                break;
            }
        }
        while (start < end && ac_is_space(text[start]))
            ++start;
        while (end > start && ac_is_space(text[end - 1]))
            --end;
        if (start == end)
            continue;
        size_t eq = start;
        while (eq < end && text[eq] != '=')
            ++eq;
        if (eq == end) {
            ++rejected;
            continue;
        }
        size_t ke = eq, vs = eq + 1;
        while (ke > start && ac_is_space(text[ke - 1]))
            --ke;
        while (vs < end && ac_is_space(text[vs]))
            ++vs;
        if (!ac_conf_set(c, text + start, ke - start, text + vs, end - vs))
            ++rejected;
    }
    return rejected;
}

/* ---- Z-order fallback ------------------------------------------------------
 *
 * Evidence (G3 fw1600, docs/temas/ANALOG_COMPOSITOR_G3.md, Paso 6):
 *  - stock GUI planes: GRAPH0 order 2 (zv90x_gui_disp.json), GRAPH1 order 1
 *    (zv90x_ar_disp.json); the stock video sink puts VIDEO0 at order 0
 *    (libOmxDispSink.so DisplaySink::startVideo, 0xd214..0xd23c);
 *  - the HAL accepts order < 9 (libduml_hal.so 0x8133c), but on HW the kernel
 *    rejected order 3 for plane 4 with EINVAL.
 * Order of trial: the requested order; then 8..4 (above the GUI, one cheap
 * ioctl each if the kernel allows a wider range); then 0, the stock order of
 * VIDEO0 (below the GUI). 1 and 2 belong to GRAPH1/GRAPH0 and are never picked
 * automatically (a duplicate could disturb the stock composition); they can
 * still be requested explicitly in the .conf. An explicit order= is tried
 * alone, without fallback, so a manual test means exactly what it says. */
static const int ac_order_fallback[] = {8, 7, 6, 5, 4, 0};

enum { AC_ORDER_MAX_CANDIDATES = 1 + (int)(sizeof(ac_order_fallback) / sizeof(ac_order_fallback[0])) };

static inline int ac_order_candidates(const struct ac_conf *c, int out[AC_ORDER_MAX_CANDIDATES])
{
    int n = 0;
    out[n++] = c->order;
    if (c->order_explicit)
        return n;
    for (size_t i = 0; i < sizeof(ac_order_fallback) / sizeof(ac_order_fallback[0]); ++i)
        if (ac_order_fallback[i] != c->order)
            out[n++] = ac_order_fallback[i];
    return n;
}

/* ---- Selection left over from a previous boot --------------------------- */

/* analog-on lives in /data and survives reboots. The file seen when the
 * worker starts is remembered; it only counts as a selection once the daemon
 * re-creates it (new inode) or touches it (O_TRUNC updates mtime). This keeps
 * the stock UI uncovered after a reboot without a daemon. */
struct ac_file_id {
    bool     present;
    uint64_t ino;
    int64_t  mtime_sec;
    int64_t  mtime_nsec;
};

static inline bool ac_selection_current(const struct ac_file_id *boot_marker,
                                        const struct ac_file_id *now)
{
    if (!now->present)
        return false;
    return !(boot_marker->present && boot_marker->ino == now->ino &&
             boot_marker->mtime_sec == now->mtime_sec &&
             boot_marker->mtime_nsec == now->mtime_nsec);
}

/* ---- View decision ------------------------------------------------------ */

enum ac_view {
    AC_VIEW_OFF = 0,         /* stock UI only: plane closed (or hidden) */
    AC_VIEW_CANVAS,          /* daemon canvas on the plane */
    AC_VIEW_PLACEHOLDER,     /* analog selected, no fresh canvas yet */
    AC_VIEW_PEEK             /* analog selected, overlay hidden after input */
};

struct ac_inputs {
    bool     enabled;        /* opt-in flag present */
    bool     analog_on;      /* /data/local/tmp/wtfg3/analog-on present */
    bool     canvas_valid;   /* file read and header verified */
    int64_t  canvas_age_ms;  /* wall clock minus canvas mtime */
    uint64_t now_ms;         /* monotonic */
    uint64_t peek_until_ms;  /* monotonic deadline, 0 = none */
    uint32_t stale_ms;
};

static inline enum ac_view ac_decide(const struct ac_inputs *in)
{
    if (!in->enabled || !in->analog_on)
        return AC_VIEW_OFF;
    if (in->peek_until_ms && in->now_ms < in->peek_until_ms)
        return AC_VIEW_PEEK;
    /* A small negative age only means clock jitter between writer and reader. */
    if (in->canvas_valid && in->canvas_age_ms >= -1000 &&
        in->canvas_age_ms <= (int64_t)in->stale_ms)
        return AC_VIEW_CANVAS;
    return AC_VIEW_PLACEHOLDER;
}

static inline const char *ac_view_name(enum ac_view v)
{
    switch (v) {
    case AC_VIEW_OFF: return "off";
    case AC_VIEW_CANVAS: return "canvas";
    case AC_VIEW_PLACEHOLDER: return "placeholder";
    case AC_VIEW_PEEK: return "peek";
    }
    return "?";
}

/* ---- Input: which evdev devices and events count as "user pressed" ------ */

/* fmt=auto: NV12 in plane-punch (validated on G3 fw1600 with 2048-byte rows:
 * correct colours and ~12 fps vs ~9 fps for ARGB, Etapa 1), ARGB in plane.
 * fmt=argb / fmt=nv12 force the format in any mode. */
static inline bool ac_want_nv12(const struct ac_conf *c)
{
    if (c->vop_fmt == AC_VOPFMT_NV12)
        return true;
    if (c->vop_fmt == AC_VOPFMT_ARGB)
        return false;
    return c->mode == AC_MODE_PLANE_PUNCH;
}

/* /dev/input is only touched when peek is explicitly enabled AND analog is
 * selected. At idle (no analog-on) the mod never opens an evdev node, so it
 * cannot disturb the stock dji_glasses input path. */
static inline bool ac_input_wanted(const struct ac_conf *c, bool analog_on)
{
    return c->peek && c->peek_ms > 0u && analog_on;
}

/* Device names declared by dump/system/etc/gui/zv902_gui_input.json. */
static inline bool ac_input_name_wanted(const char *name)
{
    static const char *const names[] = {
        "gpio_keys", "omc_keys", "wheel_keys", "ext_key", "ext_touch"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (name && strcmp(name, names[i]) == 0)
            return true;
    return false;
}

/* EV_KEY (1) with value 1 = key or touch down. */
static inline bool ac_input_is_press(uint16_t type, uint16_t code, int32_t value)
{
    (void)code;
    return type == 1u && value == 1;
}

/* ---- Pixels ------------------------------------------------------------- */

/* 640x360 -> 1920x1080 nearest-neighbour 3x into an ARGB plane with the
 * given stride in bytes (>= 1920 * 4). */
static inline void ac_expand_argb_row3x(const uint32_t *src, uint32_t *dst)
{
    for (uint32_t x = 0; x < AC_CANVAS_W; ++x) {
        uint32_t pixel = src[x];
        dst[x * 3u] = pixel;
        dst[x * 3u + 1u] = pixel;
        dst[x * 3u + 2u] = pixel;
    }
}

static inline void ac_upscale3x(const uint32_t *src, uint8_t *dst, size_t dst_stride)
{
    for (uint32_t y = 0; y < AC_CANVAS_H; ++y) {
        const uint32_t *s = src + (size_t)y * AC_CANVAS_W;
        uint32_t *d0 = (uint32_t *)(void *)(dst + (size_t)(y * 3u) * dst_stride);
        ac_expand_argb_row3x(s, d0);
        memcpy(dst + (size_t)(y * 3u + 1u) * dst_stride, d0, (size_t)AC_PANEL_W * 4u);
        memcpy(dst + (size_t)(y * 3u + 2u) * dst_stride, d0, (size_t)AC_PANEL_W * 4u);
    }
}

#define AC_PLACEHOLDER_BG     0xff08121au
#define AC_PLACEHOLDER_ACCENT 0xff2fd3c8u

/* Same palette as the daemon: dark background, cyan frame and a centred bar.
 * Shown while analog is selected but no fresh canvas exists. */
static inline void ac_fill_placeholder(uint32_t *px)
{
    for (size_t i = 0; i < (size_t)AC_CANVAS_W * AC_CANVAS_H; ++i)
        px[i] = AC_PLACEHOLDER_BG;
    for (uint32_t y = 0; y < AC_CANVAS_H; ++y) {
        for (uint32_t x = 0; x < AC_CANVAS_W; ++x) {
            bool frame = x < 4u || y < 4u || x >= AC_CANVAS_W - 4u || y >= AC_CANVAS_H - 4u;
            bool bar = y >= 176u && y < 184u && x >= 240u && x < 400u;
            if (frame || bar)
                px[(size_t)y * AC_CANVAS_W + x] = AC_PLACEHOLDER_ACCENT;
        }
    }
}

/* ---- GUI frame (gui mode) -------------------------------------------------
 *
 * duss_frame_buffer fields (G3 fw1600; RE of ioctl_disp_vop_push_frame and
 * docs/temas/ANALOG_COMPOSITOR_G3.md, Paso 7) and duss_hal_mem_buf fields
 * (ion_mem_map2 0x30f9c). */
#define AC_FB_MEM_BUF      0x20u
#define AC_FB_PIX_FMT      0x28u
#define AC_FB_WIDTH        0x38u
#define AC_FB_HEIGHT       0x3cu
#define AC_FB_P0_STRIDE    0x40u
#define AC_FB_P0_OFFSET    0x44u
#define AC_FB_PLANE_COUNT  0xb0u
#define AC_MB_FLAGS        0x1cu
#define AC_MB_VADDR        0x28u
#define AC_MB_FLAG_CACHED  0x10u
#define AC_DUSS_ARGB8_I32  20015u   /* zv90x_gui_disp.json: DUSS_PIXFMT_ARGB8_I32 */
#define AC_GUI_PLANE       5        /* GRAPH0 */
#define AC_MEM_SYNC_CLEAN  0x2u     /* duss_hal_mem_sync: CPU -> device */

struct ac_frame_info {
    uint32_t pix_fmt;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t offset;
    uint32_t plane_count;
};

static inline uint32_t ac_rd32(const void *base, size_t off)
{
    uint32_t v;
    memcpy(&v, (const uint8_t *)base + off, sizeof(v));
    return v;
}

static inline void ac_frame_read(const void *fb, struct ac_frame_info *fi)
{
    fi->pix_fmt = ac_rd32(fb, AC_FB_PIX_FMT);
    fi->width = ac_rd32(fb, AC_FB_WIDTH);
    fi->height = ac_rd32(fb, AC_FB_HEIGHT);
    fi->stride = ac_rd32(fb, AC_FB_P0_STRIDE);
    fi->offset = ac_rd32(fb, AC_FB_P0_OFFSET);
    fi->plane_count = ac_rd32(fb, AC_FB_PLANE_COUNT);
}

/* Only the full-panel ARGB GUI frame is drawn into. */
static inline bool ac_frame_drawable(const struct ac_frame_info *fi)
{
    return fi->pix_fmt == AC_DUSS_ARGB8_I32 && fi->width == AC_PANEL_W &&
           fi->height == AC_PANEL_H && fi->plane_count == 1u &&
           fi->stride >= AC_PANEL_W * 4u && fi->stride % 4u == 0u &&
           fi->stride <= 4u * 4096u && fi->offset % 4u == 0u;
}

#define AC_WINDOW_X     320u
#define AC_WINDOW_Y     180u
#define AC_WINDOW_FRAME 2u

/* Draws the 640x360 canvas into a 1920x1080 ARGB frame: 3x full panel, or 2x
 * at (320,180) with a 2 px accent frame. Only the canvas area (and frame) is
 * written; the rest of the GUI frame is left untouched. */
static inline void ac_blit_canvas(const uint32_t *src, uint8_t *dst, size_t stride, int layout)
{
    if (layout == AC_LAYOUT_FULL) {
        ac_upscale3x(src, dst, stride);
        return;
    }
    const uint32_t x0 = AC_WINDOW_X, y0 = AC_WINDOW_Y;
    const uint32_t w = AC_CANVAS_W * 2u, h = AC_CANVAS_H * 2u, f = AC_WINDOW_FRAME;
    for (uint32_t y = y0 - f; y < y0 + h + f; ++y) {
        uint32_t *row = (uint32_t *)(void *)(dst + (size_t)y * stride);
        if (y < y0 || y >= y0 + h) {
            for (uint32_t x = x0 - f; x < x0 + w + f; ++x)
                row[x] = AC_PLACEHOLDER_ACCENT;
            continue;
        }
        for (uint32_t i = 0; i < f; ++i) {
            row[x0 - f + i] = AC_PLACEHOLDER_ACCENT;
            row[x0 + w + i] = AC_PLACEHOLDER_ACCENT;
        }
        const uint32_t *s = src + (size_t)((y - y0) / 2u) * AC_CANVAS_W;
        uint32_t *d = row + x0;
        for (uint32_t x = 0; x < AC_CANVAS_W; ++x) {
            d[2u * x] = s[x];
            d[2u * x + 1u] = s[x];
        }
    }
}

/* ---- Gate helpers --------------------------------------------------------- */

enum { AC_BUILD_ID_SIZE = 16 };

/* Walk a PT_NOTE segment and require exactly one GNU build-id note that
 * equals `expected`. */
static inline bool ac_note_has_build_id(const void *notes, size_t size,
                                        const unsigned char expected[AC_BUILD_ID_SIZE])
{
    const unsigned char *cursor = notes;
    bool matches = false;
    while (size >= 3 * sizeof(uint32_t)) {
        uint32_t header[3];
        memcpy(header, cursor, sizeof(header));
        cursor += sizeof(header);
        size -= sizeof(header);
        size_t name = ((size_t)header[0] + 3) & ~(size_t)3;
        size_t desc = ((size_t)header[1] + 3) & ~(size_t)3;
        if (name > size || desc > size - name)
            return false;
        if (header[2] == 3 && header[0] == 4 && memcmp(cursor, "GNU", 4) == 0) {
            if (matches || header[1] != AC_BUILD_ID_SIZE ||
                memcmp(cursor + name, expected, AC_BUILD_ID_SIZE) != 0)
                return false;
            matches = true;
        }
        cursor += name + desc;
        size -= name + desc;
    }
    return matches && size == 0;
}

/* AArch64 "mov w1, #lo16" and "movk w1, #hi16, lsl #16": the pair the stock
 * ioctl_disp_* wrappers use to build each request number. */
static inline uint32_t ac_insn_mov_w1(uint32_t req)
{
    return 0x52800001u | ((req & 0xffffu) << 5);
}

static inline uint32_t ac_insn_movk_w1_hi(uint32_t req)
{
    return 0x72a00001u | ((req >> 16) << 5);
}

#endif /* WTFG3_ANALOG_COMPOSITOR_CORE_H */
