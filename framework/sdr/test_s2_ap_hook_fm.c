/*
 * test_s2_ap_hook_fm.c — Runs the hook's real FM-S8 code (s2_ap_hook_fm.h) on the host.
 *
 *   - producer + TX tasks   -> pthreads created through the KAL_TASK_CREATE shim
 *   - RXDFE DMA             -> a thread writing synthetic NTSC FM I/Q into the 1.25 MiB
 *                              ring at the real 15.36 M instants/s and moving +0x5c
 *   - usb0bulk10 IN         -> DEV_WRITE shim into an s2_ring; a "daemon" thread drains it
 *                              through s2_fms_feed + fm_cvbs_process_fm_s8
 *   - command task          -> the test thread calling fm_dispatch() like wtfg3_sdr_task
 *
 * Scenarios: CAPS v2, bad START args, 3 s session with keepalives + STOP (END + ACK),
 * ignored commands, STAT v2 (lap-safe DMA rate, cycle breakdown), reference kernel,
 * 7.68 MS/s output, slow M7 (the producer falls behind: the DMA rate must stay right and
 * every skip must be counted), DIAG, lease expiry, slow USB (TX overruns -> exact gaps
 * -> decoder resync), DMA stall, USB failure, idle STOP/KEEPALIVE. Wall-clock (~25 s).
 * FM_HOST_TEST supplies the M7 primitives (cycles = host nanoseconds). No hardware.
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DTARGET_G3_1400
 *        -DS2_FM_LEASE_MS=1500 -pthread s2_fm_stream.c fm_cvbs_demod.c test_s2_ap_hook_fm.c -lm
 */

#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "s2_shareram.h"
#include "s2_ring.h"
#include "s2_fm_s8.h"
#include "s2_fm_stream.h"
#include "fm_cvbs_demod.h"
#include "test_fm_synth.h"

#ifndef TARGET_G3_1400
#error "build with -DTARGET_G3_1400 (the FM-S8 hook code is G3-only)"
#endif

static int g_checks, g_fail;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------------ M7 shims */
#define FAKE_DUMP_BASE     0x50020000u
#define L1C_RXDFE_DUMP_CTL 0x71203634u
#define WTFG3_MAGIC         0x494a444fu

static uint32_t g_regs_base[64];
static uint32_t g_regs_ctl[16];
static uint32_t g_reg_dummy;
static volatile uint32_t *host_reg(uint32_t a)
{
    if (a >= FAKE_DUMP_BASE && a < FAKE_DUMP_BASE + 256u) return (volatile uint32_t *)&g_regs_base[(a - FAKE_DUMP_BASE) / 4u];
    if (a >= L1C_RXDFE_DUMP_CTL && a < L1C_RXDFE_DUMP_CTL + 64u) return (volatile uint32_t *)&g_regs_ctl[(a - L1C_RXDFE_DUMP_CTL) / 4u];
    return (volatile uint32_t *)&g_reg_dummy;
}
#define REG32(a) (*host_reg((uint32_t)(a)))

static uint32_t g_ring[S2_IQ_RING_I8_LEN / 4u];
#define FM_RING_ADDR(off) ((uintptr_t)((uint8_t *)g_ring + (off)))
#define FM_DMB()          __sync_synchronize()
#define FM_DSB()          __sync_synchronize()
#define FM_DSB_ISB()      __sync_synchronize()
#define FM_ISB_DSB()      __sync_synchronize()

static struct timespec g_t0;
static uint32_t XTASK_GET_TICK(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((ts.tv_sec - g_t0.tv_sec) * 1000 + (ts.tv_nsec - g_t0.tv_nsec) / 1000000);
}
static void VTASK_DELAY(uint32_t ticks) { if (ticks == 0u) sched_yield(); else usleep(ticks * 1000u); }

struct kal_task_attr {
    const char *name;
    void       *stack_buf;
    uint32_t    stack_size;
    uint32_t    priority;
    uint32_t    flags;
    void      (*entry)(void *);
    void       *arg;
    uint32_t    rsv[3];
};
typedef struct { void (*entry)(void *); void *arg; } thr_arg_t;
static void *thr_tramp(void *p) { thr_arg_t *a = (thr_arg_t *)p; a->entry(a->arg); return NULL; }
static int g_tasks_created;
static int KAL_TASK_CREATE(void **handle, const struct kal_task_attr *attr)
{
    thr_arg_t *a = (thr_arg_t *)malloc(sizeof(*a));
    a->entry = attr->entry;
    a->arg = attr->arg;
    pthread_t th;
    if (pthread_create(&th, NULL, thr_tramp, a) != 0) return -1;
    pthread_detach(th);
    *handle = (void *)(uintptr_t)1u;
    g_tasks_created++;
    return 0;
}

struct __attribute__((packed)) wtfg3_req { uint32_t magic, cmd, a0, a1, a2, a3; };
struct __attribute__((packed)) wtfg3_rsp { uint32_t magic, cmd, status, len; };

/* fake usb0bulk10 IN endpoint */
static uint8_t g_usb_buf[64u << 20];
static s2_ring_t g_usb;
static volatile int g_usb_delay_us;   /* per DEV_WRITE */
static volatile int g_usb_fail;
static volatile uint64_t g_usb_writes;
static pthread_mutex_t g_usb_mx = PTHREAD_MUTEX_INITIALIZER; /* TX task + command task write */
static int DEV_WRITE(void *dev, uint32_t off, const void *buf, uint32_t len)
{
    (void)dev; (void)off;
    if (g_usb_fail) return -1;
    if (g_usb_delay_us) usleep((useconds_t)g_usb_delay_us);
    pthread_mutex_lock(&g_usb_mx);
    int rc = s2_ring_write_all(&g_usb, buf, len) == 0 ? (int)len : 0;
    g_usb_writes++;
    pthread_mutex_unlock(&g_usb_mx);
    return rc;
}

/* same helpers as s2_ap_hook.c (kept identical in behaviour) */
static int usb_send_all(void *dev, const uint8_t *src, uint32_t len)
{
    uint32_t sent = 0, retries = 0;
    while (sent < len) {
        uint32_t chunk = len - sent;
        if (chunk > 65536u) chunk = 65536u;
        int n = DEV_WRITE(dev, 0, src + sent, chunk);
        if (n > 0) { sent += (uint32_t)n; retries = 0; }
        else { if (++retries > 500u) return -1; VTASK_DELAY(1); }
    }
    return (int)sent;
}
static void send_rsp(void *dev, uint32_t cmd, uint32_t status, const void *payload, uint32_t len)
{
    struct wtfg3_rsp hdr = { WTFG3_MAGIC, cmd, status, len };
    if (usb_send_all(dev, (const uint8_t *)&hdr, sizeof(hdr)) < 0) return;
    if (len > 0 && payload) usb_send_all(dev, (const uint8_t *)payload, len);
}
static uint32_t get_live_dump_base(void) { return FAKE_DUMP_BASE; }

/* M7 primitives on the host: privileged, DWT = monotonic nanoseconds, no MPU/CCR. */
#define FM_HOST_TEST 1
static uint32_t fm_priv(void) { return 1u; }
static inline uint32_t fm_irq_save(void) { return 0u; }
static inline void fm_irq_restore(uint32_t p) { (void)p; }
static uint32_t fm_cyc(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
}
static uint32_t fm_sp(void) { return (uint32_t)(uintptr_t)__builtin_frame_address(0); }
static uint32_t fm_ccr(void) { return 0u; }
static uint32_t fm_dwt_present(void) { return 1u; }
static uint32_t fm_dwt_ensure(void) { return 1u; }
static void fm_mpu_snapshot(void) { }
static uint32_t fm_bench_cached(uint32_t word) { (void)word; return S2_FM_DIAG_NOT_RUN; }
/* slow-M7 injection: busy-wait this long after every demodulated block */
static volatile uint32_t g_slow_block_us;
static void host_block_hook(void)
{
    if (!g_slow_block_us) return;
    uint32_t t0 = fm_cyc();
    while (fm_cyc() - t0 < g_slow_block_us * 1000u) { }
}
#define FM_HOST_BLOCK_HOOK() host_block_hook()

#include "s2_ap_hook_fm.h"   /* the code under test */

/* ------------------------------------------------------------------ simulated DMA */
static uint32_t *g_src;           /* synthetic instants (2 words each) */
static uint32_t g_src_n;
static volatile int g_dma_pause, g_quit;
static volatile uint64_t g_dma_instants;

static void *dma_thread(void *arg)
{
    (void)arg;
    const uint32_t ring_inst = S2_IQ_RING_I8_LEN / 8u;
    int running = 0;
    struct timespec t0;
    uint64_t produced = 0;
    uint32_t wr = 0, src = 0;
    while (!g_quit) {
        int en = (__atomic_load_n(&g_regs_ctl[0], __ATOMIC_ACQUIRE) & 1u) && !g_dma_pause;
        if (!en) { if (!(g_regs_ctl[0] & 1u)) running = 0; usleep(200); continue; }
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        if (!running) { running = 1; t0 = ts; produced = 0; wr = 0; }
        double el = (double)(ts.tv_sec - t0.tv_sec) + (double)(ts.tv_nsec - t0.tv_nsec) * 1e-9;
        uint64_t target = (uint64_t)(el * 15360000.0);
        while (produced < target) {
            uint32_t n = (uint32_t)(target - produced);
            if (n > 4096u) n = 4096u;
            if (n > ring_inst - wr) n = ring_inst - wr;
            if (n > g_src_n - src) n = g_src_n - src;
            memcpy(&g_ring[2u * wr], &g_src[2u * src], (size_t)n * 8u);
            wr = (wr + n) % ring_inst;
            src = (src + n) % g_src_n;
            produced += n;
            __atomic_store_n(&g_regs_base[0x5cu / 4u], S2_IQ_DUMP_DST + wr * 8u, __ATOMIC_RELEASE);
        }
        g_dma_instants = produced;
        usleep(150);
    }
    return NULL;
}

/* ------------------------------------------------------------------ "daemon" side */
typedef struct {
    s2_fms_parser_t p;
    fm_cvbs_demod_t d;
    uint64_t samples, gaps, gap_lost;
    int fields, stats, ends, end_reason, acks;
    uint32_t last_ack_status, last_ack_len;
    uint32_t ack_words[S2_FM_DIAG_WORDS];
    s2_fms8_stat_t last_stat;
    s2_fms8_stat2_t last_x;
    int stats2, lapsafe_all, fast_all;
    uint32_t x_rate_min, x_rate_max;
    uint32_t max_rate, min_rate;
} rx_t;
static rx_t g_rx;
static pthread_mutex_t g_rx_mx = PTHREAD_MUTEX_INITIALIZER;

static void rx_samples(void *u, const int8_t *s, uint32_t n, uint64_t f) { (void)f; rx_t *r = (rx_t *)u; r->samples += n; r->fields += fm_cvbs_process_fm_s8(&r->d, s, n); }
static void rx_gap(void *u, uint64_t lost, int reason) { (void)reason; rx_t *r = (rx_t *)u; r->gaps++; r->gap_lost += lost; fm_cvbs_resync(&r->d); }
static void rx_stat(void *u, const s2_fms8_stat_t *st)
{
    rx_t *r = (rx_t *)u;
    r->stats++;
    r->last_stat = *st;
    if (st->rate_meas_hz) {
        if (st->rate_meas_hz > r->max_rate) r->max_rate = st->rate_meas_hz;
        if (r->min_rate == 0 || st->rate_meas_hz < r->min_rate) r->min_rate = st->rate_meas_hz;
    }
}
static void rx_stat2(void *u, const s2_fms8_stat2_t *x)
{
    rx_t *r = (rx_t *)u;
    if (r->stats2 == 0) { r->lapsafe_all = 1; r->fast_all = 1; }
    r->stats2++;
    r->last_x = *x;
    if (x->ticks_win >= 900u) {
        if (!(x->flags & S2_FM_ST2_LAPSAFE)) r->lapsafe_all = 0;
        uint32_t hz = (uint32_t)((uint64_t)x->dma_inst_win * 1000u / x->ticks_win);
        if (hz > r->x_rate_max) r->x_rate_max = hz;
        if (r->x_rate_min == 0 || hz < r->x_rate_min) r->x_rate_min = hz;
    }
    if (!(x->flags & S2_FM_ST2_FAST)) r->fast_all = 0;
}
static void rx_end(void *u, uint32_t reason) { rx_t *r = (rx_t *)u; r->ends++; r->end_reason = (int)reason; }
static void rx_wtfg3(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len)
{
    rx_t *r = (rx_t *)u;
    if (cmd != S2_CMD_IQ_FIELD_FM) return;
    r->acks++;
    r->last_ack_status = status;
    r->last_ack_len = len;
    memset(r->ack_words, 0, sizeof(r->ack_words));
    memcpy(r->ack_words, p, len > sizeof(r->ack_words) ? sizeof(r->ack_words) : len);
    /* START reply carries the session id (the real daemon reads it synchronously) */
    if (status == S2_FM_OK && len == 32u) r->p.session = r->ack_words[0];
}
static const s2_fms_cb_t g_cb = { rx_samples, rx_gap, rx_stat, rx_end, rx_wtfg3, &g_rx, rx_stat2 };

static void *rx_thread(void *arg)
{
    (void)arg;
    while (!g_quit) {
        const uint8_t *p;
        uint64_t n = s2_ring_peek(&g_usb, &p);
        if (n == 0) { usleep(200); continue; }
        pthread_mutex_lock(&g_rx_mx);
        s2_fms_feed(&g_rx.p, p, (size_t)n, &g_cb);
        pthread_mutex_unlock(&g_rx_mx);
        s2_ring_consume(&g_usb, n);
    }
    return NULL;
}

static void rx_reset_rate(uint32_t rate)
{
    pthread_mutex_lock(&g_rx_mx);
    uint32_t keep_session = g_rx.p.session;
    memset(&g_rx, 0, sizeof(g_rx));
    s2_fms_init(&g_rx.p, keep_session, rate);
    fm_cvbs_init(&g_rx.d, rate, rate == S2_FM_RATE_HZ ? 1 : 0);
    fm_cvbs_enable_stream_mode(&g_rx.d);
    pthread_mutex_unlock(&g_rx_mx);
}
static void rx_reset(void) { rx_reset_rate(S2_FM_RATE_HZ); }

static void cmd(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    struct wtfg3_req q = { WTFG3_MAGIC, S2_CMD_IQ_FIELD_FM, a0, a1, a2, a3 };
    (void)fm_dispatch((void *)0x1, &q);
}
static void cmd_other(uint32_t c)
{
    struct wtfg3_req q = { WTFG3_MAGIC, c, 0, 0, 0, 0 };
    int handled = fm_dispatch((void *)0x1, &q);
    CHECK(handled == 1, "cmd %u consumed by fm_dispatch while streaming", c);
}
static void wait_ms(int ms) { usleep((useconds_t)ms * 1000u); }
static int wait_idle(int ms) { for (int t = 0; t < ms; t += 5) { if (g_fm_state == FM_ST_IDLE) return 1; wait_ms(5); } return 0; }
static int wait_acks(int n, int ms) { for (int t = 0; t < ms; t += 5) { if (g_rx.acks >= n) return 1; wait_ms(5); } return 0; }

static uint32_t start_session_ex(uint32_t rate, uint32_t mask, uint32_t a3)
{
    int a0 = g_rx.acks;
    cmd(S2_FM_OP_START, rate, mask, a3);
    wait_acks(a0 + 1, 1000);
    return g_rx.last_ack_status == S2_FM_OK ? g_rx.ack_words[0] : 0u;
}
static uint32_t start_session(uint32_t mask) { return start_session_ex(S2_FM_RATE_HZ, mask, 0u); }

/* run `ms` with a keepalive every second, then STOP and wait for END + ACK */
static rx_t run_and_stop(uint32_t sid, int ms)
{
    for (int t = 0; t < ms; t += 500) {
        wait_ms(500);
        if (t % 1000 == 500) cmd(S2_FM_OP_KEEPALIVE, sid, 0, 0);
    }
    int a = g_rx.acks;
    cmd(S2_FM_OP_STOP, sid, 0, 0);
    wait_idle(3000);
    wait_acks(a + 1, 1000);
    wait_ms(50);
    pthread_mutex_lock(&g_rx_mx);
    rx_t r = g_rx;
    pthread_mutex_unlock(&g_rx_mx);
    return r;
}

/* ------------------------------------------------------------------ scenarios */
int main(void)
{
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    printf("test_s2_ap_hook_fm (hook FM-S8 code on host, lease=%u ms):\n", (unsigned)S2_FM_LEASE_MS);
    s2_ring_init(&g_usb, g_usb_buf, sizeof(g_usb_buf));

    static uint32_t ref[640 * 240];
    make_ref(ref);
    vstd_t ntsc = { 0, 15734.2657, 3579545.45, 9.6, 52.4, 262, 20, 240 };
    g_src = synth_words(ref, &ntsc, 16, 22.0, 150e3, 4.0e6, 2500.0, 200.0, -150.0, &g_src_n);

    pthread_t th_dma, th_rx;
    pthread_create(&th_dma, NULL, dma_thread, NULL);
    pthread_create(&th_rx, NULL, rx_thread, NULL);
    rx_reset();

    /* 1. CAPS */
    cmd(S2_FM_OP_CAPS, 0, 0, 0);
    wait_acks(1, 500);
    if (getenv("HOOKFM_DEBUG"))
        printf("    [dbg] usb used=%llu head=%llu writes=%llu wtfg3=%llu bad=%llu resync=%llu acks=%d st=%d hdr_have=%u\n",
               (unsigned long long)s2_ring_used(&g_usb), (unsigned long long)g_usb.head,
               (unsigned long long)g_usb_writes, (unsigned long long)g_rx.p.wtfg3_msgs,
               (unsigned long long)g_rx.p.bad_headers, (unsigned long long)g_rx.p.resync_bytes,
               g_rx.acks, g_rx.p.state, g_rx.p.hdr_have);
    CHECK(g_rx.last_ack_status == S2_FM_OK && g_rx.last_ack_len == 32 && g_rx.ack_words[0] == S2_FM_CAPS_VERSION2 &&
          g_rx.ack_words[1] == 1 && g_rx.ack_words[2] == S2_FM_RATE_HZ && g_rx.ack_words[3] == 8192 &&
          g_rx.ack_words[4] == FM_SLOTS, "CAPS v2, FM-S8, 15.36 MHz, 8192, 16 slots");
    {
        uint32_t want = S2_FM_FEAT_STAT2 | S2_FM_FEAT_DIAG | S2_FM_FEAT_RATE_HALF | S2_FM_FEAT_KERNEL_SEL |
                        S2_FM_FEAT_PRIV | S2_FM_FEAT_DWT | S2_FM_FEAT_LUT6;
        CHECK((g_rx.ack_words[7] & want) == want, "CAPS v2 features 0x%02x", g_rx.ack_words[7]);
    }
    CHECK(g_tasks_created == 0, "CAPS does not create tasks");

    /* 2. bad START args: unknown rate, 7.68 MHz with the reference kernel, two antennas */
    cmd(S2_FM_OP_START, 5000000u, 0x04, 0);
    wait_acks(2, 500);
    CHECK(g_rx.last_ack_status == S2_FM_ERR_BAD_ARG, "START at 5 MHz rejected");
    cmd(S2_FM_OP_START, S2_FM_RATE_HALF_HZ, 0x04, S2_FM_START_REF_KERNEL);
    wait_acks(3, 500);
    CHECK(g_rx.last_ack_status == S2_FM_ERR_BAD_ARG, "START 7.68 MHz + reference kernel rejected");
    cmd(S2_FM_OP_START, S2_FM_RATE_HZ, 0x0c, 0);
    wait_acks(4, 500);
    CHECK(g_rx.last_ack_status == S2_FM_ERR_BAD_ARG && g_fm_state == FM_ST_IDLE, "START with 2 antennas rejected");
    cmd(S2_FM_OP_KEEPALIVE, 1, 0, 0);
    wait_acks(5, 500);
    CHECK(g_rx.last_ack_status == S2_FM_ERR_NO_SESSION, "KEEPALIVE while idle -> NO_SESSION");

    /* 3. 3-second session, keepalive every 1 s, ignored commands, STOP */
    rx_reset();
    uint32_t sid = start_session(0x04);
    CHECK(sid != 0 && g_fm_state == FM_ST_RUN && g_tasks_created == 2, "START ok, session %08x, 2 tasks", sid);
    CHECK(g_rx.ack_words[3] == 0, "word0 chosen (word1 is noise): ac0=%u ac1=%u", g_rx.ack_words[5], g_rx.ack_words[6]);
    for (int s = 0; s < 3; s++) {
        wait_ms(1000);
        cmd(S2_FM_OP_KEEPALIVE, sid, 0, 0);
        if (s == 1) { cmd_other(1u); cmd_other(5u); }   /* PING, IQ_CAPTURE must be ignored */
    }
    double t_stop = (double)XTASK_GET_TICK();
    int acks_before = g_rx.acks;
    cmd(S2_FM_OP_STOP, sid, 0, 0);
    int idle = wait_idle(2000);
    wait_acks(acks_before + 1, 1000);
    wait_ms(50);
    double stop_ms = (double)XTASK_GET_TICK() - t_stop;
    pthread_mutex_lock(&g_rx_mx);
    rx_t r = g_rx;
    pthread_mutex_unlock(&g_rx_mx);
    double secs = (double)r.p.samples / 15360000.0;
    printf("  session: %.2f s of samples, %llu records, %d STAT, fields=%d (%.1f/s), hsync=%u color=%d (burst lines %.0f%%)\n",
           secs, (unsigned long long)r.p.records, r.stats, r.fields, r.fields / secs, r.d.hsync_count,
           r.d.color_locked, r.d.drawn_lines ? 100.0 * r.d.color_lines / r.d.drawn_lines : 0.0);
    printf("  session: STAT rate %u..%u Hz, producer busy %u permille (host), tx_records=%u, keepalives=%u, ignored=%u, gaps=%llu, usb writes=%llu, STOP->idle %.0f ms\n",
           r.min_rate, r.max_rate, r.last_stat.busy_permille, r.last_stat.tx_records, r.last_stat.keepalives,
           r.last_stat.cmd_ignored, (unsigned long long)r.gaps, (unsigned long long)g_usb_writes, stop_ms);
    CHECK(idle && g_fm_state == FM_ST_IDLE, "hook back to idle after STOP");
    CHECK(r.ends == 1 && r.end_reason == (int)S2_FMS8_END_STOP, "END(stop) received");
    CHECK(r.acks == acks_before + 1 && r.last_ack_status == S2_FM_OK && r.ack_words[0] == sid, "STOP ACK after END");
    CHECK(secs > 2.8 && secs < 3.6, "~3 s of continuous samples (%.2f)", secs);
    CHECK(r.gaps == 0 && r.p.gap_samples == 0 && r.last_stat.gap_samples == 0, "no gaps on a healthy link");
    CHECK(r.stats >= 3, ">= 3 STAT records (%d)", r.stats);
    CHECK(r.min_rate > 15360000u * 0.97 && r.max_rate < 15360000u * 1.03, "measured rate within 3%% of 15.36 MHz");
    CHECK(r.last_stat.keepalives == 3 && r.last_stat.cmd_ignored == 2, "3 keepalives counted, 2 commands ignored");
    CHECK(r.fields / secs > 55.0, "> 55 fields/s decoded continuously (%.1f)", r.fields / secs);
    CHECK(r.d.color_locked && r.d.hsync_locked, "decoder locked with color");
    CHECK(r.p.bad_headers == 0 && r.p.resync_bytes == 0, "no framing errors");
    printf("  STAT v2: %d records, lap-safe DMA %u..%u Hz, blocks/win=%u, rd=%u ns dm=%u ns per window, poll gap max %u ns, kernel=%s\n",
           r.stats2, r.x_rate_min, r.x_rate_max, r.last_x.blocks_win, r.last_x.rd_cyc_win, r.last_x.dm_cyc_win,
           r.last_x.poll_gap_max, (r.last_x.flags & S2_FM_ST2_FAST) ? "fast" : "ref");
    CHECK(r.stats2 == r.stats && r.p.stats_v2 == (uint64_t)r.stats, "every STAT carries the v2 extension");
    CHECK(r.lapsafe_all && r.fast_all && (r.last_x.flags & S2_FM_ST2_DWT), "STAT v2 flags: lap-safe, fast kernel, DWT");
    CHECK(r.x_rate_min > 15360000u * 0.97 && r.x_rate_max < 15360000u * 1.03, "STAT v2 DMA rate within 3%%");
    CHECK(r.last_x.blocks_win > 0 && r.last_x.rd_cyc_win > 0 && r.last_x.dm_cyc_win > 0 && r.last_x.cyc_win > 0,
          "cycle breakdown present");

    /* 4. idempotent STOP after the session */
    int a1 = g_rx.acks;
    cmd(S2_FM_OP_STOP, sid, 0, 0);
    wait_acks(a1 + 1, 500);
    CHECK(g_rx.last_ack_status == S2_FM_OK && g_rx.ack_words[0] == sid, "repeated STOP -> idempotent ACK");

    /* 4b. reference kernel (A/B): same stream, v1 discriminator reading the ring */
    rx_reset();
    sid = start_session_ex(S2_FM_RATE_HZ, 0x04, S2_FM_START_REF_KERNEL);
    r = run_and_stop(sid, 2000);
    secs = (double)r.p.samples / 15360000.0;
    printf("  reference kernel: %.2f s, fields=%d (%.1f/s), gaps=%llu, color=%d, kernel=%s\n", secs, r.fields,
           r.fields / secs, (unsigned long long)r.gaps, r.d.color_locked, (r.last_x.flags & S2_FM_ST2_FAST) ? "fast" : "ref");
    CHECK(sid && r.ends == 1 && r.gaps == 0 && r.fields / secs > 55.0 && r.d.color_locked, "reference kernel session healthy");
    CHECK(r.stats2 > 0 && !(r.last_x.flags & S2_FM_ST2_FAST), "STAT v2 reports the reference kernel");

    /* 4b2. LUT (division-free) kernel */
    rx_reset();
    sid = start_session_ex(S2_FM_RATE_HZ, 0x04, S2_FM_START_LUT6_KERNEL);
    r = run_and_stop(sid, 2000);
    secs = (double)r.p.samples / 15360000.0;
    printf("  LUT kernel: %.2f s, fields=%d (%.1f/s), gaps=%llu, color=%d (burst lines %.0f%%), kernel flags 0x%02x\n", secs,
           r.fields, r.fields / secs, (unsigned long long)r.gaps, r.d.color_locked,
           r.d.drawn_lines ? 100.0 * r.d.color_lines / r.d.drawn_lines : 0.0, r.last_x.flags);
    CHECK(sid && r.ends == 1 && r.gaps == 0 && r.fields / secs > 55.0 && r.d.color_locked, "LUT kernel session healthy, color");
    CHECK(r.stats2 > 0 && (r.last_x.flags & S2_FM_ST2_LUT6), "STAT v2 reports the LUT kernel");
    int ak = g_rx.acks;
    cmd(S2_FM_OP_START, S2_FM_RATE_HZ, 0x04, S2_FM_START_REF_KERNEL | S2_FM_START_LUT6_KERNEL);
    wait_acks(ak + 1, 500);
    CHECK(g_rx.last_ack_status == S2_FM_ERR_BAD_ARG && g_fm_state == FM_ST_IDLE, "START with two kernels rejected");

    /* 4c. 7.68 MS/s output (two-instant average). The phase step between averaged
     * instants wraps once |f| > 3.84 MHz, so this mode needs deviation + offset below
     * Nyquist: the source here peaks at 3.15 MHz (the default synth reaches 3.85 MHz at
     * sync tip, which loses H lock in this mode). */
    uint32_t *src_full = g_src, n_full = g_src_n, n_low = 0;
    uint32_t *src_low = synth_words(ref, &ntsc, 16, 22.0, 150e3, 3.0e6, 2500.0, 200.0, -150.0, &n_low);
    g_src_n = n_low; g_src = src_low;
    rx_reset_rate(S2_FM_RATE_HALF_HZ);
    sid = start_session_ex(S2_FM_RATE_HALF_HZ, 0x04, 0u);
    CHECK(sid && g_rx.ack_words[2] == S2_FM_RATE_HALF_HZ, "START at 7.68 MHz accepted");
    r = run_and_stop(sid, 2000);
    g_src = src_full; g_src_n = n_full;
    secs = (double)r.p.samples / 7680000.0;
    printf("  7.68 MS/s (dev 3.0 MHz): %.2f s of samples, %llu records, fields=%d (%.1f/s), hsync locked=%d, gaps=%llu, STAT rate %u..%u Hz\n",
           secs, (unsigned long long)r.p.records, r.fields, r.fields / secs, r.d.hsync_locked,
           (unsigned long long)r.gaps, r.min_rate, r.max_rate);
    CHECK(r.ends == 1 && r.gaps == 0 && r.p.bad_headers == 0, "7.68 MS/s session clean");
    CHECK(secs > 1.6 && secs < 2.6, "7.68 MS/s sample clock (%.2f s)", secs);
    CHECK(r.min_rate > 15360000u * 0.97 && r.max_rate < 15360000u * 1.03, "STAT rate still counts DMA instants (15.36 M)");
    CHECK(r.fields / secs > 55.0 && r.d.hsync_locked, "decoder locks on the 7.68 MS/s stream (%.1f fields/s)", r.fields / secs);
    CHECK(r.stats2 > 0 && (r.last_x.flags & S2_FM_ST2_HALF), "STAT v2 reports the 7.68 MS/s mode");

    /* 4d. slow M7: 2.3 ms per 8192-instant block (~280 ns/sample, the field case). The
     * v1 estimate aliased to ~5 MHz here; v2 must still read 15.36 MHz and count every
     * skip exactly (parser == M7). */
    rx_reset();
    g_slow_block_us = 2300u;
    sid = start_session(0x04);
    r = run_and_stop(sid, 3000);
    g_slow_block_us = 0u;
    printf("  slow M7: STAT rate %u..%u Hz, dma_overruns=%u, gap_samples M7=%llu parser=%llu, out %.2f MS/s, busy %u permille, lap risk %u\n",
           r.min_rate, r.max_rate, r.last_stat.dma_overruns, (unsigned long long)r.last_stat.gap_samples,
           (unsigned long long)r.p.gap_samples, (double)r.p.samples / 3.0e6, r.last_stat.busy_permille, r.last_x.lap_risk);
    CHECK(r.min_rate > 15360000u * 0.97 && r.max_rate < 15360000u * 1.03, "slow M7: lap-safe rate stays at 15.36 MHz");
    CHECK(r.last_stat.dma_overruns > 3, "slow M7: DMA overruns counted (%u)", r.last_stat.dma_overruns);
    CHECK(r.p.gap_samples == r.last_stat.gap_samples && r.gaps > 0, "slow M7: parser lost == M7 gap_samples");
    CHECK(r.lapsafe_all && r.last_x.lap_risk == 0, "slow M7: every poll gap stays lap-safe");
    CHECK(r.last_stat.busy_permille > 800, "slow M7: producer busy (%u)", r.last_stat.busy_permille);

    /* 4e. DIAG (idle): DMA probe on ANT2 + micro-benchmarks */
    int ad = g_rx.acks;
    cmd(S2_FM_OP_DIAG, 0u, 0x04, 0);
    wait_acks(ad + 1, 3000);
    {
        uint32_t *d = g_rx.ack_words;
        double hz = d[S2_FMD_DMA_TICKS] ? (double)d[S2_FMD_DMA_INST] * 1000.0 / d[S2_FMD_DMA_TICKS] : 0.0;
        printf("  DIAG: version=%u features=0x%02x cyc/tick=%u dma=%u inst/%u ticks (%.0f Hz) still_max=%u ns ldr=%u ldm=%u dm_ref=%u dm_fast=%u dm_ram=%u (x16 ns) cached=%s\n",
               d[0], d[1], d[S2_FMD_CYC_PER_TICK], d[S2_FMD_DMA_INST], d[S2_FMD_DMA_TICKS], hz,
               d[S2_FMD_DMA_STILL_MAX], d[S2_FMD_RD_LDR_X16], d[S2_FMD_RD_LDM_X16], d[S2_FMD_DM_REF_X16],
               d[S2_FMD_DM_FAST_X16], d[S2_FMD_DM_FAST_RAM_X16],
               d[S2_FMD_RD_CACHED_X16] == S2_FM_DIAG_NOT_RUN ? "not-run" : "run");
        CHECK(g_rx.last_ack_status == S2_FM_OK && g_rx.last_ack_len == 4u * S2_FM_DIAG_WORDS && d[0] == S2_FM_DIAG_VERSION,
              "DIAG reply v1, %u B", 4u * S2_FM_DIAG_WORDS);
        CHECK(d[S2_FMD_DM_LUT6_X16] && d[S2_FMD_DM_FAST_HALF_X16] && d[S2_FMD_DM_LUT6_HALF_X16], "DIAG LUT/half benches measured");
        CHECK(d[S2_FMD_CYC_PER_TICK] > 900000u && d[S2_FMD_CYC_PER_TICK] < 1100000u, "DIAG cycles/tick (host ns per ms)");
        CHECK(hz > 15360000.0 * 0.97 && hz < 15360000.0 * 1.03, "DIAG DMA probe at 15.36 MHz (%.0f)", hz);
        CHECK(d[S2_FMD_RD_LDR_X16] && d[S2_FMD_RD_LDM_X16] && d[S2_FMD_DM_REF_X16] && d[S2_FMD_DM_FAST_X16],
              "DIAG benches measured");
        CHECK(d[S2_FMD_RD_CACHED_X16] == S2_FM_DIAG_NOT_RUN, "cached bench not run without the opt-in");
        CHECK(g_regs_ctl[0] == 0u && g_fm_state == FM_ST_IDLE, "DIAG leaves the DMA stopped and the hook idle");
    }

    /* 5. lease expiry (no keepalive) */
    rx_reset();
    sid = start_session(0x08);
    double t_lease = (double)XTASK_GET_TICK();
    int lidle = wait_idle((int)S2_FM_LEASE_MS + 2000);
    double lease_ms = (double)XTASK_GET_TICK() - t_lease;
    wait_ms(30);
    printf("  lease: END after %.0f ms without KEEPALIVE (lease %u ms)\n", lease_ms, (unsigned)S2_FM_LEASE_MS);
    CHECK(lidle && g_rx.ends == 1 && g_rx.end_reason == (int)S2_FMS8_END_LEASE, "END(lease)");
    /* measured from the START ACK, which the hook sends just before arming the lease: +-5 ms */
    CHECK(lease_ms >= S2_FM_LEASE_MS - 5 && lease_ms < S2_FM_LEASE_MS + 600, "lease honoured (%.0f ms)", lease_ms);

    /* 6. slow USB -> TX overruns -> exact gaps -> decoder resyncs and keeps decoding */
    rx_reset();
    g_usb_delay_us = 3000;   /* ~8 KiB-64 KiB writes at <= 333/s -> below 15.4 MB/s */
    sid = start_session(0x04);
    wait_ms(1200);
    cmd(S2_FM_OP_KEEPALIVE, sid, 0, 0);
    wait_ms(800);
    g_usb_delay_us = 0;
    cmd(S2_FM_OP_KEEPALIVE, sid, 0, 0);
    wait_ms(1000);
    cmd(S2_FM_OP_STOP, sid, 0, 0);
    wait_idle(3000);
    wait_ms(50);
    pthread_mutex_lock(&g_rx_mx);
    r = g_rx;
    pthread_mutex_unlock(&g_rx_mx);
    printf("  slow USB: tx_overruns=%u gap_samples(M7)=%llu, parser gaps=%llu lost=%llu, decoder resyncs=%u, fields=%d, color=%d\n",
           r.last_stat.tx_overruns, (unsigned long long)r.last_stat.gap_samples, (unsigned long long)r.gaps,
           (unsigned long long)r.p.gap_samples, r.d.resyncs, r.fields, r.d.color_locked);
    CHECK(r.last_stat.tx_overruns > 0, "TX overruns counted on the M7");
    CHECK(r.gaps > 0 && r.p.gap_samples == r.last_stat.gap_samples,
          "parser lost samples == M7 gap_samples (%llu vs %llu)",
          (unsigned long long)r.p.gap_samples, (unsigned long long)r.last_stat.gap_samples);
    CHECK(r.d.resyncs == r.gaps, "one decoder resync per gap");
    CHECK(r.ends == 1 && r.end_reason == (int)S2_FMS8_END_STOP, "session still ends cleanly (ends=%d reason=%d state=%u)",
          r.ends, r.end_reason, g_fm_state);
    CHECK(r.d.color_locked && r.d.hsync_locked, "decoder re-locked (color) after the link recovered");

    /* 7. DMA stall */
    rx_reset();
    sid = start_session(0x04);
    wait_ms(300);
    g_dma_pause = 1;
    double t_st = (double)XTASK_GET_TICK();
    int sidle = wait_idle(2000);
    double stall_ms = (double)XTASK_GET_TICK() - t_st;
    g_dma_pause = 0;
    wait_ms(30);
    printf("  DMA stall: END after %.0f ms\n", stall_ms);
    CHECK(sidle && g_rx.ends == 1 && g_rx.end_reason == (int)S2_FMS8_END_DMA, "END(dma) on a frozen DMA pointer");
    CHECK(g_regs_ctl[0] == 0u, "DMA disabled when the session ends");

    /* 8. USB failure: TX gives up, hook returns to idle without ACK */
    rx_reset();
    sid = start_session(0x04);
    wait_ms(300);
    int acks_f = g_rx.acks;
    g_usb_fail = 1;
    int fidle = wait_idle(3000);
    g_usb_fail = 0;
    wait_ms(30);
    CHECK(fidle && g_fm_state == FM_ST_IDLE, "USB failure -> session closed, hook idle");
    CHECK(g_rx.acks == acks_f, "no ACK written after a USB failure");
    cmd(S2_FM_OP_CAPS, 0, 0, 0);
    wait_acks(acks_f + 1, 500);
    CHECK(g_rx.last_ack_status == S2_FM_OK, "hook answers commands again after the failure");

    g_quit = 1;
    usleep(20000);
    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
