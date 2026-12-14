/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ew_panel_ew.h"

#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <link.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

enum { WTFG3_EW_PLATFORM = 2, WTFG3_EW_LIBRARY_COUNT };
/* The drawer scan runs on the GUI thread. 50 ms keeps the 100 ms continuity
 * rule of ew_panel_state.h with margin at a third of the former 16 ms cost. */
enum { WTFG3_SCAN_LIMIT = 2048, WTFG3_SCAN_DEPTH = 24, WTFG3_SAMPLE_MS = 50 };
enum { WTFG3_SETTLE_PASSES = 32, WTFG3_SETTLE_MS = 1000 };
/* Isolated deadline misses are discarded. A completed attempt clears the streak. */
enum { WTFG3_WALK_TIMEOUT_LIMIT = 3, WTFG3_SCAN_BACKOFF_MS = 100 };
/* Diagnostics: census on key presses, change lines, heartbeat, fail-safe. */
enum {
    WTFG3_CENSUS_LIMIT = 8192, WTFG3_CENSUS_DEPTH = 64, WTFG3_CENSUS_MS = 5000,
    WTFG3_DRAWER_LOG_MS = 1000, WTFG3_ALIVE_MS = 30000,
    WTFG3_SCAN_MAX_US = 3000, WTFG3_CENSUS_MAX_US = 4000,
};

enum wtfg3_scan_result {
    WTFG3_SCAN_IN_PROGRESS,
    WTFG3_SCAN_FOUND, WTFG3_SCAN_ABSENT, WTFG3_SCAN_DEPTH_LIMIT, WTFG3_SCAN_BUDGET_LIMIT,
    WTFG3_SCAN_DUPLICATE, WTFG3_SCAN_NO_ROOT, WTFG3_SCAN_NO_CLOCK, WTFG3_SCAN_OFF,
    WTFG3_SCAN_TIME_LIMIT,
};
static const char *const wtfg3_scan_names[] = {
    "in-progress", "found", "absent", "depth-24", "budget-2048", "duplicate", "no-root",
    "no-clock", "off", "time-limit",
};

struct wtfg3_scan_info {
    enum wtfg3_scan_result result;
    unsigned visited;
    unsigned max_depth;
    unsigned containers;
    int32_t distance[4];
    uint64_t us;
};

struct wtfg3_ew_image {
    const char *name;
    const char *build_id;
    uintptr_t bias;
    const ElfW(Phdr) *headers;
    size_t count;
    unsigned matches;
    char path[256];
    void *handle;
};

struct wtfg3_panel_target {
    const char *incremental;
    const char *gls_id;
    const char *platform_id;
    uintptr_t key_slot;
    uintptr_t bsp_slot;
    uintptr_t viewport_slot;
};

static const struct wtfg3_panel_target wtfg3_targets[] = {
    {"32055", "3d91065cf9e5307d5c4bce6e5fd313ac", "55ffda362369e7ed439bbb73e7d16a5c",
     0x6a3fec8, 0x6a3ff30, 0x6a3ffa0},
    {"38460", "54323da7526004b9e5c3d75d172539e5", "1c3dde6e1e41977c1b385cac7bc5923e",
     0x6cdfed0, 0x6cdff38, 0x6cdffa8},
};

static struct wtfg3_ew_image wtfg3_images[WTFG3_EW_LIBRARY_COUNT];
static const struct wtfg3_ew_panel_hooks *wtfg3_hooks;
typedef int (*wtfg3_key_fn)(int32_t *, uint8_t *);
typedef void (*wtfg3_bsp_fn)(void *, int32_t *, uint8_t *, int32_t *);
typedef void (*wtfg3_viewport_fn)(void *);
static _Atomic(wtfg3_key_fn) wtfg3_stock_key;
static _Atomic(wtfg3_bsp_fn) wtfg3_stock_bsp;
static _Atomic(wtfg3_viewport_fn) wtfg3_stock_done_viewport;
static void *(*wtfg3_cast)(void *, const void *);
static void *(*wtfg3_child)(void *, int32_t);
static int32_t (*wtfg3_distance)(void *);
static const void *wtfg3_root_class, *wtfg3_group_class, *wtfg3_container_class;
static atomic_bool wtfg3_ready;
static atomic_flag wtfg3_in_gui = ATOMIC_FLAG_INIT;
static _Thread_local void *wtfg3_gui_context;
static struct wtfg3_stock_observer wtfg3_observer;
static enum wtfg3_stock_state wtfg3_drawer_state;
static uintptr_t wtfg3_sampled_root;
static uint64_t wtfg3_sampled_ms = UINT64_MAX;
/* One-shot observability markers; they never change hook behavior. */
static atomic_flag wtfg3_seen_pass = ATOMIC_FLAG_INIT;
static atomic_flag wtfg3_seen_key = ATOMIC_FLAG_INIT;
static atomic_flag wtfg3_seen_outside_key = ATOMIC_FLAG_INIT;
/* GUI thread only, after ready. */
static bool wtfg3_scan_enabled = true;
static bool wtfg3_census_enabled = true;
static bool wtfg3_walks_paused;
static unsigned wtfg3_scan_timeouts, wtfg3_census_timeouts;
static uint64_t wtfg3_last_scan_timeout_ms;
static struct wtfg3_root_settle {
    void *root;
    uint64_t since_ms;
    uint64_t last_ms;
    unsigned long passes;
    bool logged;
} wtfg3_settle;
static struct wtfg3_scan_info wtfg3_logged_scan;
static bool wtfg3_logged_closed, wtfg3_logged_any;
static uint64_t wtfg3_drawer_log_ms, wtfg3_census_ms, wtfg3_alive_ms;
static unsigned wtfg3_drawer_suppressed;
static unsigned long wtfg3_passes, wtfg3_scans;
static uint64_t wtfg3_scan_max_us;

static int wtfg3_match_image(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    struct wtfg3_ew_image *image = data;
    if (!info->dlpi_name)
        return 0;
    const char *slash = strrchr(info->dlpi_name, '/');
    if (strcmp(slash ? slash + 1 : info->dlpi_name, image->name))
        return 0;
    if (++image->matches != 1)
        return 1;
    size_t length = strlen(info->dlpi_name);
    if (length >= sizeof(image->path))
        return 1;
    memcpy(image->path, info->dlpi_name, length + 1);
    image->bias = info->dlpi_addr;
    image->headers = info->dlpi_phdr;
    image->count = info->dlpi_phnum;
    return 0;
}

static bool wtfg3_elf_span(const struct wtfg3_ew_image *image, uintptr_t va,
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

/* Reads the first GNU build-id note of a PT_NOTE segment. A build-id that is
 * not 16 bytes ends the search for this segment. */
static bool wtfg3_note_build_id(const unsigned char *note, size_t len, char id[33])
{
    static const char hex[] = "0123456789abcdef";
    while (len >= sizeof(ElfW(Nhdr))) {
        ElfW(Nhdr) header;
        memcpy(&header, note, sizeof(header));
        note += sizeof(header);
        len -= sizeof(header);
        size_t name = ((size_t)header.n_namesz + 3) & ~(size_t)3;
        size_t desc = ((size_t)header.n_descsz + 3) & ~(size_t)3;
        if (name > len || desc > len - name)
            return false;
        if (header.n_type == NT_GNU_BUILD_ID && header.n_namesz == 4 &&
            !memcmp(note, "GNU", 4)) {
            if (header.n_descsz != 16)
                return false;
            for (size_t i = 0; i < 16; ++i) {
                id[2 * i] = hex[note[name + i] >> 4];
                id[2 * i + 1] = hex[note[name + i] & 15];
            }
            id[32] = '\0';
            return true;
        }
        note += name + desc;
        len -= name + desc;
    }
    return false;
}

static bool wtfg3_open_image(struct wtfg3_ew_image *image)
{
    dl_iterate_phdr(wtfg3_match_image, image);
    if (image->matches != 1 || !image->headers) {
        wtfg3_log(WTFG3_LOG_WARN, "gate: %s mapped=%u%s", image->name, image->matches,
                 image->matches == 1 ? ", path too long" : ", need exactly 1");
        return false;
    }
    image->handle = dlopen(image->path, RTLD_NOW | RTLD_NOLOAD);
    if (!image->handle) {
        const char *error = dlerror();
        wtfg3_log(WTFG3_LOG_WARN, "gate: %s NOLOAD failed: %s", image->path,
                 error ? error : "?");
        return false;
    }
    char found[33] = "none";
    for (size_t i = 0; i < image->count; ++i) {
        const ElfW(Phdr) *ph = &image->headers[i];
        char id[33];
        if (ph->p_type == PT_NOTE && ph->p_filesz <= ph->p_memsz &&
            wtfg3_elf_span(image, ph->p_vaddr, ph->p_filesz, PT_LOAD, PF_R) &&
            wtfg3_note_build_id((const void *)(image->bias + ph->p_vaddr), ph->p_filesz, id)) {
            memcpy(found, id, sizeof(found));
            if (!strcmp(id, image->build_id)) {
                wtfg3_log(WTFG3_LOG_INFO, "gate: %s build-id %s ok", image->path, id);
                return true;
            }
        }
    }
    wtfg3_log(WTFG3_LOG_WARN, "gate: %s build-id %s, expected %s", image->path, found,
             image->build_id);
    return false;
}

static void *wtfg3_ew_symbol(const struct wtfg3_ew_image *image,
                           const char *symbol, bool function)
{
    void *address = dlsym(image->handle, symbol);
    uintptr_t va = (uintptr_t)address - image->bias;
    if (address && wtfg3_elf_span(image, va, 1, PT_LOAD, PF_R | (function ? PF_X : 0)))
        return address;
    wtfg3_log(WTFG3_LOG_WARN, "bind: %s %s in %s", symbol,
             address ? "outside its segment" : "absent", image->name);
    return NULL;
}

void *wtfg3_ew_panel_symbol(enum wtfg3_ew_library library, const char *symbol, bool function)
{
    return wtfg3_ew_symbol(&wtfg3_images[library], symbol, function);
}

bool wtfg3_ew_panel_mapped(enum wtfg3_ew_library library, const void *address, size_t size,
                          bool code)
{
    if ((unsigned)library >= WTFG3_EW_LIBRARY_COUNT)
        return false;
    const struct wtfg3_ew_image *image = &wtfg3_images[library];
    uintptr_t at = (uintptr_t)address;
    if (!image->handle || !image->headers || !size || at < image->bias)
        return false;
    return wtfg3_elf_span(image, at - image->bias, size, PT_LOAD, PF_R | (code ? PF_X : 0));
}

enum wtfg3_stock_state wtfg3_ew_panel_stock_state(void)
{
    return wtfg3_drawer_state;
}

/* libew_gls.so 38460 (CONTROL_PANEL_NATIVE_MENU.md §9.1): CoreView.Owner,
 * CoreGroup.Focus (CoreGroup_OnSetFocus) and the DuOSDView embedded in
 * DuFPVApplication (DuFPVApplication_onCursorKey compares Focus with it). */
enum { WTFG3_VIEW_OWNER_FIELD = 48, WTFG3_GROUP_FOCUS = 152, WTFG3_FPV_OSD_VIEW = 0x5bf8 };
static const void *wtfg3_app_class, *wtfg3_osd_class;

bool wtfg3_ew_panel_focus_bind(void)
{
    wtfg3_app_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuFPVApplication", false);
    wtfg3_osd_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuOSDView", false);
    return wtfg3_app_class && wtfg3_osd_class;
}

static void *wtfg3_field(const void *object, size_t offset)
{
    void *value;
    memcpy(&value, (const unsigned char *)object + offset, sizeof(value));
    return value;
}

enum wtfg3_stock_focus wtfg3_ew_panel_stock_focus(void *root, void **focus)
{
    *focus = NULL;
    if (!root || !wtfg3_cast || !wtfg3_app_class || !wtfg3_osd_class ||
        wtfg3_cast(root, wtfg3_app_class) != root)
        return WTFG3_FOCUS_UNKNOWN;
    /* The layout is checked by value: the embedded base layer must carry the
     * exact DuOSDView vmt and belong to the root. Nothing else is cast. */
    void *base = (unsigned char *)root + WTFG3_FPV_OSD_VIEW;
    if (wtfg3_field(base, 0) != wtfg3_osd_class ||
        wtfg3_field(base, WTFG3_VIEW_OWNER_FIELD) != root)
        return WTFG3_FOCUS_UNKNOWN;
    *focus = wtfg3_field(root, WTFG3_GROUP_FOCUS);
    return *focus == base ? WTFG3_FOCUS_BASE : WTFG3_FOCUS_OVERLAY;
}

static bool wtfg3_resolve(void)
{
    wtfg3_key_fn key = wtfg3_ew_symbol(&wtfg3_images[WTFG3_EW_PLATFORM], "EwBspGetKeyCommand", true);
    wtfg3_bsp_fn bsp = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "EwBspKeyEventProcess", true);
    atomic_store_explicit(&wtfg3_stock_key, key, memory_order_release);
    atomic_store_explicit(&wtfg3_stock_bsp, bsp, memory_order_release);
    wtfg3_cast = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwCastObject", true);
    wtfg3_child = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "CoreGroup_GetViewAtIndex", true);
    wtfg3_distance = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "DuDrawerDrawer_OnGetCurrentDistance", true);
    wtfg3_root_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_CoreRoot", false);
    wtfg3_group_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_CoreGroup", false);
    wtfg3_container_class = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "__vmt_DuDrawerContainer", false);
    return key && bsp && wtfg3_cast && wtfg3_child && wtfg3_distance &&
           wtfg3_root_class && wtfg3_group_class && wtfg3_container_class;
}

/* Borrow the active root from the GUI context on each call. */
static void *wtfg3_current_root(void)
{
    void *root;
    memcpy(&root, wtfg3_gui_context, sizeof(root));
    return wtfg3_cast(root, wtfg3_root_class);
}

static uint64_t wtfg3_now_us(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return UINT64_MAX;
    return (uint64_t)time.tv_sec * 1000000 + (uint64_t)time.tv_nsec / 1000;
}

static uint64_t wtfg3_now(void)
{
    uint64_t us = wtfg3_now_us();
    return us == UINT64_MAX ? UINT64_MAX : us / 1000;
}

struct wtfg3_walk_time {
    uint64_t start_us;
    uint64_t limit_us;
    uint64_t elapsed_us;
    enum wtfg3_scan_result stop;
};

/* Cooperative deadline: check before each EW call, and check the final
 * return before accepting its result. An EW call already in flight can overrun. */
static bool wtfg3_walk_check(struct wtfg3_walk_time *time)
{
    if (time->stop)
        return false;
    uint64_t now = wtfg3_now_us();
    if (now == UINT64_MAX || now < time->start_us ||
        now - time->start_us < time->elapsed_us) {
        time->stop = WTFG3_SCAN_NO_CLOCK;
        return false;
    }
    time->elapsed_us = now - time->start_us;
    if (time->elapsed_us >= time->limit_us) {
        time->stop = WTFG3_SCAN_TIME_LIMIT;
        return false;
    }
    return true;
}

/* Same outcome as before; info records why a scan gave up. */
static bool wtfg3_find_container(void *node, unsigned depth, unsigned *budget, void **result,
                                struct wtfg3_scan_info *info, struct wtfg3_walk_time *time)
{
    if (!wtfg3_walk_check(time))
        return false;
    if (depth == WTFG3_SCAN_DEPTH) {
        info->result = WTFG3_SCAN_DEPTH_LIMIT;
        return false;
    }
    if (!*budget) {
        info->result = WTFG3_SCAN_BUDGET_LIMIT;
        return false;
    }
    --*budget;
    ++info->visited;
    if (depth > info->max_depth)
        info->max_depth = depth;
    if (wtfg3_cast(node, wtfg3_container_class)) {
        ++info->containers;
        if (*result) {
            info->result = WTFG3_SCAN_DUPLICATE;
            return false;
        }
        *result = node;
    }
    if (!wtfg3_walk_check(time))
        return false;
    if (!wtfg3_cast(node, wtfg3_group_class))
        return true;
    for (int32_t i = 0; ; ++i) {
        if (!wtfg3_walk_check(time))
            return false;
        void *child = wtfg3_child(node, i);
        if (!child)
            return true;
        if (!wtfg3_find_container(child, depth + 1, budget, result, info, time))
            return false;
    }
}

struct wtfg3_census {
    unsigned nodes;
    unsigned max_depth;
    unsigned containers;
    unsigned deep_groups;
    unsigned container_depth[4];
    bool budget_hit;
};

/* Diagnostic walk with wider limits that never stops at a duplicate. */
static void wtfg3_census_walk(void *node, unsigned depth, struct wtfg3_census *census,
                             struct wtfg3_walk_time *time)
{
    if (!wtfg3_walk_check(time))
        return;
    if (census->nodes == WTFG3_CENSUS_LIMIT) {
        census->budget_hit = true;
        return;
    }
    ++census->nodes;
    if (depth > census->max_depth)
        census->max_depth = depth;
    if (wtfg3_cast(node, wtfg3_container_class)) {
        if (census->containers < 4)
            census->container_depth[census->containers] = depth;
        ++census->containers;
    }
    if (!wtfg3_walk_check(time))
        return;
    if (!wtfg3_cast(node, wtfg3_group_class))
        return;
    if (depth + 1 == WTFG3_CENSUS_DEPTH) {
        ++census->deep_groups;
        return;
    }
    for (int32_t i = 0; !census->budget_hit; ++i) {
        if (!wtfg3_walk_check(time))
            return;
        void *child = wtfg3_child(node, i);
        if (!child)
            return;
        wtfg3_census_walk(child, depth + 1, census, time);
    }
}

static bool wtfg3_scan_changed(const struct wtfg3_scan_info *info, bool closed)
{
    if (!wtfg3_logged_any || wtfg3_logged_closed != closed)
        return true;
    if (wtfg3_logged_scan.result != info->result ||
        wtfg3_logged_scan.containers != info->containers)
        return true;
    return memcmp(wtfg3_logged_scan.distance, info->distance, sizeof(info->distance)) != 0;
}

/* Logs a drawer line when the outcome changes, at most once per second. */
static void wtfg3_report_scan(const struct wtfg3_scan_info *info, bool closed, uint64_t now)
{
    if (!wtfg3_scan_changed(info, closed))
        return;
    if (wtfg3_logged_any && now - wtfg3_drawer_log_ms < WTFG3_DRAWER_LOG_MS &&
        info->result != WTFG3_SCAN_TIME_LIMIT && info->result != WTFG3_SCAN_NO_CLOCK) {
        ++wtfg3_drawer_suppressed;
        return;
    }
    wtfg3_log(WTFG3_LOG_INFO, "drawer: scan=%s visited=%u depth=%u containers=%u"
             " dist=%" PRId32 ",%" PRId32 ",%" PRId32 ",%" PRId32 " closed=%d us=%" PRIu64
             " changes_skipped=%u", wtfg3_scan_names[info->result], info->visited,
             info->max_depth, info->containers, info->distance[0], info->distance[1],
             info->distance[2], info->distance[3], closed, info->us, wtfg3_drawer_suppressed);
    wtfg3_logged_scan = *info;
    wtfg3_logged_closed = closed;
    wtfg3_logged_any = true;
    wtfg3_drawer_log_ms = now;
    wtfg3_drawer_suppressed = 0;
}

/* GUI thread. Return true if the scan ran within its deadline, allowing census.
 * resume names the trace stage to restore after the scan. */
static bool wtfg3_sample(void *root, uint64_t now, bool key_event, const char *resume)
{
    /* A timed-out sample already cleared the observation. The cooldown also
     * applies to keys and suppresses their optional census. */
    if (wtfg3_scan_enabled && wtfg3_scan_timeouts && now != UINT64_MAX &&
        now >= wtfg3_last_scan_timeout_ms &&
        now - wtfg3_last_scan_timeout_ms < WTFG3_SCAN_BACKOFF_MS * wtfg3_scan_timeouts)
        return false;
    if (!key_event && wtfg3_sampled_root == (uintptr_t)root && now != UINT64_MAX &&
        now >= wtfg3_sampled_ms && now - wtfg3_sampled_ms < WTFG3_SAMPLE_MS)
        return false;
    wtfg3_sampled_root = (uintptr_t)root;
    wtfg3_sampled_ms = now;

    /* Both stock DuDrawerContainer constructors instantiate these four drawers. */
    static const size_t drawers[] = {792, 1352, 1912, 2472};
    struct wtfg3_scan_info info = {
        .result = WTFG3_SCAN_ABSENT, .distance = {-1, -1, -1, -1}
    };
    void *container = NULL;
    bool closed = false;
    bool within_deadline = false;
    if (!wtfg3_scan_enabled) {
        info.result = WTFG3_SCAN_OFF;
    } else if (!root) {
        info.result = WTFG3_SCAN_NO_ROOT;
    } else if (now == UINT64_MAX) {
        info.result = WTFG3_SCAN_NO_CLOCK;
    } else {
        wtfg3_trace_stage("scan");
        struct wtfg3_walk_time time = {.start_us = wtfg3_now_us(), .limit_us = WTFG3_SCAN_MAX_US};
        unsigned budget = WTFG3_SCAN_LIMIT;
        if (!wtfg3_find_container(root, 0, &budget, &container, &info, &time))
            container = NULL;
        if (container) {
            info.result = WTFG3_SCAN_FOUND;
            closed = true;
            for (size_t i = 0; i < sizeof(drawers) / sizeof(drawers[0]); ++i) {
                if (!wtfg3_walk_check(&time))
                    break;
                info.distance[i] = wtfg3_distance((unsigned char *)container + drawers[i]);
                closed &= info.distance[i] == 0;
            }
        }
        within_deadline = wtfg3_walk_check(&time);
        if (!within_deadline) {
            info.result = time.stop;
            container = NULL;
            closed = false;
        }
        info.us = time.elapsed_us;
        ++wtfg3_scans;
        if (info.us > wtfg3_scan_max_us)
            wtfg3_scan_max_us = info.us;
        wtfg3_trace_stage(resume);
        if (time.stop == WTFG3_SCAN_TIME_LIMIT) {
            wtfg3_last_scan_timeout_ms = now;
            ++wtfg3_scan_timeouts;
            wtfg3_scan_enabled = wtfg3_scan_timeouts < WTFG3_WALK_TIMEOUT_LIMIT;
            if (wtfg3_scan_enabled)
                wtfg3_log(WTFG3_LOG_WARN, "drawer: scan time-limit after %" PRIu64
                         " us, retry in %u ms (%u/%d consecutive)",
                         info.us, WTFG3_SCAN_BACKOFF_MS * wtfg3_scan_timeouts,
                         wtfg3_scan_timeouts, WTFG3_WALK_TIMEOUT_LIMIT);
        } else {
            wtfg3_scan_timeouts = 0;
            if (time.stop == WTFG3_SCAN_NO_CLOCK)
                wtfg3_scan_enabled = false;
        }
        if (!wtfg3_scan_enabled)
            wtfg3_log(WTFG3_LOG_WARN, "fail-safe: drawer scan %s after %" PRIu64
                     " us, walks disabled for this session", wtfg3_scan_names[time.stop], info.us);
    }
    wtfg3_drawer_state = wtfg3_stock_update(&wtfg3_observer, (uintptr_t)root,
                                         (uintptr_t)container, closed, now);
    if (now != UINT64_MAX)
        wtfg3_report_scan(&info, closed, now);
    return within_deadline;
}

/* GUI thread, just before a walk would run: the mod may pause both walks
 * (control-panel does while its panel is attached, so the scan never visits
 * its views). A pause drops the observation and logs each transition. */
static bool wtfg3_pause_walks(void)
{
    bool paused = wtfg3_scan_enabled && wtfg3_hooks && wtfg3_hooks->walks_paused &&
                  wtfg3_hooks->walks_paused();
    if (paused != wtfg3_walks_paused) {
        wtfg3_walks_paused = paused;
        wtfg3_log(WTFG3_LOG_INFO, "drawer: walks %s", paused ? "paused by the mod" : "resumed");
    }
    if (paused) {
        wtfg3_observer = (struct wtfg3_stock_observer){0};
        wtfg3_drawer_state = WTFG3_STOCK_UNKNOWN;
        wtfg3_sampled_ms = UINT64_MAX;
    }
    return paused;
}

/* The BSP pass count includes the current pass, so require > to ensure the
 * preceding passes completed. Key callbacks in a drain never advance it. */
static bool wtfg3_sample_settled(void *root, uint64_t now, bool key_event, const char *resume)
{
    if (root != wtfg3_settle.root || !root || now == UINT64_MAX || now < wtfg3_settle.last_ms)
        wtfg3_settle = (struct wtfg3_root_settle){.root = root, .since_ms = now};
    wtfg3_settle.last_ms = now;
    if (!key_event && root && now != UINT64_MAX)
        ++wtfg3_settle.passes;
    if (!root || now == UINT64_MAX || wtfg3_settle.passes <= WTFG3_SETTLE_PASSES ||
        now - wtfg3_settle.since_ms < WTFG3_SETTLE_MS) {
        wtfg3_observer = (struct wtfg3_stock_observer){0};
        wtfg3_drawer_state = WTFG3_STOCK_UNKNOWN;
        wtfg3_sampled_ms = UINT64_MAX;
        return false;
    }
    if (!wtfg3_settle.logged && wtfg3_scan_enabled) {
        wtfg3_log(WTFG3_LOG_INFO, "gui: drawer walks armed after %lu completed passes and %" PRIu64
                 " ms", wtfg3_settle.passes - 1, now - wtfg3_settle.since_ms);
        wtfg3_settle.logged = true;
    }
    if (wtfg3_pause_walks())
        return false;
    return wtfg3_sample(root, now, key_event, resume);
}

static void wtfg3_run_census(void *root, uint64_t now)
{
    if (!wtfg3_census_enabled || !wtfg3_scan_enabled || !root || now == UINT64_MAX ||
        (wtfg3_census_ms && now - wtfg3_census_ms < WTFG3_CENSUS_MS))
        return;
    wtfg3_census_ms = now;
    wtfg3_trace_stage("census");
    struct wtfg3_census census = {0};
    struct wtfg3_walk_time time = {.start_us = wtfg3_now_us(), .limit_us = WTFG3_CENSUS_MAX_US};
    wtfg3_census_walk(root, 0, &census, &time);
    (void)wtfg3_walk_check(&time);
    wtfg3_trace_stage("key");
    wtfg3_log(WTFG3_LOG_INFO, "drawer: census nodes=%u%s max_depth=%u%s containers=%u"
             " at_depth=%d,%d,%d,%d us=%" PRIu64 "%s%s%s", census.nodes,
             census.budget_hit ? "+ (limit 8192)" : "", census.max_depth,
             census.deep_groups ? "+ (limit 64)" : "", census.containers,
             census.containers > 0 ? (int)census.container_depth[0] : -1,
             census.containers > 1 ? (int)census.container_depth[1] : -1,
             census.containers > 2 ? (int)census.container_depth[2] : -1,
             census.containers > 3 ? (int)census.container_depth[3] : -1, time.elapsed_us,
             time.stop ? " (" : "", time.stop ? wtfg3_scan_names[time.stop] : "",
             time.stop ? ")" : "");
    /* The existing census interval gives it a separate 5 s retry delay. */
    if (time.stop == WTFG3_SCAN_TIME_LIMIT)
        ++wtfg3_census_timeouts;
    else
        wtfg3_census_timeouts = 0;
    if (time.stop == WTFG3_SCAN_NO_CLOCK || wtfg3_census_timeouts >= WTFG3_WALK_TIMEOUT_LIMIT) {
        wtfg3_census_enabled = false;
        wtfg3_log(WTFG3_LOG_WARN, "fail-safe: census %s, disabled for this session",
                 wtfg3_scan_names[time.stop]);
    }
}

static int wtfg3_key_hook(int32_t *key, uint8_t *edge)
{
    wtfg3_key_fn original = atomic_load_explicit(&wtfg3_stock_key, memory_order_acquire);
    int result = original(key, edge);
    if (!wtfg3_gui_context || !key || !edge || result != 0) {
        /* wtfg3_log() preserves errno and is only used here once ready. */
        if (result == 0 && !wtfg3_gui_context && key && edge &&
            atomic_load_explicit(&wtfg3_ready, memory_order_acquire) &&
            !atomic_flag_test_and_set_explicit(&wtfg3_seen_outside_key, memory_order_relaxed))
            wtfg3_log(WTFG3_LOG_WARN, "gui: key ew=%" PRId32 " outside EwBspKeyEventProcess,"
                     " not observed", *key);
        return result;
    }
    wtfg3_trace_stage("key");
    wtfg3_trace_key();
    if (!atomic_flag_test_and_set_explicit(&wtfg3_seen_key, memory_order_relaxed))
        wtfg3_log(WTFG3_LOG_INFO, "gui: first key event through the EwBspGetKeyCommand slot");
    const int stock_errno = errno;
    uint64_t now = wtfg3_now();
    void *root = wtfg3_current_root();
    bool scanned = wtfg3_sample_settled(root, now, true, "key");
    if (scanned && *edge == 1)
        wtfg3_run_census(root, now);
    bool consumed = wtfg3_hooks->key(root, *key, *edge, wtfg3_drawer_state, now);
    wtfg3_trace_stage("stock");
    errno = stock_errno;
    /* A consumed key ends this BSP drain. Stock polls again on the next tick. */
    return consumed ? -1 : result;
}

static void wtfg3_bsp_hook(void *context, int32_t *key, uint8_t *edge, int32_t *changed)
{
    wtfg3_bsp_fn original = atomic_load_explicit(&wtfg3_stock_bsp, memory_order_acquire);
    if (!context || !atomic_load_explicit(&wtfg3_ready, memory_order_acquire) ||
        atomic_flag_test_and_set_explicit(&wtfg3_in_gui, memory_order_acquire)) {
        void *outer = wtfg3_gui_context;
        wtfg3_gui_context = NULL;
        original(context, key, edge, changed);
        wtfg3_gui_context = outer;
        return;
    }

    const int previous_errno = errno;
    wtfg3_trace_stage("bsp");
    wtfg3_gui_context = context;
    void *root = wtfg3_current_root();
    if (!atomic_flag_test_and_set_explicit(&wtfg3_seen_pass, memory_order_relaxed)) {
        wtfg3_log(WTFG3_LOG_INFO, "gui: first EwBspKeyEventProcess pass root=%s",
                 root ? "CoreRoot" : "absent");
        if (wtfg3_scan_enabled)
            wtfg3_log(WTFG3_LOG_INFO, "gui: drawer walks deferred (%d completed passes, %d ms)",
                     WTFG3_SETTLE_PASSES, WTFG3_SETTLE_MS);
    }
    uint64_t now = wtfg3_now();
    ++wtfg3_passes;
    wtfg3_trace_pass(now == UINT64_MAX ? 0 : now);
    if (now != UINT64_MAX && (wtfg3_passes == 1 || now - wtfg3_alive_ms >= WTFG3_ALIVE_MS)) {
        wtfg3_log(WTFG3_LOG_INFO, "gui: alive passes=%lu scans=%lu max_scan_us=%" PRIu64,
                 wtfg3_passes, wtfg3_scans, wtfg3_scan_max_us);
        wtfg3_alive_ms = now;
        wtfg3_scan_max_us = 0;
    }
    (void)wtfg3_sample_settled(root, now, false, "bsp");
    if (wtfg3_hooks->frame) {
        wtfg3_trace_stage("frame");
        wtfg3_hooks->frame(root, now);
    }
    errno = previous_errno;
    wtfg3_trace_stage("stock");
    original(context, key, edge, changed);
    wtfg3_trace_stage("idle");
    wtfg3_gui_context = NULL;
    atomic_flag_clear_explicit(&wtfg3_in_gui, memory_order_release);
}

static void wtfg3_viewport_hook(void *viewport)
{
    wtfg3_viewport_fn original = atomic_load_explicit(&wtfg3_stock_done_viewport,
                                                     memory_order_acquire);
    if (atomic_load_explicit(&wtfg3_ready, memory_order_acquire)) {
        const int previous_errno = errno;
        wtfg3_trace_stage("teardown");
        wtfg3_log(WTFG3_LOG_INFO, "gui: EwDoneViewport, tearing down");
        wtfg3_hooks->teardown();
        wtfg3_trace_stage("idle");
        errno = previous_errno;
    }
    original(viewport);
}

static bool wtfg3_page_readonly(uintptr_t page, size_t size)
{
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps) {
        wtfg3_log(WTFG3_LOG_WARN, "slots: /proc/self/maps unavailable errno=%d", errno);
        return false;
    }
    bool readable = false;
    char line[512];
    char found[5] = "none";
    while (fgets(line, sizeof(line), maps)) {
        uintptr_t start, end;
        char mode[5];
        if (sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %4s", &start, &end, mode) == 3 &&
            start <= page && page < end && size <= end - page) {
            readable = !strcmp(mode, "r--p");
            memcpy(found, mode, sizeof(found));
            break;
        }
    }
    fclose(maps);
    if (!readable)
        wtfg3_log(WTFG3_LOG_WARN, "slots: RELRO page mode=%s, expected r--p", found);
    return readable;
}

static bool wtfg3_replace(uintptr_t *slot, uintptr_t expected, uintptr_t value)
{
    return __atomic_compare_exchange_n(slot, &expected, value, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

struct wtfg3_relro_slot {
    uintptr_t va;
    uintptr_t original;
    uintptr_t replacement;
};

/* All selected slots reside on the same stock RELRO page. */
static bool wtfg3_install_hooks(const struct wtfg3_panel_target *target)
{
    const struct wtfg3_ew_image *gls = &wtfg3_images[WTFG3_EW_GLS];
    const size_t slot_size = sizeof(uintptr_t);
    const size_t page_size = 4096;
    const long system_page_size = sysconf(_SC_PAGESIZE);
    if (system_page_size != (long)page_size) {
        wtfg3_log(WTFG3_LOG_WARN, "slots: page size %ld, expected 4096", system_page_size);
        return false;
    }

    const struct wtfg3_relro_slot slots[] = {
        {target->key_slot, (uintptr_t)atomic_load_explicit(&wtfg3_stock_key, memory_order_relaxed),
         (uintptr_t)wtfg3_key_hook},
        {target->bsp_slot, (uintptr_t)atomic_load_explicit(&wtfg3_stock_bsp, memory_order_relaxed),
         (uintptr_t)wtfg3_bsp_hook},
        {target->viewport_slot,
         (uintptr_t)atomic_load_explicit(&wtfg3_stock_done_viewport, memory_order_relaxed),
         (uintptr_t)wtfg3_viewport_hook},
    };
    size_t count = wtfg3_hooks->teardown ? 3 : 2;
    uintptr_t page_mask = ~(uintptr_t)(page_size - 1);
    uintptr_t page = (gls->bias + slots[0].va) & page_mask;
    if (!wtfg3_page_readonly(page, page_size))
        return false;
    for (size_t i = 0; i < count; ++i) {
        const struct wtfg3_relro_slot *slot = &slots[i];
        uintptr_t address = gls->bias + slot->va;
        if (!slot->original || address % slot_size || (address & page_mask) != page ||
            !wtfg3_elf_span(gls, slot->va, slot_size, PT_GNU_RELRO, 0)) {
            wtfg3_log(WTFG3_LOG_WARN, "slots: va=0x%" PRIxPTR " not on the RELRO page", slot->va);
            return false;
        }
        uintptr_t current = __atomic_load_n((uintptr_t *)address, __ATOMIC_ACQUIRE);
        if (current != slot->original) {
            wtfg3_log(WTFG3_LOG_WARN, "slots: va=0x%" PRIxPTR " holds 0x%" PRIxPTR
                     ", expected stock 0x%" PRIxPTR, slot->va, current, slot->original);
            return false;
        }
    }
    if (mprotect((void *)page, page_size, PROT_READ | PROT_WRITE) != 0) {
        wtfg3_log(WTFG3_LOG_WARN, "slots: mprotect RW errno=%d", errno);
        return false;
    }

    size_t written = 0;
    for (; written < count; ++written) {
        const struct wtfg3_relro_slot *slot = &slots[written];
        if (!wtfg3_replace((uintptr_t *)(gls->bias + slot->va), slot->original, slot->replacement))
            break;
    }
    if (written == count && mprotect((void *)page, page_size, PROT_READ) == 0) {
        wtfg3_log(WTFG3_LOG_INFO, "slots: %zu installed (key, bsp%s), RELRO restored", count,
                 count == 3 ? ", viewport" : "");
        return true;
    }
    if (written == count)
        wtfg3_log(WTFG3_LOG_WARN, "slots: mprotect RO errno=%d, rolling back", errno);
    else
        wtfg3_log(WTFG3_LOG_WARN, "slots: va=0x%" PRIxPTR " changed during install, rolling back",
                 slots[written].va);

    while (written) {
        const struct wtfg3_relro_slot *slot = &slots[--written];
        (void)wtfg3_replace((uintptr_t *)(gls->bias + slot->va), slot->replacement, slot->original);
    }
    if (mprotect((void *)page, page_size, PROT_READ) != 0)
        wtfg3_log(WTFG3_LOG_ERROR, "slots: RELRO restore failed errno=%d", errno);
    return false;
}

static const struct wtfg3_panel_target *wtfg3_get_target(void)
{
    char device[PROP_VALUE_MAX] = "";
    char build[PROP_VALUE_MAX] = "";
    int device_length = __system_property_get("ro.product.device", device);
    int build_length = __system_property_get("ro.build.version.incremental", build);
    wtfg3_log(WTFG3_LOG_INFO, "target: ro.product.device=%s ro.build.version.incremental=%s",
             device_length > 0 ? device : "(unset)", build_length > 0 ? build : "(unset)");
    if (device_length <= 0 || strcmp(device, "e3t_zv902") || build_length <= 0)
        return NULL;
    for (size_t i = 0; i < sizeof(wtfg3_targets) / sizeof(wtfg3_targets[0]); ++i) {
        if (!strcmp(build, wtfg3_targets[i].incremental))
            return &wtfg3_targets[i];
    }
    return NULL;
}

int wtfg3_ew_panel_start(const struct wtfg3_ew_panel_hooks *hooks)
{
    const struct wtfg3_panel_target *target = wtfg3_get_target();
    if (!target) {
        wtfg3_log(WTFG3_LOG_WARN, "disabled: unsupported device or firmware");
        return -1;
    }
    wtfg3_log(WTFG3_LOG_INFO, "target: G3 build %s supported", target->incremental);
    /* The walks are an opt-in diagnostic; the fail-safe below can only turn
     * requested walks off, never on. */
    wtfg3_scan_enabled = hooks->drawer_scan;
    wtfg3_walks_paused = false;
    if (!wtfg3_scan_enabled)
        wtfg3_log(WTFG3_LOG_INFO, "drawer: walks off (opt-in diagnostic not requested)");
    char previous[WTFG3_TRACE_PREVIOUS_MAX];
    if (hooks->trace_path && wtfg3_trace_open(hooks->trace_path, previous, sizeof(previous))) {
        char stage[9];
        if (!previous[0]) {
            wtfg3_log(WTFG3_LOG_INFO, "trace: no previous session");
        } else if (wtfg3_trace_ended_in_hook(previous, stage)) {
            /* Fail-safe: the last process died inside our GUI code. Keep the
             * key observation but skip the drawer walk for this session. */
            wtfg3_scan_enabled = false;
            wtfg3_log(WTFG3_LOG_WARN, "trace: previous session ended inside stage=%s: %s",
                     stage, previous);
            wtfg3_log(WTFG3_LOG_WARN, "fail-safe: drawer scan disabled for this session");
        } else {
            wtfg3_log(WTFG3_LOG_INFO, "trace: previous session ended in stage=%s: %s",
                     stage[0] ? stage : "?", previous);
        }
    } else if (hooks->trace_path) {
        wtfg3_scan_enabled = false;
        wtfg3_log(WTFG3_LOG_WARN, "fail-safe: drawer scan disabled without crash trace");
    }
    wtfg3_hooks = hooks;
    wtfg3_images[WTFG3_EW_GLS] = (struct wtfg3_ew_image){
        .name = "libew_gls.so", .build_id = target->gls_id
    };
    wtfg3_images[WTFG3_EW_RUNTIME] = (struct wtfg3_ew_image){
        .name = "libewrte_gfx_soft.11.00.so", .build_id = "f1662405458f0826d78484cade290068"
    };
    wtfg3_images[WTFG3_EW_PLATFORM] = (struct wtfg3_ew_image){
        .name = "libewplatform_unity.so", .build_id = target->platform_id
    };
    for (size_t i = 0; i < WTFG3_EW_LIBRARY_COUNT; ++i) {
        if (!wtfg3_open_image(&wtfg3_images[i])) {
            wtfg3_log(WTFG3_LOG_WARN, "disabled: image gate %s", wtfg3_images[i].name);
            goto disabled;
        }
    }
    if (!wtfg3_resolve()) {
        wtfg3_log(WTFG3_LOG_WARN, "disabled: required EW bindings absent");
        goto disabled;
    }
    wtfg3_log(WTFG3_LOG_INFO, "bind: shared EW symbols verified");
    if (hooks->bind) {
        if (!hooks->bind()) {
            wtfg3_log(WTFG3_LOG_WARN, "disabled: required EW bindings absent");
            goto disabled;
        }
        wtfg3_log(WTFG3_LOG_INFO, "bind: mod EW symbols verified");
    }
    if (hooks->teardown) {
        wtfg3_viewport_fn teardown = wtfg3_ew_panel_symbol(WTFG3_EW_RUNTIME, "EwDoneViewport", true);
        if (!teardown) {
            wtfg3_log(WTFG3_LOG_WARN, "disabled: viewport binding absent");
            goto disabled;
        }
        atomic_store_explicit(&wtfg3_stock_done_viewport, teardown, memory_order_release);
        wtfg3_log(WTFG3_LOG_INFO, "bind: EwDoneViewport verified");
    }
    /* GUI callbacks may run as soon as a slot changes; from here on lines
     * only queue for the worker. */
    if (wtfg3_log_start_worker())
        wtfg3_log(WTFG3_LOG_INFO, "log: worker running");
    if (!wtfg3_install_hooks(target)) {
        /* A callback may already have entered a pass-through wrapper. The DSO
         * uses NODELETE and its stock image references live for this process. */
        wtfg3_log(WTFG3_LOG_WARN, "disabled: stock relocation gate");
        return -1;
    }
    wtfg3_trace_stage("idle");
    atomic_store_explicit(&wtfg3_ready, true, memory_order_release);
    wtfg3_log(WTFG3_LOG_INFO, "ready: G3 EW bindings verified");
    return 0;

disabled:
    for (size_t i = 0; i < WTFG3_EW_LIBRARY_COUNT; ++i) {
        if (wtfg3_images[i].handle)
            dlclose(wtfg3_images[i].handle);
    }
    return -1;
}
