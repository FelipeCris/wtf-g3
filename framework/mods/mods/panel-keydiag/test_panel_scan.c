/* SPDX-License-Identifier: MIT */
/* Host test for the drawer scan diagnostics, the census, the crash trace and
 * the fail-safes of ew_panel_ew.c. Fake EW objects stand in for the views.
 * Build with -DWTFG3_PANEL_DIR pointing at a scratch directory. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fake_clock_gettime(clockid_t clock, struct timespec *time);
#define clock_gettime fake_clock_gettime
#include "ew_panel_ew.c"
#undef clock_gettime
#include "control_panel_runtime.h"
#include <android/log.h>
#include <sys/system_properties.h>

int __android_log_write(int priority, const char *tag, const char *text)
{
    (void)priority;
    (void)tag;
    (void)text;
    return 0;
}

int __system_property_get(const char *name, char *value)
{
    snprintf(value, PROP_VALUE_MAX, "%s",
             !strcmp(name, "ro.product.device") ? "e3t_zv902" : "38460");
    return (int)strlen(value);
}

/* ---- fake EW view tree ------------------------------------------------- */

enum { MAX_NODES = 12000, MAX_CHILDREN = 64 };
struct fake_node {
    bool group;
    bool container;
    int32_t children;
    struct fake_node *child[MAX_CHILDREN];
    unsigned char body[3000]; /* Drawer distances live at +792/+1352/... +524. */
};
static struct fake_node *nodes;
static size_t used;
static const int root_class, group_class, container_class;
static unsigned slow_us, slow_distance_us;
static unsigned child_calls, distance_calls;
static uint64_t clock_us, clock_fails_at_us;

static int fake_clock_gettime(clockid_t clock, struct timespec *time)
{
    assert(clock == CLOCK_MONOTONIC);
    if (clock_us >= clock_fails_at_us)
        return -1;
    time->tv_sec = (time_t)(clock_us / 1000000);
    time->tv_nsec = (long)(clock_us % 1000000) * 1000;
    return 0;
}

static struct fake_node *node_new(bool group, bool container)
{
    assert(used < MAX_NODES);
    struct fake_node *node = &nodes[used++];
    memset(node, 0, sizeof(*node));
    node->group = group;
    node->container = container;
    return node;
}

static void add(struct fake_node *parent, struct fake_node *child)
{
    assert(parent->children < MAX_CHILDREN);
    parent->child[parent->children++] = child;
}

static void set_distance(struct fake_node *container, int drawer, int32_t value)
{
    static const size_t offsets[] = {792, 1352, 1912, 2472};
    memcpy((unsigned char *)container + offsets[drawer] + 524, &value, sizeof(value));
}

static void *fake_cast(void *object, const void *class)
{
    struct fake_node *node = object;
    if (!node)
        return NULL;
    if (class == &container_class)
        return node->container ? node : NULL;
    if (class == &group_class || class == &root_class)
        return node->group ? node : NULL;
    return NULL;
}

static void *fake_child(void *group, int32_t index)
{
    ++child_calls;
    clock_us += slow_us;
    struct fake_node *node = group;
    return index < node->children ? node->child[index] : NULL;
}

static int32_t fake_distance(void *drawer)
{
    ++distance_calls;
    clock_us += slow_distance_us;
    int32_t value;
    memcpy(&value, (unsigned char *)drawer + 524, sizeof(value));
    return value;
}

/* ---- helpers ----------------------------------------------------------- */

static char *slurp(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return calloc(1, 1);
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *data = calloc(1, (size_t)length + 1);
    assert(fread(data, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    return data;
}

static const char *log_path = WTFG3_PANEL_DIR "/scan.log";

static void reset_state(void)
{
    wtfg3_cast = fake_cast;
    wtfg3_child = fake_child;
    wtfg3_distance = fake_distance;
    wtfg3_root_class = &root_class;
    wtfg3_group_class = &group_class;
    wtfg3_container_class = &container_class;
    wtfg3_scan_enabled = wtfg3_census_enabled = true;
    wtfg3_walks_paused = false;
    wtfg3_scan_timeouts = wtfg3_census_timeouts = 0;
    wtfg3_last_scan_timeout_ms = 0;
    wtfg3_logged_any = false;
    wtfg3_drawer_log_ms = wtfg3_census_ms = 0;
    wtfg3_drawer_suppressed = 0;
    wtfg3_sampled_root = 0;
    wtfg3_sampled_ms = UINT64_MAX;
    wtfg3_settle = (struct wtfg3_root_settle){0};
    memset(&wtfg3_observer, 0, sizeof(wtfg3_observer));
    used = 0;
    slow_us = slow_distance_us = 0;
    child_calls = distance_calls = 0;
    clock_us = 1000000;
    clock_fails_at_us = UINT64_MAX;
}

static char *run_log(void (*body)(struct fake_node *), struct fake_node *root)
{
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    body(root);
    wtfg3_log_close();
    return slurp(log_path);
}

static struct fake_node *chain(struct fake_node *from, unsigned levels)
{
    for (unsigned i = 0; i < levels; ++i) {
        struct fake_node *next = node_new(true, false);
        add(from, next);
        from = next;
    }
    return from;
}

/* ---- scenarios --------------------------------------------------------- */

/* Samples every 60 ms for 300 ms: continuous, so a closed drawer reaches
 * the 250 ms admission. Unchanged outcomes add no drawer line. */
static void sample_twice(struct fake_node *root)
{
    for (uint64_t now = 1000; now <= 1300; now += 60)
        wtfg3_sample(root, now, false, "bsp");
}

static void test_found_closed(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    struct fake_node *container = node_new(true, true);
    add(chain(root, 3), container);
    add(root, node_new(false, false));
    for (int i = 0; i < 4; ++i)
        set_distance(container, i, 0);
    char *data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=found visited=6 depth=4 containers=1 dist=0,0,0,0"
                        " closed=1 us="));
    assert(!strstr(strstr(data, "drawer:") + 1, "drawer:"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);
    free(data);

    /* An open drawer is a change and reads all four distances. */
    set_distance(container, 2, 37);
    wtfg3_logged_any = false;
    wtfg3_sampled_root = 0;
    data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=found visited=6 depth=4 containers=1 dist=0,0,37,0"
                        " closed=0"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_OPEN);
    free(data);
    puts("PASS: scan found the container, distances and closed state logged once per change");
}

static void test_fpv_tree(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    for (int i = 0; i < 37; ++i) {
        struct fake_node *group = node_new(true, false);
        add(root, group);
        for (int j = 0; j < 30; ++j)
            add(group, node_new(false, false));
    }
    add(chain(root, 6), node_new(true, true));
    slow_us = 1;
    char *data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=found visited=1155 depth=7 containers=1"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);
    free(data);
    puts("PASS: scan finds the sole drawer at the end of a 1155-node FPV tree");
}

static void test_failure_reasons(void)
{
    /* A branch 24 levels deep aborts the whole walk, even with the container
     * found near the top. */
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    chain(root, 24);
    char *data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=depth-24 visited=25 depth=23 containers=1"
                        " dist=-1,-1,-1,-1 closed=0"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN);
    free(data);

    /* Excess views invalidate the container even when found near the top. */
    reset_state();
    root = node_new(true, false);
    add(root, node_new(true, true));
    for (int i = 0; i < 40; ++i) {
        struct fake_node *group = node_new(true, false);
        add(root, group);
        for (int j = 0; j < 55; ++j)
            add(group, node_new(false, false));
    }
    data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=budget-2048 visited=2048 depth=2 containers=1"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN);
    assert(distance_calls == 0);
    free(data);

    /* A second container is ambiguous. */
    reset_state();
    root = node_new(true, false);
    add(root, node_new(true, true));
    add(root, node_new(true, true));
    data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=duplicate visited=3 depth=1 containers=2"));
    free(data);

    reset_state();
    root = node_new(true, false);
    data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=absent visited=1 depth=0 containers=0"));
    free(data);

    reset_state();
    wtfg3_scan_enabled = false;
    data = run_log(sample_twice, root);
    assert(strstr(data, "drawer: scan=off visited=0"));
    free(data);
    puts("PASS: scan reports depth-24, budget-2048, duplicate, absent and off");
}

static void census_body(struct fake_node *root)
{
    wtfg3_run_census(root, 10000);
    wtfg3_run_census(root, 12000); /* Rate limited: no second line. */
    wtfg3_run_census(root, 15000);
}

static void test_census(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    for (int i = 0; i < 40; ++i) {
        struct fake_node *group = node_new(true, false);
        add(root, group);
        for (int j = 0; j < 30; ++j)
            add(group, node_new(false, false));
    }
    add(chain(root, 30), node_new(true, true));
    add(chain(root, 5), node_new(true, true));
    char *data = run_log(census_body, root);
    assert(strstr(data, "drawer: census nodes=1278 max_depth=31 containers=2"
                        " at_depth=31,6,-1,-1 us="));
    const char *second = strstr(strstr(data, "census") + 1, "census");
    assert(second && !strstr(second + 1, "census"));
    free(data);

    reset_state();
    root = node_new(true, false);
    for (int i = 0; i < 64; ++i) {
        struct fake_node *group = node_new(true, false);
        add(root, group);
        for (int j = 0; j < 64; ++j)
            add(chain(group, 1), node_new(false, false));
    }
    data = run_log(census_body, root);
    assert(strstr(data, "drawer: census nodes=8192+ (limit 8192)"));
    free(data);

    reset_state();
    root = node_new(true, false);
    chain(root, 70);
    data = run_log(census_body, root);
    assert(strstr(data, "drawer: census nodes=64 max_depth=63+ (limit 64) containers=0"));
    free(data);
    puts("PASS: census counts nodes, depth and every container, with its own limits");
}

static void slow_body(struct fake_node *root)
{
    wtfg3_sample(root, 1000, false, "bsp");
    wtfg3_sample(root, 2000, false, "bsp");
}

static void repeated_scan_timeouts(struct fake_node *root)
{
    assert(!wtfg3_sample(root, 1000, false, "bsp"));
    assert(child_calls == 3 && wtfg3_scan_enabled);
    assert(!wtfg3_sample(root, 1099, true, "key"));
    assert(child_calls == 3 && wtfg3_scan_enabled);
    assert(!wtfg3_sample(root, 1100, true, "key"));
    assert(child_calls == 6 && wtfg3_scan_enabled);
    assert(!wtfg3_sample(root, 1299, false, "bsp"));
    assert(child_calls == 6 && wtfg3_scan_enabled);
    assert(!wtfg3_sample(root, 1300, false, "bsp"));
    assert(child_calls == 9 && !wtfg3_scan_enabled);
    assert(!wtfg3_sample(root, 3000, true, "key"));
    wtfg3_run_census(root, 3000);
    assert(child_calls == 9 && wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN);
}

static void test_repeated_scan_timeouts(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    for (int i = 0; i < 30; ++i)
        add(root, node_new(false, false));
    slow_us = 1000;
    char *data = run_log(repeated_scan_timeouts, root);
    assert(strstr(data, "drawer: scan=time-limit"));
    assert(strstr(data, "retry in 100 ms (1/3 consecutive)"));
    assert(strstr(data, "retry in 200 ms (2/3 consecutive)"));
    assert(strstr(data, "fail-safe: drawer scan time-limit after 3000 us,"
                        " walks disabled for this session"));
    assert(strstr(data, "drawer: scan=off"));
    free(data);
    puts("PASS: three consecutive 3 ms scan timeouts disable both walks for the session");
}

static void census_timeouts(struct fake_node *root)
{
    slow_us = 4000;
    wtfg3_run_census(root, 1000);
    wtfg3_run_census(root, 5999);
    assert(child_calls == 1 && wtfg3_census_enabled);
    wtfg3_run_census(root, 6000);
    assert(child_calls == 2 && wtfg3_census_enabled);
    slow_us = 0;
    wtfg3_run_census(root, 11000);
    slow_us = 4000;
    wtfg3_run_census(root, 16000);
    wtfg3_run_census(root, 21000);
    assert(child_calls == 7 && wtfg3_census_enabled);
    wtfg3_run_census(root, 26000);
    wtfg3_run_census(root, 31000);
    assert(child_calls == 8 && !wtfg3_census_enabled && wtfg3_scan_enabled);
    slow_us = 0;
    assert(wtfg3_sample(root, 31000, true, "key"));
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_WAIT);
}

static void test_census_deadline(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    char *data = run_log(census_timeouts, root);
    assert(strstr(data, " (time-limit)"));
    assert(strstr(data, "fail-safe: census time-limit, disabled for this session"));
    free(data);
    puts("PASS: census retries after 4 ms timeouts and disables independently on a streak");
}

static void distance_deadline_body(struct fake_node *root)
{
    sample_twice(root);
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);
    const unsigned prior_reads = distance_calls;
    slow_distance_us = 750;
    wtfg3_sample(root, 1350, false, "bsp");
    assert(distance_calls == prior_reads + 4);
    assert(wtfg3_scan_enabled && wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN);
}

static void test_distance_deadline(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    char *data = run_log(distance_deadline_body, root);
    assert(strstr(data, "drawer: scan=time-limit visited=2 depth=1 containers=1"
                        " dist=0,0,0,0 closed=0 us=3000"));
    free(data);
    puts("PASS: a final distance read reaching the deadline invalidates a prior closed state");
}

static void test_walk_clock_failure(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    slow_us = 1000;
    clock_fails_at_us = clock_us + slow_us;
    char *data = run_log(slow_body, root);
    assert(child_calls == 1 && distance_calls == 0);
    assert(strstr(data, "drawer: scan=no-clock"));
    assert(!wtfg3_scan_enabled && wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN);
    free(data);
    puts("PASS: losing the monotonic clock mid-walk leaves stock unknown");
}

static unsigned keys_seen;
static enum wtfg3_stock_state observed_stock;

static bool observe_key(void *root, int32_t key, uint8_t edge,
                        enum wtfg3_stock_state stock, uint64_t now)
{
    assert(root && key == 208 && edge == 1 && now <= clock_us / 1000);
    ++keys_seen;
    observed_stock = stock;
    return false;
}

static int fake_stock_key(int32_t *key, uint8_t *edge)
{
    *key = 208;
    *edge = 1;
    errno = EAGAIN;
    return 0;
}

static void fake_stock_bsp(void *context, int32_t *key, uint8_t *edge, int32_t *changed)
{
    (void)context;
    assert(wtfg3_key_hook(key, edge) == 0 && errno == EAGAIN);
    ++*changed;
}

static void test_isolated_scan_timeout(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    static const struct wtfg3_ew_panel_hooks hooks = {.key = observe_key};
    wtfg3_hooks = &hooks;
    atomic_store(&wtfg3_stock_key, fake_stock_key);
    wtfg3_gui_context = &root;
    wtfg3_settle = (struct wtfg3_root_settle){.root = root, .passes = 33};
    keys_seen = 0;
    sample_twice(root);
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);

    int32_t key;
    uint8_t edge;
    clock_us = 1350000;
    slow_us = 3000;
    unsigned prior_children = child_calls;
    assert(wtfg3_key_hook(&key, &edge) == 0 && errno == EAGAIN);
    assert(child_calls == prior_children + 1 && wtfg3_census_ms == 0);
    assert(keys_seen == 1 && observed_stock == WTFG3_STOCK_UNKNOWN && wtfg3_scan_enabled);

    clock_us = 1449000;
    slow_us = 0;
    assert(wtfg3_key_hook(&key, &edge) == 0 && errno == EAGAIN);
    assert(child_calls == prior_children + 1 && wtfg3_census_ms == 0);
    assert(keys_seen == 2 && observed_stock == WTFG3_STOCK_UNKNOWN);

    clock_us = 1450000;
    assert(wtfg3_key_hook(&key, &edge) == 0 && errno == EAGAIN);
    assert(keys_seen == 3 && observed_stock == WTFG3_STOCK_CLOSED_WAIT);
    assert(wtfg3_scan_timeouts == 0 && wtfg3_census_ms == 1450);
    for (uint64_t now = 1500; now <= 1700; now += 50) {
        clock_us = now * 1000;
        wtfg3_sample(root, now, false, "bsp");
    }
    assert(wtfg3_key_hook(&key, &edge) == 0 && errno == EAGAIN);
    assert(keys_seen == 4 && observed_stock == WTFG3_STOCK_CLOSED_250);

    clock_us = 1750000;
    slow_us = 3000;
    assert(wtfg3_key_hook(&key, &edge) == 0 && errno == EAGAIN);
    assert(keys_seen == 5 && observed_stock == WTFG3_STOCK_UNKNOWN);
    assert(wtfg3_scan_timeouts == 1 && wtfg3_scan_enabled);
    wtfg3_gui_context = NULL;
    puts("PASS: one timed-out key stays unknown through backoff, then closed admission recovers");
}

static void test_firstboot(void)
{
    reset_state();
    struct fake_node *root = node_new(true, false);
    add(root, node_new(true, true));
    static const struct wtfg3_ew_panel_hooks hooks = {.key = observe_key};
    wtfg3_hooks = &hooks;
    atomic_store(&wtfg3_stock_key, fake_stock_key);
    atomic_store(&wtfg3_stock_bsp, fake_stock_bsp);
    atomic_store(&wtfg3_ready, true);
    keys_seen = 0;
    wtfg3_passes = 0;
    const char *trace = WTFG3_PANEL_DIR "/firstboot.trace";
    char previous[WTFG3_TRACE_PREVIOUS_MAX];
    assert(wtfg3_trace_open(trace, previous, sizeof(previous)));

    int32_t key = 0, passes = 0;
    uint8_t edge = 0;
    wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(passes == 1 && keys_seen == 1 && observed_stock == WTFG3_STOCK_UNKNOWN);
    assert(child_calls == 0);
    char *data = slurp(trace);
    assert(strstr(data, "stage=idle    \npasses=0000000001\nkeys=0000000001\n"));
    free(data);
    clock_us += 900000;
    for (int i = 1; i < 32; ++i)
        wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls == 0 && keys_seen == 32);
    wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls == 0 && keys_seen == 33); /* Passes alone are insufficient. */
    clock_us += 100000;
    wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls > 0 && keys_seen == 34 && observed_stock == WTFG3_STOCK_CLOSED_WAIT);
    const unsigned after_first_scan = child_calls;
    root = node_new(true, false);
    wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls == after_first_scan && keys_seen == 35 &&
           observed_stock == WTFG3_STOCK_UNKNOWN);
    clock_us += 1000000;
    wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls == after_first_scan && keys_seen == 36 &&
           observed_stock == WTFG3_STOCK_UNKNOWN); /* Time alone is insufficient. */
    wtfg3_scan_enabled = false; /* Same runtime path as the previous-trace fail-safe. */
    for (int i = 0; i < 33; ++i)
        wtfg3_bsp_hook(&root, &key, &edge, &passes);
    assert(child_calls == after_first_scan && keys_seen == 69 &&
           observed_stock == WTFG3_STOCK_UNKNOWN);
    atomic_store(&wtfg3_ready, false);
    puts("PASS: startup and root replacement defer both walks while keys reach stock");
}

static void test_trace(void)
{
    const char *path = WTFG3_PANEL_DIR "/unit.trace";
    char previous[WTFG3_TRACE_PREVIOUS_MAX], stage[9];
    unlink(path);
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_trace_open(path, previous, sizeof(previous)) && !previous[0]);
    wtfg3_trace_stage("scan");
    wtfg3_trace_pass(123456);
    wtfg3_trace_pass(123457);
    wtfg3_trace_key();
    char *data = slurp(path);
    char expected[160];
    snprintf(expected, sizeof(expected), "wtfg3-trace 1\npid=%010d\nstage=scan    \n"
             "passes=0000000002\nkeys=0000000001\nlast_ms=000000123457\n", (int)getpid());
    assert(!strcmp(data, expected));
    free(data);

    /* A new session reads the old one and starts over. */
    assert(wtfg3_trace_open(path, previous, sizeof(previous)));
    assert(strstr(previous, "stage=scan     passes=0000000002"));
    assert(wtfg3_trace_ended_in_hook(previous, stage) && !strcmp(stage, "scan"));
    data = slurp(path);
    assert(strstr(data, "stage=init    \npasses=0000000000\n"));
    free(data);

    static const char *const ours[] = {"bsp", "census", "frame", "key", "teardown"};
    for (size_t i = 0; i < sizeof(ours) / sizeof(ours[0]); ++i) {
        wtfg3_trace_stage(ours[i]);
        assert(wtfg3_trace_open(path, previous, sizeof(previous)));
        assert(wtfg3_trace_ended_in_hook(previous, stage) && !strcmp(stage, ours[i]));
    }
    static const char *const theirs[] = {"stock", "idle", "init"};
    for (size_t i = 0; i < sizeof(theirs) / sizeof(theirs[0]); ++i) {
        wtfg3_trace_stage(theirs[i]);
        assert(wtfg3_trace_open(path, previous, sizeof(previous)));
        assert(!wtfg3_trace_ended_in_hook(previous, stage) && !strcmp(stage, theirs[i]));
    }
    assert(!wtfg3_trace_ended_in_hook("garbage", stage) && !stage[0]);

    char alias[256];
    snprintf(alias, sizeof(alias), "%s/alias.trace", WTFG3_PANEL_DIR);
    unlink(alias);
    assert(symlink(path, alias) == 0);
    assert(!wtfg3_trace_open(alias, previous, sizeof(previous)));
    wtfg3_trace_stage("scan"); /* No mapping: ignored. */
    wtfg3_log_close();
    puts("PASS: trace file layout, previous session, hook stages and symlink refusal");
}

static void test_start_failsafe(void)
{
    /* The previous process died in scan: start disables the walk before the
     * image gate (which fails on the host). */
    reset_state();
    const char *trace = WTFG3_PANEL_DIR "/start.trace";
    int fd = open(trace, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    static const char dead[] = "wtfg3-trace 1\npid=0000000978\nstage=scan    \n"
                               "passes=0000000420\nkeys=0000000000\nlast_ms=000000027990\n";
    assert(fd >= 0 && write(fd, dead, sizeof(dead) - 1) == (ssize_t)(sizeof(dead) - 1));
    close(fd);
    static const struct wtfg3_ew_panel_hooks hooks = {.trace_path = WTFG3_PANEL_DIR
                                                     "/start.trace", .drawer_scan = true};
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&hooks) == -1);
    wtfg3_log_close();
    char *data = slurp(log_path);
    assert(strstr(data, "W trace: previous session ended inside stage=scan: wtfg3-trace 1"
                        " pid=0000000978"));
    assert(strstr(data, "W fail-safe: drawer scan disabled for this session"));
    assert(strstr(data, "W disabled: image gate libew_gls.so"));
    assert(!wtfg3_scan_enabled);
    free(data);

    /* A clean previous stage only logs it; the walk stays enabled. */
    reset_state();
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&hooks) == -1); /* Previous stage: init. */
    wtfg3_log_close();
    data = slurp(log_path);
    assert(strstr(data, "I trace: previous session ended in stage=init: wtfg3-trace 1"));
    assert(wtfg3_scan_enabled);
    free(data);

    reset_state();
    static const struct wtfg3_ew_panel_hooks no_trace = {
        .trace_path = WTFG3_PANEL_DIR "/missing-dir/start.trace", .drawer_scan = true
    };
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&no_trace) == -1);
    wtfg3_log_close();
    data = slurp(log_path);
    assert(strstr(data, "W fail-safe: drawer scan disabled without crash trace"));
    assert(!wtfg3_scan_enabled);
    free(data);
    puts("PASS: start fails safe with a previous hook death or unavailable trace");
}

/* ---- v0.3.1: optional walks and the control-panel runtime over the hooks -- */

/* A mod that does not request the walks never runs them, whatever the trace. */
static void test_walks_opt_in(void)
{
    reset_state();
    static const struct wtfg3_ew_panel_hooks quiet = {.trace_path = WTFG3_PANEL_DIR "/quiet.trace"};
    unlink(WTFG3_PANEL_DIR "/quiet.trace");
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&quiet) == -1); /* image gate fails on the host */
    wtfg3_log_close();
    char *data = slurp(log_path);
    assert(strstr(data, "I drawer: walks off (opt-in diagnostic not requested)"));
    assert(strstr(data, "I trace: no previous session"));
    assert(!wtfg3_scan_enabled);
    free(data);
    /* Requested: no "walks off" line and the walk stays enabled. */
    reset_state();
    static const struct wtfg3_ew_panel_hooks asked = {
        .trace_path = WTFG3_PANEL_DIR "/quiet.trace", .drawer_scan = true
    };
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&asked) == -1);
    wtfg3_log_close();
    data = slurp(log_path);
    assert(!strstr(data, "walks off") && wtfg3_scan_enabled);
    free(data);
    puts("PASS: drawer walks are opt-in; a mod that does not ask never walks");
}

/* control_panel_runtime.c with stub views, driven through the real BSP and
 * key hooks: the same gate and stack as the mod, minus EW. */
static struct wtfg3_panel e2e_panel;
static int e2e_group;
static bool e2e_focus_clean = true;
static unsigned e2e_creates;
static struct wtfg3_rect e2e_extent(void *root)
{
    (void)root;
    return (struct wtfg3_rect){0, 0, 1920, 1080};
}
static void *e2e_create(void *root, struct wtfg3_rect bounds)
{
    (void)root;
    (void)bounds;
    ++e2e_creates;
    return &e2e_group;
}
static bool e2e_active(void *root, void *group) { (void)root; return group == &e2e_group; }
static void e2e_move(void *root, void *group, struct wtfg3_rect bounds, struct wtfg3_rect dirty)
{
    (void)root, (void)group, (void)bounds, (void)dirty;
}
static void e2e_destroy(void *root, void *group) { (void)root, (void)group; }
static unsigned e2e_rows(unsigned menu) { (void)menu; return 3; }
static int e2e_child(unsigned menu, unsigned row) { return menu == 0 && row == 1 ? 1 : -1; }
static bool e2e_push(void *group, unsigned depth, unsigned menu)
{
    (void)group, (void)depth, (void)menu;
    return true;
}
static void e2e_pop(void *group, unsigned depth) { (void)group, (void)depth; }
static void e2e_select(void *group, unsigned depth, unsigned row)
{
    (void)group, (void)depth, (void)row;
}
static void e2e_activate(void *group, unsigned depth, unsigned menu, unsigned row)
{
    (void)group, (void)depth, (void)menu, (void)row;
}
static bool e2e_clear(void *root) { (void)root; return e2e_focus_clean; }
static const struct wtfg3_panel_ops e2e_ops = {
    .extent = e2e_extent, .create = e2e_create, .active = e2e_active, .move = e2e_move,
    .destroy = e2e_destroy, .rows = e2e_rows, .child = e2e_child, .push = e2e_push,
    .pop = e2e_pop, .select = e2e_select, .activate = e2e_activate, .stock_clear = e2e_clear,
};

static bool e2e_key(void *root, int32_t key, uint8_t edge, enum wtfg3_stock_state stock,
                    uint64_t now)
{
    ++keys_seen;
    observed_stock = stock;
    return wtfg3_panel_key(&e2e_panel, &e2e_ops, root, key, edge, stock, now);
}
static void e2e_frame(void *root, uint64_t now) { wtfg3_panel_tick(&e2e_panel, &e2e_ops, root, now); }
static bool e2e_paused(void) { return e2e_panel.group != NULL; }

/* One stock key per BSP pass when pending; otherwise the drain is empty. */
static int32_t e2e_pending_key;
static uint8_t e2e_pending_edge;
static bool e2e_has_key;
static int e2e_result;
static int e2e_stock_key(int32_t *key, uint8_t *edge)
{
    if (!e2e_has_key)
        return 1;
    e2e_has_key = false;
    *key = e2e_pending_key;
    *edge = e2e_pending_edge;
    return 0;
}
static void e2e_stock_bsp(void *context, int32_t *key, uint8_t *edge, int32_t *changed)
{
    (void)context;
    e2e_result = wtfg3_key_hook(key, edge);
    ++*changed;
}

/* One GUI pass 16 ms later, optionally carrying a key event. */
static void e2e_pass(struct fake_node **root, int32_t key, uint8_t edge)
{
    clock_us += 16000;
    e2e_has_key = key != 0;
    e2e_pending_key = key;
    e2e_pending_edge = edge;
    e2e_result = 1;
    int32_t k = 0, passes = 0;
    uint8_t e = 0;
    wtfg3_bsp_hook(root, &k, &e, &passes);
    assert(passes == 1);
}

static void e2e_press(struct fake_node **root, int32_t key)
{
    e2e_pass(root, key, 1);
    e2e_pass(root, key, 0);
}

static void e2e_setup(const struct wtfg3_ew_panel_hooks *hooks, struct fake_node **root)
{
    wtfg3_hooks = hooks;
    e2e_panel = (struct wtfg3_panel){0};
    e2e_focus_clean = true;
    e2e_creates = 0;
    keys_seen = 0;
    atomic_store(&wtfg3_stock_key, e2e_stock_key);
    atomic_store(&wtfg3_stock_bsp, e2e_stock_bsp);
    atomic_store(&wtfg3_ready, true);
    *root = node_new(true, false);
    struct fake_node *container = node_new(true, true);
    add(chain(*root, 3), container);
    for (int i = 0; i < 4; ++i)
        set_distance(container, i, 0);
    for (int i = 0; i < 40; ++i) /* settle: > 32 passes and > 1000 ms */
        e2e_pass(root, 0, 0);
    while (clock_us < 1000000 + 1300000)
        e2e_pass(root, 0, 0);
}

/* The G3 defect of v0.3: a previous death in stage=scan makes start turn the
 * requested walks off; the drawer state then stays UNKNOWN for the whole
 * session, and v0.3 never opened. With a clean focus the panel opens now,
 * and an unreadable focus still refuses. */
static void test_failsafe_panel_opens(void)
{
    reset_state();
    const char *trace = WTFG3_PANEL_DIR "/e2e.trace";
    int fd = open(trace, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    static const char dead[] = "wtfg3-trace 1\npid=0000000980\nstage=scan    \n"
                               "passes=0000004200\nkeys=0000000090\nlast_ms=000000029000\n";
    assert(fd >= 0 && write(fd, dead, sizeof(dead) - 1) == (ssize_t)(sizeof(dead) - 1));
    close(fd);
    static const struct wtfg3_ew_panel_hooks hooks = {
        .trace_path = WTFG3_PANEL_DIR "/e2e.trace", .frame = e2e_frame, .key = e2e_key,
        .drawer_scan = true, .walks_paused = e2e_paused,
    };
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    assert(wtfg3_ew_panel_start(&hooks) == -1); /* fail-safe first, then the host image gate */
    assert(!wtfg3_scan_enabled);
    struct fake_node *root;
    e2e_setup(&hooks, &root);
    assert(child_calls == 0 && distance_calls == 0);

    e2e_pass(&root, 207, 1); /* left press on a clean stock UI */
    assert(e2e_result == -1 && e2e_creates == 1 && e2e_panel.group == &e2e_group);
    assert(observed_stock == WTFG3_STOCK_UNKNOWN);
    e2e_pass(&root, 207, 0);
    assert(e2e_result == -1);
    e2e_press(&root, 205);
    e2e_press(&root, 207); /* enters the cascade */
    assert(e2e_panel.depth == 2 && e2e_result == -1);
    e2e_press(&root, 208);
    e2e_press(&root, 208); /* closes from the bar */
    for (int i = 0; i < 20; ++i)
        e2e_pass(&root, 0, 0);
    assert(!e2e_panel.group);

    e2e_focus_clean = false; /* unreadable or stock overlay: the key stays with stock */
    e2e_pass(&root, 207, 1);
    assert(e2e_result == 0 && e2e_creates == 1 && !e2e_panel.group);
    e2e_pass(&root, 207, 0);
    assert(e2e_result == 0);
    assert(child_calls == 0 && distance_calls == 0 && wtfg3_census_ms == 0);
    atomic_store(&wtfg3_ready, false);
    wtfg3_log_close();
    char *data = slurp(log_path);
    assert(strstr(data, "W fail-safe: drawer scan disabled for this session"));
    assert(!strstr(data, "drawer: scan=found"));
    free(data);
    puts("PASS: v0.3.1 fail-safe turned the scan off; a clean focus still opens the panel,"
         " an unreadable one does not");
}

/* Requested walks never run while the panel is attached; they resume after. */
static void test_walks_paused_while_attached(void)
{
    reset_state();
    static const struct wtfg3_ew_panel_hooks hooks = {
        .frame = e2e_frame, .key = e2e_key, .drawer_scan = true, .walks_paused = e2e_paused,
    };
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));
    struct fake_node *root;
    e2e_setup(&hooks, &root);
    assert(child_calls > 0 && wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);

    e2e_pass(&root, 207, 1);
    assert(e2e_result == -1 && e2e_panel.group && observed_stock == WTFG3_STOCK_CLOSED_250);
    const unsigned walked = child_calls, read = distance_calls;
    const uint64_t census = wtfg3_census_ms;
    e2e_pass(&root, 207, 0);
    e2e_press(&root, 205); /* bar row 1, the one with a submenu */
    for (int round = 0; round < 3; ++round) { /* enter the cascade, move, back to the bar */
        e2e_press(&root, 207);
        assert(e2e_panel.depth == 2);
        e2e_press(&root, 205);
        e2e_press(&root, 206);
        e2e_press(&root, 208);
        assert(e2e_panel.depth == 1);
        for (int i = 0; i < 10; ++i)
            e2e_pass(&root, 0, 0);
    }
    clock_us += 6000000; /* past the 5 s census interval */
    e2e_press(&root, 206);
    assert(child_calls == walked && distance_calls == read && wtfg3_census_ms == census);
    assert(wtfg3_drawer_state == WTFG3_STOCK_UNKNOWN && observed_stock == WTFG3_STOCK_UNKNOWN);
    assert(wtfg3_walks_paused && e2e_panel.group);

    e2e_press(&root, 208); /* closes from the bar; still paused while it slides out */
    assert(child_calls == walked);
    for (int i = 0; i < 40; ++i)
        e2e_pass(&root, 0, 0);
    assert(!e2e_panel.group && !wtfg3_walks_paused && child_calls > walked);
    assert(wtfg3_drawer_state == WTFG3_STOCK_CLOSED_250);
    atomic_store(&wtfg3_ready, false);
    wtfg3_log_close();
    char *data = slurp(log_path);
    const char *paused = strstr(data, "I drawer: walks paused by the mod");
    assert(paused && strstr(paused, "I drawer: walks resumed"));
    assert(!strstr(strstr(paused, "I drawer: walks resumed") + 1, "walks paused"));
    free(data);
    puts("PASS: v0.3.1 no drawer walk or census while the panel is attached, resumed after");
}

/* ---- stock key focus --------------------------------------------------- */

/* Fake EW classes laid out like the real ones: word 0 of an object is its vmt
 * and word 2 (+16) of a vmt is the ancestor, which EwCastObject walks. */
static const void *const vmt_xobject[3] = {0};
static const void *const vmt_core_root[3] = {0, 0, vmt_xobject};
static const void *const vmt_fpv_app[3] = {0, 0, vmt_core_root};
static const void *const vmt_zv902_app[3] = {0, 0, vmt_fpv_app};
static const void *const vmt_layer[3] = {0, 0, vmt_xobject};
static const void *const vmt_osd_view[3] = {0, 0, vmt_layer};
static const void *const vmt_osd_subclass[3] = {0, 0, vmt_osd_view};
static unsigned walk_casts;

static void *walk_cast(void *object, const void *class)
{
    ++walk_casts;
    if (!object)
        return NULL;
    const void *const *vmt;
    memcpy(&vmt, object, sizeof(vmt));
    while (vmt && vmt != class)
        vmt = vmt[2];
    return vmt ? object : NULL;
}

static void put_word(unsigned char *object, size_t offset, const void *value)
{
    memcpy(object + offset, &value, sizeof(value));
}

static void test_stock_focus(void)
{
    /* A DuFPVApplication-sized root: base layer at +0x5bf8, Focus at +152. */
    static _Alignas(16) unsigned char root[0x20800];
    unsigned char *base = root + 0x5bf8, *menu = root + 0x1dfb0;
    void *focus = &focus;
    reset_state();
    wtfg3_cast = walk_cast;
    unlink(log_path);
    assert(wtfg3_log_open(log_path, "wtfg3-test"));

    /* Unbound (classes absent on the host): unknown, nothing read. */
    wtfg3_images[WTFG3_EW_GLS] = (struct wtfg3_ew_image){.name = "libew_gls.so"};
    wtfg3_app_class = wtfg3_osd_class = NULL;
    assert(!wtfg3_ew_panel_focus_bind());
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN && !focus);

    wtfg3_app_class = vmt_fpv_app;
    wtfg3_osd_class = vmt_osd_view;
    put_word(root, 0, vmt_zv902_app); /* ZV902Application derives DuFPVApplication */
    put_word(base, 0, vmt_osd_view);
    put_word(base, 48, root);
    assert(wtfg3_ew_panel_stock_focus(NULL, &focus) == WTFG3_FOCUS_UNKNOWN && !focus);

    /* Clean: the root focuses its DuOSDView, as DuFPVApplication_onCursorKey tests. */
    put_word(root, 152, base);
    walk_casts = 0;
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_BASE && focus == base);
    assert(walk_casts == 1); /* only the root is cast; the base layer is matched by value */

    /* Menu layer, any other layer or no focus at all: a stock overlay owns the 5D. */
    put_word(root, 152, menu);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_OVERLAY && focus == menu);
    put_word(root, 152, NULL);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_OVERLAY && !focus);
    /* The focused view is never dereferenced (ASan would flag this one). */
    put_word(root, 152, (void *)(uintptr_t)0x10);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_OVERLAY &&
           focus == (void *)(uintptr_t)0x10);

    /* Layout checks fail closed: plain CoreRoot, other base class (exact vmt
     * match, no cast), base not owned by the root. */
    put_word(root, 152, base);
    put_word(root, 0, vmt_core_root);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN && !focus);
    put_word(root, 0, vmt_fpv_app);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_BASE);
    put_word(base, 0, vmt_osd_subclass);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN && !focus);
    put_word(base, 0, vmt_layer);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN);
    put_word(base, 0, vmt_osd_view);
    put_word(base, 48, menu);
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN);
    put_word(base, 48, root);
    wtfg3_cast = NULL; /* shared bindings not resolved */
    assert(wtfg3_ew_panel_stock_focus(root, &focus) == WTFG3_FOCUS_UNKNOWN);
    wtfg3_log_close();
    char *data = slurp(log_path);
    assert(strstr(data, "bind: __vmt_DuFPVApplication absent in libew_gls.so"));
    free(data);
    wtfg3_app_class = wtfg3_osd_class = NULL;
    reset_state();
    puts("PASS: stock focus reads DuOSDView as clean, any other layer as overlay,"
         " fails closed on layout");
}

int main(void)
{
    mkdir(WTFG3_PANEL_DIR, 0755);
    nodes = calloc(MAX_NODES, sizeof(*nodes));
    assert(nodes);
    test_found_closed();
    test_fpv_tree();
    test_failure_reasons();
    test_census();
    test_firstboot();
    test_isolated_scan_timeout();
    test_repeated_scan_timeouts();
    test_census_deadline();
    test_distance_deadline();
    test_walk_clock_failure();
    test_trace();
    test_start_failsafe();
    test_walks_opt_in();
    test_failsafe_panel_opens();
    test_walks_paused_while_attached();
    test_stock_focus();
    free(nodes);
    return 0;
}
