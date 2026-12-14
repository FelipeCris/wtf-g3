/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_CONTROL_PANEL_RUNTIME_H
#define WTFG3_CONTROL_PANEL_RUNTIME_H

#include "ew_panel_state.h"

struct wtfg3_rect {
    int32_t left, top, right, bottom;
};

/* Fixed panel stack: the icon bar (level 0) plus up to two cascading panels,
 * each one opening to the left of the previous (CONTROL_PANEL_V03.md §4.1). */
#define WTFG3_NAV_DEPTH 3

struct wtfg3_panel_ops {
    struct wtfg3_rect (*extent)(void *root);
    /* Attaches the group with the bar (level 0, menu 0) already built. */
    void *(*create)(void *root, struct wtfg3_rect initial);
    bool (*active)(void *root, void *group);
    void (*move)(void *root, void *group, struct wtfg3_rect bounds, struct wtfg3_rect dirty);
    void (*destroy)(void *root, void *group);
    /* Content of a menu: number of rows (>= 1 for menu 0) and the submenu a
     * row opens, or -1. A build without the cascade classes reports -1 for
     * every row, which is the v0.2.2 single list. */
    unsigned (*rows)(unsigned menu);
    int (*child)(unsigned menu, unsigned row);
    /* Builds level `depth` (1 .. WTFG3_NAV_DEPTH-1) showing `menu` to the left
     * of level depth-1. False: nothing was added, the stack stays as it was. */
    bool (*push)(void *group, unsigned depth, unsigned menu);
    /* Removes level `depth` (the top one). */
    void (*pop)(void *group, unsigned depth);
    /* Shows `row` as selected at `depth`. Called when the selection changes
     * and re-asserted for every level on every GUI pass while attached,
     * because EW may recompute an item's view state behind our back. */
    void (*select)(void *group, unsigned depth, unsigned row);
    /* OK on a row without submenu at the top level (not while closing). */
    void (*activate)(void *group, unsigned depth, unsigned menu, unsigned row);
    /* The opening gate: true only when no stock menu, drawer, popup or
     * dialog owns the 5D (root focus on DuOSDView, CONTROL_PANEL_NATIVE_MENU.md
     * §9). Asked right before an open; false (or unreadable) leaves the key
     * to stock. Since v0.3.1 it does not wait for the drawer scan. */
    bool (*stock_clear)(void *root);
};

enum wtfg3_panel_motion { WTFG3_PANEL_OPENING, WTFG3_PANEL_OPEN, WTFG3_PANEL_CLOSING };

struct wtfg3_nav_level {
    unsigned menu;
    unsigned selected;
};

struct wtfg3_panel {
    void *root;
    void *group;
    struct wtfg3_rect area;
    uint64_t started_ms;
    int32_t width;
    int32_t slide;
    int32_t from_slide;
    enum wtfg3_panel_motion motion;
    unsigned depth; /* levels on screen, 1 (bar) .. WTFG3_NAV_DEPTH; 0 detached */
    struct wtfg3_nav_level level[WTFG3_NAV_DEPTH];
    /* One bit per consumed 5D key (EW 201..209) whose release is still due. */
    uint32_t held;
};

void wtfg3_panel_tick(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                     void *root, uint64_t now);
/* Opt-in test switch: open the panel once, with the same stock gates as the
 * 207 key, without synthesizing a held key. Returns true when it opened. */
bool wtfg3_panel_open_forced(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops,
                            void *root, enum wtfg3_stock_state stock, uint64_t now);
/* 5D keys (EW). Closed: 207 (left) opens when ops->stock_clear agrees (clean
 * stock focus) and the optional drawer scan has not observed an open drawer
 * (`stock` UNKNOWN, CLOSED_WAIT or CLOSED_250 never block; only
 * WTFG3_STOCK_OPEN vetoes); every other key is stock's. Open: 206/205 move the
 * selection of the top level up/down; 207 (left) or 209 (centre) enter the
 * row's submenu (209 on a row without one activates it); 208 (right) or 201
 * (Back) go back one level, and from the bar close the panel. Returns true
 * when the key was consumed (EW never sees it). Repeats and the release of a
 * consumed press are consumed too. */
bool wtfg3_panel_key(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops, void *root,
                    int32_t key, uint8_t edge, enum wtfg3_stock_state stock, uint64_t now);
void wtfg3_panel_teardown(struct wtfg3_panel *panel, const struct wtfg3_panel_ops *ops);

#endif
