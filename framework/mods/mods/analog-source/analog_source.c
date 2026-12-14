#define _GNU_SOURCE
#include "api.h"
#include "analog_source_contract.h"
#include "analog_source_ipc.h"

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/system_properties.h>

#if !defined(WTFG3_LOADER) || !defined(__ANDROID__) || !defined(__aarch64__)
#error This module requires the WTFG3 loader and Android AArch64.
#endif

#define WTFG3_FLAG "/data/local/tmp/wtfg3/analog-source-on"
#define WTFG3_LOG "/data/local/tmp/wtfg3/analog-source.log"
#define WTFG3_GLS "libew_gls.so"
#define WTFG3_EW "libewrte_gfx_soft.11.00.so"

enum {
    WTFG3_TYPE_GROUP = 22, WTFG3_TYPE_CARD = 23,
    WTFG3_ITEM_VALUE = 32, WTFG3_ITEM_TYPE = 144,
    WTFG3_RADIO_SOURCE = 32, WTFG3_RADIO_REF = 40,
    WTFG3_PENDING = 0x234, WTFG3_COUNT = 0x26c, WTFG3_UPDATING = 0x271,
    WTFG3_MENU_OWNER = 32, WTFG3_MAX_CONTEXTS = 8
};

typedef int (*wtfg3_get_int)(void *);
typedef void (*wtfg3_set_int)(void *, int);
typedef void (*wtfg3_slot_fn)(void *, void *);
typedef void *(*wtfg3_at_fn)(void *, int);

struct wtfg3_ref { void *object; wtfg3_get_int get; wtfg3_set_int set; };
struct wtfg3_slot { void *object; wtfg3_slot_fn method; };

_Static_assert(sizeof(struct wtfg3_ref) == 24, "EW XRef ABI");
_Static_assert(sizeof(struct wtfg3_slot) == 16, "EW XSlot ABI");

static struct {
    void (*done)(void *);
    wtfg3_get_int size;
    wtfg3_at_fn at;
    wtfg3_at_fn group_at;
    wtfg3_get_int get_index;
    wtfg3_set_int set_index;
    wtfg3_slot_fn commit;
    wtfg3_get_int get_button;
    void *(*card_data)(void *, void *, int, uintptr_t, const struct wtfg3_ref *,
                       const struct wtfg3_ref *, void *);
    void (*set_bitmap)(void *, void *);
    void (*message_box)(void *, const void *, void *, void *, void *, void *,
                        void *, void *, struct wtfg3_slot, struct wtfg3_slot,
                        int, int, int, void *);
    void *(*new_object)(const void *, unsigned long);
    void *(*new_string)(const char *);
    void *(*load_resource)(const void *, const void *);
    void *(*get_auto)(const void *, const void *);
    void *(*cast_object)(void *, const void *);
    void (*lock)(void *);
    void (*unlock)(void *);
    const void *inner_class;
    const void *outer_class;
    const void *model_class;
    const void *item_class;
    const void *radio_class;
    const void *image_class;
    const void *bitmap_class;
    const void *bitmap_resource;
    const struct wtfg3_ref *null_ref;
    const void *message_class;
    const void *message_base;
    const void *message_common_class;
    const void *message_common_desc;
    const void *controller_class;
    const void *controller_desc;
} wtfg3_ew;

static atomic_bool wtfg3_prepared;
static atomic_bool wtfg3_ready;
static atomic_int wtfg3_gui_tid;
static atomic_int wtfg3_menu_pending;
static atomic_bool wtfg3_analog_published;
static bool wtfg3_analog_selected; /* GUI thread only. */
static int wtfg3_log_fd = -1;
static int wtfg3_log_socket[2];

struct wtfg3_context {
    void *source;
    void *model;
    void *card;
    int custom_index;
    bool attempted;
    bool logged_at;
};

/* Only the GUI thread reads or mutates this table. It owns the EW locks. */
static struct wtfg3_context wtfg3_contexts[WTFG3_MAX_CONTEXTS];

static void wtfg3_startup_log(const char *fmt, ...)
{
    if (wtfg3_log_fd < 0)
        return;
    va_list args;
    va_start(args, fmt);
    vdprintf(wtfg3_log_fd, fmt, args);
    va_end(args);
}

static void wtfg3_gui_log(const char *fmt, ...)
{
    char line[192];
    va_list args;
    va_start(args, fmt);
    int length = vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (length > 0 && (size_t)length < sizeof(line))
        (void)send(wtfg3_log_socket[0], line, (size_t)length, MSG_DONTWAIT | MSG_NOSIGNAL);
}

static void wtfg3_request_menu_action(enum wtfg3_menu_action action)
{
    wtfg3_analog_selected = action == WTFG3_MENU_CONFIRM;
    /* Keep the latest request even if the log socket is full. Pending log
     * packets already wake the worker in that case. */
    atomic_store_explicit(&wtfg3_menu_pending, action, memory_order_release);
    const char wake = '\0';
    (void)send(wtfg3_log_socket[0], &wake, sizeof(wake), MSG_DONTWAIT | MSG_NOSIGNAL);
}

static void wtfg3_process_menu_action(enum wtfg3_menu_action action)
{
    if (action == WTFG3_MENU_NONE)
        return;
    const char *selection = action == WTFG3_MENU_CONFIRM ? "WTFG3 Analog confirmed" :
                            action == WTFG3_MENU_CANCEL ? "WTFG3 Analog cancelled" :
                            "stock aircraft confirmed";
    wtfg3_startup_log("selection: %s\n", selection);
    /* Allow up to one second for the daemon to consume an earlier command. */
    int error = wtfg3_publish_menu_command(PATH_MENU_CMD, action, 50);
    const char *command = wtfg3_menu_command(action);
    if (error) {
        wtfg3_startup_log("ipc: menu.cmd failed command=%s errno=%d\n", command, error);
        return;
    }
    atomic_store_explicit(&wtfg3_analog_published, action == WTFG3_MENU_CONFIRM,
                          memory_order_relaxed);
    wtfg3_startup_log("ipc: menu.cmd published command=%s\n", command);
}

static void *wtfg3_log_worker(void *unused)
{
    (void)unused;
    for (;;) {
        char line[192];
        ssize_t size = recv(wtfg3_log_socket[1], line, sizeof(line), 0);
        if (size < 0 && errno == EINTR)
            continue;
        if (size <= 0)
            return NULL;
        if (line[0] != '\0')
            (void)write(wtfg3_log_fd, line, (size_t)size);
        wtfg3_process_menu_action(atomic_exchange_explicit(&wtfg3_menu_pending, WTFG3_MENU_NONE,
                                                          memory_order_acquire));
    }
}

static bool wtfg3_on_gui(void)
{
    return atomic_load_explicit(&wtfg3_gui_tid, memory_order_relaxed) == gettid();
}

static bool wtfg3_class_is(const void *object, const void *class)
{
    const void *vmt;
    if (!object)
        return false;
    memcpy(&vmt, object, sizeof(vmt));
    return vmt == class;
}

static void *wtfg3_object_field(const void *object, size_t offset)
{
    void *field;
    memcpy(&field, (const char *)object + offset, sizeof(field));
    return field;
}

static int wtfg3_int_field(const void *object, size_t offset)
{
    int field;
    memcpy(&field, (const char *)object + offset, sizeof(field));
    return field;
}

static struct wtfg3_context *wtfg3_find_context(const void *source)
{
    for (size_t i = 0; i < WTFG3_MAX_CONTEXTS; ++i)
        if (wtfg3_contexts[i].source == source)
            return &wtfg3_contexts[i];
    return NULL;
}

static void wtfg3_hook_set_index(void *model, int index);

static void *wtfg3_hook_group_at(void *outer, int index)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire) || index != 0)
        return NULL;
    void *item = wtfg3_ew.group_at(outer, index);
    if (!atomic_load_explicit(&wtfg3_ready, memory_order_acquire) ||
        !wtfg3_class_is(outer, wtfg3_ew.outer_class) ||
        !wtfg3_class_is(item, wtfg3_ew.item_class) ||
        wtfg3_int_field(item, WTFG3_ITEM_TYPE) != WTFG3_TYPE_GROUP)
        return item;

    void *radio = wtfg3_object_field(item, WTFG3_ITEM_VALUE);
    if (!wtfg3_class_is(radio, wtfg3_ew.radio_class))
        return item;

    struct wtfg3_ref outlet;
    memcpy(&outlet, (const char *)radio + WTFG3_RADIO_REF, sizeof(outlet));
    void *source = wtfg3_object_field(radio, WTFG3_RADIO_SOURCE);
    if (outlet.get != wtfg3_ew.get_index || outlet.set != wtfg3_hook_set_index ||
        !wtfg3_class_is(outlet.object, wtfg3_ew.model_class) ||
        !wtfg3_class_is(source, wtfg3_ew.inner_class))
        return item;

    int unclaimed = 0;
    atomic_compare_exchange_strong(&wtfg3_gui_tid, &unclaimed, gettid());
    if (!wtfg3_on_gui() || wtfg3_find_context(source))
        return item;
    struct wtfg3_context *ctx = wtfg3_find_context(NULL);
    if (!ctx) {
        wtfg3_gui_log("switch: context capacity reached\n");
        return item;
    }
    *ctx = (struct wtfg3_context){.source = source, .model = outlet.object, .custom_index = -1};
    wtfg3_gui_log("switch: native type 22 and outlet verified\n");
    return item;
}

static void *wtfg3_create_card(void)
{
    void *image = wtfg3_ew.new_object(wtfg3_ew.image_class, 0);
    if (!wtfg3_class_is(image, wtfg3_ew.image_class))
        return NULL;
    wtfg3_ew.lock(image);

    void *card = NULL;
    void *bitmap = wtfg3_ew.load_resource(wtfg3_ew.bitmap_resource, wtfg3_ew.bitmap_class);
    bitmap = bitmap ? wtfg3_ew.cast_object(bitmap, wtfg3_ew.bitmap_class) : NULL;
    if (bitmap) {
        wtfg3_ew.set_bitmap(image, bitmap);
        void *title = wtfg3_ew.new_string("WTFG3 Analog");
        if (title) {
            void *item = wtfg3_ew.card_data(NULL, title, WTFG3_TYPE_CARD, 0,
                                          wtfg3_ew.null_ref, wtfg3_ew.null_ref, image);
            if (wtfg3_class_is(item, wtfg3_ew.item_class) &&
                wtfg3_int_field(item, WTFG3_ITEM_TYPE) == WTFG3_TYPE_CARD &&
                wtfg3_object_field(item, WTFG3_ITEM_VALUE) == image) {
                wtfg3_ew.lock(item);
                card = item;
            }
        }
    }
    wtfg3_ew.unlock(image);
    return card;
}

static int wtfg3_hook_size(void *source)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire))
        return 0;
    int count = wtfg3_ew.size(source);
    if (!wtfg3_valid_stock_count(count))
        return 0;
    if (!atomic_load_explicit(&wtfg3_ready, memory_order_acquire) || !wtfg3_on_gui())
        return count;
    struct wtfg3_context *ctx = wtfg3_find_context(source);
    if (!ctx)
        return count;

    if (!ctx->attempted) {
        ctx->attempted = true;
        if (wtfg3_ew.get_index(ctx->model) == count) {
            wtfg3_gui_log("switch: stock radio index collides with append index=%d\n", count);
            return count;
        }
        ctx->card = wtfg3_create_card();
        if (ctx->card)
            ctx->custom_index = count;
        wtfg3_gui_log("switch: native type 23 %s stock=%d\n",
                     ctx->card ? "locked" : "creation failed", count);
    }
    return count + (ctx->custom_index == count);
}

static void *wtfg3_hook_at(void *source, int index)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire))
        return NULL;
    int count = wtfg3_ew.size(source);
    struct wtfg3_context *ctx = wtfg3_on_gui() ? wtfg3_find_context(source) : NULL;
    switch (wtfg3_route_index(count, index, ctx ? ctx->custom_index : -1)) {
    case WTFG3_STOCK:
        return wtfg3_ew.at(source, index);
    case WTFG3_CUSTOM:
        if (!ctx->logged_at) {
            ctx->logged_at = true;
            wtfg3_gui_log("switch: At served WTFG3 Analog index=%d\n", index);
        }
        return ctx->card;
    case WTFG3_REJECT:
        return NULL;
    }
    return NULL;
}

static void wtfg3_hook_done(void *source)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire))
        return;
    struct wtfg3_context *ctx = wtfg3_on_gui() ? wtfg3_find_context(source) : NULL;
    if (ctx) {
        void *card = ctx->card;
        *ctx = (struct wtfg3_context){0};
        if (card) {
            wtfg3_ew.unlock(card);
            wtfg3_gui_log("switch: Done unlocked WTFG3 Analog\n");
        }
    }
    wtfg3_ew.done(source);
}

static int wtfg3_button(void *message)
{
    void *base = message ? wtfg3_ew.cast_object(message, wtfg3_ew.message_base) : NULL;
    return base ? wtfg3_ew.get_button(base) : -1;
}

static void wtfg3_custom_commit(void *model, void *message)
{
    if (!atomic_load_explicit(&wtfg3_ready, memory_order_acquire) ||
        !wtfg3_on_gui() || !wtfg3_class_is(model, wtfg3_ew.model_class))
        return;
    enum wtfg3_menu_action action = wtfg3_menu_selection(false, wtfg3_button(message), false);
    if (action != WTFG3_MENU_NONE)
        wtfg3_request_menu_action(action);
    else
        wtfg3_gui_log("selection: WTFG3 Analog invalid dialog callback\n");
}

static void wtfg3_show_confirmation(void *model)
{
    void *common = wtfg3_ew.get_auto(wtfg3_ew.message_common_desc, wtfg3_ew.message_common_class);
    void *controller = wtfg3_ew.get_auto(wtfg3_ew.controller_desc, wtfg3_ew.controller_class);
    if (!wtfg3_class_is(common, wtfg3_ew.message_common_class) ||
        !wtfg3_class_is(controller, wtfg3_ew.controller_class)) {
        wtfg3_gui_log("selection: dialog objects unavailable\n");
        return;
    }
    void *owner = wtfg3_object_field(controller, WTFG3_MENU_OWNER);
    if (!owner) {
        wtfg3_gui_log("selection: dialog owner unavailable\n");
        return;
    }
    void *body = wtfg3_ew.new_string("Select WTFG3 Analog?");
    void *cancel = wtfg3_ew.new_string("Cancel");
    void *confirm = wtfg3_ew.new_string("Confirm");
    if (!body || !cancel || !confirm) {
        wtfg3_gui_log("selection: dialog strings unavailable\n");
        return;
    }
    struct wtfg3_slot result = {model, wtfg3_custom_commit};
    struct wtfg3_slot empty = {0};
    wtfg3_gui_log("selection: opening WTFG3 Analog confirmation\n");
    wtfg3_ew.message_box(common, wtfg3_ew.message_class, owner, NULL, body, cancel,
                        confirm, NULL, result, empty, 1, 1, 0, NULL);
}

static void wtfg3_hook_set_index(void *model, int index)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire) ||
        !wtfg3_class_is(model, wtfg3_ew.model_class))
        return;
    int count = wtfg3_int_field(model, WTFG3_COUNT);
    bool updating = ((const unsigned char *)model)[WTFG3_UPDATING] != 0;
    if (updating && index == -1) {
        /* Stock's internal no-selection notification never updates pending. */
        wtfg3_ew.set_index(model, index);
        return;
    }
    if (!updating && atomic_load_explicit(&wtfg3_ready, memory_order_acquire) &&
        wtfg3_on_gui()) {
        for (size_t i = 0; i < WTFG3_MAX_CONTEXTS; ++i) {
            const struct wtfg3_context *ctx = &wtfg3_contexts[i];
            if (ctx->model == model && ctx->card && ctx->custom_index == index) {
                if (wtfg3_route_index(count, index, ctx->custom_index) == WTFG3_CUSTOM)
                    wtfg3_show_confirmation(model);
                else
                    wtfg3_gui_log("selection: rejected stale custom index=%d stock=%d\n",
                                 index, count);
                return;
            }
        }
    }
    if (wtfg3_stock_index(count, index))
        wtfg3_ew.set_index(model, index);
}

static void wtfg3_hook_commit(void *model, void *message)
{
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire) ||
        !wtfg3_class_is(model, wtfg3_ew.model_class))
        return;
    int count = wtfg3_int_field(model, WTFG3_COUNT);
    int pending = wtfg3_int_field(model, WTFG3_PENDING);
    int button = wtfg3_button(message);
    if (wtfg3_stock_commit(count, pending, button)) {
        wtfg3_ew.commit(model, message);
        if (atomic_load_explicit(&wtfg3_ready, memory_order_acquire) && wtfg3_on_gui()) {
            bool analog_selected = wtfg3_analog_selected ||
                                   atomic_load_explicit(&wtfg3_analog_published, memory_order_relaxed);
            enum wtfg3_menu_action action = wtfg3_menu_selection(true, button, analog_selected);
            if (action != WTFG3_MENU_NONE)
                wtfg3_request_menu_action(action);
        }
    } else if (wtfg3_on_gui()) {
        wtfg3_gui_log("stock: withheld commit pending=%d stock=%d\n", pending, count);
    }
}

struct wtfg3_image {
    const char *name;
    const char *path;
    uintptr_t bias;
    const ElfW(Phdr) *headers;
    size_t count;
    bool duplicate;
};

static int wtfg3_find_image(struct dl_phdr_info *info, size_t size, void *context)
{
    (void)size;
    struct wtfg3_image *image = context;
    if (!info->dlpi_name)
        return 0;
    const char *name = strrchr(info->dlpi_name, '/');
    name = name ? name + 1 : info->dlpi_name;
    if (strcmp(name, image->name))
        return 0;
    if (image->headers) {
        image->duplicate = true;
        return 1;
    }
    image->path = info->dlpi_name;
    image->bias = info->dlpi_addr;
    image->headers = info->dlpi_phdr;
    image->count = info->dlpi_phnum;
    return 0;
}

static bool wtfg3_in_segment(const struct wtfg3_image *image, uintptr_t va,
                            size_t size, unsigned type, unsigned flags)
{
    for (size_t i = 0; i < image->count; ++i) {
        const ElfW(Phdr) *ph = &image->headers[i];
        if (ph->p_type != type || (ph->p_flags & flags) != flags || va < ph->p_vaddr)
            continue;
        uintptr_t offset = va - ph->p_vaddr;
        if (offset <= ph->p_memsz && size <= ph->p_memsz - offset)
            return true;
    }
    return false;
}

static void *wtfg3_open_image(struct wtfg3_image *image,
                             const unsigned char id[WTFG3_BUILD_ID_SIZE])
{
    dl_iterate_phdr(wtfg3_find_image, image);
    if (!image->headers || image->duplicate) {
        wtfg3_startup_log("gate: image missing or ambiguous %s\n", image->name);
        return NULL;
    }
    void *handle = dlopen(image->path, RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        wtfg3_startup_log("gate: NOLOAD failed %s\n", image->name);
        return NULL;
    }
    for (size_t i = 0; i < image->count; ++i) {
        const ElfW(Phdr) *ph = &image->headers[i];
        if (ph->p_type == PT_NOTE && ph->p_filesz <= ph->p_memsz &&
            wtfg3_in_segment(image, ph->p_vaddr, ph->p_filesz, PT_LOAD, PF_R) &&
            wtfg3_has_build_id((const void *)(image->bias + ph->p_vaddr), ph->p_filesz, id)) {
            wtfg3_startup_log("gate: build-id verified %s\n", image->name);
            return handle;
        }
    }
    wtfg3_startup_log("gate: build-id mismatch %s\n", image->name);
    dlclose(handle);
    return NULL;
}

static void *wtfg3_symbol(const struct wtfg3_image *image, void *handle,
                         const char *name, uintptr_t va, unsigned flags)
{
    void *symbol = dlsym(handle, name);
    if (!symbol || (uintptr_t)symbol != image->bias + va ||
        !wtfg3_in_segment(image, va, 1, PT_LOAD, PF_R | flags)) {
        wtfg3_startup_log("gate: symbol mismatch %s expected-va=0x%lx\n",
                         name, (unsigned long)va);
        return NULL;
    }
    return symbol;
}

static bool wtfg3_resolve(const struct wtfg3_image *gls, void *gls_handle,
                         const struct wtfg3_image *rt, void *rt_handle)
{
#define BIND(image, field, symbol, va, perm) \
    do { \
        void *address = wtfg3_symbol(image, image##_handle, #symbol, va, perm); \
        if (!address) return false; \
        memcpy(&wtfg3_ew.field, &address, sizeof(address)); \
    } while (0)
    BIND(gls, done, DuStatusMenuUavSwitchItemMenuDataSource__Done, 0x908410, PF_X);
    BIND(gls, size, DuStatusMenuUavSwitchItemMenuDataSource_Size, 0x908570, PF_X);
    BIND(gls, at, DuStatusMenuUavSwitchItemMenuDataSource_At, 0x908598, PF_X);
    BIND(gls, group_at, DuStatusMenuUavSwitchSpecialMenuDataSource_At, 0x907958, PF_X);
    BIND(gls, get_index, DuStatusMenuUavSwitchDataSource_OnGetToSetUavType, 0x906e34, PF_X);
    BIND(gls, set_index, DuStatusMenuUavSwitchDataSource_OnSetToSetUavType, 0x906d90, PF_X);
    BIND(gls, commit, DuStatusMenuUavSwitchDataSource_onCommit, 0x9070dc, PF_X);
    BIND(gls, get_button, MxMessageBoxMessageBox_OnGetSelectedButtonIndex, 0x758aac, PF_X);
    BIND(gls, card_data, MxMenuDefinitionItemCollection_data, 0x7ad848, PF_X);
    BIND(gls, set_bitmap, MxBindableMenuItemIndexedImageValue_OnSetBitmap, 0x76ffc0, PF_X);
    BIND(gls, message_box, MxMessageBoxCommon_MessageBox, 0x759574, PF_X);

    BIND(gls, inner_class, __vmt_DuStatusMenuUavSwitchItemMenuDataSource, 0x6c94ec0, 0);
    BIND(gls, outer_class, __vmt_DuStatusMenuUavSwitchSpecialMenuDataSource, 0x6c94c78, 0);
    BIND(gls, model_class, __vmt_DuStatusMenuUavSwitchDataSource, 0x6c944e8, 0);
    BIND(gls, item_class, __vmt_MxBindableMenuItemData, 0x6b3fd00, 0);
    BIND(gls, radio_class, __vmt_MxBindableMenuItemRadioGroupValue, 0x6b3f040, 0);
    BIND(gls, image_class, __vmt_MxBindableMenuItemIndexedImageValue, 0x6b40cf8, 0);
    BIND(gls, bitmap_class, __vmt_ResourcesBitmap, 0x6c28638, 0);
    BIND(gls, bitmap_resource, DuImageAlbumVideoIconBitmap, 0x6c4d0b0, 0);
    BIND(gls, message_class, __vmt_DuThemedControlsMessageBox, 0x6c32948, 0);
    BIND(gls, message_base, __vmt_MxMessageBoxMessageBox, 0x6b38728, 0);
    BIND(gls, message_common_class, __vmt_MxMessageBoxCommon, 0x6b38af0, 0);
    BIND(gls, message_common_desc, MxMessageBoxgCommon, 0x6b38b58, 0);
    BIND(gls, controller_class, __vmt_MxBindableMenuController, 0x6b43aa8, 0);
    BIND(gls, controller_desc, MxBindablegMenuController, 0x6b43b10, 0);

    BIND(rt, new_object, EwNewObjectIndirect, 0xfac8, PF_X);
    BIND(rt, new_string, EwNewStringAnsi, 0x14ad0, PF_X);
    BIND(rt, load_resource, EwLoadResource, 0x11264, PF_X);
    BIND(rt, get_auto, EwGetAutoObject, 0xfda4, PF_X);
    BIND(rt, cast_object, EwCastObject, 0xff28, PF_X);
    BIND(rt, lock, EwLockObject, 0xffb0, PF_X);
    BIND(rt, unlock, EwUnlockObject, 0x10074, PF_X);
    BIND(rt, null_ref, EwNullRef, 0x3a480, 0);
#undef BIND
    wtfg3_startup_log("gate: stock symbols verified\n");
    return true;
}

static bool wtfg3_check_layout(const struct wtfg3_image *gls)
{
    static const struct { uintptr_t va; uint32_t word; } probes[] = {
        {0x906e34, 0xb9423000}, /* current_index */
        {0x906dbc, 0x3949c668}, /* updating_index */
        {0x906df4, 0xb9023661}, /* pending_index store */
        {0x90710c, 0xb9423668}, /* pending_index read */
        {0x907110, 0xb9426e69}, /* lut_count in commit */
        {0x907138, 0x710036bf}, /* commit LUT bound */
        {0x90858c, 0xb9426c00}, /* lut_count in Size */
        {0x9085e8, 0x9108e017}, /* lut offset */
        {0x9085ec, 0x7100369f}, /* At LUT bound */
        {0x9078f8, 0xf9452042}, /* setter GOT -> XRef */
        {0x76ff8c, 0xf9000928}, /* setter copied to radio value +56 */
        {0x76ffcc, 0xf9001001}, /* inner data source in radio value +32 */
        {0x7ad898, 0xb9009299}, /* native factory item type */
        {0x7ad8dc, 0xf9001280}, /* native factory item value */
        {0x9087bc, 0x7100583f}, /* provider type 22 */
        {0x9087c4, 0x71005c3f}, /* provider type 23 */
        {0x758aac, 0xb94e3800}, /* dialog button */
        {0x906e84, 0xf9401015}, /* dialog owner */
    };
    for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        uint32_t word;
        if (!wtfg3_in_segment(gls, probes[i].va, sizeof(word), PT_LOAD, PF_R | PF_X))
            return false;
        memcpy(&word, (const void *)(gls->bias + probes[i].va), sizeof(word));
        if (word != probes[i].word) {
            wtfg3_startup_log("gate: layout mismatch va=0x%lx\n", (unsigned long)probes[i].va);
            return false;
        }
    }
    if (!wtfg3_in_segment(gls, 0x6cc0a38, sizeof(uintptr_t), PT_GNU_RELRO, 0) ||
        __atomic_load_n((const uintptr_t *)(gls->bias + 0x6cc0a38), __ATOMIC_ACQUIRE) !=
            (uintptr_t)wtfg3_ew.get_index) {
        wtfg3_startup_log("gate: getter GOT mismatch\n");
        return false;
    }
    wtfg3_startup_log("gate: stock layout and getter GOT verified\n");
    return true;
}

static bool wtfg3_read_only_pages(const struct wtfg3_image *gls,
                                 const struct wtfg3_patch patches[WTFG3_PATCH_COUNT])
{
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps)
        return false;
    bool found[WTFG3_PATCH_COUNT] = {0};
    char line[512];
    while (fgets(line, sizeof(line), maps)) {
        unsigned long start, end;
        char perms[5];
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) != 3 ||
            strcmp(perms, "r--p"))
            continue;
        for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
            uintptr_t address = (uintptr_t)patches[i].slot;
            found[i] |= start <= address && address < end &&
                        end - address >= sizeof(uintptr_t);
        }
    }
    fclose(maps);
    for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
        uintptr_t address = (uintptr_t)patches[i].slot;
        if (!found[i] || address % sizeof(uintptr_t) != 0 ||
            !wtfg3_in_segment(gls, address - gls->bias, sizeof(uintptr_t), PT_GNU_RELRO, 0)) {
            wtfg3_startup_log("gate: RELRO mapping mismatch %s\n", patches[i].name);
            return false;
        }
    }
    return true;
}

static bool wtfg3_protect(uintptr_t page, bool writable, void *context)
{
    const size_t *page_size = context;
    int rc = mprotect((void *)page, *page_size, PROT_READ | (writable ? PROT_WRITE : 0));
    int error = rc == 0 ? 0 : errno;
    wtfg3_startup_log("relro: %s page=0x%lx errno=%d\n", writable ? "RW" : "RO",
                     (unsigned long)page, error);
    return rc == 0;
}

static void wtfg3_patch_event(const char *step, const char *name, void *unused)
{
    (void)unused;
    wtfg3_startup_log("relro: %s %s\n", step, name);
}

static int wtfg3_init(void)
{
    static const unsigned char gls_id[] = {
        0x54, 0x32, 0x3d, 0xa7, 0x52, 0x60, 0x04, 0xb9,
        0xe5, 0xc3, 0xd7, 0x5d, 0x17, 0x25, 0x39, 0xe5
    };
    static const unsigned char rt_id[] = {
        0xf1, 0x66, 0x24, 0x05, 0x45, 0x8f, 0x08, 0x26,
        0xd7, 0x84, 0x84, 0xca, 0xde, 0x29, 0x00, 0x68
    };
    struct wtfg3_image gls = {.name = WTFG3_GLS};
    struct wtfg3_image rt = {.name = WTFG3_EW};
    void *gls_handle = NULL, *rt_handle = NULL;
    pthread_t logger;
    char prop[PROP_VALUE_MAX];
    wtfg3_log_fd = open(WTFG3_LOG, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC |
                      O_NOFOLLOW | O_NONBLOCK, 0600);
    if (wtfg3_log_fd < 0)
        return -1;

    wtfg3_startup_log("init: analog-source pid=%d\n", getpid());
    if (!wtfg3_flag_enabled(WTFG3_FLAG)) {
        wtfg3_startup_log("disabled: opt-in flag absent\n");
        goto disabled;
    }
    if (__system_property_get("ro.product.device", prop) <= 0 || strcmp(prop, "e3t_zv902") ||
        __system_property_get("ro.build.version.incremental", prop) <= 0 || strcmp(prop, "38460")) {
        wtfg3_startup_log("gate: device or firmware mismatch\n");
        goto disabled;
    }
    long system_page_size = sysconf(_SC_PAGESIZE);
    if (system_page_size != 4096) {
        wtfg3_startup_log("gate: unsupported page size %ld\n", system_page_size);
        goto disabled;
    }
    size_t page_size = (size_t)system_page_size;

    gls_handle = wtfg3_open_image(&gls, gls_id);
    if (!gls_handle)
        goto disabled;
    rt_handle = wtfg3_open_image(&rt, rt_id);
    if (!rt_handle || !wtfg3_resolve(&gls, gls_handle, &rt, rt_handle) ||
        !wtfg3_check_layout(&gls))
        goto disabled;

#define PATCH(name, va, original, wrapper) \
    {name, (uintptr_t *)(gls.bias + (va)), (uintptr_t)wtfg3_ew.original, (uintptr_t)wrapper}
    const struct wtfg3_patch patches[WTFG3_PATCH_COUNT] = {
        PATCH("onCommit GOT", 0x6cc0a68, commit, wtfg3_hook_commit),
        PATCH("setter GOT", 0x6cc0a40, set_index, wtfg3_hook_set_index),
        PATCH("inner Done[10]", 0x6c94f10, done, wtfg3_hook_done),
        PATCH("inner At[12]", 0x6c94f20, at, wtfg3_hook_at),
        PATCH("inner Size[11]", 0x6c94f18, size, wtfg3_hook_size),
        PATCH("outer At[12]", 0x6c94cd8, group_at, wtfg3_hook_group_at),
    };
#undef PATCH
    const struct wtfg3_patch_ops ops = {wtfg3_protect, wtfg3_patch_event, &page_size};
    if (!wtfg3_read_only_pages(&gls, patches) || !wtfg3_stock_slots(patches, &ops))
        goto disabled;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, wtfg3_log_socket) != 0) {
        wtfg3_startup_log("init: log socket failed errno=%d\n", errno);
        goto disabled;
    }
    int error = pthread_create(&logger, NULL, wtfg3_log_worker, NULL);
    if (error) {
        wtfg3_startup_log("init: log worker failed error=%d\n", error);
        close(wtfg3_log_socket[0]);
        close(wtfg3_log_socket[1]);
        goto disabled;
    }
    atomic_store_explicit(&wtfg3_prepared, true, memory_order_release);
    if (!wtfg3_install_slots(patches, &ops, page_size)) {
        (void)shutdown(wtfg3_log_socket[1], SHUT_RDWR);
        (void)pthread_join(logger, NULL);
        close(wtfg3_log_socket[0]);
        close(wtfg3_log_socket[1]);
        goto disabled;
    }

    (void)pthread_detach(logger);
    wtfg3_startup_log("ready: six slots installed, RELRO restored; waiting for Status > Switch\n");
    atomic_store_explicit(&wtfg3_ready, true, memory_order_release);
    return 0;

disabled:
    /* Keep the stock DSOs pinned if EW may have copied a temporary callback. */
    if (!atomic_load_explicit(&wtfg3_prepared, memory_order_acquire)) {
        if (rt_handle)
            dlclose(rt_handle);
        if (gls_handle)
            dlclose(gls_handle);
    }
    wtfg3_startup_log("disabled: selector feature inactive for this process\n");
    close(wtfg3_log_fd);
    wtfg3_log_fd = -1;
    return -1;
}

WTFG3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)
{
    static const wtfg3_mod_t mod = {
        .name = "analog-source",
        .version = "0.1.0",
        .api_version = WTFG3_MOD_API_VERSION,
        .init = wtfg3_init,
    };
    return &mod;
}
