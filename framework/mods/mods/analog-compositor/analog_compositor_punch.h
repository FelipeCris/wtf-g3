/*
 * analog_compositor_punch.h — "plane-punch" mode of the G3 analog compositor
 * (original MIT code, see framework/mods/LICENSE).
 *
 * plane mode puts our VIDEO0 plane at order 0, below the stock GUI (GRAPH0,
 * order 2), so the opaque disconnect background hides it. The commercial
 * third-party stack keeps VIDEO0 at order 0 too and makes it visible by
 * punching a hole in GRAPH0: it sets the EW disconnect-background ViewsImage
 * (DuBackgroundBackgroundImage) to alpha 0 from the GUI thread, and restores
 * it when analog ends (docs/temas/THIRDPARTY_DRAW_PATH_RE.md, Paso 8).
 *
 * This header holds the device-independent logic: borrow CoreRoot from the
 * stock GUI context (as in ew_panel_ew.c), validate the application and
 * background VMTs, then apply/restore through the EW setters.
 *
 * The two EW setters and all struct offsets are verified against libew_gls.so
 * (fw 01.00.1600, build 38460): ViewsImage_OnSetColor stores the ARGB color at
 * ViewsImage+0x78 (120) and ViewsImage_OnSetAlphaBlended toggles bit 1 of the
 * view-state byte at ViewsImage+0x40 (64). The disconnect background lives at
 * CoreRoot+0x1338 and its embedded ViewsImage at +0xa8.
 */
#ifndef WTFG3_ANALOG_COMPOSITOR_PUNCH_H
#define WTFG3_ANALOG_COMPOSITOR_PUNCH_H

#include "analog_compositor_core.h"

#include <stdatomic.h>

/* CoreRoot / ViewsImage layout (libew_gls.so 1600). */
#define AC_CR_BG_PTR        0x1338u   /* CoreRoot + 0x1338 -> DuBackgroundBackgroundImage */
#define AC_BG_IMG           0xa8u     /* background + 0xa8 -> embedded ViewsImage */
#define AC_VIEW_STATE_OFF   0x40u     /* ViewsImage + 64: CoreView state byte */
#define AC_VIEW_COLOR_OFF   0x78u     /* ViewsImage + 120: ARGB color */
#define AC_STATE_ALPHABLEND 0x2u      /* bit 1 = CoreViewStateAlphaBlended */
#define AC_PUNCH_LOCATE_MAX 64u       /* GUI passes per open or close request */

typedef void (*ac_ew_set_alpha_fn)(void *img, int on);
typedef void (*ac_ew_set_color_fn)(void *img, uint32_t argb);

struct ac_punch_vmt {
    const void *zv902;
    const void *dufpv;
    const void *background;
};

struct ac_punch {
    struct ac_punch_vmt vmt;
    void               *img;        /* GUI only: identity of the punched image */
    ac_ew_set_alpha_fn  set_alpha;  /* ViewsImage_OnSetAlphaBlended */
    ac_ew_set_color_fn  set_color;  /* ViewsImage_OnSetColor */
    atomic_bool         want;       /* worker wants the hole open */
    bool                last_want;  /* GUI only: reset the budget on request changes */
    atomic_bool         applied;    /* hole currently open, published for exit/stats */
    uint32_t            saved_color;
    int                 saved_alpha;
    atomic_uint         punches;    /* times the hole was opened */
    atomic_uint         restores;   /* times it was restored */
    atomic_uint         locate_tries;
};

static inline void ac_punch_init(struct ac_punch *p, struct ac_punch_vmt vmt,
                                ac_ew_set_alpha_fn set_alpha, ac_ew_set_color_fn set_color)
{
    p->vmt = vmt;
    p->img = NULL;
    p->set_alpha = set_alpha;
    p->set_color = set_color;
    atomic_init(&p->want, false);
    p->last_want = false;
    atomic_init(&p->applied, false);
    p->saved_color = 0;
    p->saved_alpha = 0;
    atomic_init(&p->punches, 0);
    atomic_init(&p->restores, 0);
    atomic_init(&p->locate_tries, 0);
}

/* Reads the ViewsImage fields the setters own. Separated for host testing. */
static inline uint32_t ac_view_color(const void *img)
{
    return ac_rd32(img, AC_VIEW_COLOR_OFF);
}

static inline int ac_view_alpha_blended(const void *img)
{
    uint8_t st;
    memcpy(&st, (const uint8_t *)img + AC_VIEW_STATE_OFF, 1);
    return (st & AC_STATE_ALPHABLEND) ? 1 : 0;
}

/* The verified BSP supplies live EW objects on the GUI thread. Validate the
 * application layout before reading its background field. */
static inline void *ac_punch_locate(const void *context, const struct ac_punch_vmt *classes)
{
    if (!context)
        return NULL;
    const uint8_t *root;
    memcpy(&root, context, sizeof(root));
    if (!root)
        return NULL;
    const void *vmt;
    memcpy(&vmt, root, sizeof(vmt));
    if (!vmt || (vmt != classes->zv902 && vmt != classes->dufpv))
        return NULL;
    uint8_t *background;
    memcpy(&background, root + AC_CR_BG_PTR, sizeof(background));
    if (!background)
        return NULL;
    memcpy(&vmt, background, sizeof(vmt));
    return vmt && vmt == classes->background ? background + AC_BG_IMG : NULL;
}

/* Only borrow the image inside a BSP call. A saved pointer is used solely
 * for identity, never for dereferencing an object from an earlier pass. */
static inline bool ac_punch_tick(struct ac_punch *p, const void *context)
{
    bool want = atomic_load_explicit(&p->want, memory_order_acquire);
    if (want != p->last_want) {
        p->last_want = want;
        atomic_store_explicit(&p->locate_tries, 0u, memory_order_relaxed);
    }
    if (want == atomic_load_explicit(&p->applied, memory_order_relaxed) || !context)
        return false;
    unsigned tries = atomic_load_explicit(&p->locate_tries, memory_order_relaxed);
    if (tries >= AC_PUNCH_LOCATE_MAX)
        return false;
    atomic_store_explicit(&p->locate_tries, tries + 1u, memory_order_relaxed);

    void *img = ac_punch_locate(context, &p->vmt);
    if (!img || (!want && img != p->img))
        return false;
    if (want) {
        p->saved_color = ac_view_color(img);
        p->saved_alpha = ac_view_alpha_blended(img);
        p->set_alpha(img, 0);
        p->set_color(img, 0x00000000u);
        p->img = img;
        atomic_fetch_add_explicit(&p->punches, 1u, memory_order_relaxed);
    } else {
        p->set_color(img, p->saved_color);
        p->set_alpha(img, p->saved_alpha);
        p->img = NULL;
        atomic_fetch_add_explicit(&p->restores, 1u, memory_order_relaxed);
    }
    atomic_store_explicit(&p->applied, want, memory_order_release);
    return true;
}

static inline void ac_punch_set_want(struct ac_punch *p, bool on)
{
    atomic_store_explicit(&p->want, on, memory_order_release);
}

#endif /* WTFG3_ANALOG_COMPOSITOR_PUNCH_H */
