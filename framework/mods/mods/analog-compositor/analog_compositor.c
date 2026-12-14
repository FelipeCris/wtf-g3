/*
 * mod_analog_compositor — shows the WTFG3 analog canvas on DJI Goggles 3
 * (fw 01.00.1600, build 38460) while WTFG3 Analog is selected. Original MIT
 * code; see framework/mods/LICENSE.
 *
 * Contract:
 *   /data/local/tmp/wtfg3/analog-on      present -> canvas on a VOP 0 overlay plane
 *                                       absent  -> plane released, stock UI only
 *   /data/local/tmp/wtfg3/sdr-canvas.bin daemon canvas (64 B header + 640x360 ARGB)
 *   /data/local/tmp/wtfg3/analog-compositor-on   opt-in flag (boot and runtime)
 *   /data/local/tmp/wtfg3/analog-compositor.conf optional, read when analog-on appears
 *   /data/local/tmp/wtfg3/analog-compositor.log  log
 *
 * Runs inside dji_glasses (loaded by the WTFG3 loader). It owns its own fds to
 * /dev/dji_display and /dev/ion through framework/sdr/dji_vop_display.c and
 * never touches the stock GUI planes (GRAPH0/GRAPH1), timing or ports.
 * Evidence and design: docs/temas/ANALOG_COMPOSITOR_G3.md.
 */
#define _GNU_SOURCE
#include "api.h"
#include "analog_compositor_engine.h"
#include "analog_compositor_gate.h"
#include "analog_compositor_gui.h"
#include "analog_compositor_punch.h"
#include "analog_compositor_test_source.h"
#include "analog_compositor_watch.h"

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <time.h>

#if !defined(WTFG3_LOADER) || !defined(__ANDROID__) || !defined(__aarch64__)
#error This module requires the WTFG3 loader and Android AArch64.
#endif

#define AC_DIR       "/data/local/tmp/wtfg3"
#define AC_FLAG      AC_DIR "/analog-compositor-on"
#define AC_LOG       AC_DIR "/analog-compositor.log"
#define AC_CONF      AC_DIR "/analog-compositor.conf"
#define AC_ANALOG_ON AC_DIR "/analog-on"
#define AC_CANVAS    AC_DIR "/" AC_CANVAS_NAME

#define AC_MAX_INPUTS   8
#define AC_IDLE_MS      100u
#define AC_STATS_MS     10000u

static int ac_log_fd = -1;
static atomic_bool ac_run;
static pthread_t ac_thread;
static void *ac_hal_handle;
static void *ac_disp_handle;

/* gui mode: push_frame hook in libdisp_eng.so's GOT (Paso 7). */
static struct ac_gui ac_gui_st;
static bool ac_gui_installed;

/* plane-punch mode: the BSP call lends its GUI context for one pass. */
typedef void (*ac_bsp_key_fn)(void *, int32_t *, uint8_t *, int32_t *);
typedef void (*ac_bsp_touch_fn)(void *, void *, void *, void *, int32_t *);
static _Atomic(ac_bsp_key_fn) ac_stock_key;
static _Atomic(ac_bsp_touch_fn) ac_stock_touch;
static atomic_flag ac_punch_in_gui = ATOMIC_FLAG_INIT;
static struct ac_punch ac_punch_st;
static struct {
    uintptr_t *slot;
    uintptr_t original;
    uintptr_t replacement;
} ac_punch_hook;

static uintptr_t *ac_got_slot;
static uintptr_t ac_got_real;
static enum ac_view ac_gui_view = AC_VIEW_OFF;
static bool ac_gui_have;        /* a canvas or placeholder is published */
static bool ac_gui_ph;          /* the published one is the placeholder */
static uint32_t ac_gui_seq;
static bool ac_gui_warned;

/* Worker-thread state. */
static struct ac_engine ac_eng;
static struct ac_canvas ac_canvas_buf;
static bool ac_canvas_ok;
static ino_t ac_canvas_ino;
static struct timespec ac_canvas_mtime;
static int ac_inputs[AC_MAX_INPUTS];
static int ac_input_count;

struct ac_frame_stats {
    struct ac_timing read_time;
    struct ac_timing gen_time;
    uint64_t source_skipped;
    unsigned received, shown, discarded;
};

static void ac_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void ac_log(const char *fmt, ...)
{
    if (ac_log_fd < 0)
        return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n > sizeof(line) - 2)
        n = (int)sizeof(line) - 2;
    line[n++] = '\n';
    (void)write(ac_log_fd, line, (size_t)n);
}

static void ac_engine_log(void *user, const char *line)
{
    (void)user;
    ac_log("%s", line);
}

static uint64_t ac_clock_ms(clockid_t clock)
{
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint64_t ac_mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void ac_sleep_until(uint64_t deadline_us)
{
    const struct timespec deadline = {
        .tv_sec = (time_t)(deadline_us / 1000000u),
        .tv_nsec = (long)(deadline_us % 1000000u) * 1000L,
    };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL) == EINTR &&
           atomic_load_explicit(&ac_run, memory_order_relaxed)) {}
}

/* ---- Gate ----------------------------------------------------------------- */

struct ac_image {
    const char *name;
    const char *path;
    uintptr_t bias;
    const ElfW(Phdr) *headers;
    size_t count;
    bool duplicate;
};

static int ac_find_image(struct dl_phdr_info *info, size_t size, void *context)
{
    (void)size;
    struct ac_image *image = context;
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

static bool ac_in_segment(const struct ac_image *image, uintptr_t va, size_t size,
                          unsigned type, unsigned flags)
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

static void *ac_open_image(struct ac_image *image, const unsigned char id[AC_BUILD_ID_SIZE])
{
    dl_iterate_phdr(ac_find_image, image);
    if (!image->headers || image->duplicate) {
        ac_log("gate: image missing or ambiguous %s", image->name);
        return NULL;
    }
    void *handle = dlopen(image->path, RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        ac_log("gate: NOLOAD failed %s", image->name);
        return NULL;
    }
    for (size_t i = 0; i < image->count; ++i) {
        const ElfW(Phdr) *ph = &image->headers[i];
        if (ph->p_type == PT_NOTE && ph->p_filesz <= ph->p_memsz &&
            ac_in_segment(image, ph->p_vaddr, ph->p_filesz, PT_LOAD, PF_R) &&
            ac_note_has_build_id((const void *)(image->bias + ph->p_vaddr),
                                 ph->p_filesz, id)) {
            ac_log("gate: build-id verified %s", image->name);
            return handle;
        }
    }
    ac_log("gate: build-id mismatch %s", image->name);
    dlclose(handle);
    return NULL;
}

static bool ac_check_probes(const struct ac_image *hal)
{
    for (size_t i = 0; i < AC_HAL_PROBE_COUNT; ++i) {
        uintptr_t va = AC_HAL_PROBES[i].va;
        uint32_t words[2];
        if (!ac_in_segment(hal, va, sizeof(words), PT_LOAD, PF_R | PF_X)) {
            ac_log("gate: probe outside text va=0x%lx", (unsigned long)va);
            return false;
        }
        memcpy(words, (const void *)(hal->bias + va), sizeof(words));
        if (words[0] != ac_insn_mov_w1(AC_HAL_PROBES[i].req) ||
            words[1] != ac_insn_movk_w1_hi(AC_HAL_PROBES[i].req)) {
            ac_log("gate: ioctl probe mismatch va=0x%lx req=0x%08x",
                   (unsigned long)va, AC_HAL_PROBES[i].req);
            return false;
        }
    }
    ac_log("gate: %zu ioctl request words verified in %s", AC_HAL_PROBE_COUNT, hal->name);
    return true;
}

/* ---- GUI hooks ----------------------------------------------------------- */

static void ac_punch_on_bsp(void *context)
{
    if (atomic_flag_test_and_set_explicit(&ac_punch_in_gui, memory_order_acquire))
        return;
    int previous_errno = errno;
    (void)ac_punch_tick(&ac_punch_st, context);
    errno = previous_errno;
    atomic_flag_clear_explicit(&ac_punch_in_gui, memory_order_release);
}

static void ac_hook_key(void *context, int32_t *key, uint8_t *edge, int32_t *changed)
{
    ac_bsp_key_fn stock = atomic_load_explicit(&ac_stock_key, memory_order_acquire);
    ac_punch_on_bsp(context);
    stock(context, key, edge, changed);
}

static void ac_hook_touch(void *context, void *a, void *b, void *c, int32_t *changed)
{
    ac_bsp_touch_fn stock = atomic_load_explicit(&ac_stock_touch, memory_order_acquire);
    ac_punch_on_bsp(context);
    stock(context, a, b, c, changed);
}

static int ac_hook_push(void *inst, uint32_t plane, void *fb)
{
    return ac_gui_on_push(&ac_gui_st, inst, plane, fb);
}

static bool ac_hal_fn(const struct ac_image *hal, const char *name, uintptr_t va, void **out)
{
    void *sym = dlsym(ac_hal_handle, name);
    if (!sym || (uintptr_t)sym != hal->bias + va ||
        !ac_in_segment(hal, va, 4, PT_LOAD, PF_R | PF_X)) {
        ac_log("gui: symbol mismatch %s expected-va=0x%lx", name, (unsigned long)va);
        return false;
    }
    *out = sym;
    return true;
}

static bool ac_readonly_mapping(uintptr_t address)
{
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps)
        return false;
    bool found = false;
    char line[512];
    while (!found && fgets(line, sizeof(line), maps)) {
        unsigned long start, end;
        char perms[5];
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) == 3 && !strcmp(perms, "r--p") &&
            start <= address && address < end && end - address >= sizeof(uintptr_t))
            found = true;
    }
    fclose(maps);
    return found;
}

static bool ac_got_write(uintptr_t *slot, uintptr_t expected, uintptr_t value,
                         const char *tag, const char *what)
{
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size != 4096) {
        ac_log("%s: unsupported page size %ld", tag, page_size);
        return false;
    }
    void *page = (void *)((uintptr_t)slot & ~(uintptr_t)(page_size - 1));
    if (mprotect(page, (size_t)page_size, PROT_READ | PROT_WRITE) != 0) {
        ac_log("%s: relro RW failed errno=%d (%s)", tag, errno, what);
        return false;
    }
    bool swapped = ac_got_swap(slot, expected, value);
    int rc = mprotect(page, (size_t)page_size, PROT_READ);
    ac_log("%s: %s %s; relro RO %s", tag, what, swapped ? "done" : "slot changed, skipped",
           rc == 0 ? "restored" : "FAILED");
    return swapped;
}

static bool ac_mod_fn(void *handle, const struct ac_image *img, const char *name,
                      uintptr_t va, unsigned flags, void **out)
{
    void *sym = dlsym(handle, name);
    if (!sym || (uintptr_t)sym != img->bias + va ||
        !ac_in_segment(img, va, 4, PT_LOAD, PF_R | flags)) {
        ac_log("punch: symbol mismatch %s expected-va=0x%lx", name, (unsigned long)va);
        return false;
    }
    *out = sym;
    return true;
}

static bool ac_punch_install_slot(const struct ac_image *gls, uintptr_t va, void *original,
                                  uintptr_t replacement, const char *name)
{
    uintptr_t addr = gls->bias + va;
    if (addr % sizeof(uintptr_t) || !ac_in_segment(gls, va, sizeof(uintptr_t), PT_GNU_RELRO, 0) ||
        !ac_readonly_mapping(addr)) {
        ac_log("punch: %s slot is outside read-only RELRO", name);
        return false;
    }
    uintptr_t *slot = (uintptr_t *)addr;
    if (__atomic_load_n(slot, __ATOMIC_ACQUIRE) != (uintptr_t)original) {
        ac_log("punch: %s slot occupied; keeping its owner", name);
        return false;
    }
    if (!ac_got_write(slot, (uintptr_t)original, replacement, "punch", name))
        return false;
    ac_punch_hook.slot = slot;
    ac_punch_hook.original = (uintptr_t)original;
    ac_punch_hook.replacement = replacement;
    ac_log("punch: EW setters resolved; GUI context via %s", name);
    return true;
}

/* Resolve and install on the worker only when plane-punch is selected. */
static bool ac_punch_install(void)
{
    struct ac_image gls = {.name = AC_GLS_NAME};
    void *handle = ac_open_image(&gls, AC_GLS_BUILD_ID);
    if (!handle) {
        ac_log("punch: libew_gls.so not the verified 1600 build; plane-punch inert");
        return false;
    }
    void *set_color, *set_alpha, *zv902, *dufpv, *background, *stock;
    if (!ac_mod_fn(handle, &gls, "ViewsImage_OnSetColor", AC_GLS_SET_COLOR_VA, PF_X, &set_color) ||
        !ac_mod_fn(handle, &gls, "ViewsImage_OnSetAlphaBlended", AC_GLS_SET_ALPHA_VA, PF_X, &set_alpha) ||
        !ac_mod_fn(handle, &gls, "__vmt_ZV902Application", AC_GLS_VMT_ZV902_VA, 0, &zv902) ||
        !ac_mod_fn(handle, &gls, "__vmt_DuFPVApplication", AC_GLS_VMT_DUFPV_VA, 0, &dufpv) ||
        !ac_mod_fn(handle, &gls, "__vmt_DuBackgroundBackgroundImage", AC_GLS_VMT_BG_VA, 0, &background) ||
        !ac_mod_fn(handle, &gls, "EwBspKeyEventProcess", AC_GLS_KEY_VA, PF_X, &stock))
        goto unavailable;

    ac_ew_set_color_fn cfn;
    ac_ew_set_alpha_fn afn;
    memcpy(&cfn, &set_color, sizeof(cfn));
    memcpy(&afn, &set_alpha, sizeof(afn));
    ac_punch_init(&ac_punch_st, (struct ac_punch_vmt){zv902, dufpv, background}, afn, cfn);

    ac_bsp_key_fn key;
    memcpy(&key, &stock, sizeof(key));
    atomic_store_explicit(&ac_stock_key, key, memory_order_release);
    /* Keep the stock image reference for the life of any installed wrapper. */
    if (ac_punch_install_slot(&gls, AC_GLS_KEY_GOT, stock, (uintptr_t)ac_hook_key,
                              "EwBspKeyEventProcess"))
        return true;

    /* The panel may own the key slot. EwGuiRun next calls touch with the
     * same context, even when there is no input. Its ABI has five arguments. */
    if (ac_mod_fn(handle, &gls, "EwBspTouchEventProcess", AC_GLS_TOUCH_VA, PF_X, &stock)) {
        ac_bsp_touch_fn touch;
        memcpy(&touch, &stock, sizeof(touch));
        atomic_store_explicit(&ac_stock_touch, touch, memory_order_release);
        if (ac_punch_install_slot(&gls, AC_GLS_TOUCH_GOT, stock, (uintptr_t)ac_hook_touch,
                                  "EwBspTouchEventProcess"))
            return true;
    }

unavailable:
    dlclose(handle);
    return false;
}

static void ac_punch_uninstall(void)
{
    if (!ac_punch_hook.slot)
        return;
    /* The worker cleared want. Give the BSP a chance to restore. Once idle
     * with no outstanding punch, keep the guard held for in-flight callers. */
    unsigned i;
    for (i = 0; i < 200; ++i) {
        if (!atomic_flag_test_and_set_explicit(&ac_punch_in_gui, memory_order_acquire)) {
            if (!atomic_load_explicit(&ac_punch_st.applied, memory_order_acquire))
                break;
            atomic_flag_clear_explicit(&ac_punch_in_gui, memory_order_release);
        }
        usleep(1000);
    }
    if (i == 200)
        ac_log("punch: background restoration unconfirmed before exit (GUI idle or context changed)");
    (void)ac_got_write(ac_punch_hook.slot, ac_punch_hook.replacement, ac_punch_hook.original,
                       "punch", "BSP hook removal");
}

/* Installs the hook only if libdisp_eng.so is the verified 1600 build and its
 * GOT slot still points to the stock push_frame. Failure leaves gui mode
 * unavailable; the rest of the mod keeps working. */
static bool ac_gui_install(const struct ac_image *hal)
{
    struct ac_image de = {.name = AC_DISP_ENG_NAME};
    ac_disp_handle = ac_open_image(&de, AC_DISP_ENG_BUILD_ID);
    if (!ac_disp_handle)
        return false;
    void *push, *map, *sync;
    if (!ac_hal_fn(hal, "duss_hal_display_push_frame", AC_HAL_PUSH_FRAME_VA, &push) ||
        !ac_hal_fn(hal, "duss_hal_mem_map", AC_HAL_MEM_MAP_VA, &map) ||
        !ac_hal_fn(hal, "duss_hal_mem_sync", AC_HAL_MEM_SYNC_VA, &sync))
        return false;
    if (!ac_in_segment(&de, AC_DISP_ENG_PUSH_GOT, sizeof(uintptr_t), PT_GNU_RELRO, 0)) {
        ac_log("gui: GOT slot 0x%x outside RELRO", AC_DISP_ENG_PUSH_GOT);
        return false;
    }
    uintptr_t *slot = (uintptr_t *)(de.bias + AC_DISP_ENG_PUSH_GOT);
    if (__atomic_load_n(slot, __ATOMIC_ACQUIRE) != (uintptr_t)push) {
        ac_log("gui: GOT slot does not point to the stock push_frame");
        return false;
    }
    if (!ac_readonly_mapping((uintptr_t)slot)) {
        ac_log("gui: GOT slot page is not a read-only mapping");
        return false;
    }
    ac_push_fn real_push;
    ac_mem_map_fn mem_map;
    ac_mem_sync_fn mem_sync;
    memcpy(&real_push, &push, sizeof(push));
    memcpy(&mem_map, &map, sizeof(map));
    memcpy(&mem_sync, &sync, sizeof(sync));
    ac_gui_init(&ac_gui_st, real_push, mem_map, mem_sync);
    ac_push_fn hook = ac_hook_push;
    uintptr_t hook_addr;
    memcpy(&hook_addr, &hook, sizeof(hook_addr));
    if (!ac_got_write(slot, (uintptr_t)push, hook_addr, "gui", "push_frame hook install"))
        return false;
    ac_got_slot = slot;
    ac_got_real = (uintptr_t)push;
    ac_gui_installed = true;
    ac_log("gui: push_frame hook installed (libdisp_eng.so GOT 0x%x); pass-through until analog-on",
           AC_DISP_ENG_PUSH_GOT);
    return true;
}

static void ac_gui_uninstall(void)
{
    if (!ac_gui_installed)
        return;
    ac_gui_set_active(&ac_gui_st, false, AC_LAYOUT_WINDOW);
    ac_push_fn hook = ac_hook_push;
    uintptr_t hook_addr;
    memcpy(&hook_addr, &hook, sizeof(hook_addr));
    (void)ac_got_write(ac_got_slot, hook_addr, ac_got_real, "gui", "push_frame hook removal");
    ac_gui_installed = false;
}

/* Worker side of gui mode: publish what to draw and toggle the hook. */
static void ac_gui_apply(enum ac_view view, const struct ac_canvas *canvas)
{
    if (view != ac_gui_view)
        ac_log("view: %s -> %s (gui)", ac_view_name(ac_gui_view), ac_view_name(view));
    ac_gui_view = view;
    if (!ac_gui_installed) {
        if (view != AC_VIEW_OFF && !ac_gui_warned) {
            ac_log("gui: overlay unavailable in this process (see gui: lines at init); "
                   "mode=plane uses the VOP plane instead");
            ac_gui_warned = true;
        }
        return;
    }
    int layout = ac_eng.conf.layout;
    switch (view) {
    case AC_VIEW_OFF:
        ac_gui_set_active(&ac_gui_st, false, layout);
        ac_gui_have = false;
        ac_gui_warned = false;
        return;
    case AC_VIEW_PEEK:
        ac_gui_set_active(&ac_gui_st, false, layout);
        return;
    case AC_VIEW_CANVAS:
        if (canvas && (!ac_gui_have || ac_gui_ph || canvas->hdr.seq != ac_gui_seq)) {
            ac_gui_publish(&ac_gui_st, canvas->pixels);
            ac_gui_seq = canvas->hdr.seq;
            ac_gui_ph = false;
            ac_gui_have = true;
        }
        break;
    case AC_VIEW_PLACEHOLDER:
        if (!ac_gui_have || !ac_gui_ph) {
            ac_gui_publish(&ac_gui_st, ac_eng.placeholder);
            ac_gui_ph = true;
            ac_gui_have = true;
        }
        break;
    }
    if (ac_gui_have)
        ac_gui_set_active(&ac_gui_st, true, layout);
}

static bool ac_is_glasses(void)
{
    char comm[32] = {0};
    int fd = open("/proc/self/comm", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, comm, sizeof(comm) - 1);
    close(fd);
    if (n <= 0)
        return false;
    comm[n] = '\0';
    char *nl = strchr(comm, '\n');
    if (nl)
        *nl = '\0';
    return strcmp(comm, "dji_glasses") == 0;
}

static bool ac_props_ok(void)
{
    char prop[PROP_VALUE_MAX];
    return __system_property_get("ro.product.device", prop) > 0 && !strcmp(prop, AC_DEVICE) &&
           __system_property_get("ro.build.version.incremental", prop) > 0 &&
           !strcmp(prop, AC_INCREMENTAL);
}

/* ---- Files ------------------------------------------------------------------ */

static void ac_load_conf(void)
{
    struct ac_conf conf;
    ac_conf_default(&conf);
    int rejected = 0;
    bool present = false;
    char text[1024];
    int fd = open(AC_CONF, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd >= 0) {
        ssize_t n = read(fd, text, sizeof(text));
        close(fd);
        if (n > 0) {
            present = true;
            rejected = ac_conf_parse(&conf, text, (size_t)n);
        }
    }
    if (conf.mode != AC_MODE_PLANE_PUNCH) {
        conf.test_source = false;
        conf.test_fps = 60;
    }
    ac_log("conf: %s mode=%s layout=%s order=%d%s plane=%d aspect=%s peek=%s peek_ms=%u "
           "release=%s stale_ms=%u frame_ms=%u source=%s test_fps=%u rejected=%d",
           present ? "file" : "defaults",
           conf.mode == AC_MODE_PLANE_PUNCH ? "plane-punch" : conf.mode == AC_MODE_PLANE ? "plane" : "gui",
           conf.layout == AC_LAYOUT_FULL ? "full" : "window", conf.order,
           conf.order_explicit ? "(explicit)" : "(auto-fallback)", conf.plane,
           conf.aspect_4_3 ? "4:3" : "16:9", conf.peek ? "on" : "off", conf.peek_ms,
           conf.release_hide ? "hide" : "close", conf.stale_ms, conf.frame_ms,
           conf.test_source ? "test" : "file", conf.test_fps, rejected);
    if (!ac_conf_equal(&conf, &ac_eng.conf))
        ac_engine_close(&ac_eng, "conf changed");
    ac_eng.conf = conf;
    ac_eng.want_nv12 = ac_want_nv12(&conf);
    ac_eng.clock_us = conf.mode == AC_MODE_PLANE_PUNCH ? ac_mono_us : NULL;
}

static bool ac_canvas_unchanged(const struct stat *st)
{
    return st->st_ino == ac_canvas_ino && st->st_mtim.tv_sec == ac_canvas_mtime.tv_sec &&
           st->st_mtim.tv_nsec == ac_canvas_mtime.tv_nsec;
}

static int64_t ac_canvas_age(const struct stat *st)
{
    int64_t mtime_ms = (int64_t)st->st_mtim.tv_sec * 1000 + st->st_mtim.tv_nsec / 1000000;
    return (int64_t)ac_clock_ms(CLOCK_REALTIME) - mtime_ms;
}

/* Reads the canvas only when the daemon renamed a new file into place. */
static bool ac_read_canvas(bool *valid, int64_t *age_ms, struct ac_timing *timing)
{
    *valid = false;
    *age_ms = 0;
    struct stat st;
    if (timing) {
        /* In plane-punch, periodic stale/config checks need only metadata
         * if a publication has not changed. Revalidate after opening. */
        if (lstat(AC_CANVAS, &st) != 0 || !S_ISREG(st.st_mode))
            return false;
        if (ac_canvas_unchanged(&st)) {
            *age_ms = ac_canvas_age(&st);
            *valid = ac_canvas_ok;
            return false;
        }
    }
    int fd = open(AC_CANVAS, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return false;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return false;
    }
    *age_ms = ac_canvas_age(&st);
    if (ac_canvas_unchanged(&st)) {
        close(fd);
        *valid = ac_canvas_ok;
        return false;
    }
    uint64_t start = timing ? ac_mono_us() : 0;
    size_t got = 0;
    uint8_t *dst = (uint8_t *)&ac_canvas_buf;
    while (got < AC_CANVAS_BYTES) {
        ssize_t n = read(fd, dst + got, AC_CANVAS_BYTES - got);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    if (timing)
        ac_timing_add(timing, (uint32_t)(ac_mono_us() - start));
    ac_canvas_ok = (size_t)st.st_size == AC_CANVAS_BYTES &&
                   ac_canvas_valid(&ac_canvas_buf.hdr, got);
    ac_canvas_ino = st.st_ino;
    ac_canvas_mtime = st.st_mtim;
    *valid = ac_canvas_ok;
    return ac_canvas_ok;
}

static bool ac_wait_canvas(int fd, uint32_t timeout_ms)
{
    struct pollfd event = {.fd = fd, .events = POLLIN};
    uint64_t now = ac_mono_us();
    const uint64_t deadline = now + timeout_ms * 1000u;
    do {
        int rc = poll(&event, 1, (int)((deadline - now + 999u) / 1000u));
        if (rc == 0)
            return true;
        if ((rc < 0 && errno != EINTR) || (event.revents & (POLLERR | POLLHUP | POLLNVAL)))
            return false;
        if (rc > 0) {
            enum ac_watch_result result = ac_watch_read(fd);
            if (result != AC_WATCH_IDLE)
                return result == AC_WATCH_CHANGED;
        }
        now = ac_mono_us();
    } while (now < deadline);
    return true;
}

static struct ac_file_id ac_file_identity(const char *path)
{
    struct ac_file_id id = {false, 0, 0, 0};
    struct stat st;
    if (stat(path, &st) == 0) {
        id.present = true;
        id.ino = (uint64_t)st.st_ino;
        id.mtime_sec = (int64_t)st.st_mtim.tv_sec;
        id.mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
    }
    return id;
}

/* ---- Input (peek) --------------------------------------------------------- */

/* Opened lazily, only while analog is selected and peek is enabled. At idle
 * the mod never touches /dev/input (stage-A crash fix). */
static void ac_open_inputs(void)
{
    if (ac_input_count)
        return;
    for (int i = 0; i < 32 && ac_input_count < AC_MAX_INPUTS; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        char name[64] = {0};
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || !ac_input_name_wanted(name)) {
            close(fd);
            continue;
        }
        ac_inputs[ac_input_count++] = fd;
        ac_log("input: watching %s (%s)", path, name);
    }
    if (!ac_input_count)
        ac_log("input: no stock key device found; peek inactive");
}

static void ac_close_inputs(void)
{
    for (int i = 0; i < ac_input_count; ++i)
        close(ac_inputs[i]);
    if (ac_input_count)
        ac_log("input: released %d device(s)", ac_input_count);
    ac_input_count = 0;
}

static int ac_poll_inputs(void)
{
    int presses = 0;
    for (int i = 0; i < ac_input_count; ++i) {
        struct input_event ev[16];
        for (;;) {
            ssize_t n = read(ac_inputs[i], ev, sizeof(ev));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            for (size_t k = 0; k < (size_t)n / sizeof(ev[0]); ++k)
                presses += ac_input_is_press(ev[k].type, ev[k].code, ev[k].value);
        }
    }
    return presses;
}

/* ---- Worker --------------------------------------------------------------- */

static void *ac_worker(void *unused)
{
    (void)unused;
    /* Do NOT open /dev/input here: at idle the mod must not touch the stock
     * input path. Inputs are opened lazily only when analog is selected and
     * peek is enabled (ac_input_wanted), and closed when analog ends. */
    const struct ac_file_id boot_marker = ac_file_identity(AC_ANALOG_ON);
    if (boot_marker.present)
        ac_log("analog-on: present at start; ignored until the daemon re-creates or touches it");
    bool was_on = false;
    bool punch_install_attempted = false;
    uint64_t peek_until = 0;
    uint64_t next_stats = 0;
    unsigned stat_pushes = 0, stat_draws = 0, stat_skip_format = 0;
    unsigned logged_restores = 0;
    struct ac_frame_stats frames = {0};
    struct ac_test_source test = {0};
    uint64_t stats_since = 0;
    int canvas_watch = -1;
    while (atomic_load_explicit(&ac_run, memory_order_acquire)) {
        uint64_t now = ac_clock_ms(CLOCK_MONOTONIC);
        bool enabled = wtfg3_flag_enabled(AC_FLAG);
        bool on = false;
        if (enabled) {
            const struct ac_file_id current = ac_file_identity(AC_ANALOG_ON);
            on = ac_selection_current(&boot_marker, &current);
        }
        if (on && !was_on) {
            ac_log("analog-on: present");
            ac_load_conf();
            frames = (struct ac_frame_stats){0};
            ac_eng.render_time = (struct ac_timing){0};
            ac_eng.vop_time = (struct ac_timing){0};
            ac_eng.canvas_dirty = false;
            if (ac_eng.conf.mode == AC_MODE_PLANE_PUNCH) {
                ac_canvas_ino = 0; /* treat the first snapshot as a new frame */
                if (!ac_eng.conf.test_source) {
                    canvas_watch = ac_watch_open(AC_DIR);
                    if (canvas_watch < 0)
                        ac_log("canvas: inotify unavailable errno=%d; polling", errno);
                    else
                        ac_log("canvas: inotify active, fallback=%u ms", ac_eng.conf.frame_ms);
                }
            }
            if (ac_eng.conf.mode == AC_MODE_PLANE_PUNCH && !punch_install_attempted) {
                punch_install_attempted = true;
                if (!ac_punch_install())
                    ac_log("punch: GUI context unavailable; plane stays under the GUI");
            }
            peek_until = 0;
            test = (struct ac_test_source){.epoch_us = ac_mono_us()};
            stats_since = now;
            next_stats = now + AC_STATS_MS;
            if (ac_input_wanted(&ac_eng.conf, true)) {
                ac_log("peek: enabled; opening /dev/input (opt-in, unverified on G3)");
                ac_open_inputs();
            }
        } else if (!on && was_on) {
            ac_log("analog-on: absent%s", enabled ? "" : " (opt-in flag removed)");
            ac_close_inputs();
            if (canvas_watch >= 0) {
                close(canvas_watch);
                canvas_watch = -1;
            }
        }
        was_on = on;

        int disp_mode = ac_eng.conf.mode;
        bool gui_mode = disp_mode == AC_MODE_GUI;
        bool punch_mode = disp_mode == AC_MODE_PLANE_PUNCH;
        bool test_mode = punch_mode && ac_eng.conf.test_source;
        enum ac_view cur_view = gui_mode ? ac_gui_view : ac_eng.view;
        int presses = ac_input_count ? ac_poll_inputs() : 0;
        if (on && presses && ac_eng.conf.peek_ms && cur_view != AC_VIEW_OFF) {
            if (cur_view != AC_VIEW_PEEK)
                ac_log("peek: key press, overlay hidden for %u ms", ac_eng.conf.peek_ms);
            peek_until = now + ac_eng.conf.peek_ms;
        }

        bool valid = false;
        int64_t age = 0;
        bool test_ready = on && test_mode && now >= peek_until && !ac_eng.inert &&
                          now >= ac_eng.retry_at_ms;
        if (on) {
            bool fresh = false;
            if (test_mode) {
                uint64_t start = ac_mono_us();
                uint32_t seq;
                if (test_ready && ac_test_take_frame(&test, ac_eng.conf.test_fps, start,
                                                    &seq, &frames.source_skipped)) {
                    ac_fill_test_canvas(&ac_canvas_buf, seq);
                    ac_timing_add(&frames.gen_time, (uint32_t)(ac_mono_us() - start));
                    fresh = true;
                }
                valid = test.next_frame != 0;
            } else {
                fresh = ac_read_canvas(&valid, &age, punch_mode ? &frames.read_time : NULL);
            }
            if (punch_mode && fresh) {
                frames.received++;
                frames.discarded += ac_eng.canvas_dirty;
                ac_eng.canvas_dirty = true;
            }
        }
        const struct ac_inputs in = {
            .enabled = enabled, .analog_on = on, .canvas_valid = valid,
            .canvas_age_ms = age, .now_ms = now, .peek_until_ms = peek_until,
            .stale_ms = ac_eng.conf.stale_ms,
        };
        enum ac_view view = ac_decide(&in);
        if (punch_mode && ac_eng.canvas_dirty &&
            (!valid || age < -1000 || age > (int64_t)ac_eng.conf.stale_ms)) {
            frames.discarded++;
            ac_eng.canvas_dirty = false;
        }
        bool pushed = false;
        if (gui_mode) {
            /* gui mode never holds a VOP plane */
            (void)ac_engine_apply(&ac_eng, AC_VIEW_OFF, NULL, now, 0);
            ac_gui_apply(view, valid ? &ac_canvas_buf : NULL);
        } else {
            ac_gui_apply(AC_VIEW_OFF, NULL);
            bool pending = ac_eng.canvas_dirty;
            pushed = ac_engine_apply(&ac_eng, view, valid ? &ac_canvas_buf : NULL, now,
                                     ac_clock_ms(CLOCK_MONOTONIC) * 1000u);
            if (pushed) {
                wtfg3_health_frame();
                if (punch_mode && view == AC_VIEW_CANVAS && pending) {
                    frames.shown += ac_eng.shown;
                    frames.discarded += !ac_eng.shown;
                }
            }
        }
        if (ac_punch_hook.slot) {
            /* open the GRAPH0 hole only while our plane shows content */
            bool want = disp_mode == AC_MODE_PLANE_PUNCH && ac_eng.shown && ac_eng.have_frame &&
                        (view == AC_VIEW_CANVAS || view == AC_VIEW_PLACEHOLDER);
            if (want != atomic_load_explicit(&ac_punch_st.want, memory_order_relaxed)) {
                ac_log("punch: %s GRAPH0 hole (view=%s)", want ? "open" : "close",
                       ac_view_name(view));
                ac_punch_set_want(&ac_punch_st, want);
            }
            unsigned restores = atomic_load_explicit(&ac_punch_st.restores, memory_order_relaxed);
            if (restores != logged_restores) {
                ac_log("punch: background restored restores=%u", restores);
                logged_restores = restores;
            }
        }

        if (on && now >= next_stats) {
            if (gui_mode) {
                unsigned pushes = atomic_load(&ac_gui_st.pushes);
                unsigned draws = atomic_load(&ac_gui_st.draws);
                unsigned sf = atomic_load(&ac_gui_st.skip_format);
                ac_log("stats: mode=gui view=%s graph0_pushes=%u (+%u) draws=%u (+%u) "
                       "skip_format=%u skip_unmapped=%u skip_nosync=%u seq=%u",
                       ac_view_name(view), pushes, pushes - stat_pushes, draws,
                       draws - stat_draws, sf, atomic_load(&ac_gui_st.skip_unmapped),
                       atomic_load(&ac_gui_st.skip_nosync), ac_gui_seq);
                if (sf != stat_skip_format)
                    ac_log("gui: GRAPH0 frame not drawable fmt=%u %ux%u",
                           atomic_load(&ac_gui_st.last_fmt), atomic_load(&ac_gui_st.last_w),
                           atomic_load(&ac_gui_st.last_h));
                stat_pushes = pushes;
                stat_draws = draws;
                stat_skip_format = sf;
            } else if (punch_mode) {
                ac_log("stats: mode=plane-punch view=%s fmt=%s frames=%u errors=%u order=%d "
                       "punch_img=%s punches=%u restores=%u locate_tries=%u "
                       "window_ms=%llu shown=%u received=%u discarded=%u pending=%u "
                       "read_us=%u/%u/%u render_us=%u/%u/%u vop_us=%u/%u/%u "
                       "source=%s gen_us=%u/%u/%u source_skipped=%llu",
                       ac_view_name(view), ac_eng.want_nv12 ? "nv12" : "argb", ac_eng.frames,
                       ac_eng.push_errors, ac_eng.vop.z_order,
                       atomic_load(&ac_punch_st.applied) ? "yes" : "no",
                       atomic_load(&ac_punch_st.punches), atomic_load(&ac_punch_st.restores),
                       atomic_load(&ac_punch_st.locate_tries),
                       (unsigned long long)(now - stats_since), frames.shown, frames.received,
                       frames.discarded, (unsigned)ac_eng.canvas_dirty,
                       ac_timing_avg(&frames.read_time), frames.read_time.max_us, frames.read_time.samples,
                       ac_timing_avg(&ac_eng.render_time), ac_eng.render_time.max_us, ac_eng.render_time.samples,
                       ac_timing_avg(&ac_eng.vop_time), ac_eng.vop_time.max_us, ac_eng.vop_time.samples,
                       test_mode ? "test" : "file", ac_timing_avg(&frames.gen_time),
                       frames.gen_time.max_us, frames.gen_time.samples,
                       (unsigned long long)frames.source_skipped);
                frames = (struct ac_frame_stats){0};
                ac_eng.render_time = (struct ac_timing){0};
                ac_eng.vop_time = (struct ac_timing){0};
                stats_since = now;
            } else {
                ac_log("stats: mode=plane view=%s frames=%u errors=%u opens=%u seq=%u",
                       ac_view_name(view), ac_eng.frames, ac_eng.push_errors, ac_eng.opens,
                       ac_eng.last_seq);
            }
            next_stats = now + AC_STATS_MS;
        }
        if (test_ready && ac_eng.open && ac_eng.shown) {
            if (ac_eng.conf.test_fps) {
                uint64_t end = ac_mono_us();
                uint64_t check_at = end + (uint64_t)ac_eng.conf.frame_ms * 1000u;
                uint64_t due = ac_test_deadline(&test, ac_eng.conf.test_fps);
                ac_sleep_until(due < check_at ? due : check_at);
                continue;
            }
            if (pushed)
                continue;
        }
        if (canvas_watch >= 0) {
            if (!ac_wait_canvas(canvas_watch, ac_eng.conf.frame_ms)) {
                close(canvas_watch);
                canvas_watch = -1;
                ac_log("canvas: inotify watch lost; polling");
            }
            continue;
        }
        usleep((on ? ac_eng.conf.frame_ms : AC_IDLE_MS) * 1000u);
    }
    if (canvas_watch >= 0)
        close(canvas_watch);
    ac_gui_apply(AC_VIEW_OFF, NULL);
    ac_punch_set_want(&ac_punch_st, false);   /* GUI thread restores on next BSP pass */
    ac_engine_close(&ac_eng, "mod exit");
    ac_close_inputs();
    return NULL;
}

/* ---- Mod entry ---------------------------------------------------------- */

static int ac_init(void)
{
    struct ac_image hal = {.name = AC_HAL_NAME};
    ac_log_fd = open(AC_LOG, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW |
                     O_NONBLOCK, 0600);
    if (ac_log_fd < 0)
        return -1;
    ac_log("init: analog-compositor 0.1.0 pid=%d", getpid());
    if (!wtfg3_flag_enabled(AC_FLAG)) {
        ac_log("disabled: opt-in flag absent");
        goto disabled;
    }
    if (!ac_is_glasses()) {
        ac_log("gate: process is not dji_glasses");
        goto disabled;
    }
    if (!ac_props_ok()) {
        ac_log("gate: device or firmware mismatch");
        goto disabled;
    }
    ac_hal_handle = ac_open_image(&hal, AC_HAL_BUILD_ID);
    if (!ac_hal_handle || !ac_check_probes(&hal))
        goto disabled;

    ac_engine_init(&ac_eng, NULL, ac_engine_log, NULL);
    if (!ac_gui_install(&hal))
        ac_log("gui: overlay unavailable; analog-compositor.conf mode=plane still works");
    atomic_store_explicit(&ac_run, true, memory_order_release);
    int error = pthread_create(&ac_thread, NULL, ac_worker, NULL);
    if (error) {
        atomic_store_explicit(&ac_run, false, memory_order_release);
        ac_log("init: worker failed error=%d", error);
        goto disabled;
    }
    ac_log("ready: waiting for analog-on (idle: no /dev/input, no display; gui hook %s)",
           ac_gui_installed ? "pass-through" : "absent");
    return 0;

disabled:
    if (ac_hal_handle) {
        dlclose(ac_hal_handle);
        ac_hal_handle = NULL;
    }
    ac_log("disabled: compositor inactive for this process");
    close(ac_log_fd);
    ac_log_fd = -1;
    return -1;
}

static void ac_exit(void)
{
    if (!atomic_exchange_explicit(&ac_run, false, memory_order_acq_rel))
        return;
    pthread_join(ac_thread, NULL);
    ac_punch_uninstall();
    ac_gui_uninstall();
    ac_log("exit: frames=%u errors=%u gui_draws=%u", ac_eng.frames, ac_eng.push_errors,
           atomic_load(&ac_gui_st.draws));
}

WTFG3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)
{
    static const wtfg3_mod_t mod = {
        .name = "analog-compositor",
        .version = "0.1.0",
        .api_version = WTFG3_MOD_API_VERSION,
        .init = ac_init,
        .exit = ac_exit,
    };
    return &mod;
}
