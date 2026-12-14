/* SPDX-License-Identifier: MIT */
#include "control_panel_runtime.h"

#include <stddef.h>

/* EW key codes from zv902_gui_input.json (key_mapping). Physical 5D up/down
 * verified on the G3 (2026-12-10): 206 moves the selection up, 205 down. */
enum {
    WTFG3_BACK_KEY = 201,
    WTFG3_UP_KEY = 206,
    WTFG3_DOWN_KEY = 205,
    /* Physical 5D left/right verified on the G3 (2026-12-10): 207 is the LEFT
     * button (opens our right-edge panel and enters submenus), 208 is the
     * RIGHT button (goes back / closes; with the panel closed it belongs to
     * stock and opens DJI's left menu). */
    WTFG3_RIGHT_KEY = 208,
    WTFG3_OPEN_KEY = 207,
    WTFG3_OK_KEY = 209,
};

/* The group spans the whole root so the cascade has room to the left of the
 * bar. It slides in from the right edge in WTFG3_SLIDE_MS whatever its width
 * (v0.2.2: 620 px at 52 px per 16 ms, the same ~190 ms). */
enum {
    WTFG3_PANEL_MAX_WIDTH = 4096,
    WTFG3_SLIDE_MS = 190,
};

static struct wtfg3_rect wtfg3_bounds(const struct wtfg3_panel *panel, int32_t slide)
{
    int32_t left = panel->area.right - slide;
    return (struct wtfg3_rect){left, panel->area.top, left + panel->width, panel->area.bottom};
}

static void wtfg3_detach(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops)
{
    if (!panel->group)
        return;
    ops->destroy(panel->root, panel->group);
    panel->group = NULL;
    panel->root = NULL;
    panel->depth = 0;
}

static bool wtfg3_open(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                      void *root, uint64_t now)
{
    struct wtfg3_rect area = ops->extent(root);
    int64_t width = (int64_t)area.right - area.left;
    if (width <= 0 || area.top >= area.bottom || area.right > INT32_MAX - WTFG3_PANEL_MAX_WIDTH)
        return false;
    panel->area = area;
    panel->width = width < WTFG3_PANEL_MAX_WIDTH ? (int32_t)width : WTFG3_PANEL_MAX_WIDTH;
    void *group = ops->create(root, wtfg3_bounds(panel, 0));
    if (!group)
        return false;

    panel->root = root;
    panel->group = group;
    panel->started_ms = now;
    panel->motion = WTFG3_PANEL_OPENING;
    panel->slide = 0;
    panel->depth = 1;
    panel->level[0] = (struct wtfg3_nav_level){0, 0};
    return true;
}

static void wtfg3_animate(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                         void *root, uint64_t now)
{
    uint64_t elapsed = now - panel->started_ms;
    int32_t step = elapsed >= WTFG3_SLIDE_MS ? panel->width :
                   (int32_t)((uint64_t)panel->width * elapsed / WTFG3_SLIDE_MS);
    bool opening = panel->motion == WTFG3_PANEL_OPENING;
    int32_t slide = opening ? step : panel->from_slide - step;
    if (slide > panel->width)
        slide = panel->width;
    if (slide < 0)
        slide = 0;
    if (slide != panel->slide) {
        struct wtfg3_rect bounds = wtfg3_bounds(panel, slide);
        struct wtfg3_rect dirty = bounds;
        if (slide < panel->slide)
            dirty.left = panel->area.right - panel->slide;
        dirty.right = panel->area.right;
        ops->move(root, panel->group, bounds, dirty);
        panel->slide = slide;
    }
    if (opening && slide == panel->width)
        panel->motion = WTFG3_PANEL_OPEN;
    else if (!opening && slide == 0)
        wtfg3_detach(panel, ops);
}

void wtfg3_panel_tick(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                     void *root, uint64_t now)
{
    if (!panel->group)
        return;
    if (root != panel->root || now == UINT64_MAX || now < panel->started_ms ||
        !ops->active(root, panel->group)) {
        wtfg3_detach(panel, ops);
        return;
    }
    if (panel->motion != WTFG3_PANEL_OPEN)
        wtfg3_animate(panel, ops, root, now);
    for (unsigned depth = 0; panel->group && depth < panel->depth; ++depth)
        ops->select(panel->group, depth, panel->level[depth].selected);
}

/* Bit of a 5D key in panel->held, or -1 for keys the panel never consumes. */
static int wtfg3_key_bit(int32_t key)
{
    switch (key) {
    case WTFG3_BACK_KEY: case WTFG3_UP_KEY: case WTFG3_DOWN_KEY:
    case WTFG3_RIGHT_KEY: case WTFG3_OPEN_KEY: case WTFG3_OK_KEY:
        return key - WTFG3_BACK_KEY;
    default:
        return -1;
    }
}

/* Enters the submenu of the selected row; false when the row has none. At
 * the fixed depth limit, or when the level cannot be built, the row is inert
 * and the stack stays as it was. */
static bool wtfg3_enter(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops)
{
    struct wtfg3_nav_level *top = &panel->level[panel->depth - 1];
    int child = ops->child(top->menu, top->selected);
    if (child < 0)
        return false;
    if (panel->depth < WTFG3_NAV_DEPTH && ops->push(panel->group, panel->depth, (unsigned)child)) {
        panel->level[panel->depth] = (struct wtfg3_nav_level){(unsigned)child, 0};
        ++panel->depth;
        ops->select(panel->group, panel->depth - 1, 0);
    }
    return true;
}

static void wtfg3_navigate(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                          int32_t key)
{
    if (panel->motion == WTFG3_PANEL_CLOSING)
        return; /* swallowed while the panel slides out */
    struct wtfg3_nav_level *top = &panel->level[panel->depth - 1];
    unsigned selected = top->selected, rows = ops->rows(top->menu);
    if (key == WTFG3_UP_KEY && selected > 0)
        --selected;
    else if (key == WTFG3_DOWN_KEY && selected + 1 < rows)
        ++selected;
    else if (key == WTFG3_OPEN_KEY)
        (void)wtfg3_enter(panel, ops);
    else if (key == WTFG3_OK_KEY && !wtfg3_enter(panel, ops))
        ops->activate(panel->group, panel->depth - 1, top->menu, selected);
    if (selected != top->selected) {
        top->selected = selected;
        ops->select(panel->group, panel->depth - 1, selected);
    }
}

/* Right or Back: one level back; from the bar, slide the panel out. */
static void wtfg3_back(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops, uint64_t now)
{
    if (panel->motion == WTFG3_PANEL_CLOSING)
        return;
    if (panel->depth > 1) {
        --panel->depth;
        ops->pop(panel->group, panel->depth);
        return;
    }
    panel->motion = WTFG3_PANEL_CLOSING;
    panel->started_ms = now;
    panel->from_slide = panel->slide;
}

/* v0.3.1: the stock focus (ops->stock_clear) is the opening gate. The drawer
 * scan is an optional diagnostic that may be off, disabled by the fail-safe,
 * paused or unresolved, so UNKNOWN never blocks and CLOSED_250 is not
 * required: the focus already moves to DuDrawerContainer while a drawer is
 * open (CONTROL_PANEL_NATIVE_MENU.md §9.8). Only positive evidence of an open
 * drawer, from a scan that completed in time, still vetoes. */
static bool wtfg3_drawers_allow(enum wtfg3_stock_state stock)
{
    return stock != WTFG3_STOCK_OPEN;
}

bool wtfg3_panel_key(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops, void *root,
                    int32_t key, uint8_t edge, enum wtfg3_stock_state stock, uint64_t now)
{
    int bit = wtfg3_key_bit(key);
    if (bit < 0)
        return false;
    uint32_t mask = UINT32_C(1) << bit;
    if (panel->held & mask) {
        if (edge == 0)
            panel->held &= ~mask;
        return true;
    }
    if (edge != 1 || now == UINT64_MAX || !root)
        return false;

    /* The stock key callback may change roots between two events in one drain. */
    if (panel->group && (root != panel->root || !ops->active(root, panel->group)))
        wtfg3_detach(panel, ops);
    if (!panel->group) {
        /* Closed: only a clean stock UI opens the panel; with a stock menu,
         * drawer or popup open (or an unreadable focus) the left press is
         * theirs (it closes DJI's left menu), and every other key belongs
         * to stock. */
        if (key != WTFG3_OPEN_KEY || !ops->stock_clear(root) || !wtfg3_drawers_allow(stock) ||
            !wtfg3_open(panel, ops, root, now))
            return false;
    } else if (key == WTFG3_BACK_KEY || key == WTFG3_RIGHT_KEY) {
        /* Directional like the stock menus: left enters (the cascade grows to
         * the left), right or Back goes back, and from the bar slides the
         * panel out. The press that closes it is consumed, so the next
         * right/centre press goes to stock (DJI's left menu) and two menus
         * are never open at once. */
        wtfg3_back(panel, ops, now);
    } else {
        wtfg3_navigate(panel, ops, key);
    }
    panel->held |= mask;
    return true;
}

bool wtfg3_panel_open_forced(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                            void *root, enum wtfg3_stock_state stock, uint64_t now)
{
    if (panel->group || !root || now == UINT64_MAX || !ops->stock_clear(root) ||
        !wtfg3_drawers_allow(stock))
        return false;
    /* A stale root from a previous session was dropped by the frame tick. */
    return wtfg3_open(panel, ops, root, now);
}

void wtfg3_panel_teardown(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops)
{
    wtfg3_detach(panel, ops);
    *panel = (struct wtfg3_panel){0};
}
