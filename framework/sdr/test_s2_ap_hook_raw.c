/*
 * test_s2_ap_hook_raw.c — Runs the hook's real RAW1 code (s2_ap_hook_raw.h, on top of
 * s2_ap_hook_fm.h) on the host.
 *
 *   - raw task          -> pthread created through the KAL_TASK_CREATE shim
 *   - RXDFE DMA         -> a thread writing synthetic NTSC FM I/Q into the 1.25 MiB ring at
 *                          the real 15.36 M instants/s and moving +0x5c
 *   - usb0bulk10 IN     -> DEV_WRITE shim into an s2_ring, optionally rate-limited (slow USB)
 *                          or refusing writes > 64 KiB (big-write fallback)
 *   - "daemon"          -> a thread running s2_rawp_feed + the A53 FM discriminator +
 *                          fm_cvbs_process_fm_s8 (what s2_raw_rx does)
 *   - command task      -> the test thread calling raw_dispatch() then fm_dispatch()
 *
 * Wall clock (~15 s). FM_HOST_TEST supplies the M7 primitives. No hardware.
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DTARGET_G3_1400
 *        -DS2_FM_LEASE_MS=1500 -DS2_RAW_LEASE_MS=1500 -pthread s2_fm_stream.c s2_raw_stream.c
 *        fm_cvbs_demod.c test_s2_ap_hook_raw.c -lm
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
#include "s2_raw_iq.h"
#include "s2_raw_stream.h"
#include "fm_cvbs_demod.h"
#include "test_fm_synth.h"

#ifndef TARGET_G3_1400
#error "build with -DTARGET_G3_1400"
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
    const char *name; void *stack_buf; uint32_t stack_size; uint32_t priority; uint32_t flags;
    void (*entry)(void *); void *arg; uint32_t rsv[3];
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
static uint8_t g_usb_buf[256u << 20];
static s2_ring_t g_usb;
static volatile double g_usb_Bps;          /* 0 = unlimited */
static volatile int g_usb_fail, g_usb_refuse_big;
static volatile uint64_t g_usb_writes, g_usb_big_writes;
static pthread_mutex_t g_usb_mx = PTHREAD_MUTEX_INITIALIZER;
static int DEV_WRITE(void *dev, uint32_t off, const void *buf, uint32_t len)
{
    (void)dev; (void)off;
    if (g_usb_fail) return -1;
    if (len > 65536u) {
        if (g_usb_refuse_big) return -5;
        g_usb_big_writes++;
    }
    if (g_usb_Bps > 0.0) usleep((useconds_t)((double)len * 1e6 / g_usb_Bps));
    pthread_mutex_lock(&g_usb_mx);
    int rc = s2_ring_write_all(&g_usb, buf, len) == 0 ? (int)len : 0;
    g_usb_writes++;
    pthread_mutex_unlock(&g_usb_mx);
    return rc;
}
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

#include "s2_ap_hook_fm.h"   /* DMA programming, fm_poll, FM-S8 (must stay compatible) */
#include "s2_ap_hook_raw.h"  /* the code under test */

/* ------------------------------------------------------------------ simulated DMA */
static uint32_t *g_src;
static uint32_t g_src_n;
static volatile int g_dma_pause, g_quit;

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
        usleep(150);
    }
    return NULL;
}

/* ------------------------------------------------------------------ "daemon" side */
typedef struct {
    s2_rawp_t p;
    fm_cvbs_demod_t d;
    s2_fm_s8_state_t fm;
    uint64_t inst, gaps;
    int fields, stats, ends, acks, lapsafe_all;
    uint32_t end_reason, last_ack_status, last_ack_len, word;
    uint32_t ack_words[8];
    uint32_t rate_min, rate_max, stat_flags_or;
    s2_raw_stat_t last;
} rx_t;
static rx_t g_rx;
static pthread_mutex_t g_rx_mx = PTHREAD_MUTEX_INITIALIZER;

static void rx_data(void *u, const uint8_t *p, uint32_t n, uint64_t f)
{
    (void)f;
    rx_t *r = (rx_t *)u;
    static uint32_t g[4096];
    static int8_t s8[4096];
    r->inst += n;
    while (n) {
        uint32_t k = n > 4096u ? 4096u : n;
        for (uint32_t i = 0; i < k; i++) memcpy(&g[i], p + 8u * i + 4u * r->word, 4);
        uint32_t o = s2_fm_s8_demod(&r->fm, g, 1u, k, s8);
        r->fields += fm_cvbs_process_fm_s8(&r->d, s8, o);
        p += 8u * k;
        n -= k;
    }
}
static void rx_gap(void *u, uint64_t lost, int reason) { (void)lost; (void)reason; rx_t *r = (rx_t *)u; r->gaps++; s2_fm_s8_discontinuity(&r->fm); fm_cvbs_resync(&r->d); }
static void rx_stat(void *u, const s2_raw_stat_t *st)
{
    rx_t *r = (rx_t *)u;
    if (r->stats == 0) r->lapsafe_all = 1;
    r->stats++;
    r->last = *st;
    r->stat_flags_or |= st->flags;
    if (st->ticks_win >= 900u) {
        if (!(st->flags & S2_RAW_ST_LAPSAFE)) r->lapsafe_all = 0;
        uint32_t hz = (uint32_t)((uint64_t)st->dma_inst_win * 1000u / st->ticks_win);
        if (hz > r->rate_max) r->rate_max = hz;
        if (!r->rate_min || hz < r->rate_min) r->rate_min = hz;
    }
}
static void rx_end(void *u, uint32_t reason) { rx_t *r = (rx_t *)u; r->ends++; r->end_reason = reason; }
static void rx_wtfg3(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len)
{
    rx_t *r = (rx_t *)u;
    if (cmd != S2_CMD_IQ_RAW_CONT) return;
    r->acks++;
    r->last_ack_status = status;
    r->last_ack_len = len;
    memset(r->ack_words, 0, sizeof(r->ack_words));
    memcpy(r->ack_words, p, len > sizeof(r->ack_words) ? sizeof(r->ack_words) : len);
    if (status == S2_RAW_OK && len == 32u && r->ack_words[1] == 8u) { r->p.session = r->ack_words[0]; r->word = r->ack_words[3]; }
}
static const s2_rawp_cb_t g_cb = { rx_data, rx_gap, rx_stat, rx_end, rx_wtfg3, &g_rx };

static void *rx_thread(void *arg)
{
    (void)arg;
    while (!g_quit) {
        const uint8_t *p;
        uint64_t n = s2_ring_peek(&g_usb, &p);
        if (n == 0) { usleep(200); continue; }
        pthread_mutex_lock(&g_rx_mx);
        s2_rawp_feed(&g_rx.p, p, (size_t)n, &g_cb);
        pthread_mutex_unlock(&g_rx_mx);
        s2_ring_consume(&g_usb, n);
    }
    return NULL;
}
static void rx_reset(void)
{
    pthread_mutex_lock(&g_rx_mx);
    memset(&g_rx, 0, sizeof(g_rx));
    s2_rawp_init(&g_rx.p, 0u);
    fm_cvbs_init(&g_rx.d, 15360000u, 1);
    fm_cvbs_enable_stream_mode(&g_rx.d);
    s2_fm_s8_reset(&g_rx.fm, 1);
    pthread_mutex_unlock(&g_rx_mx);
}

static int dispatch(uint32_t c, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    struct wtfg3_req q = { WTFG3_MAGIC, c, a0, a1, a2, a3 };
    if (raw_dispatch((void *)0x1, &q)) return 1;
    return fm_dispatch((void *)0x1, &q);
}
static void wait_ms(int ms) { usleep((useconds_t)ms * 1000u); }
static int wait_acks(int n, int ms) { for (int t = 0; t < ms; t += 5) { if (g_rx.acks >= n) return 1; wait_ms(5); } return 0; }
static int wait_idle(int ms) { for (int t = 0; t < ms; t += 5) { if (g_raw_state == RAW_ST_IDLE) return 1; wait_ms(5); } return 0; }
static int wait_ends(int n, int ms) { for (int t = 0; t < ms; t += 5) { if (g_rx.ends >= n) return 1; wait_ms(5); } return 0; }

static uint32_t start_raw(uint32_t mask, uint32_t batch, uint32_t a3)
{
    int a = g_rx.acks;
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, mask, batch, a3);
    wait_acks(a + 1, 1000);
    return g_rx.last_ack_status == S2_RAW_OK ? g_rx.ack_words[0] : 0u;
}
static rx_t run_and_stop(uint32_t sid, int ms)
{
    for (int t = 0; t < ms; t += 500) {
        wait_ms(500);
        dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_KEEPALIVE, sid, 0, 0);
    }
    int a = g_rx.acks;
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_STOP, sid, 0, 0);
    wait_idle(3000);
    wait_acks(a + 1, 2000);
    for (int t = 0; t < 3000 && s2_ring_used(&g_usb); t += 5) wait_ms(5);
    pthread_mutex_lock(&g_rx_mx);
    rx_t r = g_rx;
    pthread_mutex_unlock(&g_rx_mx);
    return r;
}

int main(void)
{
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    printf("test_s2_ap_hook_raw (hook RAW1 code on host, lease=%u ms):\n", (unsigned)S2_RAW_LEASE_MS);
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
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_CAPS, 0, 0, 0);
    wait_acks(1, 500);
    CHECK(g_rx.last_ack_status == S2_RAW_OK && g_rx.last_ack_len == 32 && g_rx.ack_words[0] == 1 &&
          g_rx.ack_words[1] == S2_IQ_RING_I8_LEN && g_rx.ack_words[2] == S2_RAW_RATE_HZ && g_rx.ack_words[3] == 8 &&
          (g_rx.ack_words[6] & S2_RAW_FEAT_BIGWRITE), "CAPS v1: ring 1.25 MiB, 15.36 MHz, 8 B, big-write");
    CHECK(g_tasks_created == 0, "CAPS creates no task");

    /* 2. bad START: two antennas, batch not a multiple of 64 KiB, batch > ring/2, unknown flag */
    int a = g_rx.acks;
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, 0x0c, 0, 0);
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, 0x04, 100000u, 0);
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, 0x04, 0x100000u, 0);
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, 0x04, 0, 0x80u);
    wait_acks(a + 4, 1000);
    CHECK(g_rx.acks == a + 4 && g_rx.last_ack_status == S2_RAW_ERR_BAD_ARG && g_raw_state == RAW_ST_IDLE,
          "4 bad STARTs rejected, still idle");
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_KEEPALIVE, 1, 0, 0);
    wait_acks(a + 5, 500);
    CHECK(g_rx.last_ack_status == S2_RAW_ERR_NO_SESSION, "KEEPALIVE while idle -> NO_SESSION");

    /* 3. 2.5 s session, unlimited USB: every instant, colour, STAT, ignored commands, STOP */
    rx_reset();
    uint32_t sid = start_raw(0x04, 0, 0);
    CHECK(sid != 0 && g_raw_state == RAW_ST_RUN && g_tasks_created == 1, "START ok, session %08x, 1 task", sid);
    CHECK(g_rx.ack_words[3] == 0 && g_rx.ack_words[7] == S2_RAW_BATCH_DEFAULT, "word0 chosen, batch 256 KiB");
    wait_ms(400);
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_KEEPALIVE, sid, 0, 0);
    int ign = dispatch(S2_CMD_IQ_FIELD_FM, S2_FM_OP_START, S2_FM_RATE_HZ, 0x04, 0) + dispatch(1u, 0, 0, 0, 0);
    CHECK(ign == 2 && g_fm_state == FM_ST_IDLE, "FM-S8 START and PING consumed (ignored) during RAW1");
    rx_t r = run_and_stop(sid, 1800);
    double secs = (double)r.inst / 15360000.0;
    printf("  session: %.2f s of instants, %llu records, %d STAT, fields=%d (%.1f/s), color=%d, gaps=%llu, "
           "STAT dma %u..%u Hz, sent %u/%u, calls/win %u, ignored %u, keepalives %u\n",
           secs, (unsigned long long)r.p.records, r.stats, r.fields, r.fields / secs, r.d.color_locked,
           (unsigned long long)r.gaps, r.rate_min, r.rate_max, r.last.sent_inst_win, r.last.dma_inst_win,
           r.last.tx_calls_win, r.last.cmd_ignored, r.last.keepalives);
    CHECK(r.ends == 1 && r.end_reason == S2_RAW_END_STOP && r.last_ack_status == S2_RAW_OK && r.ack_words[0] == sid,
          "END(stop) then ACK");
    CHECK(g_raw_state == RAW_ST_IDLE && (g_regs_ctl[0] & 1u) == 0u, "idle, DMA stopped");
    CHECK(r.gaps == 0 && r.p.gap_events == 0 && r.p.torn == 0 && r.last.overruns == 0, "no gap, no torn payload");
    CHECK(secs > 2.0 && r.fields / secs > 57.0 && r.d.color_locked, "~60 fields/s with colour from the A53 path");
    CHECK(r.lapsafe_all && r.rate_min > 15000000u && r.rate_max < 15700000u, "STAT lap-safe, DMA ~15.36 MHz");
    CHECK(r.last.cmd_ignored == 2 && r.last.keepalives >= 1, "STAT: 2 ignored, keepalives counted");
    CHECK(r.p.resyncs == 0 && r.p.seq_gaps == 0, "clean framing");

    /* 4. slow USB (25.52 MB/s): the hook jumps forward and counts; parser sees the same */
    rx_reset();
    g_usb_Bps = 25.52e6;
    sid = start_raw(0x04, 0, 0);
    r = run_and_stop(sid, 2500);
    g_usb_Bps = 0.0;
    /* cumulative coverage: sent / (sent + skipped); the host DMA thread's per-window rate jitters */
    uint64_t cov = (r.last.sent_inst + r.last.gap_inst) ? r.last.sent_inst * 1000u / (r.last.sent_inst + r.last.gap_inst) : 0;
    printf("  slow USB 25.52 MB/s: overruns=%u gap M7=%llu parser=%llu, coverage=%llu permille, torn=%u\n",
           r.last.overruns, (unsigned long long)r.last.gap_inst, (unsigned long long)r.p.gap_inst,
           (unsigned long long)cov, r.last.torn);
    printf("    [slow] ends=%d reason=%u acks=%d stats=%d last: ticks_win=%u dma_win=%u sent_win=%u state=%u usb_used=%llu\n",
           r.ends, r.end_reason, r.acks, r.stats, r.last.ticks_win, r.last.dma_inst_win, r.last.sent_inst_win,
           g_raw_state, (unsigned long long)s2_ring_used(&g_usb));
    CHECK(r.last.overruns > 10 && r.p.gap_events > 5, "overruns counted (%u)", r.last.overruns);
    CHECK(r.p.gap_inst <= r.last.gap_inst && r.last.gap_inst - r.p.gap_inst <= S2_IQ_RING_I8_LEN / 8u,
          "parser gaps == hook gaps up to a trailing jump");
    {
        uint64_t txbps = r.last.ticks_win ? (uint64_t)r.last.sent_inst_win * 8000u / r.last.ticks_win : 0;
        CHECK(cov > 100 && cov < 500 && txbps > 20000000u && txbps < 26500000u,
              "coverage far below real time (%llu permille) at ~25 MB/s sent (%llu B/s)",
              (unsigned long long)cov, (unsigned long long)txbps);
    }
    CHECK(r.ends == 1 && r.end_reason == S2_RAW_END_STOP, "slow session still stops cleanly");

    /* 5. big writes accepted, then refused (fallback to 64 KiB pieces, session continues) */
    rx_reset();
    sid = start_raw(0x04, 0x80000u, S2_RAW_START_BIGWRITE);
    r = run_and_stop(sid, 1200);
    CHECK(g_usb_big_writes > 0 && (r.stat_flags_or & S2_RAW_ST_BIGWRITE) && r.gaps == 0, "big writes used (%llu)",
          (unsigned long long)g_usb_big_writes);
    rx_reset();
    g_usb_refuse_big = 1;
    sid = start_raw(0x04, 0, S2_RAW_START_BIGWRITE);
    r = run_and_stop(sid, 1200);
    g_usb_refuse_big = 0;
    CHECK((r.stat_flags_or & S2_RAW_ST_BIGWRITE_OFF) && r.ends == 1 && r.gaps == 0 && r.inst > 10000000u,
          "big write refused -> 64 KiB fallback, no loss");

    /* 6. lease: no KEEPALIVE -> END(lease) */
    rx_reset();
    sid = start_raw(0x04, 0, 0);
    int ok = wait_ends(1, 3000);
    CHECK(ok && g_rx.end_reason == S2_RAW_END_LEASE && wait_idle(500), "END(lease) after %u ms", (unsigned)S2_RAW_LEASE_MS);

    /* 7. DMA stall -> END(dma) */
    rx_reset();
    sid = start_raw(0x04, 0, 0);
    wait_ms(300);
    g_dma_pause = 1;
    ok = wait_ends(1, 2000);
    g_dma_pause = 0;
    CHECK(ok && g_rx.end_reason == S2_RAW_END_DMA && wait_idle(500), "DMA stall -> END(dma)");

    /* 8. USB failure: the session closes without END and the hook answers again */
    rx_reset();
    sid = start_raw(0x04, 0, 0);
    wait_ms(300);
    g_usb_fail = 1;
    ok = wait_idle(3000);
    g_usb_fail = 0;
    CHECK(ok, "USB failure -> idle");
    rx_reset();                       /* the daemon drops its parser with the failed session */
    a = g_rx.acks;
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_CAPS, 0, 0, 0);
    CHECK(wait_acks(a + 1, 500) && g_rx.last_ack_status == S2_RAW_OK, "CAPS answered after the failure");
    /* idempotent STOP of the last session */
    a = g_rx.acks;
    dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_STOP, sid, 0, 0);
    CHECK(wait_acks(a + 1, 500) && g_rx.last_ack_status == S2_RAW_OK && g_rx.ack_words[0] == sid, "idle STOP: idempotent ACK");

    /* 9. FM-S8 session running: a RAW1 START is ignored (cannot reprogram the DMA) */
    dispatch(S2_CMD_IQ_FIELD_FM, S2_FM_OP_START, S2_FM_RATE_HZ, 0x04, 0);
    for (int t = 0; t < 200 && g_fm_state != FM_ST_RUN; t += 5) wait_ms(5);
    int handled = dispatch(S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, 0x04, 0, 0);
    CHECK(g_fm_state == FM_ST_RUN && handled == 1 && g_raw_state == RAW_ST_IDLE && g_fm_cmd_ignored >= 1,
          "RAW1 START during FM-S8 ignored by fm_dispatch");
    g_fm_stop_req = 1u;
    for (int t = 0; t < 2000 && g_fm_state != FM_ST_IDLE; t += 5) wait_ms(5);
    CHECK(g_fm_state == FM_ST_IDLE, "FM-S8 session stopped");

    g_quit = 1;
    pthread_join(th_dma, NULL);
    pthread_join(th_rx, NULL);
    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
