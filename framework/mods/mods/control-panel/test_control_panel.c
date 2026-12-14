/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "control_panel.c"
#include <android/log.h>

/* An EW object: ew[] must stay first so WTFG3_VIEW_OWNER (48), WTFG3_VIEW_STATE
 * (64) and the embedded switch (+2256, Active byte +537) index into it as on
 * the device. The trailing fields are the fake's own bookkeeping. */
enum { FAKE_EW = 2800, FAKE_KIDS = 8, FAKE_ROW_W = 560, FAKE_ROW_H = 100 };

struct fake_view {
    unsigned char ew[FAKE_EW];
    struct wtfg3_rect bounds;
    unsigned locks;
    int focus;            /* roots only: 1 = stock, 2 = panel modal */
    const void *cls;      /* vmt a pool object was created from */
    void *kids[FAKE_KIDS];
    unsigned nkids;
    int in_use;           /* pool slot live until detached or collected */
    /* menu items */
    char text[WTFG3_CAPTION_MAX];
    void *bitmap;
    int enabled;
    int embedded;
    int inited;
    uint32_t state;
    unsigned captions, actives;
    /* MxBindableMenuItemData */
    const char *d_caption;
    void *d_bitmap;
    void *d_action;
    /* roots only: casts to DuFPVApplication (key sound) */
    int fpv;
};

static struct fake_view root_a, root_b, root_c;
static struct fake_view pool[48];
static struct fake_view *g_group;        /* most recent panel group */
static unsigned char panel_entry[48], stock_entry[48];
static struct wtfg3_rect dirty_area;
/* Distinct class tokens, matched by address like the real __vmt_* exports. */
static const int core_group_class, level2_menu_class, icon_item_class, focus_ring_class;
static const int action_value_class, bitmap_class, menu_base_class, item_base_class;
static const int item_data_class; /* created by the fake MxMenuDefinitionItemCollection_data */
static const int switch_item_class, label_item_class, switch_class;
static const int icon_resources[3];
static const struct wtfg3_xref fake_null_ref; /* EwNullRef: all zero */
static int fake_bitmaps[3];
static char fake_string_ring[64][WTFG3_CAPTION_MAX];
static unsigned fake_string_next;
static const char *const labels[3] = {"Plugins", "Settings", "Info"};
static const char *const icon_names[3] = {
    "DuImageMoreIcon", "DuImageSettingsIcon", "DuImageStatusIcon"
};
static const void *fail_new_class;       /* EwNewObjectIndirect returns NULL for it */
static const void *fail_cast_class;      /* EwCastObject returns NULL for this vmt */
static int fail_bitmap, fail_string, fail_data, fail_switch_cast, switch_stuck;
static int32_t natural_w = FAKE_ROW_W, natural_h = FAKE_ROW_H;
static const char *missing_symbol;
static unsigned attaches, detaches;
static enum wtfg3_stock_state fake_stock = WTFG3_STOCK_UNKNOWN;

enum wtfg3_stock_state wtfg3_ew_panel_stock_state(void) { return fake_stock; }

int __system_property_get(const char *name, char *value)
{
    assert(!strcmp(name, "ro.build.version.incremental"));
    strcpy(value, "38460");
    return 5;
}

/* Stock key focus (ew_panel_ew.c, tested in test_panel_scan.c): the fake
 * returns whatever the scenario sets; the default is a clean stock UI. */
static bool fake_focus_bound = true;
static enum wtfg3_stock_focus fake_focus = WTFG3_FOCUS_BASE;
static uintptr_t fake_focus_offset = 0x5bf8; /* offset of the focused layer in the root */
static unsigned focus_reads;

bool wtfg3_ew_panel_focus_bind(void) { return fake_focus_bound; }

enum wtfg3_stock_focus wtfg3_ew_panel_stock_focus(void *root, void **focus)
{
    ++focus_reads;
    *focus = NULL;
    if (fake_focus != WTFG3_FOCUS_UNKNOWN && fake_focus_offset)
        *focus = (void *)((uintptr_t)root + fake_focus_offset); /* never dereferenced */
    return fake_focus;
}

static bool is_root(const void *o) { return o == &root_a || o == &root_b || o == &root_c; }

static bool is_item_class(const void *cls)
{
    return cls == &icon_item_class || cls == &switch_item_class || cls == &label_item_class;
}

static void set_ref(void *object, size_t offset, void *value)
{
    memcpy((unsigned char *)object + offset, &value, sizeof(value));
}

static void fake_gc(void);

/* Collects before every allocation: anything the builder still needs must be
 * attached or locked at that point, the strictest timing EW could choose. */
static struct fake_view *fake_alloc(const void *class)
{
    fake_gc();
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i) {
        if (pool[i].in_use)
            continue;
        struct fake_view *v = &pool[i];
        memset(v, 0, sizeof(*v));
        v->cls = class;
        v->in_use = 1;
        return v;
    }
    assert(!"fake pool exhausted");
    return NULL;
}

static void *fake_new(const void *class, int parameter)
{
    assert(parameter == 0);
    assert(class == &core_group_class || class == &level2_menu_class ||
           is_item_class(class) || class == &focus_ring_class || class == &action_value_class);
    if (fail_new_class && class == fail_new_class)
        return NULL;
    struct fake_view *v = fake_alloc(class);
    if (class == &core_group_class)
        g_group = v;
    if (class == &switch_item_class || class == &label_item_class) {
        /* __Init sizes the row with the theme rect 1011. */
        v->bounds = (struct wtfg3_rect){0, 0, natural_w, natural_h};
        if (class == &switch_item_class) {
            const void *vmt = &switch_class; /* embedded MxBindableSwitch at +2256 */
            memcpy(v->ew + WTFG3_SWITCH_IN_ITEM, &vmt, sizeof(vmt));
        }
    }
    return v;
}

/* Stock key click (key_sound.c). The effect sits at FAKE_EFFECT inside the
 * root's ew[] (free bytes: 128 vmt, 144 owner link), found by the same code
 * fingerprint as on the device, built here at host addresses. */
enum { FAKE_EFFECT = 128, FAKE_CLICK_AT = 33, FAKE_STUB_HAS = 64, FAKE_STUB_PLAY = 68 };
static const int fpv_app_class, sound_effect_class, keyboard_global, keyboard_class;
static const int audio_global, audio_class;
static int keyboard_object, audio_object;
static uint32_t fake_code[72];
static uintptr_t fake_got[3]; /* has-sound slot, play slot, an unrelated function */
static bool fake_mapped = true;
static int32_t fake_virtual_key = -1, fake_silent_key = -1;
static unsigned plays, auto_objects;
static void *last_effect;

bool wtfg3_ew_panel_mapped(enum wtfg3_ew_library library, const void *address, size_t size,
                          bool code)
{
    assert(library == WTFG3_EW_GLS && address && size);
    (void)code;
    return fake_mapped;
}

static void *fake_auto_object(const void *global, const void *class)
{
    ++auto_objects;
    if (global == &keyboard_global && class == &keyboard_class)
        return &keyboard_object;
    assert(global == &audio_global && class == &audio_class);
    return &audio_object;
}

static unsigned char fake_is_virtual(void *self, int32_t key, uint16_t character)
{
    assert(self == &keyboard_object && character == 0);
    return key == fake_virtual_key;
}

static unsigned char fake_has_sound(void *self, int32_t key)
{
    assert(self == &audio_object);
    return key != fake_silent_key;
}

static void fake_play(void *effect)
{
    ++plays;
    last_effect = effect;
}

static void fake_other(void *effect)
{
    (void)effect;
    assert(!"never called");
}

static uint32_t a64_bl(uintptr_t pc, uintptr_t target)
{
    return 0x94000000u | (uint32_t)(((target - pc) >> 2) & 0x03FFFFFFu);
}

/* adrp x16 / ldr x17,[x16,#o] / add x16,x16,#o / br x17 at stub, for slot. */
static void a64_plt(uint32_t *stub, uintptr_t slot)
{
    uintptr_t pc = (uintptr_t)stub;
    int64_t pages = ((int64_t)(slot & ~(uintptr_t)0xFFF) - (int64_t)(pc & ~(uintptr_t)0xFFF)) /
                    4096;
    uint32_t imm = (uint32_t)pages & 0x1FFFFFu, offset = (uint32_t)(slot & 0xFFF);
    assert(offset % 8 == 0 && pages >= -(1 << 20) && pages < (1 << 20));
    stub[0] = 0x90000010u | (imm & 3u) << 29 | (imm >> 2) << 5;
    stub[1] = 0xF9400211u | (offset / 8) << 10;
    stub[2] = 0x91000210u | offset << 10;
    stub[3] = 0xD61F0220u;
}

/* DuFPVApplication_DriveKeyboardHitting stand-in: NOPs around the stock click. */
static void build_fake_click(uint32_t effect)
{
    for (size_t i = 0; i < sizeof(fake_code) / sizeof(fake_code[0]); ++i)
        fake_code[i] = 0xD503201Fu;
    uint32_t *w = &fake_code[FAKE_CLICK_AT];
    w[0] = a64_bl((uintptr_t)&w[0], (uintptr_t)&fake_code[FAKE_STUB_HAS]);
    w[1] = 0x72001C1Fu;                                   /* tst w0, #0xff */
    w[2] = 0x54000060u;                                   /* b.eq .+12 */
    w[3] = 0x91000000u | effect << 10 | 22u << 5;         /* add x0, x22, #effect */
    w[4] = a64_bl((uintptr_t)&w[4], (uintptr_t)&fake_code[FAKE_STUB_PLAY]);
    a64_plt(&fake_code[FAKE_STUB_HAS], (uintptr_t)&fake_got[0]);
    a64_plt(&fake_code[FAKE_STUB_PLAY], (uintptr_t)&fake_got[1]);
    fake_got[0] = (uintptr_t)fake_has_sound;
    fake_got[1] = (uintptr_t)fake_play;
    fake_got[2] = (uintptr_t)fake_other;
}

static void set_effect(void *root, const void *vmt, void *link)
{
    memcpy((unsigned char *)root + FAKE_EFFECT, &vmt, sizeof(vmt));
    memcpy((unsigned char *)root + FAKE_EFFECT + 16, &link, sizeof(link));
}

/* The switch item embedding `view` at +2256, or NULL. */
static struct fake_view *switch_owner(const void *view)
{
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i)
        if (pool[i].in_use && pool[i].cls == &switch_item_class &&
            (const unsigned char *)view == pool[i].ew + WTFG3_SWITCH_IN_ITEM)
            return &pool[i];
    return NULL;
}

static void *fake_cast(void *object, const void *base)
{
    struct fake_view *v = object;
    if (is_root(object))
        return base == &fpv_app_class && v->fpv ? object : NULL;
    struct fake_view *owner = switch_owner(object);
    if (owner)
        return base == &switch_class && !fail_switch_cast ? object : NULL;
    assert(v && v->in_use);
    if (fail_cast_class && v->cls == fail_cast_class)
        return NULL;
    if (v->cls == base || (base == &menu_base_class && v->cls == &level2_menu_class) ||
        (base == &item_base_class && is_item_class(v->cls)))
        return object;
    return NULL;
}

static void fake_lock(void *object)
{
    ++((struct fake_view *)object)->locks;
}

static void fake_unlock(void *object)
{
    struct fake_view *view = object;
    assert(view->locks > 0);
    --view->locks;
}

static void fake_add(void *parent, void *view, int32_t order)
{
    struct fake_view *v = view;
    assert(order == 0 && !wtfg3_ref(view, WTFG3_VIEW_OWNER) && v->locks > 0);
    if (is_root(parent)) {
        assert(v->cls == &core_group_class); /* the panel group joins a root */
        set_ref(view, WTFG3_VIEW_OWNER, parent);
        ++attaches;
        return;
    }
    struct fake_view *p = parent;
    assert(p->in_use && p->locks > 0);
    if (p->cls == &core_group_class)
        assert(v->cls == &level2_menu_class && p->nkids < WTFG3_NAV_DEPTH);
    else
        assert(p->cls == &level2_menu_class &&
               (v->cls == &focus_ring_class || is_item_class(v->cls)));
    assert(p->nkids < FAKE_KIDS);
    set_ref(view, WTFG3_VIEW_OWNER, parent);
    p->kids[p->nkids++] = view;
}

static void fake_free_tree(struct fake_view *view)
{
    for (unsigned i = 0; i < view->nkids; ++i) {
        struct fake_view *kid = view->kids[i];
        assert(kid->locks == 0); /* content views must not leak a lock */
        fake_free_tree(kid);
    }
    view->in_use = 0;
}

/* Models the EW collector: unattached, unlocked objects are reclaimed. */
static void fake_gc(void)
{
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i)
        if (pool[i].in_use && !pool[i].locks && !wtfg3_ref(&pool[i], WTFG3_VIEW_OWNER))
            pool[i].in_use = 0;
}

static unsigned fake_live(void)
{
    unsigned live = 0;
    for (size_t i = 0; i < sizeof(pool) / sizeof(pool[0]); ++i)
        live += pool[i].in_use ? 1u : 0u;
    return live;
}

static void fake_remove(void *parent, void *view)
{
    assert(wtfg3_ref(view, WTFG3_VIEW_OWNER) == parent);
    set_ref(view, WTFG3_VIEW_OWNER, NULL);
    if (is_root(parent)) {
        assert(!wtfg3_modal(view));
        assert(((struct fake_view *)parent)->focus == 1);
        ++detaches;
        fake_free_tree(view); /* the group and its content leave together */
        return;
    }
    /* A cascade level leaves the group: always the last one added. */
    struct fake_view *p = parent, *v = view;
    assert(p->cls == &core_group_class && v->cls == &level2_menu_class);
    assert(p->nkids > 1 && p->kids[p->nkids - 1] == view);
    p->kids[--p->nkids] = NULL;
    assert(v->locks == 0);
    fake_free_tree(v);
}

static void fake_bounds(void *view, struct wtfg3_rect bounds)
{
    ((struct fake_view *)view)->bounds = bounds;
}

static struct wtfg3_rect fake_extent(void *view)
{
    return ((struct fake_view *)view)->bounds;
}

static void fake_invalidate(void *root, struct wtfg3_rect area)
{
    assert(is_root(root));
    dirty_area = area;
}

static void fake_begin(void *root, void *view)
{
    assert(!wtfg3_ref(root, WTFG3_ROOT_MODAL));
    assert(wtfg3_ref(view, WTFG3_VIEW_OWNER) == root);
    assert(((struct fake_view *)root)->focus == 1);
    set_ref(panel_entry, WTFG3_MODAL_PREVIOUS, NULL);
    set_ref(panel_entry, WTFG3_MODAL_GROUP, view);
    set_ref(root, WTFG3_ROOT_MODAL, panel_entry);
    ((struct fake_view *)view)->ew[WTFG3_VIEW_STATE] |= WTFG3_MODAL_BIT;
    ((struct fake_view *)root)->focus = 2;
}

static void fake_end(void *root, void *view)
{
    assert(wtfg3_modal(view) && wtfg3_ref(root, WTFG3_ROOT_MODAL) == panel_entry);
    assert(wtfg3_ref(panel_entry, WTFG3_MODAL_GROUP) == view);
    ((struct fake_view *)view)->ew[WTFG3_VIEW_STATE] &= (unsigned char)~WTFG3_MODAL_BIT;
    set_ref(root, WTFG3_ROOT_MODAL, NULL);
    ((struct fake_view *)root)->focus = 1;
}

static void fake_embedded(void *view, bool embedded)
{
    struct fake_view *v = view;
    assert(is_item_class(v->cls) && !embedded);
    v->embedded = 0;
}

static void *fake_load_resource(const void *resource, const void *class)
{
    assert(class == &bitmap_class);
    for (unsigned i = 0; i < 3; ++i)
        if (resource == &icon_resources[i])
            return fail_bitmap ? NULL : &fake_bitmaps[i];
    assert(!"unknown resource");
    return NULL;
}

static void *fake_new_string(const char *text)
{
    assert(text && strlen(text) < WTFG3_CAPTION_MAX);
    if (fail_string)
        return NULL;
    char *copy = fake_string_ring[fake_string_next++ % 64];
    strcpy(copy, text);
    return copy;
}

static void *fake_item_data(void *self, void *caption, int32_t type, void *bitmap,
                            struct wtfg3_xref enabled, struct wtfg3_xref visible, void *action)
{
    struct fake_view *a = action;
    assert(!self && type == 0);
    assert(!memcmp(&enabled, &fake_null_ref, sizeof(enabled)));
    assert(!memcmp(&visible, &fake_null_ref, sizeof(visible)));
    assert(a->cls == &action_value_class && a->locks > 0); /* anchored across the call */
    assert(caption);
    assert(bitmap >= (void *)&fake_bitmaps[0] && bitmap <= (void *)&fake_bitmaps[2]);
    if (fail_data)
        return NULL;
    struct fake_view *d = fake_alloc(&item_data_class);
    d->d_caption = caption;
    d->d_bitmap = bitmap;
    d->d_action = action;
    return d;
}

static void fake_item_init(void *item, void *data)
{
    struct fake_view *i = item, *d = data;
    assert(i->cls == &icon_item_class && i->locks > 0);
    assert(d->cls == &item_data_class && d->locks > 0);
    /* Stock casts the value to MxBindableMenuItemActionValue without a check. */
    assert(((struct fake_view *)d->d_action)->cls == &action_value_class);
    snprintf(i->text, sizeof(i->text), "%s", d->d_caption);
    i->bitmap = d->d_bitmap;
    i->inited = 1;
}

static void fake_item_enabled(void *item, bool enabled)
{
    assert(is_item_class(((struct fake_view *)item)->cls));
    ((struct fake_view *)item)->enabled = enabled;
}

static void fake_item_state(void *item, uint32_t state)
{
    struct fake_view *i = item;
    assert(i->cls == &icon_item_class && i->inited && i->in_use);
    i->state = state;
}

static void fake_set_caption(void *item, void *caption)
{
    struct fake_view *i = item;
    assert((i->cls == &switch_item_class || i->cls == &label_item_class) && i->in_use);
    snprintf(i->text, sizeof(i->text), "%s", (const char *)caption);
    ++i->captions;
}

static void fake_set_active(void *view, bool on)
{
    struct fake_view *owner = switch_owner(view);
    assert(owner);
    ++owner->actives;
    /* switch_stuck: the byte read back is not the one written (layout drift). */
    ((unsigned char *)view)[WTFG3_SWITCH_ACTIVE] = (on != (switch_stuck != 0)) ? 1 : 0;
}

static void fake_switch_state(void *item, uint32_t state)
{
    struct fake_view *i = item;
    assert(i->cls == &switch_item_class && i->in_use);
    i->state = state;
}

static void fake_label_state(void *item, uint32_t state)
{
    struct fake_view *i = item;
    assert(i->cls == &label_item_class && i->in_use);
    i->state = state;
}

void *wtfg3_ew_panel_symbol(enum wtfg3_ew_library library, const char *name, bool function)
{
    if (missing_symbol && !strcmp(name, missing_symbol))
        return NULL;
    if (!function) {
        static const struct {
            enum wtfg3_ew_library library;
            const char *name;
            const void *address;
        } objects[] = {
            {WTFG3_EW_GLS, "__vmt_CoreGroup", &core_group_class},
            {WTFG3_EW_GLS, "__vmt_DuThemedControlsLevel2Menu", &level2_menu_class},
            {WTFG3_EW_GLS, "__vmt_DuThemedControlsIconTextMenuItem", &icon_item_class},
            {WTFG3_EW_GLS, "__vmt_DuThemedControlsRegularFocusRing", &focus_ring_class},
            {WTFG3_EW_GLS, "__vmt_MxBindableMenuItemActionValue", &action_value_class},
            {WTFG3_EW_GLS, "__vmt_ResourcesBitmap", &bitmap_class},
            {WTFG3_EW_GLS, "__vmt_MxBindableMenu", &menu_base_class},
            {WTFG3_EW_GLS, "__vmt_MxBindableMenuItem", &item_base_class},
            {WTFG3_EW_GLS, "__vmt_DuThemedControlsSwitchMenuItem", &switch_item_class},
            {WTFG3_EW_GLS, "__vmt_DuThemedControlsLabelMenuItem", &label_item_class},
            {WTFG3_EW_GLS, "__vmt_MxBindableSwitch", &switch_class},
            {WTFG3_EW_GLS, "DuImageMoreIcon", &icon_resources[0]},
            {WTFG3_EW_GLS, "DuImageSettingsIcon", &icon_resources[1]},
            {WTFG3_EW_GLS, "DuImageStatusIcon", &icon_resources[2]},
            {WTFG3_EW_RUNTIME, "EwNullRef", &fake_null_ref},
            {WTFG3_EW_GLS, "__vmt_DuFPVApplication", &fpv_app_class},
            {WTFG3_EW_GLS, "__vmt_MxAudioSoundEffect", &sound_effect_class},
            {WTFG3_EW_GLS, "MxVirtualKeyboardg", &keyboard_global},
            {WTFG3_EW_GLS, "__vmt_MxVirtualKeyboardG", &keyboard_class},
            {WTFG3_EW_GLS, "DuAudiog", &audio_global},
            {WTFG3_EW_GLS, "__vmt_DuAudioG", &audio_class},
        };
        for (size_t i = 0; i < sizeof(objects) / sizeof(objects[0]); ++i)
            if (library == objects[i].library && !strcmp(name, objects[i].name))
                return (void *)objects[i].address;
        return NULL;
    }
    static const struct {
        enum wtfg3_ew_library library;
        const char *name;
        void *address;
    } symbols[] = {
        {WTFG3_EW_RUNTIME, "EwNewObjectIndirect", fake_new},
        {WTFG3_EW_RUNTIME, "EwNewStringAnsi", fake_new_string},
        {WTFG3_EW_RUNTIME, "EwLoadResource", fake_load_resource},
        {WTFG3_EW_RUNTIME, "EwCastObject", fake_cast},
        {WTFG3_EW_RUNTIME, "EwLockObject", fake_lock},
        {WTFG3_EW_RUNTIME, "EwUnlockObject", fake_unlock},
        {WTFG3_EW_GLS, "CoreGroup_Add", fake_add},
        {WTFG3_EW_GLS, "CoreGroup_Remove", fake_remove},
        {WTFG3_EW_GLS, "CoreRectView__OnSetBounds", fake_bounds},
        {WTFG3_EW_GLS, "CoreRectView_GetExtent", fake_extent},
        {WTFG3_EW_GLS, "CoreRoot_InvalidateArea", fake_invalidate},
        {WTFG3_EW_GLS, "CoreRoot_BeginModal", fake_begin},
        {WTFG3_EW_GLS, "CoreRoot_EndModal", fake_end},
        {WTFG3_EW_GLS, "CoreGroup_OnSetEmbedded", fake_embedded},
        {WTFG3_EW_GLS, "MxMenuDefinitionItemCollection_data", fake_item_data},
        {WTFG3_EW_GLS, "DuThemedControlsIconTextMenuItem_InitializeWithData", fake_item_init},
        {WTFG3_EW_GLS, "MxBindableMenuItem_OnSetMxEnabled", fake_item_enabled},
        {WTFG3_EW_GLS, "DuThemedControlsIconTextMenuItem_UpdateViewState", fake_item_state},
        {WTFG3_EW_GLS, "MxBindableMenuItem_OnSetCaption", fake_set_caption},
        {WTFG3_EW_GLS, "MxBindableSwitch_OnSetActive", fake_set_active},
        {WTFG3_EW_GLS, "DuThemedControlsSwitchMenuItem_UpdateViewState", fake_switch_state},
        {WTFG3_EW_GLS, "DuThemedControlsLabelMenuItem_UpdateViewState", fake_label_state},
        {WTFG3_EW_RUNTIME, "EwGetAutoObject", fake_auto_object},
        {WTFG3_EW_GLS, "MxVirtualKeyboardG_IsVirtualKey", fake_is_virtual},
        {WTFG3_EW_GLS, "DuAudioG_HasButtonPressSoundEffect", fake_has_sound},
        {WTFG3_EW_GLS, "MxAudioSoundEffect_Play", fake_play},
        {WTFG3_EW_GLS, "DuFPVApplication_DriveKeyboardHitting", fake_code},
    };
    for (size_t i = 0; i < sizeof(symbols) / sizeof(symbols[0]); ++i)
        if (library == symbols[i].library && !strcmp(name, symbols[i].name))
            return symbols[i].address;
    return NULL;
}

int wtfg3_ew_panel_start(const struct wtfg3_ew_panel_hooks *hooks)
{
    (void)hooks;
    assert(false); /* The host test exercises the callbacks without ELF hooks. */
    return -1;
}

/* Log lines, counted by kind. The I/O worker logs from its own thread. */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned logged_attaches, logged_detaches, logged_failures, logged_selects[3];
static unsigned logged_refusals, logged_menu_refusals, logged_unknown_refusals;
static unsigned logged_focus_menu, logged_focus_clean;
static unsigned logged_sound_ready, logged_sound_unavailable, logged_sound_played;
static unsigned logged_sound_skipped, logged_sound_gate, logged_sound_layout, logged_muted;
static unsigned logged_cascade_on, logged_cascade_off, logged_enter, logged_enter_failed;
static unsigned logged_back, logged_saved, logged_save_failed, logged_flag_done;
static unsigned logged_readonly, logged_switch_refused;
static char last_sound_line[WTFG3_LOG_LINE_MAX], last_cascade_line[WTFG3_LOG_LINE_MAX];
static char last_fail_line[WTFG3_LOG_LINE_MAX];

static void copy_line(char *out, const char *text)
{
    size_t length = strlen(text);
    if (length >= WTFG3_LOG_LINE_MAX)
        length = WTFG3_LOG_LINE_MAX - 1;
    memcpy(out, text, length);
    out[length] = '\0';
}

int __android_log_write(int priority, const char *tag, const char *text)
{
    assert(!strcmp(tag, WTFG3_CONTROL_PANEL_TAG));
    pthread_mutex_lock(&log_lock);
    if (strstr(text, "bind: cascade "))
        copy_line(last_cascade_line, text);
    if (strstr(text, "panel enter failed: "))
        copy_line(last_fail_line, text);
    if (strstr(text, "key sound: ")) {
        copy_line(last_sound_line, text);
        if (strstr(text, "key sound: ready (stock MxAudioSoundEffect_Play root+0x80 from"
                         " DuFPVApplication_DriveKeyboardHitting+0x84)"))
            ++logged_sound_ready;
        if (strstr(text, "key sound: unavailable (")) {
            assert(priority == ANDROID_LOG_WARN && strstr(text, "), panel stays silent"));
            ++logged_sound_unavailable;
        }
        if (strstr(text, " played (stock MxAudioSoundEffect_Play root+0x80)"))
            ++logged_sound_played;
        if (strstr(text, " skipped ("))
            ++logged_sound_skipped;
        if (strstr(text, " skipped (stock gate: "))
            ++logged_sound_gate;
        if (strstr(text, " skipped (root layout mismatch)"))
            ++logged_sound_layout;
        if (strstr(text, " muted (Panel sounds off)"))
            ++logged_muted;
    }
    if (strstr(text, "panel open refused: ")) {
        assert(strstr(text, ", key left to stock"));
        ++logged_refusals;
        if (strstr(text, "stock overlay (menu layer (DJI menus))"))
            ++logged_menu_refusals;
        if (strstr(text, "unknown (unreadable)"))
            ++logged_unknown_refusals;
    }
    if (strstr(text, "stock focus: stock overlay (menu layer (DJI menus))"))
        ++logged_focus_menu;
    if (strstr(text, "stock focus: clean (DuOSDView (base))"))
        ++logged_focus_clean;
    if (strstr(text, "panel attached: right-edge native menu, 3 entries"))
        ++logged_attaches;
    if (strstr(text, "panel menu build failed, detached"))
        ++logged_failures;
    for (unsigned i = 0; i < 3; ++i) {
        char line[64];
        snprintf(line, sizeof(line), "panel select: entry=%u label=%s (log only)", i, labels[i]);
        if (strstr(text, line))
            ++logged_selects[i];
    }
    if (strstr(text, "panel detached")) {
        assert(priority == ANDROID_LOG_INFO);
        ++logged_detaches;
    }
    if (strstr(text, "bind: cascade classes verified"))
        ++logged_cascade_on;
    if (strstr(text, "bind: cascade unavailable (") && strstr(text, "simple v0.2.2 list"))
        ++logged_cascade_off;
    if (strstr(text, "panel enter: depth="))
        ++logged_enter;
    if (strstr(text, "panel enter failed: depth="))
        ++logged_enter_failed;
    if (strstr(text, "panel back: depth="))
        ++logged_back;
    if (strstr(text, "settings: saved slot "))
        ++logged_saved;
    if (strstr(text, "settings: save failed"))
        ++logged_save_failed;
    if (strstr(text, "plugins: ") && strstr(text, "applies after reboot") &&
        strstr(text, " start flag "))
        ++logged_flag_done;
    if (strstr(text, "(read-only)"))
        ++logged_readonly;
    if (strstr(text, "panel switch refused: "))
        ++logged_switch_refused;
    pthread_mutex_unlock(&log_lock);
    return 0;
}

/* libew_gls.so 38460 bytes (llvm-objdump of the dump): the stock click in
 * DuFPVApplication_DriveKeyboardHitting @ 0x8586bc (+0x84..+0x94), the PLT
 * stubs of DuAudioG_HasButtonPressSoundEffect (0x611d68) and
 * MxAudioSoundEffect_Play (0x5f79f8) and their JUMP_SLOTs. */
static const uint32_t real_click[5] = {0x97f6e58au, 0x72001c1fu, 0x54000060u, 0x913782c0u,
                                       0x97f67caau};
static const uint32_t real_stub_has[4] = {0xb0033630u, 0xf9450a11u, 0x91284210u, 0xd61f0220u};
static const uint32_t real_stub_play[4] = {0xd0033690u, 0xf9442e11u, 0x91216210u, 0xd61f0220u};
static int real_tamper; /* 1: tst replaced, 2: stub br replaced, 3: GOT unreadable */

static bool real_read(uintptr_t address, void *out, size_t size, bool code)
{
    if (code && address == 0x8586bc && size == 64 * 4) {
        uint32_t words[64];
        for (size_t i = 0; i < 64; ++i)
            words[i] = 0xD503201Fu;
        memcpy(&words[0x84 / 4], real_click, sizeof(real_click));
        if (real_tamper == 1)
            words[0x88 / 4] = 0xD503201Fu;
        memcpy(out, words, sizeof(words));
        return true;
    }
    if (code && size == 16 && (address == 0x611d68 || address == 0x5f79f8)) {
        uint32_t stub[4];
        memcpy(stub, address == 0x611d68 ? real_stub_has : real_stub_play, sizeof(stub));
        if (real_tamper == 2)
            stub[3] = 0xD61F0200u; /* br x16 */
        memcpy(out, stub, sizeof(stub));
        return true;
    }
    if (!code && size == sizeof(uintptr_t) && real_tamper != 3 &&
        (address == 0x6cd6a10 || address == 0x6cc9858)) {
        uintptr_t value = address == 0x6cd6a10 ? 0x966448 : 0x7caf74;
        memcpy(out, &value, sizeof(value));
        return true;
    }
    return false;
}

/* Level `depth` menu of a panel group: menus join the group in stack order. */
static struct fake_view *level_menu(struct fake_view *group, unsigned depth)
{
    assert(group && group->in_use && group->nkids > depth);
    struct fake_view *menu = group->kids[depth];
    assert(menu->cls == &level2_menu_class);
    return menu;
}

static struct fake_view *menu_of(struct fake_view *group)
{
    assert(group && group->in_use && group->nkids >= 1);
    return level_menu(group, 0);
}

/* The bar selection shows on exactly one row (0x60), the others are plain
 * (0x40), and the focus ring sits on the selected row. */
static void check_selected(struct fake_view *group, unsigned selected)
{
    struct fake_view *menu = menu_of(group);
    struct fake_view *ring = menu->kids[0];
    for (unsigned i = 0; i < 3; ++i) {
        struct fake_view *item = menu->kids[1 + i];
        assert(item->state == (i == selected ? WTFG3_ROW_SELECTED : WTFG3_ROW_PLAIN));
    }
    struct wtfg3_rect row = {0, 22 + 176 * (int32_t)selected, 212, 174 + 176 * (int32_t)selected};
    assert(!memcmp(&ring->bounds, &row, sizeof(row)));
}

/* Whole bar built from stock classes in local coordinates, no lock left
 * behind except the create-time lock on the group. */
static void check_menu(struct fake_view *group, int32_t w, unsigned selected)
{
    struct fake_view *menu = menu_of(group);
    assert(group->nkids == 1);
    assert(menu->cls == &level2_menu_class && menu->locks == 0);
    assert(menu->bounds.left == w - 340 && menu->bounds.right == w - 115);
    assert(menu->bounds.top == 90 && menu->bounds.bottom == 640);
    assert(menu->nkids == 4);
    struct fake_view *ring = menu->kids[0];
    assert(ring->cls == &focus_ring_class && ring->locks == 0);
    for (unsigned i = 0; i < 3; ++i) {
        struct fake_view *item = menu->kids[1 + i];
        assert(item->cls == &icon_item_class && item->locks == 0);
        assert(item->bounds.left == 0 && item->bounds.right == 212);
        assert(item->bounds.top == 22 + 176 * (int32_t)i);
        assert(item->bounds.bottom == item->bounds.top + 152);
        assert(!strcmp(item->text, labels[i]) && item->bitmap == &fake_bitmaps[i]);
        assert(item->enabled && !item->embedded && item->inited);
    }
    check_selected(group, selected);
    assert(group->locks == 1);
    /* Only the group, menu, ring and rows survive a collection. */
    fake_gc();
    assert(fake_live() == 6);
}

/* A cascade level: menu left of the previous one, rows at their natural
 * size, captions and switch states as the content says, ring on `selected`. */
static void check_level(struct fake_view *group, unsigned depth, unsigned menu_id,
                        unsigned selected)
{
    struct fake_view *menu = level_menu(group, depth);
    struct fake_view *previous = level_menu(group, depth - 1);
    unsigned count = wtfg3_menu_rows(&wtfg3_model, menu_id);
    assert(menu->locks == 0 && menu->nkids == 1 + count);
    assert(menu->bounds.right == previous->bounds.left - 12);
    assert(menu->bounds.left == menu->bounds.right - natural_w - 13);
    assert(menu->bounds.top == 90 && menu->bounds.bottom == 90 + 44 + (int32_t)count * natural_h);
    struct fake_view *ring = menu->kids[0];
    assert(ring->cls == &focus_ring_class && ring->locks == 0);
    struct wtfg3_rect sel = {0, 22 + (int32_t)selected * natural_h, natural_w,
                            22 + (int32_t)(selected + 1) * natural_h};
    assert(!memcmp(&ring->bounds, &sel, sizeof(sel)));
    for (unsigned i = 0; i < count; ++i) {
        struct fake_view *item = menu->kids[1 + i];
        struct wtfg3_row row;
        assert(wtfg3_menu_row(&wtfg3_model, menu_id, i, &row));
        assert(item->locks == 0 && item->enabled && !item->embedded);
        assert(item->cls == (row.kind == WTFG3_ROW_SWITCH ? &switch_item_class :
                             &label_item_class));
        assert(!strcmp(item->text, row.caption));
        assert(item->bounds.left == 0 && item->bounds.right == natural_w);
        assert(item->bounds.top == 22 + (int32_t)i * natural_h);
        assert(item->bounds.bottom == item->bounds.top + natural_h);
        assert(item->state == (i == selected ? WTFG3_ROW_SELECTED : WTFG3_ROW_PLAIN));
        if (row.kind == WTFG3_ROW_SWITCH)
            assert(item->ew[WTFG3_SWITCH_IN_ITEM + WTFG3_SWITCH_ACTIVE] == (row.on ? 1 : 0));
    }
}

/* A failed open leaves no trace: no live object, no lock, stock focus. */
static void check_failed_open(struct fake_view *root, unsigned *attempts)
{
    ++*attempts;
    fake_gc();
    assert(fake_live() == 0 && !root->locks && root->focus == 1);
    assert(attaches == *attempts && detaches == *attempts && logged_failures == *attempts);
    assert(!wtfg3_ref(root, WTFG3_ROOT_MODAL));
}

/* Press and release in one go (both consumed when the panel takes the key). */
static void tap(struct fake_view *root, int32_t key, uint64_t now)
{
    assert(wtfg3_key(root, key, 1, WTFG3_STOCK_CLOSED_250, now));
    assert(wtfg3_key(root, key, 0, WTFG3_STOCK_CLOSED_250, now + 1));
}

static char scratch[64];

static void scratch_path(char *out, size_t size, const char *name)
{
    snprintf(out, size, "%s/%s", scratch, name);
}

static bool exists(const char *name)
{
    char path[128];
    scratch_path(path, sizeof(path), name);
    return access(path, F_OK) == 0;
}

static void write_file(const char *name, const void *data, size_t size)
{
    char path[128];
    scratch_path(path, sizeof(path), name);
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, size, f) == size);
    fclose(f);
}

static size_t read_file(const char *name, unsigned char *out, size_t size)
{
    char path[128];
    scratch_path(path, sizeof(path), name);
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t got = fread(out, 1, size, f);
    fclose(f);
    return got;
}

/* Runtime stack with stub ops: depth limit, failed push, back order. */
static unsigned stub_pushes, stub_pops, stub_activates, stub_selects;
static bool stub_push_ok = true;
static int stub_group;
static struct wtfg3_rect stub_extent(void *root) { (void)root; return (struct wtfg3_rect){0, 0, 1000, 800}; }
static void *stub_create(void *root, struct wtfg3_rect r) { (void)root; (void)r; return &stub_group; }
static bool stub_active(void *root, void *group) { (void)root; return group == &stub_group; }
static void stub_move(void *root, void *g, struct wtfg3_rect b, struct wtfg3_rect d)
{ (void)root; (void)g; (void)b; (void)d; }
static void stub_destroy(void *root, void *group) { (void)root; (void)group; }
static unsigned stub_rows(unsigned menu) { (void)menu; return 3; }
static int stub_child(unsigned menu, unsigned row) { (void)row; return (int)menu + 1; }
static bool stub_push(void *group, unsigned depth, unsigned menu)
{
    assert(group == &stub_group && menu == depth);
    ++stub_pushes;
    return stub_push_ok;
}
static void stub_pop(void *group, unsigned depth)
{
    assert(group == &stub_group && depth >= 1 && depth < WTFG3_NAV_DEPTH);
    ++stub_pops;
}
static void stub_select(void *g, unsigned d, unsigned r) { (void)g; (void)d; (void)r; ++stub_selects; }
static void stub_activate(void *g, unsigned d, unsigned m, unsigned r)
{ (void)g; (void)d; (void)m; (void)r; ++stub_activates; }
static bool stub_clear(void *root) { (void)root; return true; }

static void test_runtime_stack(void)
{
    static const struct wtfg3_panel_ops ops = {
        .extent = stub_extent, .create = stub_create, .active = stub_active, .move = stub_move,
        .destroy = stub_destroy, .rows = stub_rows, .child = stub_child, .push = stub_push,
        .pop = stub_pop, .select = stub_select, .activate = stub_activate,
        .stock_clear = stub_clear,
    };
    struct wtfg3_panel p = {0};
    int root;
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 1, WTFG3_STOCK_CLOSED_250, 10));
    assert(p.depth == 1 && !stub_pushes);
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 0, WTFG3_STOCK_CLOSED_250, 11));
    wtfg3_panel_tick(&p, &ops, &root, 300);
    assert(p.motion == WTFG3_PANEL_OPEN && p.slide == 1000);
    /* Left enters, centre too; the third level is the limit. */
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 1, WTFG3_STOCK_CLOSED_250, 301));
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 0, WTFG3_STOCK_CLOSED_250, 302));
    assert(p.depth == 2 && stub_pushes == 1 && p.level[1].menu == 1);
    assert(wtfg3_panel_key(&p, &ops, &root, 205, 1, WTFG3_STOCK_CLOSED_250, 303));
    assert(wtfg3_panel_key(&p, &ops, &root, 205, 0, WTFG3_STOCK_CLOSED_250, 304));
    assert(p.level[1].selected == 1 && p.level[0].selected == 0);
    assert(wtfg3_panel_key(&p, &ops, &root, 209, 1, WTFG3_STOCK_CLOSED_250, 305));
    assert(wtfg3_panel_key(&p, &ops, &root, 209, 0, WTFG3_STOCK_CLOSED_250, 306));
    assert(p.depth == 3 && stub_pushes == 2 && p.level[2].menu == 2 && !p.level[2].selected);
    for (int i = 0; i < 3; ++i) { /* at the limit: inert, never a fourth level */
        assert(wtfg3_panel_key(&p, &ops, &root, i ? 209 : 207, 1, WTFG3_STOCK_CLOSED_250, 307));
        assert(wtfg3_panel_key(&p, &ops, &root, i ? 209 : 207, 0, WTFG3_STOCK_CLOSED_250, 308));
    }
    assert(p.depth == WTFG3_NAV_DEPTH && stub_pushes == 2 && !stub_activates);
    /* Back pops one level at a time, keeping each level's selection. */
    assert(wtfg3_panel_key(&p, &ops, &root, 208, 1, WTFG3_STOCK_CLOSED_250, 310));
    assert(wtfg3_panel_key(&p, &ops, &root, 208, 0, WTFG3_STOCK_CLOSED_250, 311));
    assert(p.depth == 2 && stub_pops == 1 && p.level[1].selected == 1);
    /* A failed build leaves the stack as it was. */
    stub_push_ok = false;
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 1, WTFG3_STOCK_CLOSED_250, 312));
    assert(wtfg3_panel_key(&p, &ops, &root, 207, 0, WTFG3_STOCK_CLOSED_250, 313));
    assert(p.depth == 2 && stub_pushes == 3);
    stub_push_ok = true;
    assert(wtfg3_panel_key(&p, &ops, &root, 201, 1, WTFG3_STOCK_CLOSED_250, 314));
    assert(wtfg3_panel_key(&p, &ops, &root, 201, 0, WTFG3_STOCK_CLOSED_250, 315));
    assert(p.depth == 1 && stub_pops == 2 && p.motion == WTFG3_PANEL_OPEN);
    /* From the bar, right closes. */
    assert(wtfg3_panel_key(&p, &ops, &root, 208, 1, WTFG3_STOCK_CLOSED_250, 316));
    assert(p.motion == WTFG3_PANEL_CLOSING);
    wtfg3_panel_tick(&p, &ops, &root, 600);
    assert(!p.group && !p.depth);
    wtfg3_panel_teardown(&p, &ops);
    puts("PASS: panel stack: left/centre enter, depth limit 3, failed push keeps the stack,"
         " right/Back pop then close");
}

static void test_store(void)
{
    static const unsigned char wiki[] = "Wikipedia";
    assert(wtfg3_adler32(wiki, 9) == 0x11E60398u); /* RFC 1950 reference value */
    struct wtfg3_settings on = {.panel_sounds = true}, off = {.panel_sounds = false}, out;
    unsigned char a[WTFG3_STORE_SLOT], b[WTFG3_STORE_SLOT], file[WTFG3_STORE_FILE];
    uint32_t seq;
    wtfg3_store_encode(&off, 7, a);
    assert(!memcmp(a, "wtfg3cpst", 8) && a[8] == 1 && a[10] == 4 && a[12] == 7 && a[20] == 0);
    assert(wtfg3_store_decode(a, &out, &seq) && !out.panel_sounds && seq == 7);
    /* Every single-byte corruption of the checked bytes or the tail fails. */
    for (unsigned i = 0; i < WTFG3_STORE_SLOT; ++i) {
        memcpy(b, a, sizeof(b));
        b[i] ^= 0x40;
        assert(!wtfg3_store_decode(b, &out, &seq));
    }
    /* Payload value 2 with a matching checksum is still invalid. */
    memcpy(b, a, sizeof(b));
    b[20] = 2;
    memset(b + 16, 0, 4);
    uint32_t check = wtfg3_adler32(b, 24);
    for (unsigned i = 0; i < 4; ++i)
        b[16 + i] = (unsigned char)(check >> (8 * i));
    assert(!wtfg3_store_decode(b, &out, &seq));

    struct wtfg3_store_state st;
    /* Newer wins; an older slot loses. */
    wtfg3_store_encode(&on, 5, file);
    wtfg3_store_encode(&off, 4, file + WTFG3_STORE_SLOT);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0 && st.value.panel_sounds && st.seq == 5);
    wtfg3_store_encode(&off, 6, file + WTFG3_STORE_SLOT);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 1 && !st.value.panel_sounds);
    /* Sequence wrap: 0 is newer than 0xFFFFFFFF. */
    wtfg3_store_encode(&on, 0xFFFFFFFFu, file);
    wtfg3_store_encode(&off, 0, file + WTFG3_STORE_SLOT);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 1 && st.seq == 0);
    wtfg3_store_encode(&on, 0, file);
    wtfg3_store_encode(&off, 0xFFFFFFFFu, file + WTFG3_STORE_SLOT);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0 && st.value.panel_sounds);
    /* Equal sequences: A. A corrupt newer slot loses to the older valid one. */
    wtfg3_store_encode(&on, 9, file);
    wtfg3_store_encode(&off, 9, file + WTFG3_STORE_SLOT);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0);
    wtfg3_store_encode(&off, 10, file + WTFG3_STORE_SLOT);
    file[WTFG3_STORE_SLOT + 20] ^= 1; /* torn: payload changed, check not */
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0 && st.value.panel_sounds && st.seq == 9);
    /* Short file: only A present. Nothing valid: defaults (sounds on). */
    assert(wtfg3_store_pick(file, WTFG3_STORE_SLOT, &st) == 0);
    assert(wtfg3_store_pick(file, WTFG3_STORE_SLOT - 1, &st) == -1 && st.value.panel_sounds);
    memset(file, 0xA5, sizeof(file));
    assert(wtfg3_store_pick(file, sizeof(file), &st) == -1 && st.value.panel_sounds &&
           !st.seq && st.slot == -1);
    assert(wtfg3_store_pick(NULL, 0, &st) == -1 && st.value.panel_sounds);

    /* On disk: missing -> defaults; saves alternate A, B, A with seq 1, 2, 3. */
    char path[128];
    scratch_path(path, sizeof(path), "store-test.settings");
    int error = 0;
    assert(!wtfg3_store_load(path, &st, &error) && error == ENOENT && st.value.panel_sounds);
    assert(wtfg3_store_save(path, &st, &off, &error) && st.slot == 0 && st.seq == 1);
    assert(wtfg3_store_save(path, &st, &on, &error) && st.slot == 1 && st.seq == 2);
    assert(wtfg3_store_save(path, &st, &off, &error) && st.slot == 0 && st.seq == 3);
    struct wtfg3_store_state again;
    assert(wtfg3_store_load(path, &again, &error) && again.slot == 0 && again.seq == 3 &&
           !again.value.panel_sounds);
    struct stat info;
    assert(stat(path, &info) == 0 && info.st_size == WTFG3_STORE_FILE &&
           (info.st_mode & 0777) == 0600);
    /* A torn next write (garbage in B) keeps A's value. */
    assert(read_file("store-test.settings", file, sizeof(file)) == WTFG3_STORE_FILE);
    memset(file + WTFG3_STORE_SLOT, 0xFF, 30);
    write_file("store-test.settings", file, sizeof(file));
    assert(wtfg3_store_load(path, &again, &error) && again.slot == 0 && again.seq == 3 &&
           !again.value.panel_sounds);
    /* The next save repairs B with seq 4 and wins. */
    assert(wtfg3_store_save(path, &again, &on, &error) && again.slot == 1 && again.seq == 4);
    assert(wtfg3_store_load(path, &st, &error) && st.slot == 1 && st.value.panel_sounds);
    /* Wrap on disk: A at 0xFFFFFFFF, the next save writes B with 0 and wins. */
    wtfg3_store_encode(&off, 0xFFFFFFFFu, file);
    memset(file + WTFG3_STORE_SLOT, 0, WTFG3_STORE_SLOT);
    write_file("store-test.settings", file, sizeof(file));
    assert(wtfg3_store_load(path, &st, &error) && st.slot == 0 && st.seq == 0xFFFFFFFFu);
    assert(wtfg3_store_save(path, &st, &on, &error) && st.slot == 1 && st.seq == 0);
    assert(wtfg3_store_load(path, &again, &error) && again.slot == 1 && again.seq == 0 &&
           again.value.panel_sounds);
    /* An unwritable path fails without touching the state. */
    struct wtfg3_store_state before = again;
    assert(!wtfg3_store_save("/nonexistent-wtfg3-dir/x.settings", &again, &off, &error) &&
           error == ENOENT && !memcmp(&before, &again, sizeof(again)));
    puts("PASS: A/B store: Adler-32, corruption, older slot, sequence wrap, defaults,"
         " torn write keeps the previous value");
}

static void test_content(void)
{
    /* The panel cannot switch itself off from its own list. */
    for (unsigned i = 0; i < WTFG3_PLUGIN_COUNT; ++i) {
        assert(strcmp(wtfg3_plugins[i].id, "control-panel"));
        char flag[64];
        snprintf(flag, sizeof(flag), "%s-on", wtfg3_plugins[i].id);
        assert(!strcmp(flag, wtfg3_plugins[i].flag));
    }
    int pid = 4242;
    char log[2048];
    snprintf(log, sizeof(log),
             "[1 +5ms] === wtfg3-mods loader start, pid 999, mode=self_lib ===\n"
             "[1 +6ms] mod loaded: analog-compositor v0.1.0 (mod_analog_compositor.so)\n"
             "[2 +5ms] === wtfg3-mods loader start, pid %d, mode=self_lib ===\n"
             "[2 +6ms] mctutorial-guard: fresh-allocation armed (profile=g3-38460)\n"
             "[2 +9ms] mod analog-compositor (mod_analog_compositor.so v0.1.0): init rc=-1,"
             " disabled for session\n"
             "[2 +9ms] mod loaded: analog-source v0.2.0 (mod_analog_source.so)\n"
             "[2 +9ms] mod loaded: control-panel v0.3.1 (mod_control_panel.so)\n"
             "[2 +9ms] mods loaded: 2\n"
             "[2 +9ms] mod loaded: panel-keydiag-extra v1 (x.so)", pid);
    struct wtfg3_status st;
    wtfg3_status_unknown(&st);
    wtfg3_loader_parse(log, strlen(log), pid, &st);
    assert(st.mods_loaded == 3 && !strcmp(st.guard, "armed"));
    assert(st.loaded[0] == 0 && st.loaded[1] == 1 && st.loaded[2] == 0 && st.loaded[3] == 0);
    wtfg3_loader_parse(log, strlen(log), 999, &st); /* older session, no guard line */
    assert(st.mods_loaded == 1 && st.loaded[0] == 1 && !strcmp(st.guard, "unknown"));
    wtfg3_loader_parse(log, strlen(log), 42, &st); /* a pid prefix is not our pid */
    assert(st.mods_loaded == -1 && st.loaded[1] == -1);
    static const char preload[] = "=== wtfg3-mods loader start, pid 77 ===\n"
                                  "mctutorial-guard: skipped: lock failed (profile=none)\n"
                                  "mod loaded: menu-inject v1 (mod_menu_inject.so)\n";
    wtfg3_loader_parse(preload, sizeof(preload) - 1, 77, &st);
    assert(st.mods_loaded == 1 && st.loaded[2] == 1 && !strcmp(st.guard, "skipped"));
    wtfg3_loader_parse(NULL, 0, 77, &st);
    assert(st.mods_loaded == -1);

    /* Captions follow the model. */
    struct wtfg3_model m = {.settings = {.panel_sounds = true}};
    wtfg3_status_unknown(&m.status);
    strcpy(m.build, "38460");
    struct wtfg3_row row;
    assert(wtfg3_menu_rows(&m, WTFG3_MENU_BAR) == 3 && wtfg3_menu_rows(&m, WTFG3_MENU_COUNT) == 0);
    assert(wtfg3_menu_row(&m, WTFG3_MENU_BAR, 0, &row) && row.kind == WTFG3_ROW_ENTRY &&
           row.child == WTFG3_MENU_PLUGINS && !strcmp(row.caption, "Plugins"));
    assert(!wtfg3_menu_row(&m, WTFG3_MENU_BAR, 3, &row));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGINS, 3, &row) && row.kind == WTFG3_ROW_SUBMENU &&
           row.child == WTFG3_MENU_PLUGIN0 + 3 && !strcmp(row.caption, "< panel-keydiag"));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_SETTINGS, 0, &row) && row.kind == WTFG3_ROW_SWITCH &&
           row.on && row.action == WTFG3_ACTION_SOUNDS && !strcmp(row.caption, "Panel sounds"));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_INFO, 1, &row) &&
           !strcmp(row.caption, "Firmware build 38460"));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_INFO, 2, &row) &&
           !strcmp(row.caption, "Mods loaded: unknown"));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGIN0 + 1, 0, &row) && row.kind == WTFG3_ROW_SWITCH &&
           !row.on && row.plugin == 1 && row.action == WTFG3_ACTION_PLUGIN_FLAG);
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGIN0 + 1, 1, &row) &&
           !strcmp(row.caption, "Running now: unknown"));
    m.status = st;
    m.status.flag[1] = 1;
    m.status.loaded[1] = 0;
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGIN0 + 1, 0, &row) && row.on);
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGIN0 + 1, 1, &row) &&
           !strcmp(row.caption, "Running now: no"));
    assert(wtfg3_menu_row(&m, WTFG3_MENU_PLUGIN0 + 1, 2, &row) &&
           !strcmp(row.caption, "Applies after reboot"));
    assert(wtfg3_menu_rows(&m, WTFG3_MENU_PLUGIN0 + 1) == 3);
    assert(wtfg3_menu_rows(&m, WTFG3_MENU_PLUGIN0 + 3) == 4); /* panel-keydiag warns */
    puts("PASS: content: plugin table without control-panel, loader.log session parse,"
         " captions desired vs actual");
}

int main(void)
{
    /* The callbacks log through the per-mod logger; the logcat copy is checked. */
    (void)wtfg3_log_open("/nonexistent-wtfg3-dir/control-panel.log", WTFG3_CONTROL_PANEL_TAG);
    strcpy(scratch, "/tmp/wtfg3-cp-XXXXXX");
    assert(mkdtemp(scratch));
    test_runtime_stack();
    test_store();
    test_content();

    /* Content from an empty state dir: defaults (sounds on), unknown status. */
    wtfg3_content_init(scratch);
    assert(wtfg3_model.settings.panel_sounds && !strcmp(wtfg3_model.build, "38460"));
    assert(wtfg3_model.status.mods_loaded == -1 && wtfg3_model.status.flag[0] == 0);

    build_fake_click(FAKE_EFFECT);
    static const char *const required[] = {
        "CoreRoot_EndModal", "__vmt_DuThemedControlsLevel2Menu",
        "__vmt_DuThemedControlsIconTextMenuItem", "__vmt_DuThemedControlsRegularFocusRing",
        "__vmt_MxBindableMenuItemActionValue", "__vmt_ResourcesBitmap", "__vmt_MxBindableMenu",
        "__vmt_MxBindableMenuItem", "DuImageMoreIcon", "DuImageStatusIcon", "EwNullRef",
        "EwLoadResource", "EwCastObject", "CoreGroup_OnSetEmbedded",
        "MxMenuDefinitionItemCollection_data",
        "DuThemedControlsIconTextMenuItem_InitializeWithData",
        "MxBindableMenuItem_OnSetMxEnabled", "DuThemedControlsIconTextMenuItem_UpdateViewState",
    };
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        missing_symbol = required[i]; /* any missing symbol keeps the mod off */
        assert(!wtfg3_bind());
    }
    missing_symbol = NULL;
    fake_focus_bound = false; /* the stock focus classes are required too */
    assert(!wtfg3_bind());
    fake_focus_bound = true;
    assert(!logged_sound_ready && !logged_sound_unavailable); /* only after a full bind */
    assert(!logged_cascade_on && !logged_cascade_off);
    /* Cascade classes are optional: without one the bar is the v0.2.2 list. */
    static const char *const cascade[] = {
        "__vmt_DuThemedControlsSwitchMenuItem", "__vmt_DuThemedControlsLabelMenuItem",
        "__vmt_MxBindableSwitch", "MxBindableMenuItem_OnSetCaption",
        "MxBindableSwitch_OnSetActive", "DuThemedControlsSwitchMenuItem_UpdateViewState",
        "DuThemedControlsLabelMenuItem_UpdateViewState",
    };
    for (size_t i = 0; i < sizeof(cascade) / sizeof(cascade[0]); ++i) {
        missing_symbol = cascade[i];
        assert(wtfg3_bind() && !wtfg3_cascade);
        assert(logged_cascade_off == i + 1 && strstr(last_cascade_line, cascade[i]));
    }
    missing_symbol = NULL;
    unsigned ready0 = logged_sound_ready;
    assert(wtfg3_bind() && wtfg3_cascade && logged_cascade_on == 1);
    assert(wtfg3_key_sound_ready() && logged_sound_ready == ready0 + 1);
    for (unsigned i = 0; i < 3; ++i)
        assert(!strcmp(wtfg3_bar_icons[i], icon_names[i]));
    root_a.bounds = (struct wtfg3_rect){0, 0, 1920, 1080};
    root_b.bounds = (struct wtfg3_rect){100, 20, 540, 700};
    root_c.bounds = (struct wtfg3_rect){0, 0, 1280, 600}; /* too short for the menu */
    root_a.focus = root_b.focus = root_c.focus = 1;

    assert(!wtfg3_key(NULL, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    /* v0.3.1: only an observed open drawer vetoes a clean focus; UNKNOWN and
     * CLOSED_WAIT open (covered after the stock menu group below). */
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_OPEN, 100));
    assert(!wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_CLOSED_250, 100));
    assert(!wtfg3_key(&root_a, 205, 1, WTFG3_STOCK_CLOSED_250, 100)); /* closed: stock keys */
    assert(!wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 100));
    assert(!wtfg3_key(&root_a, 209, 1, WTFG3_STOCK_CLOSED_250, 100));
    assert(!wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 100));
    fail_new_class = &core_group_class;
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    fail_new_class = NULL;
    set_ref(&root_a, WTFG3_ROOT_MODAL, stock_entry);
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    set_ref(&root_a, WTFG3_ROOT_MODAL, NULL);
    assert(!attaches);

    /* Fail-safe: any missing stock piece detaches the group and draws nothing. */
    unsigned attempts = 0;
    static const void *const fail_classes[] = {
        &level2_menu_class, &focus_ring_class, &icon_item_class, &action_value_class,
    };
    for (size_t i = 0; i < sizeof(fail_classes) / sizeof(fail_classes[0]); ++i) {
        fail_new_class = fail_classes[i];
        assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
        check_failed_open(&root_a, &attempts);
    }
    fail_new_class = NULL;
    fail_cast_class = &level2_menu_class; /* not an MxBindableMenu */
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    check_failed_open(&root_a, &attempts);
    fail_cast_class = &icon_item_class;   /* not an MxBindableMenuItem */
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    check_failed_open(&root_a, &attempts);
    fail_cast_class = NULL;
    int *const switches[] = {&fail_bitmap, &fail_string, &fail_data};
    for (size_t i = 0; i < sizeof(switches) / sizeof(switches[0]); ++i) {
        *switches[i] = 1;
        assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
        check_failed_open(&root_a, &attempts);
        *switches[i] = 0;
    }
    assert(!wtfg3_key(&root_c, 207, 1, WTFG3_STOCK_CLOSED_250, 100)); /* root too short */
    check_failed_open(&root_c, &attempts);
    assert(attempts == 10);

    /* A clean open builds the stock bar with the first entry selected; the
     * group spans the root (room for the cascade) and starts off screen. */
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 100));
    assert(g_group->bounds.left == 1920 && g_group->bounds.right == 3840);
    assert(root_a.focus == 2 && root_a.locks == 1 && g_group->locks == 1);
    check_menu(g_group, 1920, 0);
    struct fake_view *panel = g_group;
    struct fake_view *menu = menu_of(panel);
    puts("PASS: stock native bar built in local coordinates, fail-safe on every missing piece");

    /* v0.2.2 list (cascade classes unresolved): left is swallowed, OK logs. */
    missing_symbol = "__vmt_MxBindableSwitch";
    assert(wtfg3_bind() && !wtfg3_cascade);
    missing_symbol = NULL;
    assert(wtfg3_key(&root_a, 207, 2, WTFG3_STOCK_CLOSED_250, 105));
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 111));
    wtfg3_frame(&root_a, 116);
    assert(panel->bounds.left == 1920 - 161 && dirty_area.right == 1920); /* 1920*16/190 */
    wtfg3_frame(&root_a, 300);
    assert(panel->bounds.left == 0 && panel->bounds.right == 1920);
    check_menu(panel, 1920, 0); /* content survives the slide */

    /* 5D navigation: up/down clamp at the ends, repeats and releases consumed. */
    assert(wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 301));
    check_selected(panel, 0);
    assert(wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 302));
    assert(wtfg3_key(&root_a, 205, 1, WTFG3_STOCK_CLOSED_250, 303));
    check_selected(panel, 1);
    assert(wtfg3_key(&root_a, 205, 2, WTFG3_STOCK_CLOSED_250, 304)); /* repeat: no move */
    check_selected(panel, 1);
    assert(wtfg3_key(&root_a, 205, 0, WTFG3_STOCK_CLOSED_250, 305));
    tap(&root_a, 205, 306);
    check_selected(panel, 2);
    tap(&root_a, 205, 308);
    check_selected(panel, 2);
    tap(&root_a, 206, 310);
    check_selected(panel, 1);
    /* OK only logs the selected entry. */
    tap(&root_a, 209, 312);
    assert(logged_selects[1] == 1 && !logged_selects[0] && !logged_selects[2]);
    /* Left on the bar without the cascade is swallowed; unrelated keys stay
     * with stock. */
    tap(&root_a, 207, 316);
    assert(panel->nkids == 1 && !logged_enter);
    assert(!wtfg3_key(&root_a, 210, 1, WTFG3_STOCK_CLOSED_250, 318));
    assert(!wtfg3_key(&root_a, 204, 1, WTFG3_STOCK_CLOSED_250, 318));
    check_selected(panel, 1);
    assert(attaches == attempts + 1 && menu_of(panel) == menu);
    /* EW recomputing a row's view state is undone on the next GUI pass. */
    ((struct fake_view *)menu->kids[1])->state = WTFG3_ROW_SELECTED;
    ((struct fake_view *)menu->kids[2])->state = 0;
    wtfg3_frame(&root_a, 319);
    check_selected(panel, 1);

    /* Back closes from the bar; while closing the 5D is swallowed. */
    assert(wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_CLOSED_250, 320));
    assert(wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 321));
    assert(wtfg3_key(&root_a, 209, 1, WTFG3_STOCK_CLOSED_250, 322));
    check_selected(panel, 1);
    assert(logged_selects[1] == 1);
    wtfg3_frame(&root_a, 336);
    assert(panel->bounds.left == 161 && dirty_area.left == 0 && root_a.focus == 2);
    wtfg3_frame(&root_a, 520);
    fake_gc();
    assert(!root_a.locks && !panel->in_use && root_a.focus == 1 && !fake_live());
    assert(detaches == attempts + 1);
    /* Releases of presses consumed while open never reach stock. */
    assert(wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 521));
    assert(wtfg3_key(&root_a, 209, 0, WTFG3_STOCK_CLOSED_250, 522));
    assert(wtfg3_key(&root_a, 201, 0, WTFG3_STOCK_CLOSED_250, 523));
    assert(!wtfg3_key(&root_a, 201, 0, WTFG3_STOCK_CLOSED_250, 524));
    assert(!wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 525)); /* closed: stock again */
    assert(!wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 526));

    /* Root replacement between passes detaches the whole subtree. */
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 600));
    wtfg3_frame(&root_b, 620);
    assert(root_a.focus == 1 && !root_a.locks);
    assert(root_b.focus == 1 && !root_b.locks);
    assert(wtfg3_key(&root_b, 207, 0, WTFG3_STOCK_OPEN, 621));
    assert(!wtfg3_key(&root_b, 207, 1, WTFG3_STOCK_OPEN, 622)); /* observed open drawer */
    assert(wtfg3_key(&root_b, 207, 1, WTFG3_STOCK_CLOSED_250, 890));
    wtfg3_frame(&root_b, 910);
    assert(g_group->bounds.left == 540 - 46 && g_group->bounds.top == 20); /* 440*20/190 */
    check_menu(g_group, 440, 0); /* 540-100 wide; a reopen starts at the first entry */
    assert(wtfg3_key(&root_b, 205, 1, WTFG3_STOCK_CLOSED_250, 911));
    check_selected(g_group, 1);
    /* Directional close: the 5D right (reverse of the opening left) closes it too. */
    assert(wtfg3_key(&root_b, 208, 1, WTFG3_STOCK_CLOSED_250, 912));
    wtfg3_frame(&root_b, 932);
    assert(root_b.focus == 1 && !root_b.locks);
    assert(wtfg3_key(&root_b, 207, 0, WTFG3_STOCK_CLOSED_250, 933));
    assert(wtfg3_key(&root_b, 205, 0, WTFG3_STOCK_CLOSED_250, 934));
    assert(wtfg3_key(&root_b, 208, 0, WTFG3_STOCK_CLOSED_250, 935));
    /* Closed again: the next right/centre press belongs to stock (DJI's left menu). */
    assert(!wtfg3_key(&root_b, 208, 1, WTFG3_STOCK_CLOSED_250, 936));
    assert(!wtfg3_key(&root_b, 208, 0, WTFG3_STOCK_CLOSED_250, 937));
    assert(!wtfg3_key(&root_b, 209, 1, WTFG3_STOCK_CLOSED_250, 938));
    assert(!wtfg3_key(&root_b, 209, 0, WTFG3_STOCK_CLOSED_250, 939));

    /* Teardown before the GUI frees the root releases the attached panel. */
    assert(wtfg3_key(&root_b, 207, 1, WTFG3_STOCK_CLOSED_250, 940));
    struct fake_view *last = g_group;
    wtfg3_teardown();
    fake_gc();
    assert(!root_b.locks && !last->in_use && root_b.focus == 1 && !fake_live());
    assert(!wtfg3_menu.group);

    /* Opt-in force open: same gate as the key, one shot, then Back closes. */
    unsigned a0 = attaches, d0 = detaches;
    wtfg3_force_open = true;
    wtfg3_forced = false;
    fake_stock = WTFG3_STOCK_OPEN;
    wtfg3_frame(&root_a, 1000);
    assert(attaches == a0 && !wtfg3_forced); /* an observed open drawer vetoes */
    fake_stock = WTFG3_STOCK_CLOSED_250;
    wtfg3_frame(&root_a, 1001);
    assert(attaches == a0 + 1 && wtfg3_forced && root_a.focus == 2);
    check_menu(g_group, 1920, 0);
    struct fake_view *forced = g_group;
    wtfg3_frame(&root_a, 1200); /* animate to fully open */
    assert(forced->bounds.left == 0 && forced->in_use);
    tap(&root_a, 205, 1201);
    tap(&root_a, 209, 1203);
    assert(logged_selects[1] == 2);
    assert(wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_CLOSED_250, 1205)); /* Back */
    wtfg3_frame(&root_a, 1405);
    fake_gc();
    assert(!root_a.locks && !forced->in_use && root_a.focus == 1 && detaches == d0 + 1);
    wtfg3_frame(&root_a, 1406); /* latched: does not reopen after Back */
    assert(attaches == a0 + 1 && !fake_live());
    wtfg3_force_open = false;

    /* 5 successful attachments logged; every detach (incl. 10 build failures) logged. */
    assert(attaches == 15 && detaches == 15);
    assert(logged_attaches == 5 && logged_detaches == 15 && logged_failures == 10);
    puts("PASS: v0.2.2 list fallback: 5D navigation, OK log, Back, consumed releases,"
         " root change, force-open");

    /* Stock menu open (root focus on DJI's menu layer): the left press and its
     * release go to stock, which closes its own menu; nothing is attached. */
    assert(wtfg3_bind() && wtfg3_cascade);
    a0 = attaches;
    d0 = detaches;
    unsigned refusals0 = logged_refusals;
    fake_focus = WTFG3_FOCUS_OVERLAY;
    fake_focus_offset = 0x1dfb0;
    unsigned reads0 = focus_reads;
    wtfg3_frame(&root_a, 2000); /* the pass logs the change once */
    wtfg3_frame(&root_a, 2016);
    assert(focus_reads == reads0 + 2 && logged_focus_menu == 1);
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 2020));
    assert(!wtfg3_key(&root_a, 207, 2, WTFG3_STOCK_CLOSED_250, 2021)); /* repeat: stock */
    assert(!wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 2022));
    assert(!wtfg3_key(&root_a, 205, 1, WTFG3_STOCK_CLOSED_250, 2023)); /* menu navigation */
    assert(!wtfg3_key(&root_a, 205, 0, WTFG3_STOCK_CLOSED_250, 2024));
    assert(!wtfg3_key(&root_a, 209, 1, WTFG3_STOCK_CLOSED_250, 2025));
    assert(!wtfg3_key(&root_a, 209, 0, WTFG3_STOCK_CLOSED_250, 2026));
    assert(attaches == a0 && detaches == d0 && !fake_live() && !root_a.locks);
    assert(root_a.focus == 1 && !wtfg3_ref(&root_a, WTFG3_ROOT_MODAL));
    assert(logged_menu_refusals == 1 && logged_refusals == refusals0 + 1); /* press only */
    /* Any other stock layer (drawer, dialog, hint) or no focus at all: stock too. */
    static const uintptr_t overlays[] = {0x1f4f0, 0x1f1d8, 0x201b0, 0x20600, 0};
    for (size_t i = 0; i < sizeof(overlays) / sizeof(overlays[0]); ++i) {
        fake_focus_offset = overlays[i];
        assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 2030 + i));
        assert(!wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 2030 + i));
    }
    assert(attaches == a0 && logged_refusals == refusals0 + 6);

    /* Unreadable focus (not the FPV application, layout mismatch): fail-safe,
     * the panel does not open and the key stays with stock. */
    fake_focus = WTFG3_FOCUS_UNKNOWN;
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 2040));
    assert(!wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 2041));
    assert(attaches == a0 && logged_unknown_refusals == 1);
    /* The force-open waits for a clean UI too, retried silently on each pass. */
    wtfg3_force_open = true;
    wtfg3_forced = false;
    wtfg3_frame(&root_a, 2050);
    wtfg3_frame(&root_a, 2066);
    fake_focus = WTFG3_FOCUS_OVERLAY;
    fake_focus_offset = 0x1dfb0;
    wtfg3_frame(&root_a, 2082);
    assert(attaches == a0 && !wtfg3_forced && logged_refusals == refusals0 + 7);
    /* An open drawer observed by the optional scan still vetoes a clean focus
     * (the focus normally reports it first as DuDrawerContainer). */
    fake_focus = WTFG3_FOCUS_BASE;
    fake_focus_offset = 0x5bf8;
    fake_stock = WTFG3_STOCK_OPEN;
    wtfg3_frame(&root_a, 2098);
    assert(attaches == a0 && !wtfg3_forced);
    assert(!wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_OPEN, 2099));
    assert(!wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_OPEN, 2100));
    fake_stock = WTFG3_STOCK_CLOSED_250;
    wtfg3_frame(&root_a, 2114); /* clean UI: the pending force-open now attaches */
    assert(attaches == a0 + 1 && wtfg3_forced && root_a.focus == 2);
    assert(logged_focus_clean >= 1);
    assert(wtfg3_key(&root_a, 208, 1, WTFG3_STOCK_CLOSED_250, 2120));
    wtfg3_frame(&root_a, 2400);
    assert(wtfg3_key(&root_a, 208, 0, WTFG3_STOCK_CLOSED_250, 2401));
    wtfg3_force_open = false;

    /* Clean stock UI: the left press opens the panel as before. */
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 2500));
    assert(attaches == a0 + 2 && root_a.focus == 2);
    check_menu(g_group, 1920, 0);
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 2501));
    assert(wtfg3_key(&root_a, 208, 1, WTFG3_STOCK_CLOSED_250, 2502)); /* right closes */
    wtfg3_frame(&root_a, 2800);
    assert(wtfg3_key(&root_a, 208, 0, WTFG3_STOCK_CLOSED_250, 2801));
    fake_gc();
    assert(!root_a.locks && root_a.focus == 1 && !fake_live() && detaches == d0 + 2);
    assert(logged_refusals == refusals0 + 7); /* clean opens are never refused */
    wtfg3_teardown();
    puts("PASS: stock menu/popup open leaves 207 to stock, unreadable focus fails safe,"
         " clean UI opens");

    /* v0.3.1 (CONTROL_PANEL_V031_FIX.md). Defect seen on the G3 with v0.3:
     * after a crash trace the fail-safe turned the drawer scan off, the drawer
     * state stayed UNKNOWN for the whole boot and neither 207 nor the
     * force-open ever opened. The focus is the gate now. */
    a0 = attaches;
    d0 = detaches;
    refusals0 = logged_refusals;
    unsigned unknown0 = logged_unknown_refusals;
    fake_focus = WTFG3_FOCUS_BASE;
    fake_focus_offset = 0x5bf8;
    fake_stock = WTFG3_STOCK_UNKNOWN; /* scan off, fail-safe, paused or unresolved */
    assert(!wtfg3_walks_paused());
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_UNKNOWN, 4000));
    assert(attaches == a0 + 1 && root_a.focus == 2);
    check_menu(g_group, 1920, 0);
    /* The optional scan never walks while the panel is attached (cascade
     * included, ew_panel_ew.c asks this hook before each walk). */
    assert(wtfg3_walks_paused());
    wtfg3_frame(&root_a, 4200); /* fully open */
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_UNKNOWN, 4201));
    tap(&root_a, 205, 4202);
    tap(&root_a, 207, 4204); /* enter Settings: a cascade level */
    assert(wtfg3_menu.level[1].menu && wtfg3_walks_paused());
    tap(&root_a, 208, 4206); /* back to the bar */
    assert(!wtfg3_menu.level[1].menu);
    assert(wtfg3_key(&root_a, 208, 1, WTFG3_STOCK_UNKNOWN, 4208)); /* right closes from the bar */
    wtfg3_frame(&root_a, 4300);
    assert(wtfg3_walks_paused()); /* still attached while it slides out */
    wtfg3_frame(&root_a, 4600);
    assert(!wtfg3_walks_paused());
    assert(wtfg3_key(&root_a, 208, 0, WTFG3_STOCK_UNKNOWN, 4601));
    fake_gc();
    assert(!root_a.locks && root_a.focus == 1 && !fake_live() && detaches == d0 + 1);
    /* A drawer still settling (CLOSED_WAIT) with a clean focus opens too. */
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_WAIT, 4400));
    assert(attaches == a0 + 2);
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_WAIT, 4401));
    assert(wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_CLOSED_WAIT, 4402)); /* Back */
    wtfg3_frame(&root_a, 4700);
    assert(wtfg3_key(&root_a, 201, 0, WTFG3_STOCK_CLOSED_WAIT, 4701));
    fake_gc();
    assert(!root_a.locks && !fake_live() && detaches == d0 + 2);
    /* Unreadable focus: fail-closed whatever the drawer state says. */
    fake_focus = WTFG3_FOCUS_UNKNOWN;
    static const enum wtfg3_stock_state any_stock[] = {
        WTFG3_STOCK_UNKNOWN, WTFG3_STOCK_CLOSED_WAIT, WTFG3_STOCK_CLOSED_250, WTFG3_STOCK_OPEN,
    };
    for (size_t i = 0; i < sizeof(any_stock) / sizeof(any_stock[0]); ++i) {
        assert(!wtfg3_key(&root_a, 207, 1, any_stock[i], 4800 + i));
        assert(!wtfg3_key(&root_a, 207, 0, any_stock[i], 4810 + i));
    }
    assert(attaches == a0 + 2 && logged_unknown_refusals == unknown0 + 4);
    /* The force-open with the scan off: waits for a readable clean focus,
     * then opens once. */
    wtfg3_force_open = true;
    wtfg3_forced = false;
    fake_stock = WTFG3_STOCK_UNKNOWN;
    wtfg3_frame(&root_a, 4900);
    assert(attaches == a0 + 2 && !wtfg3_forced);
    fake_focus = WTFG3_FOCUS_BASE;
    wtfg3_frame(&root_a, 4916);
    assert(attaches == a0 + 3 && wtfg3_forced && root_a.focus == 2);
    assert(wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_UNKNOWN, 4920));
    wtfg3_frame(&root_a, 5200);
    assert(wtfg3_key(&root_a, 201, 0, WTFG3_STOCK_UNKNOWN, 5201));
    fake_gc();
    wtfg3_frame(&root_a, 5216); /* latched: no reopen */
    assert(attaches == a0 + 3 && !fake_live() && detaches == d0 + 3);
    wtfg3_force_open = false;
    assert(logged_refusals == refusals0 + 4); /* only the unreadable presses */
    fake_stock = WTFG3_STOCK_CLOSED_250;
    wtfg3_teardown();
    puts("PASS: v0.3.1 open gate: scan off/fail-safe/unresolved or settling + clean focus opens,"
         " unreadable focus refuses, observed open drawer vetoes");

    /* Key sound, decoders on the real 38460 bytes: the fingerprint finds the
     * click and its effect offset 3552 (0xde0) at +0x84. */
    assert(wtfg3_a64_bl_target(0x858740, real_click[0]) == 0x611d68);
    assert(wtfg3_a64_bl_target(0x858750, real_click[4]) == 0x5f79f8);
    assert(!wtfg3_a64_bl_target(0x858744, real_click[1]));
    uintptr_t got = 0;
    assert(wtfg3_a64_plt_got(0x611d68, real_stub_has, &got) && got == 0x6cd6a10);
    assert(wtfg3_a64_plt_got(0x5f79f8, real_stub_play, &got) && got == 0x6cc9858);
    assert(!wtfg3_a64_plt_got(0x611d68, real_click, &got));
    uint32_t at = 0;
    assert(wtfg3_key_sound_scan(0x8586bc, real_read, 0x966448, 0x7caf74, &at) == 3552);
    assert(at == 0x84);
    assert(!wtfg3_key_sound_scan(0x8586bc, real_read, 0x7caf74, 0x966448, NULL)); /* swapped */
    assert(!wtfg3_key_sound_scan(0x8586bc, real_read, 0x966448, 0x7caf00, NULL)); /* other fn */
    for (real_tamper = 1; real_tamper <= 3; ++real_tamper)
        assert(!wtfg3_key_sound_scan(0x8586bc, real_read, 0x966448, 0x7caf74, NULL));
    real_tamper = 0;
    assert(!wtfg3_key_sound_scan(0, real_read, 0x966448, 0x7caf74, NULL));
    assert(!wtfg3_key_sound_scan(0x8586c0, real_read, 0x966448, 0x7caf74, NULL)); /* unmapped */

    /* Every consumed key so far came from a plain test root, never a
     * DuFPVApplication: no click, each attempt logged. */
    assert(!plays && !auto_objects && logged_sound_skipped > 0 && !logged_sound_played);
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 3000));
    assert(strstr(last_sound_line, "key sound: ew=207 edge=1 skipped (root is not"
                                   " DuFPVApplication)"));
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 3001));
    assert(wtfg3_key(&root_a, 208, 1, WTFG3_STOCK_CLOSED_250, 3002));
    wtfg3_frame(&root_a, 3300);
    assert(wtfg3_key(&root_a, 208, 0, WTFG3_STOCK_CLOSED_250, 3301));
    assert(!plays && root_a.focus == 1);

    /* FPV root with the stock effect: each consumed press or repeat clicks once
     * on root+offset, releases never do, stock-owned keys are left to stock. */
    root_a.fpv = 1;
    set_effect(&root_a, &sound_effect_class, &root_a);
    void *effect = (unsigned char *)&root_a + FAKE_EFFECT;
    unsigned skipped0 = logged_sound_skipped, a1 = attaches;
    assert(!wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 3400)); /* closed: stock clicks */
    assert(!wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 3401));
    assert(!plays && logged_sound_skipped == skipped0);
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 3402)); /* open */
    assert(attaches == a1 + 1 && plays == 1 && last_effect == effect && auto_objects == 2);
    assert(strstr(last_sound_line, "key sound: ew=207 edge=1 played (stock"
                                   " MxAudioSoundEffect_Play root+0x80)"));
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 3403));
    assert(plays == 1);
    wtfg3_frame(&root_a, 3700);
    assert(wtfg3_key(&root_a, 205, 1, WTFG3_STOCK_CLOSED_250, 3701));
    assert(plays == 2);
    assert(wtfg3_key(&root_a, 205, 2, WTFG3_STOCK_CLOSED_250, 3702)); /* repeat: as stock */
    assert(plays == 3 && strstr(last_sound_line, "ew=205 edge=2 played"));
    assert(wtfg3_key(&root_a, 205, 0, WTFG3_STOCK_CLOSED_250, 3703));
    check_selected(g_group, 1);
    /* Stock gates: a key stock does not click for stays silent with us too. */
    unsigned gate0 = logged_sound_gate;
    fake_silent_key = 206;
    assert(wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 3704));
    assert(strstr(last_sound_line, "ew=206 edge=1 skipped (stock gate: no button sound)"));
    assert(wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 3705));
    fake_silent_key = -1;
    fake_virtual_key = 205;
    assert(wtfg3_key(&root_a, 205, 1, WTFG3_STOCK_CLOSED_250, 3706));
    assert(strstr(last_sound_line, "ew=205 edge=1 skipped (stock gate: virtual key)"));
    assert(wtfg3_key(&root_a, 205, 0, WTFG3_STOCK_CLOSED_250, 3707));
    fake_virtual_key = -1;
    assert(plays == 3 && logged_sound_gate == gate0 + 2);
    check_selected(g_group, 1); /* the gates never change navigation */
    /* Layout checked by value on every use: wrong vmt or owner link, no call. */
    unsigned layout0 = logged_sound_layout;
    set_effect(&root_a, &audio_class, &root_a);
    tap(&root_a, 205, 3708);
    set_effect(&root_a, &sound_effect_class, &root_b);
    tap(&root_a, 206, 3710);
    assert(plays == 3 && logged_sound_layout == layout0 + 2);
    set_effect(&root_a, &sound_effect_class, &root_a);
    /* Entering a panel, going back, the closing press and a press swallowed
     * while closing all click. */
    tap(&root_a, 209, 3712);             /* bar row 1: enters Settings */
    assert(g_group->nkids == 2);
    tap(&root_a, 208, 3714);             /* back to the bar */
    assert(g_group->nkids == 1);
    assert(wtfg3_key(&root_a, 208, 1, WTFG3_STOCK_CLOSED_250, 3716)); /* closes */
    assert(wtfg3_key(&root_a, 206, 1, WTFG3_STOCK_CLOSED_250, 3717)); /* swallowed */
    assert(plays == 7);
    wtfg3_frame(&root_a, 4000);
    assert(root_a.focus == 1 && !root_a.locks);
    assert(wtfg3_key(&root_a, 208, 0, WTFG3_STOCK_CLOSED_250, 4001)); /* consumed releases */
    assert(wtfg3_key(&root_a, 206, 0, WTFG3_STOCK_CLOSED_250, 4002));
    assert(!wtfg3_key(&root_a, 209, 1, WTFG3_STOCK_CLOSED_250, 4003)); /* stock again */
    assert(!wtfg3_key(&root_a, 209, 0, WTFG3_STOCK_CLOSED_250, 4004));
    assert(!wtfg3_key(&root_a, 210, 1, WTFG3_STOCK_CLOSED_250, 4005));
    assert(plays == 7 && logged_sound_played == 7 && last_effect == effect);

    /* Fail-closed: any unresolved symbol or fingerprint mismatch leaves the
     * panel working as before, silent, with one "unavailable" line per bind. */
    static const char *const sound_symbols[] = {
        "EwGetAutoObject", "MxVirtualKeyboardG_IsVirtualKey",
        "DuAudioG_HasButtonPressSoundEffect", "MxAudioSoundEffect_Play",
        "__vmt_DuFPVApplication", "__vmt_MxAudioSoundEffect", "MxVirtualKeyboardg",
        "__vmt_MxVirtualKeyboardG", "DuAudiog", "__vmt_DuAudioG",
        "DuFPVApplication_DriveKeyboardHitting",
    };
    unsigned unavailable = logged_sound_unavailable;
    for (size_t i = 0; i < sizeof(sound_symbols) / sizeof(sound_symbols[0]); ++i) {
        missing_symbol = sound_symbols[i];
        assert(wtfg3_bind() && !wtfg3_key_sound_ready());
        assert(logged_sound_unavailable == ++unavailable);
    }
    missing_symbol = NULL;
    fake_mapped = false; /* stock code outside its segment */
    assert(wtfg3_bind() && !wtfg3_key_sound_ready() && logged_sound_unavailable == ++unavailable);
    fake_mapped = true;
    fake_got[1] = fake_got[2]; /* the second call goes elsewhere */
    assert(wtfg3_bind() && !wtfg3_key_sound_ready() && logged_sound_unavailable == ++unavailable);
    build_fake_click(FAKE_EFFECT);
    fake_code[FAKE_CLICK_AT + 1] = 0xD503201Fu; /* no tst after the gate */
    assert(wtfg3_bind() && !wtfg3_key_sound_ready() && logged_sound_unavailable == ++unavailable);
    build_fake_click(FAKE_EFFECT + 4); /* misaligned effect offset */
    assert(wtfg3_bind() && !wtfg3_key_sound_ready() && logged_sound_unavailable == ++unavailable);
    assert(strstr(last_sound_line, "key sound: unavailable (stock click sequence not found"));
    /* Unavailable: the panel opens, navigates and closes as before, silently. */
    a1 = attaches;
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 5000));
    assert(attaches == a1 + 1 && root_a.focus == 2);
    assert(strstr(last_sound_line, "key sound: ew=207 edge=1 skipped (unavailable)"));
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 5001));
    wtfg3_frame(&root_a, 5300);
    tap(&root_a, 205, 5301);
    check_selected(g_group, 1);
    assert(wtfg3_key(&root_a, 201, 1, WTFG3_STOCK_CLOSED_250, 5303));
    wtfg3_frame(&root_a, 5600);
    assert(wtfg3_key(&root_a, 201, 0, WTFG3_STOCK_CLOSED_250, 5601));
    fake_gc();
    assert(root_a.focus == 1 && !root_a.locks && !fake_live() && plays == 7);
    /* A clean bind restores the click. */
    build_fake_click(FAKE_EFFECT);
    ready0 = logged_sound_ready;
    assert(wtfg3_bind() && wtfg3_key_sound_ready() && logged_sound_ready == ready0 + 1);
    assert(wtfg3_key(&root_a, 207, 1, WTFG3_STOCK_CLOSED_250, 6000));
    assert(plays == 8 && last_effect == effect);
    assert(wtfg3_key(&root_a, 207, 0, WTFG3_STOCK_CLOSED_250, 6001));
    wtfg3_teardown();
    puts("PASS: key sound replays the stock click for consumed keys, stock gates and"
         " layout respected, fail-closed when unresolved");

    /* ---- Cascade with the native switch, real files in the scratch dir. ---- */
    /* A loader log for this process, and analog-source's flag already set. */
    char loader[512];
    int length = snprintf(loader, sizeof(loader),
                          "[1 +1ms] === wtfg3-mods loader start, pid %d, mode=self_lib ===\n"
                          "[1 +2ms] mctutorial-guard: fresh-allocation armed (profile=x)\n"
                          "[1 +3ms] mod loaded: analog-source v0.2.0 (mod_analog_source.so)\n"
                          "[1 +4ms] mod loaded: control-panel v0.3.1 (mod_control_panel.so)\n",
                          (int)getpid());
    write_file("loader.log", loader, (size_t)length);
    write_file("analog-source-on", "", 0);
    wtfg3_content_init(scratch);
    assert(wtfg3_model.settings.panel_sounds && wtfg3_model.status.mods_loaded == 2);
    assert(wtfg3_model.status.flag[1] == 1 && wtfg3_model.status.loaded[1] == 1);
    assert(wtfg3_model.status.flag[0] == 0 && wtfg3_model.status.loaded[0] == 0);
    assert(!strcmp(wtfg3_model.status.guard, "armed"));
    root_a.fpv = 0;
    assert(wtfg3_bind() && wtfg3_cascade);

    /* Switches before the I/O worker runs: refused, nothing changes. */
    tap(&root_a, 207, 7000);
    wtfg3_frame(&root_a, 7300);
    struct fake_view *g = g_group;
    tap(&root_a, 206, 7301);
    tap(&root_a, 206, 7303);
    tap(&root_a, 205, 7305);               /* bar row 1: Settings */
    tap(&root_a, 207, 7307);               /* left enters */
    /* one enter in the v0.3.1 gate part and one in the key sound part */
    assert(g->nkids == 2 && logged_enter == 3);
    check_level(g, 1, WTFG3_MENU_SETTINGS, 0);
    check_selected(g, 1);                  /* the bar keeps showing the path */
    tap(&root_a, 209, 7309);               /* centre on the switch */
    assert(logged_switch_refused == 1 && wtfg3_model.settings.panel_sounds);
    assert(!exists("control-panel.settings"));
    tap(&root_a, 201, 7311);               /* Back pops */
    assert(g->nkids == 1 && logged_back == 3);

    assert(wtfg3_io_start(&wtfg3_store_initial) && wtfg3_io_running());
    wtfg3_io_flush();
    wtfg3_frame(&root_a, 7320);             /* the refresh queued at attach lands */

    /* Plugins: one "<" row per known mod; analog-source's detail shows the
     * flag (desired) next to the loader's view (actual). */
    tap(&root_a, 206, 7321);               /* bar row 0: Plugins */
    tap(&root_a, 209, 7323);               /* centre enters too */
    check_level(g, 1, WTFG3_MENU_PLUGINS, 0);
    tap(&root_a, 205, 7325);
    check_level(g, 1, WTFG3_MENU_PLUGINS, 1);
    tap(&root_a, 207, 7327);               /* < analog-source */
    assert(g->nkids == 3);
    check_level(g, 2, WTFG3_MENU_PLUGIN0 + 1, 0);
    struct fake_view *detail = level_menu(g, 2), *bar = level_menu(g, 0);
    struct fake_view *start = detail->kids[1], *running = detail->kids[2];
    assert(start->ew[WTFG3_SWITCH_IN_ITEM + WTFG3_SWITCH_ACTIVE] == 1);
    assert(!strcmp(start->text, "Start at boot") && !strcmp(running->text, "Running now: yes"));
    assert(!strcmp(((struct fake_view *)detail->kids[3])->text, "Applies after reboot"));
    /* Cascade to the left: bar 1580..1805, Plugins 995..1568, detail 410..983. */
    assert(bar->bounds.left == 1580 && level_menu(g, 1)->bounds.left == 995);
    assert(detail->bounds.left == 410 && detail->bounds.right == 983);
    /* Left on a switch at the depth limit: inert. */
    unsigned enter0 = logged_enter;
    tap(&root_a, 207, 7329);
    assert(g->nkids == 3 && logged_enter == enter0);
    /* Centre toggles the flag off: the file goes, the switch follows. */
    tap(&root_a, 209, 7331);
    assert(start->ew[WTFG3_SWITCH_IN_ITEM + WTFG3_SWITCH_ACTIVE] == 0);
    wtfg3_io_flush();
    assert(!exists("analog-source-on") && logged_flag_done == 1);
    wtfg3_frame(&root_a, 7333);
    assert(wtfg3_model.status.flag[1] == 0 && wtfg3_model.status.loaded[1] == 1);
    check_level(g, 2, WTFG3_MENU_PLUGIN0 + 1, 0);
    tap(&root_a, 209, 7335);               /* and back on */
    wtfg3_io_flush();
    wtfg3_frame(&root_a, 7337);
    assert(exists("analog-source-on") && logged_flag_done == 2);
    assert(start->ew[WTFG3_SWITCH_IN_ITEM + WTFG3_SWITCH_ACTIVE] == 1);
    /* Read-only rows only log. */
    tap(&root_a, 205, 7339);
    tap(&root_a, 209, 7341);
    assert(logged_readonly == 1 && g->nkids == 3);
    check_level(g, 2, WTFG3_MENU_PLUGIN0 + 1, 1);
    /* Right pops the detail, Back pops Plugins (keeping its selection). */
    tap(&root_a, 208, 7343);
    assert(g->nkids == 2);
    check_level(g, 1, WTFG3_MENU_PLUGINS, 1);
    /* panel-keydiag: created flag, its detail warns about this panel. */
    tap(&root_a, 205, 7345);
    tap(&root_a, 205, 7347);
    tap(&root_a, 207, 7349);
    check_level(g, 2, WTFG3_MENU_PLUGIN0 + 3, 0);
    assert(!strcmp(((struct fake_view *)level_menu(g, 2)->kids[4])->text,
                   "On: hides this panel"));
    tap(&root_a, 209, 7351);
    wtfg3_io_flush();
    assert(exists("panel-keydiag-on"));
    tap(&root_a, 209, 7353);
    wtfg3_io_flush();
    assert(!exists("panel-keydiag-on"));
    tap(&root_a, 201, 7355);
    tap(&root_a, 201, 7357);
    assert(g->nkids == 1);

    /* Settings: Panel sounds off is saved (slot A, seq 1) and mutes our click. */
    root_a.fpv = 1;
    unsigned plays0 = plays;
    tap(&root_a, 205, 7359);               /* bar row 1 */
    tap(&root_a, 207, 7361);
    check_level(g, 1, WTFG3_MENU_SETTINGS, 0);
    assert(plays == plays0 + 2);
    tap(&root_a, 209, 7363);               /* -> off; this press still clicks */
    assert(plays == plays0 + 3 && !wtfg3_model.settings.panel_sounds);
    wtfg3_io_flush();
    assert(logged_saved == 1);
    unsigned char file[WTFG3_STORE_FILE];
    assert(read_file("control-panel.settings", file, sizeof(file)) == WTFG3_STORE_FILE);
    struct wtfg3_store_state st;
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0 && st.seq == 1 &&
           !st.value.panel_sounds);
    check_level(g, 1, WTFG3_MENU_SETTINGS, 0);
    unsigned muted0 = logged_muted;
    tap(&root_a, 209, 7365);               /* -> on; pressed while off: silent */
    assert(plays == plays0 + 3 && logged_muted == muted0 + 1);
    wtfg3_io_flush();
    assert(read_file("control-panel.settings", file, sizeof(file)) == WTFG3_STORE_FILE);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 1 && st.seq == 2 && st.value.panel_sounds);
    tap(&root_a, 209, 7367);               /* off again: slot A, seq 3 */
    wtfg3_io_flush();
    tap(&root_a, 201, 7369);               /* muted */
    assert(plays == plays0 + 4 && logged_muted == muted0 + 2);
    root_a.fpv = 0;

    /* Info: read-only rows from the model. */
    tap(&root_a, 205, 7371);
    tap(&root_a, 207, 7373);
    check_level(g, 1, WTFG3_MENU_INFO, 0);
    struct fake_view *info = level_menu(g, 1);
    assert(!strcmp(((struct fake_view *)info->kids[1])->text, "Panel v0.3.1"));
    assert(!strcmp(((struct fake_view *)info->kids[2])->text, "Firmware build 38460"));
    assert(!strcmp(((struct fake_view *)info->kids[3])->text, "Mods loaded: 2"));
    assert(!strcmp(((struct fake_view *)info->kids[4])->text, "McTutorial guard: armed"));
    tap(&root_a, 201, 7375);

    /* Fail-safe enter: a missing class, a switch that is not an
     * MxBindableSwitch, a stuck Active byte, a caption string: nothing is
     * left behind and the bar stays usable. */
    tap(&root_a, 206, 7377);               /* bar row 1: Settings */
    unsigned failed0 = logged_enter_failed;
    fake_gc();
    unsigned live0 = fake_live();
    int *const enter_switches[] = {&fail_switch_cast, &switch_stuck, &fail_string};
    for (size_t i = 0; i < 3; ++i) {
        *enter_switches[i] = 1;
        tap(&root_a, 207, 7379 + 2 * i);
        *enter_switches[i] = 0;
        fake_gc();
        assert(g->nkids == 1 && fake_live() == live0);
    }
    fail_new_class = &switch_item_class;
    tap(&root_a, 207, 7385);
    fail_new_class = &level2_menu_class;
    tap(&root_a, 207, 7387);
    fail_new_class = &focus_ring_class;
    tap(&root_a, 207, 7389);
    fail_new_class = NULL;
    fake_gc();
    assert(g->nkids == 1 && fake_live() == live0 && logged_enter_failed == failed0 + 6);
    tap(&root_a, 207, 7391);               /* and a clean enter still works */
    check_level(g, 1, WTFG3_MENU_SETTINGS, 0);
    /* Rows of an unexpected natural size are clamped; a bogus one uses the default. */
    tap(&root_a, 201, 7393);
    natural_w = 5000;
    natural_h = 10;
    tap(&root_a, 207, 7395);
    assert(level_menu(g, 1)->bounds.right - level_menu(g, 1)->bounds.left == 640 + 13);
    tap(&root_a, 201, 7397);
    natural_w = 0;
    natural_h = 0;
    tap(&root_a, 207, 7399);
    assert(level_menu(g, 1)->bounds.right - level_menu(g, 1)->bounds.left == 520 + 13);
    assert(level_menu(g, 1)->bounds.bottom == 90 + 44 + 96);
    tap(&root_a, 201, 7401);
    natural_w = FAKE_ROW_W;
    natural_h = FAKE_ROW_H;
    tap(&root_a, 208, 7403);               /* bar: close */
    wtfg3_frame(&root_a, 7700);
    fake_gc();
    assert(!root_a.locks && root_a.focus == 1 && !fake_live());

    /* No room on the left (narrow root): the enter fails, nothing leaks. */
    assert(wtfg3_key(&root_b, 207, 1, WTFG3_STOCK_CLOSED_250, 8000));
    assert(wtfg3_key(&root_b, 207, 0, WTFG3_STOCK_CLOSED_250, 8001));
    wtfg3_frame(&root_b, 8300);
    failed0 = logged_enter_failed;
    tap(&root_b, 207, 8301);
    assert(g_group->nkids == 1 && logged_enter_failed == failed0 + 1);
    assert(strstr(last_fail_line, "no room on the left"));
    tap(&root_b, 208, 8303);
    wtfg3_frame(&root_b, 8600);
    fake_gc();
    assert(!root_b.locks && root_b.focus == 1 && !fake_live());
    puts("PASS: cascade: bar -> panel -> detail to the left, native switch rows,"
         " flags and Panel sounds persisted off the GUI thread, fail-safe enter");

    /* Persistence: a new session reads the last saved value (sounds off). */
    wtfg3_io_stop();
    wtfg3_content_init(scratch);
    assert(!wtfg3_model.settings.panel_sounds && wtfg3_store_initial.seq == 3 &&
           wtfg3_store_initial.slot == 0);
    /* A corrupt file falls back to the defaults. */
    memset(file, 0x5A, sizeof(file));
    write_file("control-panel.settings", file, sizeof(file));
    wtfg3_content_init(scratch);
    assert(wtfg3_model.settings.panel_sounds && wtfg3_store_initial.slot == -1);
    /* The next save after the defaults writes slot A with seq 1. */
    assert(wtfg3_io_start(&wtfg3_store_initial));
    struct wtfg3_settings off = {.panel_sounds = false};
    wtfg3_io_save(&off);
    wtfg3_io_flush();
    assert(read_file("control-panel.settings", file, sizeof(file)) == WTFG3_STORE_FILE);
    assert(wtfg3_store_pick(file, sizeof(file), &st) == 0 && st.seq == 1);
    /* A flag wish is applied off the caller's thread and published once. */
    unsigned generation = 0;
    struct wtfg3_status status;
    wtfg3_io_flag(0, true);
    wtfg3_io_flush();
    assert(wtfg3_io_poll(&status, &generation) && status.flag[0] == 1 && exists("analog-compositor-on"));
    assert(!wtfg3_io_poll(&status, &generation));
    wtfg3_io_stop();
    puts("PASS: settings survive a restart, corrupt file -> defaults, flag wish published once");

    /* Clean up the scratch dir. */
    static const char *const files[] = {
        "control-panel.settings", "store-test.settings", "loader.log", "analog-source-on",
        "analog-compositor-on",
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        char path[128];
        scratch_path(path, sizeof(path), files[i]);
        (void)unlink(path);
    }
    assert(rmdir(scratch) == 0);
    return 0;
}
