/*
 * Host test for mod_menu_inject (x86-64, no device).
 *
 * Exercises the build gate, the G3 identity checks, the data-source wrapper,
 * item construction (N3 legacy and G3 strict) and the Reload hook with fake
 * EW objects. The real EW/vtable patch is build-gated and needs the device:
 * a passing host test is not hardware proof.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>

#include "../../api.h"

/* Test hooks exported by menu_inject.c under -DWTFG3_MENU_TEST. */
typedef int (*fn_size)(void *);
typedef void *(*fn_at)(void *, int);
typedef void *(*fn_newstr)(const char *);
typedef void *(*fn_newobj)(const void *, void *);
typedef void (*fn_voidp)(void *);
typedef int (*fn_setnoi)(void *, int);
void wtfg3_menu_test_reset(void);
int  wtfg3_menu_test_ntargets(void);
const char *wtfg3_menu_test_select(const char *buildprop);
int  wtfg3_menu_test_use_target(const char *buildprop);
int  wtfg3_menu_test_strict(void);
void *wtfg3_menu_test_legacy_ds_vmt(void);
void *wtfg3_menu_test_action_id(void);
void wtfg3_menu_test_set_classes(void *item_vmt, void *action_vmt);
int  wtfg3_menu_test_wrap(void *ds);
int  wtfg3_menu_test_prepare(void *ds);
int  wtfg3_menu_test_wrap_size(void *ds);
void *wtfg3_menu_test_wrap_at(void *ds, int i);
void *wtfg3_menu_test_item(void);
void *wtfg3_menu_test_action(void);
void *wtfg3_menu_test_action_fn(void);
void wtfg3_menu_test_set_newstr(fn_newstr f);
void wtfg3_menu_test_set_reload(fn_voidp reload, fn_setnoi setnoi);
void wtfg3_menu_test_configure_1600(void **main, void **ds, void **provider,
                                  fn_newobj new_object, void *(*share_string)(void *));
void wtfg3_menu_test_set_gui_ready_1600(int ready);
void wtfg3_menu_test_set_outline_1600(void **icon_item_cls, int enable);
void wtfg3_menu_test_hook_reload(void *self);
int  wtfg3_menu_test_is_a(const void *obj, const void *cls);
int  wtfg3_menu_test_check(void *reload, void *dismiss, void *post, void *vmain,
                          void *vitem, void *vact, const unsigned char *id,
                          unsigned long *bias);
unsigned long wtfg3_menu_test_target_va(int which);
const unsigned char *wtfg3_menu_test_target_build_id(void);
int  wtfg3_menu_test_check_slots(void *reload, void *dismiss, void *post, void *vmain);
const char *wtfg3_menu_test_next_cmd(int *idx);

#define SLOT_RELOAD 55
#define SLOT_DISMISS 57
#define SLOT_POST 60
#define DS_SIZE 11
#define DS_AT   12
#define DS_OFFSET 584
#define PROVIDER_OFFSET 592

static const char N3_PROP[] =
    "ro.build.id=PD1A\nro.build.version.incremental=29024\n";
static const char G3_1400_PROP[] =
    "ro.build.display.id=e3t_zv902-userdebug 9 PD1A.180720.031 32055 test-keys\n"
    "ro.build.version.incremental=32055\n"
    "ro.product.name=e3t_zv902\nro.product.device=e3t_zv902\n";
static const char G3_1600_PROP[] =
    "ro.build.version.incremental=38460\r\n"
    "ro.product.device=e3t_zv902\r\n";

/* ---- fake EW class tables and objects --------------------------------- */

/* Class table layout used by the mod: [2] = ancestor. */
static void *xobject_vmt[16];
static void *item_vmt[16];      /* MxBindableMenuItemData        */
static void *item_sub_vmt[16];  /* a subclass of it              */
static void *action_vmt[16];    /* MxBindableMenuItemActionValue */
static void *other_value_vmt[16];

struct fake_obj { void **vmt; unsigned long f[31]; };

static struct fake_obj rows[4];
static struct fake_obj values[4];

static int orig_size_calls;
static int fake_size(void *d) { (void)d; orig_size_calls++; return 4; }
static void *fake_at(void *d, int i)
{
    (void)d;
    return (i >= 0 && i < 4) ? (void *)&rows[i] : 0;
}
static int fake_size2(void *d) { (void)d; return 2; }
static void *fake_at2(void *d, int i) { (void)d; return i == 0 ? (void *)&rows[1] : 0; }

static void *ds_vmt[32];
static void *ds2_vmt[32];
struct fake_ds { void **vmt; };

static void *fake_str(const char *s) { return (void *)s; }

static void init_objects(void)
{
    memset(rows, 0, sizeof rows);
    memset(values, 0, sizeof values);
    item_vmt[2] = xobject_vmt;
    item_sub_vmt[2] = item_vmt;
    action_vmt[2] = xobject_vmt;
    other_value_vmt[2] = xobject_vmt;
    for (int i = 0; i < 4; i++) {
        rows[i].vmt = item_vmt;
        rows[i].f[3] = 0x1000 + i;              /* +32 value (set below) */
        rows[i].f[4] = 0x1234;                  /* +40 icon              */
        rows[i].f[15] = 0xaaaa;                 /* +128 title            */
        rows[i].f[16] = 0xbbbb;                 /* +136 subtitle         */
        rows[i].f[17] = 7;                      /* +144 type             */
        values[i].vmt = other_value_vmt;
        values[i].f[3] = 0x5555;                /* +32 slot object       */
        values[i].f[4] = 0x6666;                /* +40 slot method       */
        rows[i].f[3] = (unsigned long)&values[i];
    }
    /* Row 2 is the first action row, and a subclass of the item class. */
    rows[2].vmt = item_sub_vmt;
    values[2].vmt = action_vmt;
    memset(ds_vmt, 0, sizeof ds_vmt);
    ds_vmt[2] = xobject_vmt;
    ds_vmt[DS_SIZE] = (void *)fake_size;
    ds_vmt[DS_AT] = (void *)fake_at;
    memset(ds2_vmt, 0, sizeof ds2_vmt);
    ds2_vmt[2] = xobject_vmt;
    ds2_vmt[DS_SIZE] = (void *)fake_size2;
    ds2_vmt[DS_AT] = (void *)fake_at2;
}

/* ---- fake menu for the Reload hook ------------------------------------ */

static int stock_reload_calls, setnoi_calls, post_calls;
static void fake_post(void *self) { (void)self; post_calls++; }
static void fake_stock_reload(void *self)
{
    /* Like MxBindableAbstractMenu_Reload: Size/At loop through the data
     * source's vtable, then tail-call slot 60. */
    void *ds = *(void **)((char *)self + DS_OFFSET);
    void **v = *(void ***)ds;
    int n = ((fn_size)v[DS_SIZE])(ds);
    for (int i = 0; i < n; i++) assert(((fn_at)v[DS_AT])(ds, i) != 0);
    stock_reload_calls++;
    (*(void ***)self)[SLOT_POST] == (void *)fake_post ? fake_post(self) : (void)0;
}
static int fake_setnoi(void *self, int n) { (void)self; (void)n; setnoi_calls++; return 0; }

static void *menu_vmt[64];
static unsigned char menu_obj[1024] __attribute__((aligned(8)));

static void test_gate(void)
{
    assert(wtfg3_menu_test_ntargets() == 3);
    assert(strcmp(wtfg3_menu_test_select(N3_PROP), "N3 01.00.0900") == 0);
    /* N3 keeps the upstream gate: a substring search of build.prop. */
    assert(strcmp(wtfg3_menu_test_select("ro.build.version.incremental=290241\n"),
                  "N3 01.00.0900") == 0);
    assert(strcmp(wtfg3_menu_test_select(G3_1400_PROP), "G3 01.00.1400") == 0);
    assert(strcmp(wtfg3_menu_test_select(G3_1600_PROP), "G3 01.00.1600") == 0);
    /* Fail closed: unknown build, prefix collision, wrong/missing device. */
    assert(!wtfg3_menu_test_select("ro.build.version.incremental=12345\n"));
    assert(!wtfg3_menu_test_select("ro.build.version.incremental=320551\n"
                                  "ro.product.device=e3t_zv902\n"));
    assert(!wtfg3_menu_test_select("ro.build.version.incremental=3205\n"
                                  "ro.product.device=e3t_zv902\n"));
    assert(!wtfg3_menu_test_select("ro.build.version.incremental=38460\n"
                                  "ro.product.device=e3t_zv300\n"));
    assert(!wtfg3_menu_test_select("ro.build.version.incremental=38460\n"));
    assert(!wtfg3_menu_test_select("x.ro.build.version.incremental=38460\n"
                                  "ro.product.device=e3t_zv902\n"));
    assert(!wtfg3_menu_test_select(""));
}

static void test_identity(const char *prop)
{
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(prop));
    const unsigned long bias = 0x7000000000UL;
    void *p[6];
    for (int i = 0; i < 6; i++) p[i] = (void *)(bias + wtfg3_menu_test_target_va(i));
    unsigned char id[16];
    memcpy(id, wtfg3_menu_test_target_build_id(), 16);
    unsigned long got = 0;
    assert(wtfg3_menu_test_check(p[0], p[1], p[2], p[3], p[4], p[5], id, &got) == 1);
    assert(got == bias);
    /* One symbol off by 8 bytes -> mismatch. */
    assert(wtfg3_menu_test_check(p[0], p[1], p[2], (char *)p[3] + 8, p[4], p[5],
                                id, &got) == 0);
    /* Wrong build id -> mismatch. */
    id[15] ^= 1;
    assert(wtfg3_menu_test_check(p[0], p[1], p[2], p[3], p[4], p[5], id, &got) == -1);

    /* Slot check against a fake class table. */
    void *vm[64] = {0};
    vm[SLOT_RELOAD] = p[0]; vm[SLOT_DISMISS] = p[1]; vm[SLOT_POST] = p[2];
    assert(wtfg3_menu_test_check_slots(p[0], p[1], p[2], vm));
    vm[SLOT_RELOAD] = (void *)0x1;   /* already patched by someone else */
    assert(!wtfg3_menu_test_check_slots(p[0], p[1], p[2], vm));
}

/* N3 0900 must behave exactly like upstream c140dbf. */
static void test_n3_legacy(void)
{
    init_objects();
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(N3_PROP));
    assert(!wtfg3_menu_test_strict());
    wtfg3_menu_test_set_newstr(fake_str);
    struct fake_ds ds = { ds_vmt };
    assert(wtfg3_menu_test_wrap(&ds));
    /* One shared static vtable copy; header copied verbatim. */
    assert(ds.vmt == (void **)wtfg3_menu_test_legacy_ds_vmt());
    assert(ds.vmt[DS_SIZE] != (void *)fake_size);
    assert(ds.vmt[2] == xobject_vmt);

    /* Upstream row counting: +1 as soon as the data source is wrapped, and
     * index 0 falls back to the first stock row until the item is ready. */
    assert(wtfg3_menu_test_wrap_size(&ds) == 5);
    assert(wtfg3_menu_test_wrap_at(&ds, 0) == &rows[0]);
    assert(wtfg3_menu_test_wrap_at(&ds, 1) == &rows[0]);

    assert(wtfg3_menu_test_prepare(&ds) == 1);
    unsigned char *item = wtfg3_menu_test_item();
    unsigned long *d = (unsigned long *)item;
    /* Template = row 0 (no type check), 256-byte row clone. */
    assert(d[0] == (unsigned long)item_vmt);
    assert(memcmp(item + 8 * 18, (unsigned char *)&rows[0] + 8 * 18,
                  256 - 8 * 18) == 0);
    assert(strcmp((const char *)d[16], "WTFG3") == 0);
    assert(strcmp((const char *)d[17], "Mods") == 0);
    assert(d[5] == 0x1234);
    /* 64-byte action clone; slot object = the private int, method = ours. */
    unsigned long *a = (unsigned long *)d[4];
    assert(a == wtfg3_menu_test_action());
    assert(a[0] == (unsigned long)other_value_vmt);
    assert(memcmp((unsigned char *)a + 48, (unsigned char *)&values[0] + 48, 16) == 0);
    assert(a[4] == (unsigned long)wtfg3_menu_test_action_id());
    assert(a[5] == (unsigned long)wtfg3_menu_test_action_fn());

    assert(wtfg3_menu_test_wrap_size(&ds) == 5);
    assert(wtfg3_menu_test_wrap_at(&ds, 0) == item);
    assert(wtfg3_menu_test_wrap_at(&ds, 1) == &rows[0]);
    assert(wtfg3_menu_test_wrap_at(&ds, 4) == &rows[3]);

    /* Upstream: a second data source re-fills the same shared copy, so both
     * objects now point at one table holding the second class's methods. */
    struct fake_ds ds2 = { ds2_vmt };
    assert(wtfg3_menu_test_wrap(&ds2));
    assert(ds2.vmt == ds.vmt);
    assert(wtfg3_menu_test_wrap_size(&ds2) == 3);
}

static void test_g3_strict(const char *prop)
{
    init_objects();
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(prop));
    wtfg3_menu_test_set_newstr(fake_str);
    struct fake_ds ds = { ds_vmt };

    /* EW is-a walk. */
    assert(wtfg3_menu_test_is_a(&rows[2], item_vmt));
    assert(!wtfg3_menu_test_is_a(&values[0], action_vmt));
    assert(!wtfg3_menu_test_is_a(0, item_vmt));

    /* No item/action classes resolved -> no template, no row. */
    assert(wtfg3_menu_test_wrap(&ds));
    assert(wtfg3_menu_test_prepare(&ds) == 0);
    assert(wtfg3_menu_test_wrap_size(&ds) == 4);

    wtfg3_menu_test_set_classes(item_vmt, action_vmt);
    /* The copy is a subclass of the real data-source class. */
    assert(ds.vmt[2] == (void *)ds_vmt);
    assert(wtfg3_menu_test_is_a(&ds, ds_vmt));
    assert(wtfg3_menu_test_is_a(&ds, xobject_vmt));

    assert(wtfg3_menu_test_prepare(&ds) == 1);
    unsigned char *item = wtfg3_menu_test_item();
    unsigned long *d = (unsigned long *)item;
    assert(d[0] == (unsigned long)item_sub_vmt);   /* template = row 2 */
    assert(d[18] == 7);                            /* +144 type copied */
    /* Exactly 152 bytes cloned; the rest of the buffer stays zero. */
    for (int i = 152; i < 256; i++) assert(item[i] == 0);
    unsigned long *a = (unsigned long *)d[4];
    assert(a[0] == (unsigned long)action_vmt);
    assert(a[4] == (unsigned long)item);           /* slot object = row clone */
    assert(a[5] == (unsigned long)wtfg3_menu_test_action_fn());
    unsigned char *ab = (unsigned char *)a;
    for (int i = 48; i < 64; i++) assert(ab[i] == 0);
    assert(strcmp((const char *)d[16], "WTFG3") == 0);

    assert(wtfg3_menu_test_wrap_size(&ds) == 5);
    assert(wtfg3_menu_test_wrap_at(&ds, 0) == item);
    assert(wtfg3_menu_test_wrap_at(&ds, 3) == &rows[2]);

    /* Second data source of another class: own vtable copy; the first one
     * keeps calling its own original methods. */
    struct fake_ds ds2 = { ds2_vmt };
    assert(wtfg3_menu_test_wrap(&ds2));
    assert(ds2.vmt != ds.vmt);
    assert(wtfg3_menu_test_wrap_size(&ds) == 4);    /* row now on ds2 only */
    orig_size_calls = 0;
    assert(wtfg3_menu_test_wrap_size(&ds) == 4 && orig_size_calls == 1);
    assert(wtfg3_menu_test_prepare(&ds2) == 0);     /* ds2 has no action row */
    assert(wtfg3_menu_test_wrap_size(&ds2) == 2);
}

static void test_reload_hook(const char *prop, int strict)
{
    init_objects();
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(prop));
    wtfg3_menu_test_set_newstr(fake_str);
    wtfg3_menu_test_set_classes(item_vmt, action_vmt);
    struct fake_ds ds = { ds_vmt };
    memset(menu_obj, 0, sizeof menu_obj);
    memset(menu_vmt, 0, sizeof menu_vmt);
    menu_vmt[SLOT_POST] = (void *)fake_post;
    *(void ***)menu_obj = menu_vmt;
    *(void **)(menu_obj + DS_OFFSET) = &ds;
    stock_reload_calls = setnoi_calls = post_calls = 0;
    wtfg3_menu_test_set_reload(fake_stock_reload, fake_setnoi);

    wtfg3_menu_test_hook_reload(menu_obj);
    assert(stock_reload_calls == 1);
    assert(wtfg3_menu_test_wrap_size(&ds) == 5);
    if (strict) {
        assert(wtfg3_menu_test_strict());
        /* G3: never CoreVerticalList_OnSetNoOfItems, no extra Postreload. */
        assert(setnoi_calls == 0);
        assert(post_calls == 1);
    } else {
        /* N3 (upstream): set_noi(menu, 0) + one extra Postreload. */
        assert(setnoi_calls == 1);
        assert(post_calls == 2);
    }
}

static void *fw1600_ds_vmt[16];
static void *fw1600_provider_vmt[12];
static void *fw1600_icon_view_vmt[12];
static unsigned long fw1600_row[19], fw1600_action[6];
static int fw1600_inject, fw1600_allocations, fw1600_supplied;
static unsigned long fw1600_expect_icon;
static int fw1600_trigger_reentrant, fw1600_reentrant_calls;

static void *fake_new_object(const void *cls, void *arg)
{
    assert(!arg);
    assert(cls == item_vmt || cls == action_vmt);
    unsigned long *obj = cls == item_vmt ? fw1600_row : fw1600_action;
    memset(obj, 0, cls == item_vmt ? sizeof fw1600_row : sizeof fw1600_action);
    obj[0] = (unsigned long)cls;
    obj[3] = (unsigned long)cls;    /* Runtime-initialized class information. */
    fw1600_allocations++;
    return obj;
}

static void *fake_share_string(void *s) { return s; }
static void *fake_no_string(const char *s) { (void)s; return 0; }

static void fake_reload_1600(void *self)
{
    struct fake_ds *ds = *(void **)((char *)self + DS_OFFSET);
    if (fw1600_trigger_reentrant) {
        /* Nested Reload must see only stock rows (4, not 5) and must NOT
         * disturb the outer wrapper. */
        fw1600_trigger_reentrant = 0;
        int saved_inject = fw1600_inject;
        fw1600_inject = 0;
        wtfg3_menu_test_hook_reload(self);
        fw1600_reentrant_calls++;
        fw1600_inject = saved_inject;
    }
    if (ds) {
        void **v = ds->vmt;
        if (fw1600_inject) assert(v != fw1600_ds_vmt);
        assert(((fn_size)v[DS_SIZE])(ds) == 4 + fw1600_inject);
        if (fw1600_inject) {
            const unsigned long *row = ((fn_at)v[DS_AT])(ds, 0);
            assert(row == fw1600_row);
            assert(row[3] == (unsigned long)item_vmt);
            assert(row[4] == (unsigned long)fw1600_action);
            assert(row[5] == fw1600_expect_icon && row[6] == 0);
            assert(*(const uint32_t *)((const char *)row + 144) == 1U);
            assert(strcmp((const char *)row[16], "WTFG3") == 0);
            assert(strcmp((const char *)row[17], "Mods") == 0);
            assert(fw1600_action[3] == (unsigned long)action_vmt);
            assert(fw1600_action[4] == (unsigned long)self && fw1600_action[5]);
            fw1600_supplied++;
        }
        for (int i = 0; i < 4; ++i)
            assert(((fn_at)v[DS_AT])(ds, i + fw1600_inject) == &rows[i]);
    }
    stock_reload_calls++;
    fake_post(self);
}

static unsigned char fw1600_full_menu[5584] __attribute__((aligned(8)));
static unsigned char fw1600_view0[2400] __attribute__((aligned(8)));
static unsigned char fw1600_view1[2400] __attribute__((aligned(8)));
static unsigned char fw1600_tail_view[128] __attribute__((aligned(8)));

static void test_reload_1600(void)
{
    init_objects();
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(G3_1600_PROP));
    wtfg3_menu_test_set_classes(item_vmt, action_vmt);
    wtfg3_menu_test_set_newstr(fake_str);
    wtfg3_menu_test_set_reload(fake_reload_1600, fake_setnoi);
    fw1600_ds_vmt[DS_SIZE] = (void *)fake_size;
    fw1600_ds_vmt[DS_AT] = (void *)fake_at;
    wtfg3_menu_test_configure_1600(menu_vmt, fw1600_ds_vmt, fw1600_provider_vmt,
                                  fake_new_object, fake_share_string);
    struct fake_ds ds = { fw1600_ds_vmt }, provider = { fw1600_provider_vmt };
    *(void ***)menu_obj = menu_vmt;
    *(void **)(menu_obj + PROVIDER_OFFSET) = &provider;
    stock_reload_calls = setnoi_calls = post_calls = 0;
    fw1600_allocations = fw1600_supplied = fw1600_inject = 0;
    fw1600_trigger_reentrant = fw1600_reentrant_calls = 0;
    fw1600_expect_icon = 0x1234;
    values[2].vmt = other_value_vmt;    /* No stock action template. */

    /* EW GUI not ready -> fail closed (stock only) WITHOUT permanently disabling. */
    *(void **)(menu_obj + DS_OFFSET) = &ds;
    wtfg3_menu_test_set_gui_ready_1600(0);
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(ds.vmt == fw1600_ds_vmt && fw1600_allocations == 0 && fw1600_supplied == 0);
    assert(stock_reload_calls == 1);

    /* Once EW GUI becomes ready, Reload injects normally with borrowed icon + Type=1. */
    wtfg3_menu_test_set_gui_ready_1600(1);
    *(void **)(menu_obj + DS_OFFSET) = 0;
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(fw1600_allocations == 0);

    *(void **)(menu_obj + DS_OFFSET) = &ds;
    fw1600_inject = 1;
    for (int i = 0; i < 2; ++i) {
        wtfg3_menu_test_hook_reload(menu_obj);
        assert(ds.vmt == fw1600_ds_vmt);
    }
    assert(fw1600_supplied == 2 && fw1600_allocations == 4);

    /* Reentrant nested Reload sees stock-only rows; outer Reload still restores ds. */
    fw1600_trigger_reentrant = 1;
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(fw1600_reentrant_calls == 1 && fw1600_supplied == 3 && ds.vmt == fw1600_ds_vmt);

    /* Fallback when no stock row has an icon (fail-open to icon=0, Type=1). */
    for (int i = 0; i < 4; ++i) rows[i].f[4] = 0;
    fw1600_expect_icon = 0;
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(fw1600_supplied == 4 && ds.vmt == fw1600_ds_vmt);

    /* Post-Reload CoreOutline diagnostic walk on a full-size MainMenu mock. */
    memset(fw1600_full_menu, 0, sizeof fw1600_full_menu);
    memset(fw1600_view0, 0, sizeof fw1600_view0);
    memset(fw1600_view1, 0, sizeof fw1600_view1);
    memset(fw1600_tail_view, 0, sizeof fw1600_tail_view);
    *(void ***)fw1600_full_menu = menu_vmt;
    *(void **)(fw1600_full_menu + DS_OFFSET) = &ds;
    *(void **)(fw1600_full_menu + PROVIDER_OFFSET) = &provider;
    *(void **)(fw1600_full_menu + 152) = fw1600_view0;          /* Focus */
    *(int *)(fw1600_full_menu + 5496) = -1;                     /* defaultFocusIndex */
    *(void **)(fw1600_full_menu + 2800) = fw1600_view0;         /* CoreOutline.next */
    *(void ***)fw1600_view0 = fw1600_icon_view_vmt;
    *(void **)(fw1600_view0 + 32) = fw1600_view1;               /* next */
    *(uint32_t *)(fw1600_view0 + 64) = 0x411U;                  /* Visible|Enabled|Embedded */
    *(void **)(fw1600_view0 + 2232) = (void *)"WTFG3";           /* Caption */
    *(void **)(fw1600_view0 + 2360) = (void *)0x1234UL;         /* ViewsImage.Bitmap */
    *(void ***)fw1600_view1 = fw1600_icon_view_vmt;
    *(void **)(fw1600_view1 + 32) = fw1600_tail_view;
    *(uint32_t *)(fw1600_view1 + 64) = 0x411U;
    *(uint32_t *)(fw1600_tail_view + 64) = 0x200U;              /* CoreOutline boundary */
    wtfg3_menu_test_set_outline_1600(fw1600_icon_view_vmt, 1);
    wtfg3_menu_test_hook_reload(fw1600_full_menu);
    assert(fw1600_supplied == 5 && ds.vmt == fw1600_ds_vmt);
    wtfg3_menu_test_set_outline_1600(0, 0);

    /* A string failure leaves the data source stock and disables retries. */
    fw1600_inject = 0;
    wtfg3_menu_test_set_newstr(fake_no_string);
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(ds.vmt == fw1600_ds_vmt && fw1600_allocations == 12);
    wtfg3_menu_test_set_newstr(fake_str);
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(ds.vmt == fw1600_ds_vmt && fw1600_allocations == 12);

    /* A provider mismatch disables the mod before allocating or wrapping. */
    wtfg3_menu_test_reset();
    assert(wtfg3_menu_test_use_target(G3_1600_PROP));
    wtfg3_menu_test_set_classes(item_vmt, action_vmt);
    wtfg3_menu_test_set_newstr(fake_str);
    wtfg3_menu_test_set_reload(fake_reload_1600, fake_setnoi);
    wtfg3_menu_test_configure_1600(menu_vmt, fw1600_ds_vmt, fw1600_provider_vmt,
                                  fake_new_object, fake_share_string);
    *(void **)(menu_obj + PROVIDER_OFFSET) = 0;
    wtfg3_menu_test_hook_reload(menu_obj);
    *(void **)(menu_obj + PROVIDER_OFFSET) = &provider;
    wtfg3_menu_test_hook_reload(menu_obj);
    assert(ds.vmt == fw1600_ds_vmt && fw1600_allocations == 12);
    assert(stock_reload_calls == 12 && post_calls == 12 && setnoi_calls == 0);
}

int main(void)
{
    test_gate();
    test_identity(G3_1400_PROP);
    test_identity(G3_1600_PROP);
    test_n3_legacy();
    test_g3_strict(G3_1400_PROP);
    test_reload_hook(N3_PROP, 0);
    test_reload_hook(G3_1400_PROP, 1);
    test_reload_1600();

    int ci = 0;
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "analog") == 0);
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "open") == 0);
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "capture") == 0);
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "status") == 0);
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "close") == 0);
    assert(strcmp(wtfg3_menu_test_next_cmd(&ci), "analog") == 0);

    printf("test_menu_inject: OK (gate, G3 identity, N3 legacy, G3 1400, fw1600 scoped Reload, command cycle)\n");
    return 0;
}
