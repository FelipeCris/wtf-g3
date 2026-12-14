/*
 * analog_compositor_gui.h — "gui" mode of the G3 analog compositor (original
 * MIT code, see framework/mods/LICENSE).
 *
 * On G3 fw1600 the kernel only lets a second client blend its own VOP plane at
 * order 0, below the GUI (GRAPH0 = 2, GRAPH1 = 1), where it stays hidden
 * (docs/temas/ANALOG_COMPOSITOR_G3.md, Paso 7). Instead, this mode draws the
 * canvas into the ARGB frame the stock GUI pushes to GRAPH0, right before it
 * reaches duss_hal_display_push_frame. The device glue installs
 * ac_gui_on_push() in libdisp_eng.so's GOT slot for that function.
 *
 * Threads: the worker publishes canvases with ac_gui_publish() and toggles
 * ac_gui_set_active(); the GUI thread runs ac_gui_on_push(). A triple buffer
 * lets the hook read a stable canvas while the worker writes the next one.
 * The hook never logs, allocates or blocks; it counts events for the worker.
 */
#ifndef WTFG3_ANALOG_COMPOSITOR_GUI_H
#define WTFG3_ANALOG_COMPOSITOR_GUI_H

#include "analog_compositor_core.h"

#include <stdatomic.h>

typedef int (*ac_push_fn)(void *inst, uint32_t plane, void *fb);
typedef int (*ac_mem_map_fn)(void *mem_buf, void **out_vaddr);
typedef int (*ac_mem_sync_fn)(void *mem_buf, uint32_t flags);

enum { AC_GUI_SLOTS = 3 };

struct ac_gui {
    uint32_t       slots[AC_GUI_SLOTS][AC_CANVAS_W * AC_CANVAS_H];
    atomic_int     ready;       /* slot with the latest canvas, -1 = none */
    atomic_int     reading;     /* slot the hook is reading, -1 = none */
    atomic_bool    active;      /* draw while true */
    atomic_int     layout;      /* enum ac_layout */

    /* stock functions, set once before the GOT slot is patched */
    ac_push_fn     real_push;
    ac_mem_map_fn  mem_map;     /* optional: map a frame that has no vaddr */
    ac_mem_sync_fn mem_sync;    /* required for cached frames */

    /* counters read by the worker (relaxed) */
    atomic_uint    pushes;          /* GRAPH0 pushes seen */
    atomic_uint    draws;           /* frames drawn into */
    atomic_uint    skip_format;     /* GRAPH0 frame not 1920x1080 ARGB */
    atomic_uint    skip_unmapped;   /* no CPU address for the frame */
    atomic_uint    skip_nosync;     /* cached frame and no sync function */
    atomic_uint    last_fmt;        /* last rejected format, for the log */
    atomic_uint    last_w;
    atomic_uint    last_h;
};

static inline void ac_gui_init(struct ac_gui *g, ac_push_fn real_push,
                               ac_mem_map_fn mem_map, ac_mem_sync_fn mem_sync)
{
    memset(g->slots, 0, sizeof(g->slots));
    atomic_init(&g->ready, -1);
    atomic_init(&g->reading, -1);
    atomic_init(&g->active, false);
    atomic_init(&g->layout, AC_LAYOUT_WINDOW);
    g->real_push = real_push;
    g->mem_map = mem_map;
    g->mem_sync = mem_sync;
    atomic_init(&g->pushes, 0);
    atomic_init(&g->draws, 0);
    atomic_init(&g->skip_format, 0);
    atomic_init(&g->skip_unmapped, 0);
    atomic_init(&g->skip_nosync, 0);
    atomic_init(&g->last_fmt, 0);
    atomic_init(&g->last_w, 0);
    atomic_init(&g->last_h, 0);
}

/* Worker: copy a canvas into a slot that is neither published nor being read,
 * then publish it. The hook never reads a slot while it is written. */
static inline void ac_gui_publish(struct ac_gui *g, const uint32_t *px)
{
    int ready = atomic_load(&g->ready);
    int reading = atomic_load(&g->reading);
    int slot = 0;
    while (slot == ready || slot == reading)
        ++slot;
    memcpy(g->slots[slot], px, sizeof(g->slots[slot]));
    atomic_store(&g->ready, slot);
}

static inline void ac_gui_set_active(struct ac_gui *g, bool on, int layout)
{
    atomic_store(&g->layout, layout);
    atomic_store(&g->active, on);
}

/* Hook: pin the published slot. Re-checks ready so the worker cannot have
 * picked this slot for writing between the load and the pin. */
static inline int ac_gui_pin(struct ac_gui *g)
{
    int slot;
    do {
        slot = atomic_load(&g->ready);
        atomic_store(&g->reading, slot);
    } while (slot != atomic_load(&g->ready));
    return slot;
}

/* Draws into a GRAPH0 frame when active; always forwards to the stock push. */
static inline void ac_gui_draw(struct ac_gui *g, void *fb)
{
    atomic_fetch_add_explicit(&g->pushes, 1u, memory_order_relaxed);
    if (!fb)
        return;
    struct ac_frame_info fi;
    ac_frame_read(fb, &fi);
    if (!ac_frame_drawable(&fi)) {
        atomic_store_explicit(&g->last_fmt, fi.pix_fmt, memory_order_relaxed);
        atomic_store_explicit(&g->last_w, fi.width, memory_order_relaxed);
        atomic_store_explicit(&g->last_h, fi.height, memory_order_relaxed);
        atomic_fetch_add_explicit(&g->skip_format, 1u, memory_order_relaxed);
        return;
    }
    void *mem_buf;
    memcpy(&mem_buf, (const uint8_t *)fb + AC_FB_MEM_BUF, sizeof(mem_buf));
    if (!mem_buf) {
        atomic_fetch_add_explicit(&g->skip_unmapped, 1u, memory_order_relaxed);
        return;
    }
    void *va;
    memcpy(&va, (const uint8_t *)mem_buf + AC_MB_VADDR, sizeof(va));
    if (!va && g->mem_map && (g->mem_map(mem_buf, &va) != 0))
        va = NULL;
    if (!va) {
        atomic_fetch_add_explicit(&g->skip_unmapped, 1u, memory_order_relaxed);
        return;
    }
    uint32_t flags = ac_rd32(mem_buf, AC_MB_FLAGS);
    bool cached = (flags & AC_MB_FLAG_CACHED) != 0u;
    if (cached && !g->mem_sync) {
        atomic_fetch_add_explicit(&g->skip_nosync, 1u, memory_order_relaxed);
        return;
    }
    int slot = ac_gui_pin(g);
    if (slot >= 0 && slot < AC_GUI_SLOTS) {
        ac_blit_canvas(g->slots[slot], (uint8_t *)va + fi.offset, fi.stride,
                       atomic_load(&g->layout));
        if (cached)
            (void)g->mem_sync(mem_buf, AC_MEM_SYNC_CLEAN);
        atomic_fetch_add_explicit(&g->draws, 1u, memory_order_relaxed);
    }
    atomic_store(&g->reading, -1);
}

static inline int ac_gui_on_push(struct ac_gui *g, void *inst, uint32_t plane, void *fb)
{
    if ((plane & 0xffu) == (uint32_t)AC_GUI_PLANE && atomic_load(&g->active))
        ac_gui_draw(g, fb);
    else if ((plane & 0xffu) == (uint32_t)AC_GUI_PLANE)
        atomic_fetch_add_explicit(&g->pushes, 1u, memory_order_relaxed);
    return g->real_push ? g->real_push(inst, plane, fb) : 0;
}

/* GOT slot swap: only replaces the expected value (CAS). */
static inline bool ac_got_swap(uintptr_t *slot, uintptr_t expected, uintptr_t value)
{
    return __atomic_compare_exchange_n(slot, &expected, value, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

#endif /* WTFG3_ANALOG_COMPOSITOR_GUI_H */
