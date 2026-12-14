/* SPDX-License-Identifier: MIT */
#include "api.h"
#include "control_panel_runtime.h"
#include "ew_panel_ew.h"
#include "key_sound.h"
#include "panel_content.h"
#include "panel_io.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/system_properties.h>

#define WTFG3_CONTROL_PANEL_TAG "wtfg3-control-panel"
#define WTFG3_CONTROL_PANEL_VERSION WTFG3_PANEL_VERSION

/* Identical field layout in the two admitted libew_gls.so builds. */
enum {
    WTFG3_VIEW_OWNER = 48,
    WTFG3_VIEW_STATE = 64,
    WTFG3_MODAL_BIT = 0x80,
    WTFG3_ROOT_MODAL = 176,
    WTFG3_MODAL_PREVIOUS = 32,
    WTFG3_MODAL_GROUP = 40,
    /* MxBindableSwitchMenuItem embeds its MxBindableSwitch at +2256, whose
     * Active byte is +537 (CONTROL_PANEL_V03.md §3.1, 38460). */
    WTFG3_SWITCH_IN_ITEM = 2256,
    WTFG3_SWITCH_ACTIVE = 537,
};

/* Icon bar (level 0), in the panel group's local coordinates. The group spans
 * the root and slides in from its right edge; its children follow it. A
 * DuThemedControlsLevel2Menu holds one DuThemedControlsIconTextMenuItem per
 * entry plus a DuThemedControlsRegularFocusRing drawn behind the selected
 * row. Geometry as v0.2.2 (CONTROL_PANEL_NATIVE_MENU.md §3): the bar ends
 * 115 px before the right edge. */
enum {
    WTFG3_MENU_W = 225,        /* themed menu width */
    WTFG3_MENU_RIGHT = 115,    /* gap between the bar and the group's right edge */
    WTFG3_MENU_TOP = 90,
    WTFG3_ROW_TOP = 22,        /* first row, menu-local */
    WTFG3_ROW_PITCH = 176,
    WTFG3_ROW_W = 212,
    WTFG3_ROW_H = 152,
    WTFG3_MENU_ENTRIES = 3,
};
/* Cascading panels (levels 1..): a Level2Menu to the left of the previous
 * level, rows stacked at their natural theme size (MxThemeTheme rect 1011,
 * read back from the first row), clamped to sane bounds. */
enum {
    WTFG3_PANEL_GAP = 12,
    WTFG3_PANEL_SIDE = 13,     /* menu width beyond the rows, as the bar (225 - 212) */
    WTFG3_ROW_MIN_W = 240,
    WTFG3_ROW_MAX_W = 640,
    WTFG3_ROW_MIN_H = 48,
    WTFG3_ROW_MAX_H = 176,
    WTFG3_ROW_DEFAULT_W = 520,
    WTFG3_ROW_DEFAULT_H = 96,
};
/* *_UpdateViewState: bit 0x20 draws the row as selected, 0x40 alone as a
 * plain row (same values for the three item classes, §3.1). */
#define WTFG3_ROW_SELECTED 0x60
#define WTFG3_ROW_PLAIN    0x40

static const char *const wtfg3_bar_icons[WTFG3_MENU_ENTRIES] = {
    /* stock DuImage* bitmap resources in libew_gls.so */
    "DuImageMoreIcon", "DuImageSettingsIcon", "DuImageStatusIcon",
};

/* EW XRef (object + getter + setter), 24 bytes: passed by reference under
 * AAPCS64, which is what MxMenuDefinitionItemCollection_data reads. */
struct wtfg3_xref {
    void *object;
    void *get;
    void *set;
};

static struct {
    const void *group_class;
    const void *menu_class;
    const void *item_class;
    const void *ring_class;
    const void *action_class;
    const void *bitmap_class;
    const void *menu_base;
    const void *item_base;
    const void *icons[WTFG3_MENU_ENTRIES];
    struct wtfg3_xref null_ref;
    void *(*new_object)(const void *, int);
    void *(*new_string)(const char *);
    void *(*load_resource)(const void *, const void *);
    void *(*cast)(void *, const void *);
    void (*lock)(void *);
    void (*unlock)(void *);
    void (*add)(void *, void *, int32_t);
    void (*remove)(void *, void *);
    void (*bounds)(void *, struct wtfg3_rect);
    struct wtfg3_rect (*extent)(void *);
    void (*invalidate)(void *, struct wtfg3_rect);
    void (*begin_modal)(void *, void *);
    void (*end_modal)(void *, void *);
    void (*embedded)(void *, bool);
    void *(*item_data)(void *, void *, int32_t, void *, struct wtfg3_xref, struct wtfg3_xref,
                       void *);
    void (*item_init)(void *, void *);
    void (*item_enabled)(void *, bool);
    void (*item_state)(void *, uint32_t);
    /* Cascade (v0.3), optional: without them the bar is the v0.2.2 list. */
    const void *switch_item_class;
    const void *label_item_class;
    const void *switch_class;
    void (*set_caption)(void *, void *);
    void (*set_active)(void *, bool);
    void (*switch_state)(void *, uint32_t);
    void (*label_state)(void *, uint32_t);
} wtfg3_ew;

/* True when every cascade class and setter resolved at bind. */
static bool wtfg3_cascade;

/* Set once at init from WTFG3_PANEL_OPEN_FLAG; honored by the frame callback. */
static bool wtfg3_force_open;

/* Panel content. Written by the init thread before the hooks exist, then
 * only by the GUI thread (the I/O worker publishes snapshots, see panel_io.h). */
static struct wtfg3_model wtfg3_model;
static struct wtfg3_store_state wtfg3_store_initial;
static _Thread_local unsigned wtfg3_status_generation;

/* EW objects are only retained and released by their owning GUI thread. */
static _Thread_local struct wtfg3_panel wtfg3_panel;

/* Non-owning handles into the attached panel's subtree, one entry per stack
 * level; valid while `group` is attached, cleared by wtfg3_destroy (and by
 * wtfg3_pop for its level). The locked group keeps them reachable. */
struct wtfg3_level {
    void *menu;
    void *ring;
    struct wtfg3_rect frame; /* menu bounds in the group */
    unsigned id;            /* menu id (panel_content.h) */
    unsigned count;
    int32_t row_top, row_pitch, row_w, row_h;
    void *items[WTFG3_MENU_ROWS_MAX];
    enum wtfg3_row_kind kinds[WTFG3_MENU_ROWS_MAX];
    bool on[WTFG3_MENU_ROWS_MAX];
    char captions[WTFG3_MENU_ROWS_MAX][WTFG3_CAPTION_MAX];
};

static _Thread_local struct {
    void *group;
    struct wtfg3_level level[WTFG3_NAV_DEPTH];
} wtfg3_menu;

struct wtfg3_symbol {
    enum wtfg3_ew_library library;
    const char *name;
    bool function;
    void *out; /* address of a pointer-sized field */
};

/* Resolves a table; returns the first missing name, NULL when complete. */
static const char *wtfg3_resolve(const struct wtfg3_symbol *table, size_t count)
{
    const char *missing = NULL;
    for (size_t i = 0; i < count; ++i) {
        void *address = wtfg3_ew_panel_symbol(table[i].library, table[i].name, table[i].function);
        memcpy(table[i].out, &address, sizeof(address));
        if (!address && !missing)
            missing = table[i].name;
    }
    return missing;
}

static bool wtfg3_bind_cascade(void)
{
    const struct wtfg3_symbol table[] = {
        {WTFG3_EW_GLS, "__vmt_DuThemedControlsSwitchMenuItem", false, &wtfg3_ew.switch_item_class},
        {WTFG3_EW_GLS, "__vmt_DuThemedControlsLabelMenuItem", false, &wtfg3_ew.label_item_class},
        {WTFG3_EW_GLS, "__vmt_MxBindableSwitch", false, &wtfg3_ew.switch_class},
        {WTFG3_EW_GLS, "MxBindableMenuItem_OnSetCaption", true, &wtfg3_ew.set_caption},
        {WTFG3_EW_GLS, "MxBindableSwitch_OnSetActive", true, &wtfg3_ew.set_active},
        {WTFG3_EW_GLS, "DuThemedControlsSwitchMenuItem_UpdateViewState", true,
         &wtfg3_ew.switch_state},
        {WTFG3_EW_GLS, "DuThemedControlsLabelMenuItem_UpdateViewState", true,
         &wtfg3_ew.label_state},
    };
    const char *missing = wtfg3_resolve(table, sizeof(table) / sizeof(table[0]));
    if (missing) {
        wtfg3_log(WTFG3_LOG_WARN, "bind: cascade unavailable (%s unresolved),"
                 " simple v0.2.2 list", missing);
        return false;
    }
    wtfg3_log(WTFG3_LOG_INFO, "bind: cascade classes verified (SwitchMenuItem, LabelMenuItem,"
             " MxBindableSwitch)");
    return true;
}

static bool wtfg3_bind(void)
{
    wtfg3_ew.group_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_CoreGroup", false);
    wtfg3_ew.menu_class =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuThemedControlsLevel2Menu", false);
    wtfg3_ew.item_class =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuThemedControlsIconTextMenuItem", false);
    wtfg3_ew.ring_class =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuThemedControlsRegularFocusRing", false);
    wtfg3_ew.action_class =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_MxBindableMenuItemActionValue", false);
    wtfg3_ew.bitmap_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_ResourcesBitmap", false);
    wtfg3_ew.menu_base = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_MxBindableMenu", false);
    wtfg3_ew.item_base = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_MxBindableMenuItem", false);
    bool icons = true;
    for (unsigned i = 0; i < WTFG3_MENU_ENTRIES; ++i) {
        wtfg3_ew.icons[i] = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, wtfg3_bar_icons[i], false);
        icons = icons && wtfg3_ew.icons[i];
    }
    const struct wtfg3_xref *null_ref = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwNullRef", false);
    if (null_ref)
        memcpy(&wtfg3_ew.null_ref, null_ref, sizeof(wtfg3_ew.null_ref));
    wtfg3_ew.new_object = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwNewObjectIndirect", true);
    wtfg3_ew.new_string = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwNewStringAnsi", true);
    wtfg3_ew.load_resource = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwLoadResource", true);
    wtfg3_ew.cast = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwCastObject", true);
    wtfg3_ew.lock = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwLockObject", true);
    wtfg3_ew.unlock = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwUnlockObject", true);
    wtfg3_ew.add = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreGroup_Add", true);
    wtfg3_ew.remove = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreGroup_Remove", true);
    wtfg3_ew.bounds = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreRectView__OnSetBounds", true);
    wtfg3_ew.extent = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreRectView_GetExtent", true);
    wtfg3_ew.invalidate = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreRoot_InvalidateArea", true);
    wtfg3_ew.begin_modal = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreRoot_BeginModal", true);
    wtfg3_ew.end_modal = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreRoot_EndModal", true);
    wtfg3_ew.embedded = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreGroup_OnSetEmbedded", true);
    wtfg3_ew.item_data =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "MxMenuDefinitionItemCollection_data", true);
    wtfg3_ew.item_init = wtfg3_ew_panel_symbol(
        WTFG3_EW_GLS, "DuThemedControlsIconTextMenuItem_InitializeWithData", true);
    wtfg3_ew.item_enabled =
        wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "MxBindableMenuItem_OnSetMxEnabled", true);
    wtfg3_ew.item_state = wtfg3_ew_panel_symbol(
        WTFG3_EW_GLS, "DuThemedControlsIconTextMenuItem_UpdateViewState", true);
    bool bound = wtfg3_ew.group_class && wtfg3_ew.menu_class && wtfg3_ew.item_class &&
           wtfg3_ew.ring_class && wtfg3_ew.action_class && wtfg3_ew.bitmap_class &&
           wtfg3_ew.menu_base && wtfg3_ew.item_base && icons && null_ref &&
           wtfg3_ew.new_object && wtfg3_ew.new_string && wtfg3_ew.load_resource &&
           wtfg3_ew.cast && wtfg3_ew.lock && wtfg3_ew.unlock && wtfg3_ew.add && wtfg3_ew.remove &&
           wtfg3_ew.bounds && wtfg3_ew.extent && wtfg3_ew.invalidate && wtfg3_ew.begin_modal &&
           wtfg3_ew.end_modal && wtfg3_ew.embedded && wtfg3_ew.item_data && wtfg3_ew.item_init &&
           wtfg3_ew.item_enabled && wtfg3_ew.item_state && wtfg3_ew_panel_focus_bind();
    /* Optional: without the cascade classes the bar is the v0.2.2 list, and
     * without the stock click the panel works as before, silent. */
    wtfg3_cascade = bound && wtfg3_bind_cascade();
    if (bound)
        wtfg3_key_sound_bind();
    return bound;
}

static void *wtfg3_ref(const void *object, size_t field)
{
    void *value;
    memcpy(&value, (const unsigned char *)object + field, sizeof(value));
    return value;
}

static bool wtfg3_modal(const void *group)
{
    return (((const unsigned char *)group)[WTFG3_VIEW_STATE] & WTFG3_MODAL_BIT) != 0;
}

static bool wtfg3_active(void *root, void *group)
{
    void *top = wtfg3_ref(root, WTFG3_ROOT_MODAL);
    return top && wtfg3_ref(top, WTFG3_MODAL_GROUP) == group &&
           wtfg3_ref(group, WTFG3_VIEW_OWNER) == root && wtfg3_modal(group);
}

static void wtfg3_destroy(void *root, void *group)
{
    if (wtfg3_menu.group == group)
        memset(&wtfg3_menu, 0, sizeof(wtfg3_menu));
    /* EndModal expects both the modal state bit and an entry in this root. */
    void *entry = wtfg3_ref(root, WTFG3_ROOT_MODAL);
    for (unsigned i = 0; entry && i < 32 && wtfg3_modal(group); ++i) {
        if (wtfg3_ref(entry, WTFG3_MODAL_GROUP) == group) {
            wtfg3_ew.end_modal(root, group);
            break;
        }
        entry = wtfg3_ref(entry, WTFG3_MODAL_PREVIOUS);
    }
    bool modal = wtfg3_modal(group);
    if (!modal && wtfg3_ref(group, WTFG3_VIEW_OWNER) == root)
        wtfg3_ew.remove(root, group);
    wtfg3_ew.unlock(group);
    wtfg3_ew.unlock(root);
    wtfg3_log(modal ? WTFG3_LOG_WARN : WTFG3_LOG_INFO, "%s",
             modal ? "panel cleanup: modal state unmatched" : "panel detached");
}

/* GC anchors held while a level is built. Every EW object created here stays
 * locked until the build ends; on success the attached views remain reachable
 * through the locked group, the item data and action values become garbage. */
struct wtfg3_locks {
    void *objects[2 + 3 * WTFG3_MENU_ROWS_MAX]; /* menu, ring; item, action, data each */
    unsigned count;
};

static void *wtfg3_keep(struct wtfg3_locks *locks, void *object)
{
    if (!object || locks->count >= sizeof(locks->objects) / sizeof(locks->objects[0]))
        return NULL;
    wtfg3_ew.lock(object);
    locks->objects[locks->count++] = object;
    return object;
}

static void wtfg3_release(struct wtfg3_locks *locks)
{
    while (locks->count)
        wtfg3_ew.unlock(locks->objects[--locks->count]);
}

static struct wtfg3_rect wtfg3_row_rect(const struct wtfg3_level *level, unsigned index)
{
    int32_t top = level->row_top + (int32_t)index * level->row_pitch;
    return (struct wtfg3_rect){0, top, level->row_w, top + level->row_h};
}

/* Creates a locked view of `vmt` in `parent` at `bounds`, checked to derive
 * from `base` when given. */
static void *wtfg3_view(struct wtfg3_locks *locks, void *parent, const void *vmt,
                       const void *base, struct wtfg3_rect bounds)
{
    void *view = wtfg3_keep(locks, wtfg3_ew.new_object(vmt, 0));
    if (!view || (base && !wtfg3_ew.cast(view, base)))
        return NULL;
    wtfg3_ew.bounds(view, bounds);
    wtfg3_ew.add(parent, view, 0);
    return wtfg3_ref(view, WTFG3_VIEW_OWNER) == parent ? view : NULL;
}

/* One stock icon+text bar row, initialized the way the stock menus feed their
 * items: MxMenuDefinitionItemCollection_data(NULL, caption, 0, bitmap, null,
 * null, action) and DuThemedControlsIconTextMenuItem_InitializeWithData. The
 * action value must be an MxBindableMenuItemActionValue (InitializeWithData
 * casts it without a NULL check); its slot stays empty, OK is handled by the
 * key hook. */
static void *wtfg3_bar_item(struct wtfg3_locks *locks, struct wtfg3_level *level, unsigned index,
                           const char *label)
{
    void *item = wtfg3_view(locks, level->menu, wtfg3_ew.item_class, wtfg3_ew.item_base,
                           wtfg3_row_rect(level, index));
    if (!item)
        return NULL;
    wtfg3_ew.embedded(item, false);
    void *bitmap = wtfg3_ew.load_resource(wtfg3_ew.icons[index], wtfg3_ew.bitmap_class);
    void *action = wtfg3_keep(locks, wtfg3_ew.new_object(wtfg3_ew.action_class, 0));
    void *caption = wtfg3_ew.new_string(label);
    if (!bitmap || !action || !caption)
        return NULL;
    void *data = wtfg3_ew.item_data(NULL, caption, 0, bitmap, wtfg3_ew.null_ref,
                                   wtfg3_ew.null_ref, action);
    if (!wtfg3_keep(locks, data))
        return NULL;
    wtfg3_ew.item_init(item, data);
    wtfg3_ew.item_enabled(item, true);
    return item;
}

static void wtfg3_item_state(const struct wtfg3_level *level, unsigned index, uint32_t state)
{
    void *item = level->items[index];
    switch (level->kinds[index]) {
    case WTFG3_ROW_ENTRY:
        wtfg3_ew.item_state(item, state);
        break;
    case WTFG3_ROW_SWITCH:
        wtfg3_ew.switch_state(item, state);
        break;
    default:
        wtfg3_ew.label_state(item, state);
        break;
    }
}

static void wtfg3_select(void *group, unsigned depth, unsigned index)
{
    if (!group || group != wtfg3_menu.group || depth >= WTFG3_NAV_DEPTH)
        return;
    const struct wtfg3_level *level = &wtfg3_menu.level[depth];
    if (!level->menu || index >= level->count)
        return;
    wtfg3_ew.bounds(level->ring, wtfg3_row_rect(level, index));
    for (unsigned i = 0; i < level->count; ++i)
        wtfg3_item_state(level, i, i == index ? WTFG3_ROW_SELECTED : WTFG3_ROW_PLAIN);
}

/* The embedded MxBindableSwitch of a switch row, checked by value. */
static void *wtfg3_switch_of(void *item)
{
    void *view = (unsigned char *)item + WTFG3_SWITCH_IN_ITEM;
    return wtfg3_ew.cast(view, wtfg3_ew.switch_class) == view ? view : NULL;
}

static bool wtfg3_switch_set(void *item, bool on)
{
    void *view = wtfg3_switch_of(item);
    if (!view)
        return false;
    wtfg3_ew.set_active(view, on);
    return ((const unsigned char *)view)[WTFG3_SWITCH_ACTIVE] == (on ? 1 : 0);
}

static bool wtfg3_caption_set(void *item, const char *text)
{
    void *caption = wtfg3_ew.new_string(text);
    if (!caption)
        return false;
    wtfg3_ew.set_caption(item, caption);
    return true;
}

/* A text or switch row from the stock theme classes: created at its natural
 * size, which the caller reads back before laying the rows out. */
static void *wtfg3_list_item(struct wtfg3_locks *locks, void *menu, const struct wtfg3_row *row)
{
    bool is_switch = row->kind == WTFG3_ROW_SWITCH;
    void *item = wtfg3_keep(locks, wtfg3_ew.new_object(
        is_switch ? wtfg3_ew.switch_item_class : wtfg3_ew.label_item_class, 0));
    if (!item || !wtfg3_ew.cast(item, wtfg3_ew.item_base))
        return NULL;
    wtfg3_ew.add(menu, item, 0);
    if (wtfg3_ref(item, WTFG3_VIEW_OWNER) != menu)
        return NULL;
    wtfg3_ew.embedded(item, false);
    if (!wtfg3_caption_set(item, row->caption))
        return NULL;
    wtfg3_ew.item_enabled(item, true);
    if (is_switch && !wtfg3_switch_set(item, row->on))
        return NULL;
    return item;
}

static int32_t wtfg3_clamp(int32_t value, int32_t low, int32_t high, int32_t fallback)
{
    if (value <= 0)
        return fallback;
    return value < low ? low : value > high ? high : value;
}

/* Builds level `depth` showing `menu` to the left of level depth-1. Any
 * missing piece fails closed: the half-built menu leaves the group. */
static bool wtfg3_push(void *group, unsigned depth, unsigned menu)
{
    if (!wtfg3_cascade || !group || group != wtfg3_menu.group || depth == 0 ||
        depth >= WTFG3_NAV_DEPTH || !wtfg3_menu.level[depth - 1].menu)
        return false;
    unsigned count = wtfg3_menu_rows(&wtfg3_model, menu);
    if (!count || count > WTFG3_MENU_ROWS_MAX)
        return false;
    struct wtfg3_level level = {.id = menu, .count = count, .row_top = WTFG3_ROW_TOP};
    struct wtfg3_row rows[WTFG3_MENU_ROWS_MAX];
    for (unsigned i = 0; i < count; ++i) {
        if (!wtfg3_menu_row(&wtfg3_model, menu, i, &rows[i]))
            return false;
        level.kinds[i] = rows[i].kind;
        level.on[i] = rows[i].on;
        memcpy(level.captions[i], rows[i].caption, sizeof(level.captions[i]));
    }
    struct wtfg3_locks locks = {.count = 0};
    const char *why = NULL;
    struct wtfg3_rect parked = {0, 0, 1, 1};
    level.menu = wtfg3_view(&locks, group, wtfg3_ew.menu_class, wtfg3_ew.menu_base, parked);
    /* Added first, so the ring stays behind every row. */
    level.ring = level.menu ? wtfg3_view(&locks, level.menu, wtfg3_ew.ring_class, NULL, parked)
                            : NULL;
    if (!level.ring)
        why = "menu";
    for (unsigned i = 0; !why && i < count; ++i) {
        level.items[i] = wtfg3_list_item(&locks, level.menu, &rows[i]);
        if (!level.items[i])
            why = rows[i].kind == WTFG3_ROW_SWITCH ? "switch row" : "text row";
    }
    if (!why) {
        struct wtfg3_rect natural = wtfg3_ew.extent(level.items[0]);
        level.row_w = wtfg3_clamp(natural.right - natural.left, WTFG3_ROW_MIN_W, WTFG3_ROW_MAX_W,
                                 WTFG3_ROW_DEFAULT_W);
        level.row_h = wtfg3_clamp(natural.bottom - natural.top, WTFG3_ROW_MIN_H, WTFG3_ROW_MAX_H,
                                 WTFG3_ROW_DEFAULT_H);
        level.row_pitch = level.row_h;
        int32_t right = wtfg3_menu.level[depth - 1].frame.left - WTFG3_PANEL_GAP;
        int32_t width = level.row_w + WTFG3_PANEL_SIDE;
        level.frame = (struct wtfg3_rect){right - width, WTFG3_MENU_TOP, right,
                                         WTFG3_MENU_TOP + 2 * WTFG3_ROW_TOP +
                                             (int32_t)count * level.row_h};
        if (level.frame.left < 0)
            why = "no room on the left";
    }
    if (!why) {
        wtfg3_ew.bounds(level.menu, level.frame);
        for (unsigned i = 0; i < count; ++i)
            wtfg3_ew.bounds(level.items[i], wtfg3_row_rect(&level, i));
    }
    wtfg3_release(&locks);
    if (why) {
        if (level.menu && wtfg3_ref(level.menu, WTFG3_VIEW_OWNER) == group)
            wtfg3_ew.remove(group, level.menu);
        wtfg3_log(WTFG3_LOG_WARN, "panel enter failed: depth=%u menu=%s (%s), stays at depth %u",
                 depth, wtfg3_menu_name(menu), why, depth);
        return false;
    }
    wtfg3_menu.level[depth] = level;
    wtfg3_log(WTFG3_LOG_INFO, "panel enter: depth=%u menu=%s rows=%u row=%" PRId32 "x%" PRId32
             " x=%" PRId32 "..%" PRId32, depth, wtfg3_menu_name(menu), count, level.row_w,
             level.row_h, level.frame.left, level.frame.right);
    return true;
}

static void wtfg3_pop(void *group, unsigned depth)
{
    if (!group || group != wtfg3_menu.group || depth == 0 || depth >= WTFG3_NAV_DEPTH)
        return;
    struct wtfg3_level *level = &wtfg3_menu.level[depth];
    if (level->menu && wtfg3_ref(level->menu, WTFG3_VIEW_OWNER) == group)
        wtfg3_ew.remove(group, level->menu);
    wtfg3_log(WTFG3_LOG_INFO, "panel back: depth=%u menu=%s", depth, wtfg3_menu_name(level->id));
    memset(level, 0, sizeof(*level));
}

/* Re-applies captions and switch states that changed in the model. */
static void wtfg3_refresh_levels(void)
{
    for (unsigned depth = 1; wtfg3_menu.group && depth < WTFG3_NAV_DEPTH; ++depth) {
        struct wtfg3_level *level = &wtfg3_menu.level[depth];
        for (unsigned i = 0; level->menu && i < level->count; ++i) {
            struct wtfg3_row row;
            if (!wtfg3_menu_row(&wtfg3_model, level->id, i, &row))
                continue;
            if (strcmp(row.caption, level->captions[i]) && wtfg3_caption_set(level->items[i],
                                                                            row.caption))
                memcpy(level->captions[i], row.caption, sizeof(level->captions[i]));
            if (level->kinds[i] == WTFG3_ROW_SWITCH && row.on != level->on[i] &&
                wtfg3_switch_set(level->items[i], row.on))
                level->on[i] = row.on;
        }
    }
}

static void wtfg3_activate(void *group, unsigned depth, unsigned menu, unsigned index)
{
    if (!group || group != wtfg3_menu.group || depth >= WTFG3_NAV_DEPTH)
        return;
    struct wtfg3_row row;
    if (!wtfg3_menu_row(&wtfg3_model, menu, index, &row))
        return;
    if (!wtfg3_cascade || row.kind == WTFG3_ROW_ENTRY || row.kind == WTFG3_ROW_LABEL ||
        row.kind == WTFG3_ROW_SUBMENU) {
        if (menu == WTFG3_MENU_BAR)
            wtfg3_log(WTFG3_LOG_INFO, "panel select: entry=%u label=%s (log only)", index,
                     row.caption);
        else
            wtfg3_log(WTFG3_LOG_INFO, "panel select: menu=%s row=%u label=%s (read-only)",
                     wtfg3_menu_name(menu), index, row.caption);
        return;
    }
    if (!wtfg3_io_running()) {
        wtfg3_log(WTFG3_LOG_WARN, "panel switch refused: %s (io worker unavailable)", row.caption);
        return;
    }
    if (row.action == WTFG3_ACTION_SOUNDS) {
        wtfg3_model.settings.panel_sounds = !row.on;
        wtfg3_io_save(&wtfg3_model.settings);
        wtfg3_log(WTFG3_LOG_INFO, "settings: Panel sounds -> %s (saving)", row.on ? "off" : "on");
    } else if (row.action == WTFG3_ACTION_PLUGIN_FLAG && row.plugin >= 0) {
        wtfg3_model.status.flag[row.plugin] = row.on ? 0 : 1;
        wtfg3_io_flag((unsigned)row.plugin, !row.on);
        wtfg3_log(WTFG3_LOG_INFO, "plugins: %s start at boot -> %s (saving, applies after reboot)",
                 wtfg3_plugins[row.plugin].id, row.on ? "off" : "on");
    }
    wtfg3_refresh_levels();
}

static unsigned wtfg3_rows(unsigned menu)
{
    return wtfg3_menu_rows(&wtfg3_model, menu);
}

static int wtfg3_child(unsigned menu, unsigned row)
{
    struct wtfg3_row out;
    if (!wtfg3_cascade || !wtfg3_menu_row(&wtfg3_model, menu, row, &out))
        return -1;
    return out.child;
}

/* Builds the icon bar inside the locked, attached group. Any missing piece
 * fails closed: the caller detaches the group, so nothing partial is drawn. */
static bool wtfg3_fill(void *group, int32_t w, int32_t h)
{
    int32_t menu_bottom = WTFG3_MENU_TOP + WTFG3_ROW_TOP + WTFG3_MENU_ENTRIES * WTFG3_ROW_PITCH;
    if (w < WTFG3_MENU_W + WTFG3_MENU_RIGHT || h < menu_bottom)
        return false;
    struct wtfg3_locks locks = {.count = 0};
    struct wtfg3_level level = {
        .frame = {w - WTFG3_MENU_RIGHT - WTFG3_MENU_W, WTFG3_MENU_TOP, w - WTFG3_MENU_RIGHT,
                  menu_bottom},
        .id = WTFG3_MENU_BAR, .count = WTFG3_MENU_ENTRIES, .row_top = WTFG3_ROW_TOP,
        .row_pitch = WTFG3_ROW_PITCH, .row_w = WTFG3_ROW_W, .row_h = WTFG3_ROW_H,
    };
    bool built = false;
    level.menu = wtfg3_view(&locks, group, wtfg3_ew.menu_class, wtfg3_ew.menu_base, level.frame);
    /* Added first, so the ring stays behind every row. */
    level.ring = level.menu ? wtfg3_view(&locks, level.menu, wtfg3_ew.ring_class, NULL,
                                        wtfg3_row_rect(&level, 0)) : NULL;
    if (level.ring) {
        built = true;
        for (unsigned i = 0; built && i < WTFG3_MENU_ENTRIES; ++i) {
            struct wtfg3_row row;
            built = wtfg3_menu_row(&wtfg3_model, WTFG3_MENU_BAR, i, &row);
            level.kinds[i] = WTFG3_ROW_ENTRY;
            level.items[i] = built ? wtfg3_bar_item(&locks, &level, i, row.caption) : NULL;
            built = level.items[i] != NULL;
        }
    }
    wtfg3_release(&locks);
    if (!built)
        return false;
    memset(&wtfg3_menu, 0, sizeof(wtfg3_menu));
    wtfg3_menu.group = group;
    wtfg3_menu.level[0] = level;
    wtfg3_select(group, 0, 0);
    return true;
}

static void *wtfg3_create(void *root, struct wtfg3_rect bounds)
{
    if (wtfg3_ref(root, WTFG3_ROOT_MODAL))
        return NULL;
    void *group = wtfg3_ew.new_object(wtfg3_ew.group_class, 0);
    if (!group)
        return NULL;

    wtfg3_ew.lock(root);
    wtfg3_ew.lock(group);
    wtfg3_ew.bounds(group, bounds);
    wtfg3_ew.add(root, group, 0);
    if (wtfg3_ref(group, WTFG3_VIEW_OWNER) == root && !wtfg3_ref(root, WTFG3_ROOT_MODAL))
        wtfg3_ew.begin_modal(root, group);
    if (!wtfg3_active(root, group)) {
        wtfg3_destroy(root, group);
        return NULL;
    }
    if (!wtfg3_fill(group, bounds.right - bounds.left, bounds.bottom - bounds.top)) {
        wtfg3_destroy(root, group);
        wtfg3_log(WTFG3_LOG_WARN, "panel menu build failed, detached");
        return NULL;
    }
    wtfg3_log(WTFG3_LOG_INFO, "panel attached: right-edge native menu, %d entries"
             " (Level2Menu, IconTextMenuItem, RegularFocusRing), cascade %s",
             WTFG3_MENU_ENTRIES, wtfg3_cascade ? "on" : "off (v0.2.2 list)");
    /* Loaded mods and flags may have changed since the last look. */
    wtfg3_io_refresh();
    return group;
}

static struct wtfg3_rect wtfg3_extent(void *root)
{
    return wtfg3_ew.extent(root);
}

static void wtfg3_move(void *root, void *group, struct wtfg3_rect bounds, struct wtfg3_rect dirty)
{
    wtfg3_ew.bounds(group, bounds);
    wtfg3_ew.invalidate(root, dirty);
}

/* Stock layers of DuFPVApplication that take the root focus, by offset in the
 * root (CONTROL_PANEL_NATIVE_MENU.md §9.1, 38460). Names are only for the log. */
static const struct {
    uintptr_t offset;
    const char *name;
} wtfg3_layers[] = {
    {0x5bf8, "DuOSDView (base)"},
    {0x1cae8, "DuNotificationViewView"},
    {0x1dfb0, "menu layer (DJI menus)"},
    {0x1f1d8, "dialog layer"},
    {0x1f4f0, "DuDrawerContainer"},
    {0x201b0, "DuNotificationViewHintWindowView"},
    {0x20600, "DuGlobalDialogsGlobalDialogLayer"},
};

/* Names the root's focused child for the log: a known layer, an offset inside
 * the root object, none, or elsewhere. Never dereferences it. */
static const char *wtfg3_focus_name(const void *root, const void *focus, char *buffer,
                                   size_t size)
{
    if (!focus)
        return "none";
    uintptr_t at = (uintptr_t)focus, base = (uintptr_t)root;
    if (at < base || at - base >= 0x40000)
        return "outside the root";
    for (size_t i = 0; i < sizeof(wtfg3_layers) / sizeof(wtfg3_layers[0]); ++i)
        if (at - base == wtfg3_layers[i].offset)
            return wtfg3_layers[i].name;
    snprintf(buffer, size, "root+0x%" PRIxPTR, at - base);
    return buffer;
}

static const char *const wtfg3_focus_kinds[] = {"unknown", "clean", "stock overlay"};

/* Last logged reading. GUI thread only; logged once per change. */
static _Thread_local struct {
    void *root;
    void *focus;
    enum wtfg3_stock_focus kind;
    bool valid;
} wtfg3_focus_seen;

static enum wtfg3_stock_focus wtfg3_focus_sample(void *root, void **focus)
{
    enum wtfg3_stock_focus kind = wtfg3_ew_panel_stock_focus(root, focus);
    if (!wtfg3_focus_seen.valid || wtfg3_focus_seen.root != root ||
        wtfg3_focus_seen.focus != *focus || wtfg3_focus_seen.kind != kind) {
        char name[32];
        wtfg3_log(WTFG3_LOG_INFO, "stock focus: %s (%s)", wtfg3_focus_kinds[kind],
                 kind == WTFG3_FOCUS_UNKNOWN ? "unreadable" :
                 wtfg3_focus_name(root, *focus, name, sizeof(name)));
        wtfg3_focus_seen.root = root;
        wtfg3_focus_seen.focus = *focus;
        wtfg3_focus_seen.kind = kind;
        wtfg3_focus_seen.valid = true;
    }
    return kind;
}

/* True while wtfg3_key runs, so a refused key press is logged but the pending
 * force-open, retried on every pass, is not. */
static _Thread_local bool wtfg3_in_key;

/* Opening gate: the stock UI must be clean (root focus on DuOSDView). A stock
 * menu, drawer or dialog, or an unreadable focus, keeps the key with stock. */
static bool wtfg3_stock_clear(void *root)
{
    void *focus;
    enum wtfg3_stock_focus kind = wtfg3_focus_sample(root, &focus);
    if (kind == WTFG3_FOCUS_BASE)
        return true;
    if (!wtfg3_in_key)
        return false;
    char name[32];
    wtfg3_log(WTFG3_LOG_INFO, "panel open refused: %s (%s), key left to stock",
             wtfg3_focus_kinds[kind], kind == WTFG3_FOCUS_UNKNOWN ? "unreadable" :
             wtfg3_focus_name(root, focus, name, sizeof(name)));
    return false;
}

static const struct wtfg3_panel_ops wtfg3_ops = {
    .extent = wtfg3_extent, .create = wtfg3_create, .active = wtfg3_active,
    .move = wtfg3_move, .destroy = wtfg3_destroy, .rows = wtfg3_rows, .child = wtfg3_child,
    .push = wtfg3_push, .pop = wtfg3_pop, .select = wtfg3_select, .activate = wtfg3_activate,
    .stock_clear = wtfg3_stock_clear,
};

/* Latched once the forced open succeeds, so Back can close it without the flag
 * reopening it on the next pass. */
static _Thread_local bool wtfg3_forced;

static void wtfg3_frame(void *root, uint64_t now)
{
    /* One cast and three loads per pass: the log shows every stock menu/popup
     * change, which is what the hardware test reads back. */
    void *focus;
    (void)wtfg3_focus_sample(root, &focus);
    /* New flags/loader status from the I/O worker (trylock, never waits). */
    struct wtfg3_status status;
    if (wtfg3_io_poll(&status, &wtfg3_status_generation)) {
        wtfg3_model.status = status;
        wtfg3_refresh_levels();
    }
    if (wtfg3_force_open && !wtfg3_forced &&
        wtfg3_panel_open_forced(&wtfg3_panel, &wtfg3_ops, root,
                               wtfg3_ew_panel_stock_state(), now)) {
        wtfg3_forced = true;
        wtfg3_log(WTFG3_LOG_INFO, "panel force-open: flag %s", WTFG3_PANEL_OPEN_FLAG);
    }
    wtfg3_panel_tick(&wtfg3_panel, &wtfg3_ops, root, now);
}

static bool wtfg3_key(void *root, int32_t key, uint8_t edge, enum wtfg3_stock_state stock,
                     uint64_t now)
{
    wtfg3_in_key = true;
    /* Read before the key: the press that turns Panel sounds off still
     * clicks, the one that turns it on does not (it was off when pressed). */
    bool sounds = wtfg3_model.settings.panel_sounds;
    bool consumed = wtfg3_panel_key(&wtfg3_panel, &wtfg3_ops, root, key, edge, stock, now);
    wtfg3_in_key = false;
    /* A consumed key never reaches DuFPVApplication_DriveKeyboardHitting, which
     * plays the stock click on every edge != 0: play that same click here,
     * unless the user turned our panel sounds off. */
    if (consumed && sounds)
        wtfg3_key_sound_play(root, key, edge);
    else if (consumed && edge)
        wtfg3_log(WTFG3_LOG_INFO, "key sound: ew=%" PRId32 " edge=%u muted (Panel sounds off)",
                 key, (unsigned)edge);
    return consumed;
}

static void wtfg3_teardown(void)
{
    wtfg3_panel_teardown(&wtfg3_panel, &wtfg3_ops);
    wtfg3_focus_seen.valid = false;
}

/* GUI thread (v0.3.1): the optional drawer scan never walks the tree while
 * our panel is attached, sliding out included, so it never visits our views
 * and the cascade's extra nodes never lengthen it. */
static bool wtfg3_walks_paused(void)
{
    return wtfg3_panel.group != NULL;
}

/* Init thread, before the EW hooks: firmware build, settings and the first
 * status (flags and loader log), all synchronous. */
static void wtfg3_content_init(const char *dir)
{
    memset(&wtfg3_model, 0, sizeof(wtfg3_model));
    if (__system_property_get("ro.build.version.incremental", wtfg3_model.build) <= 0)
        wtfg3_model.build[0] = '\0';
    wtfg3_model.build[sizeof(wtfg3_model.build) - 1] = '\0';
    wtfg3_io_setup(dir);
    wtfg3_io_load_settings(&wtfg3_store_initial);
    wtfg3_model.settings = wtfg3_store_initial.value;
    wtfg3_io_read_status(&wtfg3_model.status);
}

static int wtfg3_init(void)
{
    static struct wtfg3_ew_panel_hooks hooks = {
        .trace_path = WTFG3_PANEL_VIEW_TRACE, .bind = wtfg3_bind, .frame = wtfg3_frame,
        .teardown = wtfg3_teardown, .key = wtfg3_key, .walks_paused = wtfg3_walks_paused,
    };
    wtfg3_log_open(WTFG3_PANEL_VIEW_LOG, WTFG3_CONTROL_PANEL_TAG);
    wtfg3_log(WTFG3_LOG_INFO, "start: control-panel v" WTFG3_CONTROL_PANEL_VERSION " pid=%d",
             (int)getpid());
    if (!wtfg3_flag_enabled(WTFG3_PANEL_VIEW_FLAG)) {
        wtfg3_log(WTFG3_LOG_INFO, "disabled: flag %s absent", WTFG3_PANEL_VIEW_FLAG);
        wtfg3_log_close();
        return -1;
    }
    wtfg3_log(WTFG3_LOG_INFO, "flag: %s present", WTFG3_PANEL_VIEW_FLAG);
    wtfg3_force_open = wtfg3_flag_enabled(WTFG3_PANEL_OPEN_FLAG);
    wtfg3_log(WTFG3_LOG_INFO, "force-open: %s %s", WTFG3_PANEL_OPEN_FLAG,
             wtfg3_force_open ? "present" : "absent");
    /* v0.3.1: the stock focus is the opening gate; the drawer scan is only a
     * diagnostic, off unless its flag exists, and never runs while the panel
     * is attached. */
    hooks.drawer_scan = wtfg3_flag_enabled(WTFG3_PANEL_SCAN_FLAG);
    wtfg3_log(WTFG3_LOG_INFO, "drawer scan: %s %s (%s; open gate = stock focus)",
             WTFG3_PANEL_SCAN_FLAG, hooks.drawer_scan ? "present" : "absent",
             hooks.drawer_scan ? "diagnostic on, paused while the panel is attached" :
                                 "diagnostic off");
    if (wtfg3_flag_enabled(WTFG3_PANEL_DIAG_FLAG)) {
        wtfg3_log(WTFG3_LOG_WARN, "disabled: panel-keydiag flag also present");
        wtfg3_log_close();
        return -1;
    }
    wtfg3_content_init(WTFG3_PANEL_DIR);
    int result = wtfg3_ew_panel_start(&hooks);
    if (result != 0) {
        wtfg3_log_close();
        return result;
    }
    /* After the log worker runs; until then switch changes would only queue. */
    (void)wtfg3_io_start(&wtfg3_store_initial);
    return 0;
}

WTFG3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)
{
    static const wtfg3_mod_t mod = {
        .name = "control-panel", .version = WTFG3_CONTROL_PANEL_VERSION,
        .api_version = WTFG3_MOD_API_VERSION, .init = wtfg3_init
    };
    return &mod;
}
