/*
 * test_s2_raw_rx.c — Host tests for the daemon RAW1 session (s2_raw_rx.c + s2_raw_stream.c)
 * against a fake hook that emits the RXDFE ring format: 8-byte instants (word0 = synthetic
 * NTSC FM I/Q, word1 = low noise) in RAW1 DATA records, STAT ~1/s, END + ACK on STOP.
 * The fake follows the hook algorithm (s2_ap_hook_raw.h): DMA at 15.36 M instants/s, a USB
 * budget in bytes/s, jump forward + GAP when the sender falls more than half a ring behind.
 * The IN pipe is chopped into 2048 B + zero-length completions (the framing AnalG3N reports
 * for the Sparrow2 G3; not verified by us), so the parser must not rely on URB boundaries.
 * Virtual clock (deterministic); CPU per field is real host CPU time.
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE s2_raw_rx.c s2_raw_stream.c
 *        s2_usb_stream.c s2_usb_bulk.c fm_cvbs_demod.c test_s2_raw_rx.c -lm
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "s2_raw_rx.h"
#include "test_fm_synth.h"

static int g_checks, g_fail;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t g_now;
#define RING_INST (0x140000u / 8u)

/* ------------------------------------------------------------------ fake hook + usbfs */
#define FQ 128
typedef struct {
    uint8_t *in; size_t in_len, in_rd, in_cap;
    int mode;                   /* 0 ok, 1 old hook (unknown cmd), 2 START rejected */
    double usb_Bps;             /* sender budget (bytes per second) */
    double budget;
    int streaming, silent, zlp_pending, garbage_once;
    uint32_t session, seq, batch, stops, keepalives, pend;
    uint64_t t0, t_last, t_stat, rd_idx;
    uint32_t lease_ms; uint64_t lease_t;
    s2_raw_stat_t st;
    uint64_t w_dma, w_sent; uint32_t w_calls;
    s2_usbdevfs_urb_t *q[FQ]; int disc[FQ]; unsigned qh, qt;
    const uint32_t *src; uint32_t src_n;
} fdev_t;
static fdev_t g_dev;

static void in_put(const void *p, size_t n)
{
    if (g_dev.in_len + n > g_dev.in_cap) {
        memmove(g_dev.in, g_dev.in + g_dev.in_rd, g_dev.in_len - g_dev.in_rd);
        g_dev.in_len -= g_dev.in_rd; g_dev.in_rd = 0;
        if (g_dev.in_len + n > g_dev.in_cap) { g_dev.in_cap = (g_dev.in_len + n) * 2; g_dev.in = realloc(g_dev.in, g_dev.in_cap); }
    }
    memcpy(g_dev.in + g_dev.in_len, p, n);
    g_dev.in_len += n;
}
static void rsp(uint32_t cmd, uint32_t status, const void *payload, uint32_t len)
{
    s2_wtfg3_rsp_t h = { S2_WTFG3_MAGIC, cmd, status, len };
    in_put(&h, sizeof(h));
    if (len) in_put(payload, len);
}
static void rec(uint32_t flags, uint64_t first, uint32_t len, const void *pl)
{
    s2_raw_hdr_t h = { S2_RAW_MAGIC, 32, 1, (uint8_t)flags, g_dev.session, g_dev.seq++, first, len, 0 };
    h.check = s2_raw_hdr_check(&h);
    in_put(&h, sizeof(h));
    if (len && pl) in_put(pl, len);
}
static uint64_t dma_idx(uint64_t now) { return (now - g_dev.t0) * 15360000ull / 1000000ull; }
static void dev_stat(uint64_t now, int final)
{
    if (!final) {
        uint32_t ticks = (uint32_t)((now - g_dev.t_stat) / 1000u);
        g_dev.st.tick_ms = (uint32_t)(now / 1000u);
        g_dev.st.elapsed_ms = (uint32_t)((now - g_dev.t0) / 1000u);
        g_dev.st.flags = S2_RAW_ST_LAPSAFE | S2_RAW_ST_DWT;
        g_dev.st.ticks_win = ticks;
        g_dev.st.cyc_win = ticks * 400000u;
        uint64_t d = dma_idx(now);
        g_dev.st.dma_inst_win = (uint32_t)(d - g_dev.w_dma);
        g_dev.st.sent_inst_win = (uint32_t)g_dev.w_sent;
        g_dev.st.tx_calls_win = g_dev.w_calls;
        g_dev.st.tx_ticks_win = ticks / 2u;
        g_dev.st.tx_cyc_win = g_dev.st.cyc_win / 2u;
        g_dev.st.tx_cyc_max = 400000u;
        g_dev.st.keepalives = g_dev.keepalives;
        g_dev.st.batch_bytes = g_dev.batch;
        g_dev.w_dma = d; g_dev.w_sent = 0; g_dev.w_calls = 0;
        g_dev.t_stat = now;
    }
    rec(S2_RAW_F_STAT, g_dev.rd_idx, sizeof(g_dev.st), &g_dev.st);
}
static void dev_produce(uint64_t now)
{
    if (!g_dev.streaming) return;
    if (g_dev.silent) { g_dev.t_last = now; return; }
    if (g_dev.lease_ms && now - g_dev.lease_t > (uint64_t)g_dev.lease_ms * 1000u) {
        dev_stat(now, 1);
        uint32_t e[2] = { S2_RAW_END_LEASE, 0 };
        rec(S2_RAW_F_END, g_dev.rd_idx, 8, e);
        g_dev.streaming = 0;
        return;
    }
    g_dev.budget += (double)(now - g_dev.t_last) * g_dev.usb_Bps / 1e6;
    if (g_dev.budget > 4e6) g_dev.budget = 4e6;
    g_dev.t_last = now;
    uint64_t d = dma_idx(now);
    for (;;) {
        uint64_t behind = d > g_dev.rd_idx ? d - g_dev.rd_idx : 0;
        if (behind > RING_INST / 2) {
            uint64_t skip = behind - RING_INST / 4;
            g_dev.rd_idx += skip; g_dev.st.gap_inst += skip; g_dev.st.overruns++;
            g_dev.pend |= S2_RAW_F_GAP;
            behind = RING_INST / 4;
        }
        uint32_t pos = (uint32_t)(g_dev.rd_idx % RING_INST);
        uint32_t n = RING_INST - pos;
        if (n > g_dev.batch / 8) n = g_dev.batch / 8;
        if (n > behind) n = (uint32_t)behind;
        if (!(n >= 8192 || (n > 0 && pos + n == RING_INST))) break;
        double bytes = 32.0 + n * 8.0;
        if (g_dev.budget < bytes) break;
        g_dev.budget -= bytes;
        if (g_dev.garbage_once) {               /* junk between records: the parser resyncs */
            static const uint8_t junk[13] = { 1, 2, 3, 'R', 'A', 'W', '1', 9, 9, 9, 9, 9, 9 };
            in_put(junk, sizeof(junk));
            g_dev.garbage_once = 0;
        }
        rec(S2_RAW_F_DATA | g_dev.pend, g_dev.rd_idx, n * 8, NULL);
        g_dev.pend = 0;
        for (uint32_t k = 0; k < n; k++) {
            uint32_t s = (uint32_t)((g_dev.rd_idx + k) % g_dev.src_n);
            in_put(&g_dev.src[2u * s], 8);
        }
        g_dev.rd_idx += n; g_dev.st.sent_inst += n; g_dev.w_sent += n; g_dev.w_calls += (n * 8 + 65535) / 65536;
    }
    if (now - g_dev.t_stat >= 1000000u) dev_stat(now, 0);
}

static int64_t fake_ioctl(int fd, unsigned long req, void *arg, void *user)
{
    (void)fd; (void)user;
    if (req == S2_USBDEVFS_BULK) {
        s2_usbdevfs_bulktransfer_t *bt = (s2_usbdevfs_bulktransfer_t *)arg;
        if (bt->ep == S2_USB_EP_OUT) {
            const s2_wtfg3_req_t *q = (const s2_wtfg3_req_t *)bt->data;
            if (q->cmd != S2_CMD_IQ_RAW_CONT || g_dev.mode == 1) {
                if (!g_dev.streaming) rsp(q->cmd, 0xdead0001u, NULL, 0);
                return bt->len;
            }
            if (g_dev.streaming) {
                if (q->a0 == S2_RAW_OP_KEEPALIVE && q->a1 == g_dev.session) { g_dev.keepalives++; g_dev.lease_t = g_now; }
                if (q->a0 == S2_RAW_OP_STOP && q->a1 == g_dev.session) {
                    g_dev.stops++;
                    dev_stat(g_now, 1);
                    uint32_t e[2] = { S2_RAW_END_STOP, 0 };
                    rec(S2_RAW_F_END, g_dev.rd_idx, 8, e);
                    uint32_t sid = g_dev.session;
                    rsp(S2_CMD_IQ_RAW_CONT, S2_RAW_OK, &sid, 4);
                    g_dev.streaming = 0;
                }
                return bt->len;
            }
            uint32_t r8[8] = {0};
            if (q->a0 == S2_RAW_OP_CAPS) {
                r8[0] = 1; r8[1] = 0x140000; r8[2] = S2_RAW_RATE_HZ; r8[3] = 8; r8[4] = 0xa0000; r8[5] = 5000; r8[6] = 7; r8[7] = 0x73278000u;
                rsp(S2_CMD_IQ_RAW_CONT, S2_RAW_OK, r8, 32);
            } else if (q->a0 == S2_RAW_OP_START) {
                if (g_dev.mode == 2) { rsp(S2_CMD_IQ_RAW_CONT, S2_RAW_ERR_NO_DMA, NULL, 0); return bt->len; }
                g_dev.session = 0x52001234u + g_dev.stops;
                g_dev.batch = q->a2 ? q->a2 : S2_RAW_BATCH_DEFAULT;
                r8[0] = g_dev.session; r8[1] = 8; r8[2] = S2_RAW_RATE_HZ; r8[3] = 0; r8[4] = q->a1; r8[5] = 1800; r8[6] = 5; r8[7] = g_dev.batch;
                rsp(S2_CMD_IQ_RAW_CONT, S2_RAW_OK, r8, 32);
                g_dev.streaming = 1; g_dev.seq = 0; g_dev.pend = S2_RAW_F_START;
                g_dev.t0 = g_dev.t_last = g_dev.t_stat = g_dev.lease_t = g_now;
                g_dev.rd_idx = 0; g_dev.budget = 0; g_dev.w_dma = 0; g_dev.w_sent = 0;
                memset(&g_dev.st, 0, sizeof(g_dev.st));
            } else {
                rsp(S2_CMD_IQ_RAW_CONT, S2_RAW_ERR_NO_SESSION, NULL, 0);
            }
            return bt->len;
        }
        size_t avail = g_dev.in_len - g_dev.in_rd;
        if (avail == 0) return -110;
        size_t n = avail < bt->len ? avail : bt->len;
        memcpy(bt->data, g_dev.in + g_dev.in_rd, n);
        g_dev.in_rd += n;
        return (int64_t)n;
    }
    if (req == S2_USBDEVFS_SUBMITURB) { g_dev.disc[g_dev.qt % FQ] = 0; g_dev.q[g_dev.qt++ % FQ] = (s2_usbdevfs_urb_t *)arg; return 0; }
    if (req == S2_USBDEVFS_DISCARDURB) {
        for (unsigned i = g_dev.qh; i != g_dev.qt; i++) if (g_dev.q[i % FQ] == arg) { g_dev.disc[i % FQ] = 1; return 0; }
        return -22;
    }
    if (req == S2_USBDEVFS_REAPURB || req == S2_USBDEVFS_REAPURBNDELAY) {
        if (g_dev.qh == g_dev.qt) return -11;
        unsigned slot = g_dev.qh % FQ;
        s2_usbdevfs_urb_t *u = g_dev.q[slot];
        if (g_dev.disc[slot]) { g_dev.qh++; u->status = -2; u->actual_length = 0; *(void **)arg = u; return 0; }
        size_t n;
        if (g_dev.zlp_pending) { n = 0; g_dev.zlp_pending = 0; }
        else {
            size_t avail = g_dev.in_len - g_dev.in_rd;
            if (avail == 0) return -11;
            n = avail < 2048u ? avail : 2048u;
            if (n > (size_t)u->buffer_length) n = (size_t)u->buffer_length;
            memcpy(u->buffer, g_dev.in + g_dev.in_rd, n);
            g_dev.in_rd += n;
            if (n == 2048u) g_dev.zlp_pending = 1;
        }
        g_dev.qh++;
        u->status = 0;
        u->actual_length = (int32_t)n;
        *(void **)arg = u;
        return 0;
    }
    return -25;
}
static const s2_usb_bulk_ops_t g_ops = { NULL, NULL, NULL, NULL, fake_ioctl, NULL };

/* ------------------------------------------------------------------ daemon-side hooks */
static int g_pubs, g_pub_color;
static uint64_t v_now(void *u) { (void)u; return g_now; }
static void v_sleep(void *u, uint32_t us) { (void)u; g_now += us; dev_produce(g_now); }
static uint64_t v_cpu(void *u)
{
    (void)u;
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}
static void on_publish(void *u, const fm_cvbs_demod_t *d, int valid) { (void)u; (void)valid; g_pubs++; g_pub_color = d->color_locked; }

static uint8_t g_urbs[32u * 65536u];
static uint8_t g_ringbuf[16u << 20];
static fm_cvbs_demod_t g_d;
static s2_raw_rx_t g_rx;

static s2_raw_rx_cfg_t mkcfg(int bench)
{
    s2_raw_rx_cfg_t c;
    memset(&c, 0, sizeof(c));
    c.ops = &g_ops; c.fd = 7; c.now_us = v_now; c.sleep_us = v_sleep; c.cpu_us = v_cpu; c.publish = on_publish;
    c.max_fps = 60; c.bench = bench;
    return c;
}
static void dev_reset(int mode, double Bps)
{
    uint8_t *in = g_dev.in; size_t cap = g_dev.in_cap;
    const uint32_t *src = g_dev.src; uint32_t src_n = g_dev.src_n;
    memset(&g_dev, 0, sizeof(g_dev));
    g_dev.in = in; g_dev.in_cap = cap; g_dev.src = src; g_dev.src_n = src_n;
    g_dev.mode = mode; g_dev.usb_Bps = Bps;
    g_pubs = 0; g_pub_color = 0;
}
static int run_ms(int ms, uint64_t ring_cap)
{
    (void)ring_cap;
    for (int t = 0; t < ms; t += 2) {
        g_now += 2000;
        dev_produce(g_now);
        if (s2_raw_rx_service(&g_rx, 64u << 20) != 0) return -1;
    }
    return 0;
}
static int start(s2_raw_rx_cfg_t *c, uint64_t ring_cap)
{
    return s2_raw_rx_start(&g_rx, c, &g_d, g_urbs, 32, 65536, g_ringbuf, ring_cap, 0x04, CVBS_STD_AUTO);
}

int main(void)
{
    printf("test_s2_raw_rx (daemon RAW1 session vs fake hook emitting the ring format, virtual clock):\n");
    static uint32_t ref[640 * 240];
    make_ref(ref);
    vstd_t ntsc = { 0, 15734.2657, 3579545.45, 9.6, 52.4, 262, 20, 240 };
    g_dev.src = synth_words(ref, &ntsc, 8, 22.0, 150e3, 4.0e6, 2500.0, 200.0, -150.0, &g_dev.src_n);
    g_now = 1000000;
    char st[8192];
    s2_raw_rx_cfg_t cfg;

    /* 1. parser unit: header check, garbage resync, byte-by-byte, WTFG3 after END */
    {
        s2_rawp_t p; s2_rawp_init(&p, 0x1234);
        static uint8_t buf[4096]; size_t n = 0;
        s2_raw_hdr_t h = { S2_RAW_MAGIC, 32, 1, S2_RAW_F_DATA | S2_RAW_F_START, 0x1234, 0, 100, 64, 0 };
        h.check = s2_raw_hdr_check(&h);
        memcpy(buf + n, &h, 32); n += 32;
        for (int k = 0; k < 64; k++) buf[n++] = (uint8_t)k;
        buf[n++] = 0xaa; buf[n++] = 'R';                     /* garbage */
        s2_raw_hdr_t h2 = h; h2.flags = S2_RAW_F_DATA | S2_RAW_F_GAP; h2.seq = 1; h2.first_inst = 200; h2.len = 16; h2.check = s2_raw_hdr_check(&h2);
        memcpy(buf + n, &h2, 32); n += 32;
        for (int k = 0; k < 16; k++) buf[n++] = (uint8_t)(100 + k);
        s2_raw_hdr_t h3 = h; h3.flags = S2_RAW_F_END; h3.seq = 2; h3.first_inst = 202; h3.len = 8; h3.check = s2_raw_hdr_check(&h3);
        memcpy(buf + n, &h3, 32); n += 32;
        uint32_t e[2] = { S2_RAW_END_STOP, 0 }; memcpy(buf + n, e, 8); n += 8;
        s2_wtfg3_rsp_t r = { S2_WTFG3_MAGIC, S2_CMD_IQ_RAW_CONT, 0, 4 }; memcpy(buf + n, &r, 16); n += 16;
        uint32_t sid = 0x1234; memcpy(buf + n, &sid, 4); n += 4;
        s2_rawp_cb_t cb;
        memset(&cb, 0, sizeof(cb));
        /* byte-by-byte feed through a tiny adaptor */
        uint64_t got_inst = 0; int gaps = 0, ends = 0, wtfg3 = 0; uint64_t lost_sum = 0;
        for (size_t k = 0; k < n; k++) {
            s2_rawp_feed(&p, buf + k, 1, &cb);
        }
        got_inst = p.inst; gaps = (int)p.gap_events; ends = (int)p.ends; wtfg3 = (int)p.wtfg3; lost_sum = p.gap_inst;
        CHECK(got_inst == 10 && p.data_records == 2, "byte-by-byte: 10 instants in 2 DATA records (%llu)", (unsigned long long)got_inst);
        CHECK(gaps == 1 && lost_sum == 92, "gap 108 -> 200 counted exactly (lost %llu)", (unsigned long long)lost_sum);
        CHECK(p.resyncs == 1 && p.resync_bytes == 2, "garbage skipped: %llu resyncs, %llu bytes", (unsigned long long)p.resyncs, (unsigned long long)p.resync_bytes);
        CHECK(ends == 1 && wtfg3 == 1, "END and the WTFG3 ACK parsed (%d/%d)", ends, wtfg3);
        s2_rawp_init(&p, 0x9999);
        s2_rawp_feed(&p, buf, n, &cb);
        CHECK(p.records == 0 && p.inst == 0, "foreign session: nothing accepted");
    }

    /* 2. old hook -> raw-caps; START rejected; dual mask refused */
    dev_reset(1, 4e8); cfg = mkcfg(0);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == -1 && strcmp(g_rx.reason, "raw-caps") == 0, "old hook -> raw-caps (%s)", g_rx.reason);
    dev_reset(2, 4e8);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == -1 && strcmp(g_rx.reason, "start-rejected") == 0, "START rejected (%s)", g_rx.reason);
    CHECK(s2_raw_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x0c, CVBS_STD_AUTO) == -1 &&
          strcmp(g_rx.reason, "ant-mask") == 0, "dual-antenna mask refused before any I/O");

    /* 3. fast USB (400 MB/s, ~SuperSpeed class): decode NTSC on the "A53" for 3 s */
    dev_reset(0, 4e8); cfg = mkcfg(0);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0 && g_rx.active && g_rx.session == 0x52001234u, "START ok");
    g_dev.garbage_once = 1;
    int rc = run_ms(3000, 0);
    char *e = s2_raw_rx_status(&g_rx, st, st + sizeof(st) - 1); *e = 0;
    printf("  fast USB 3 s: fields=%llu valid=%llu pub=%d fields/s=%u bytes/s=%u inst/s=%u gaps=%llu resyncs=%llu color=%d "
           "zlp=%llu short=%llu dsp_us/field=%u (host x86)\n",
           (unsigned long long)g_rx.fields_total, (unsigned long long)g_rx.valid_fields, g_pubs, g_rx.fields_per_s,
           g_rx.bytes_per_s, g_rx.inst_per_s, (unsigned long long)g_rx.p.gap_events, (unsigned long long)g_rx.p.resyncs,
           g_d.color_locked, (unsigned long long)g_rx.us.zero_len, (unsigned long long)g_rx.us.short_urbs, g_rx.dsp_us_per_field);
    CHECK(rc == 0 && !g_rx.failed, "healthy session (%s)", g_rx.reason);
    CHECK(g_rx.fields_per_s >= 58 && g_rx.fields_per_s <= 61, "~59.94 fields/s (%u)", g_rx.fields_per_s);
    CHECK(g_rx.valid_fields >= 170 && g_pub_color && g_d.color_locked, "valid fields with colour (%llu)", (unsigned long long)g_rx.valid_fields);
    CHECK(g_rx.inst_per_s > 15200000 && g_rx.inst_per_s < 15500000, "15.36 M instants/s through the parser (%u)", g_rx.inst_per_s);
    CHECK(g_rx.bytes_per_s > 122000000 && g_rx.bytes_per_s < 124500000, "~122.9 MB/s on the wire (%u)", g_rx.bytes_per_s);
    CHECK(g_rx.p.gap_events == 0 && g_rx.p.resyncs == 1 && g_rx.us.zero_len > 1000, "junk resynced once, 2048+ZLP framing absorbed");
    CHECK(strstr(st, "raw_coverage_permille=1000") && strstr(st, "color_locked=1") && strstr(st, "transport_state=streaming"),
          "status: full coverage, colour, streaming");
    CHECK(g_dev.keepalives >= 2, "keepalive every second (%d)", g_dev.keepalives);
    rc = s2_raw_rx_stop(&g_rx, 500);
    CHECK(rc == 0 && g_rx.end_seen && g_rx.ack_seen && g_rx.us.in_flight == 0 && !g_rx.active, "STOP: END + ACK, URBs reaped");
    CHECK(g_dev.in_len == g_dev.in_rd, "IN pipe empty after STOP");

    /* 4. bench, fast USB: fits real time */
    dev_reset(0, 4e8); cfg = mkcfg(1);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0, "bench START");
    uint64_t t0 = g_now;
    rc = run_ms(3000, 0);
    (void)s2_raw_rx_stop(&g_rx, 500);
    e = s2_raw_rx_bench_str(&g_rx, g_now - t0, st, st + sizeof(st) - 1); *e = 0;
    CHECK(rc == 0 && strstr(st, "rawbench_fits_realtime=1") && strstr(st, "rawbench_coverage_permille=1000"),
          "bench @400 MB/s: fits real time");
    CHECK(g_rx.fields_total == 0, "bench does not decode");

    /* 5. bench at the measured 25.52 MB/s (allow_slow): coverage ~20 %, exact gaps */
    dev_reset(0, 25.52e6); cfg = mkcfg(1); cfg.allow_slow = 1;
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0, "bench START (slow)");
    t0 = g_now;
    rc = run_ms(4000, 0);
    (void)s2_raw_rx_stop(&g_rx, 500);
    e = s2_raw_rx_bench_str(&g_rx, g_now - t0, st, st + sizeof(st) - 1); *e = 0;
    uint64_t cov = g_rx.m7_dma_total ? g_rx.m7_sent_total * 1000u / g_rx.m7_dma_total : 0;
    printf("  bench @25.52 MB/s: data %.2f MB/s, coverage %llu permille, gaps %llu (lost %llu inst), m7 overruns %u\n",
           (double)g_rx.p.data_bytes / ((double)(g_now - t0)), (unsigned long long)cov,
           (unsigned long long)g_rx.p.gap_events, (unsigned long long)g_rx.p.gap_inst, g_rx.m7.overruns);
    CHECK(rc == 0 && strstr(st, "rawbench_fits_realtime=0"), "bench @25.52 MB/s: does NOT fit");
    CHECK(cov >= 180 && cov <= 230, "coverage ~208 permille (%llu)", (unsigned long long)cov);
    /* exact except a final jump not followed by any DATA record before END */
    CHECK(g_rx.p.gap_inst <= g_rx.m7.gap_inst && g_rx.m7.gap_inst - g_rx.p.gap_inst <= RING_INST,
          "parser gap instants == hook gap instants up to the trailing jump (%llu/%llu)",
          (unsigned long long)g_rx.p.gap_inst, (unsigned long long)g_rx.m7.gap_inst);

    /* 6. transport at 25.52 MB/s without allow_slow: fail-closed raw-slow */
    dev_reset(0, 25.52e6); cfg = mkcfg(0);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0, "START (slow transport)");
    rc = run_ms(4000, 0);
    CHECK(rc == -1 && strcmp(g_rx.reason, "raw-slow") == 0, "slow USB -> raw-slow (%s)", g_rx.reason);
    rc = s2_raw_rx_stop(&g_rx, 500);
    CHECK(!g_rx.active && strcmp(g_rx.reason, "raw-slow") == 0, "stopped, reason kept");

    /* 7. host ring too small for the reader -> raw-host-slow */
    dev_reset(0, 4e8); cfg = mkcfg(1);
    CHECK(start(&cfg, 1u << 16) == 0, "START with a 64 KiB host ring");
    for (int k = 0; k < 50 && !g_rx.failed; k++) {          /* reader runs, consumer starved */
        g_now += 2000; dev_produce(g_now);
        (void)s2_ustream_pump(&g_rx.us, 0, 32);
        if (g_rx.us.dropped_bytes) (void)s2_raw_rx_service(&g_rx, 0);
    }
    CHECK(g_rx.failed && strcmp(g_rx.reason, "raw-host-slow") == 0, "host drops -> raw-host-slow (%s)", g_rx.reason);
    (void)s2_raw_rx_stop(&g_rx, 500);

    /* 8. hook goes silent -> no-data; lease expiry -> end-lease */
    dev_reset(0, 4e8); cfg = mkcfg(0);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0, "START (silent)");
    g_dev.silent = 1;
    rc = run_ms(2000, 0);
    CHECK(rc == -1 && strcmp(g_rx.reason, "no-data") == 0, "silent hook -> no-data (%s)", g_rx.reason);
    (void)s2_raw_rx_stop(&g_rx, 200);
    dev_reset(0, 4e8); cfg = mkcfg(0);
    CHECK(start(&cfg, sizeof(g_ringbuf)) == 0, "START (lease)");
    g_dev.lease_ms = 1500;
    g_dev.keepalives = -1000000;   /* ignore keepalives: emulate a lost OUT path */
    for (int t = 0; t < 2500 && !g_rx.failed; t += 2) {
        g_now += 2000; g_dev.lease_t = g_dev.t0; dev_produce(g_now);
        (void)s2_raw_rx_service(&g_rx, 64u << 20);
    }
    CHECK(g_rx.failed && strcmp(g_rx.reason, "end-lease") == 0, "END(lease) -> end-lease (%s)", g_rx.reason);
    (void)s2_raw_rx_stop(&g_rx, 200);

    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
