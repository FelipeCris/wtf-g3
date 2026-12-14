/*
 * test_s2_fm_rx.c — Host tests for the daemon FM-S8 session (s2_fm_rx.c) against a fake
 * usbfs device that speaks the hook protocol: synchronous CAPS/START replies over
 * USBDEVFS_BULK, then FMS8 records delivered through async URBs, produced from synthetic
 * NTSC FM I/Q by the same s2_fm_s8_demod the M7 runs. Virtual clock (deterministic).
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE s2_fm_rx.c s2_fm_stream.c
 *        s2_usb_stream.c s2_usb_bulk.c fm_cvbs_demod.c test_s2_fm_rx.c -lm
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "s2_fm_rx.h"
#include "test_fm_synth.h"

static int g_checks, g_fail;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t g_now;          /* virtual microseconds */

/* ------------------------------------------------------------------ fake device */
#define FQ 128
typedef struct {
    uint8_t *in; size_t in_len, in_rd, in_cap;
    int caps_mode;              /* 0 ok (v1), 1 old hook (unknown cmd), 2 caps ok but START rejected,
                                   3 v2 hook (CAPS v2, STAT 128 B, DIAG) */
    uint32_t v2_tick_us;        /* v2: real microseconds per M7 tick (1000 = 1 ms) */
    uint32_t v2_ovr_per_stat;   /* v2: DMA overruns added per STAT */
    int v2_not_lapsafe;         /* v2: clear LAPSAFE in the extension */
    uint32_t rate;              /* output rate of the session (START a1) */
    uint32_t start_a3;
    uint32_t ovr;
    int8_t half_seeded;
    uint32_t stat_rate;         /* rate_meas_hz reported in STAT (0 = true rate) */
    int streaming, stop_pending;
    uint32_t session, seq;
    uint64_t inst;              /* instants produced */
    uint64_t t_last;            /* virtual time already produced */
    uint64_t t_stat;
    s2_fm_s8_state_t st;
    int drop_rec_from, drop_rec_n, rec_no;
    int silent;                 /* stop producing (stall without END) */
    int keepalives, stops;
    s2_usbdevfs_urb_t *q[FQ]; int disc[FQ]; unsigned qh, qt;
    const uint32_t *src; uint32_t src_n, src_pos;
} fdev_t;
static fdev_t g_dev;

static void in_put(const void *p, size_t n)
{
    if (g_dev.in_len + n > g_dev.in_cap) {
        /* compact then grow */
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
static void rec(uint8_t flags, uint64_t first, const void *payload, uint32_t count)
{
    s2_fms8_hdr_t h = { S2_FMS8_MAGIC, 32, 1, flags, g_dev.session, g_dev.seq++, first, count,
                        g_dev.rate ? g_dev.rate : S2_FM_RATE_HZ };
    in_put(&h, sizeof(h));
    if (count) in_put(payload, count);
}
static void dev_stat(void)
{
    s2_fms8_stat_t s;
    memset(&s, 0, sizeof(s));
    s.rate_meas_hz = g_dev.stat_rate ? g_dev.stat_rate : S2_FM_RATE_HZ;
    s.busy_permille = 420;
    s.keepalives = (uint32_t)g_dev.keepalives;
    if (g_dev.caps_mode != 3) { rec(S2_FMS8_F_STAT, g_dev.inst, &s, sizeof(s)); return; }
    uint32_t tus = g_dev.v2_tick_us ? g_dev.v2_tick_us : 1000u;
    s.tick_ms = (uint32_t)(g_now / tus);
    g_dev.ovr += g_dev.v2_ovr_per_stat;
    s.dma_overruns = g_dev.ovr;
    s2_fms8_stat2_t x;
    memset(&x, 0, sizeof(x));
    x.flags = S2_FM_ST2_DWT | S2_FM_ST2_FAST | (g_dev.v2_not_lapsafe ? 0u : S2_FM_ST2_LAPSAFE) |
              (g_dev.rate == S2_FM_RATE_HALF_HZ ? S2_FM_ST2_HALF : 0u);
    x.ticks_win = 1000000u / tus;
    x.cyc_win = x.ticks_win * 600000u;                  /* a 600 MHz M7 if the tick is 1 ms */
    x.dma_inst_win = S2_FM_RATE_HZ;
    x.blocks_win = 1875u;
    x.rd_cyc_win = 1875u * 8192u * 12u;
    x.dm_cyc_win = 1875u * 8192u * 20u;
    x.tx_cyc_win = x.cyc_win / 10u;
    x.tx_bytes_win = 15400000u;
    x.ccr = 0x00070200u;
    x.stack_addr = 0x20012340u;
    uint8_t b[S2_FM_STAT_V2_BYTES];
    memcpy(b, &s, sizeof(s));
    memcpy(b + sizeof(s), &x, sizeof(x));
    rec(S2_FMS8_F_STAT, g_dev.inst, b, sizeof(b));
}
/* produce FM-S8 records up to virtual time `now` */
static void dev_produce(uint64_t now)
{
    if (!g_dev.streaming || g_dev.silent) { g_dev.t_last = now; return; }
    static int8_t s8[S2_FM_PAYLOAD_MAX];
    uint64_t want = (now - g_dev.t_last) * 15360000ull / 1000000ull;
    while (want >= S2_FM_PAYLOAD_MAX) {
        const uint32_t *w = g_dev.src + 2u * g_dev.src_pos;
        uint32_t n = S2_FM_PAYLOAD_MAX;
        if (g_dev.src_pos + n > g_dev.src_n) { g_dev.src_pos = 0; w = g_dev.src; }
        int had = g_dev.st.have_prev;
        uint32_t cnt;
        if (g_dev.rate == S2_FM_RATE_HALF_HZ) {         /* v2 7.68 MS/s: the hook's half kernel */
            static uint32_t gw[S2_FM_PAYLOAD_MAX];
            for (uint32_t k = 0; k < n; k++) gw[k] = w[2u * k];
            if (!had) s2_fm_s8_seed(&g_dev.st, s2_fm_shadd16(gw[0], gw[1]));
            int32_t si = 0, sq = 0;
            cnt = s2_fm_s8_demod_fast_half(&g_dev.st, gw, n, s8, &si, &sq);
            s2_fm_s8_dc_update(&g_dev.st, si, sq, cnt);
            had = 1;
        } else {
            cnt = s2_fm_s8_demod(&g_dev.st, w, 2u, n, s8);
        }
        uint64_t first = g_dev.rate == S2_FM_RATE_HALF_HZ ? g_dev.inst / 2u : g_dev.inst + (had ? 0 : 1);
        g_dev.src_pos += n;
        int drop = g_dev.rec_no >= g_dev.drop_rec_from && g_dev.rec_no < g_dev.drop_rec_from + g_dev.drop_rec_n;
        if (drop) g_dev.seq++;
        else rec(g_dev.rec_no == 0 ? S2_FMS8_F_START : 0, first, s8, cnt);
        g_dev.rec_no++;
        g_dev.inst += n;
        want -= n;
        g_dev.t_last += (uint64_t)n * 1000000ull / 15360000ull;
    }
    if (now - g_dev.t_stat >= 1000000u) { dev_stat(); g_dev.t_stat = now; }
}

static int64_t fake_ioctl(int fd, unsigned long req, void *arg, void *user)
{
    (void)fd; (void)user;
    if (req == S2_USBDEVFS_BULK) {
        s2_usbdevfs_bulktransfer_t *bt = (s2_usbdevfs_bulktransfer_t *)arg;
        if (bt->ep == S2_USB_EP_OUT) {
            const s2_wtfg3_req_t *q = (const s2_wtfg3_req_t *)bt->data;
            if (q->cmd != S2_CMD_IQ_FIELD_FM || g_dev.caps_mode == 1) {
                if (!g_dev.streaming) rsp(q->cmd, 0xdead0001u, NULL, 0);
                return bt->len;
            }
            if (g_dev.streaming) {
                if (q->a0 == S2_FM_OP_KEEPALIVE && q->a1 == g_dev.session) g_dev.keepalives++;
                if (q->a0 == S2_FM_OP_STOP && q->a1 == g_dev.session) {
                    g_dev.stops++;
                    dev_stat();
                    rec((uint8_t)(S2_FMS8_F_END | (S2_FMS8_END_STOP << S2_FMS8_REASON_SHIFT)), g_dev.inst, NULL, 0);
                    uint32_t sid = g_dev.session;
                    rsp(S2_CMD_IQ_FIELD_FM, S2_FM_OK, &sid, 4);
                    g_dev.streaming = 0;
                }
                return bt->len;
            }
            uint32_t r8[8] = {0};
            int v2 = g_dev.caps_mode == 3;
            if (q->a0 == S2_FM_OP_CAPS) {
                r8[0] = v2 ? 2 : 1; r8[1] = 1; r8[2] = S2_FM_RATE_HZ; r8[3] = 8192; r8[4] = 16; r8[5] = 5000; r8[6] = 0x140000;
                r8[7] = v2 ? 0xdfu : 0u;
                rsp(S2_CMD_IQ_FIELD_FM, S2_FM_OK, r8, 32);
            } else if (v2 && q->a0 == S2_FM_OP_DIAG) {
                uint32_t d[S2_FM_DIAG_WORDS] = { 1, 0xdf, 0x00070200, 600000, 3072000, 200, 120000000, 30000,
                                                 16 * 60, 16 * 9, S2_FM_DIAG_NOT_RUN, 16 * 70, 16 * 30, 16 * 31,
                                                 0x1308002b, 0x0302002b, 16 * 20, 16 * 16, 16 * 11, 0 };
                d[1] |= q->a1 << 8;       /* echo flags/mask for the test */
                d[15] ^= q->a2;
                rsp(S2_CMD_IQ_FIELD_FM, S2_FM_OK, d, sizeof(d));
            } else if (q->a0 == S2_FM_OP_START) {
                if (g_dev.caps_mode == 2) { rsp(S2_CMD_IQ_FIELD_FM, S2_FM_ERR_NO_DMA, NULL, 0); return bt->len; }
                g_dev.session = 0x46001234u + (uint32_t)g_dev.stops;
                g_dev.rate = q->a1;
                g_dev.start_a3 = q->a3;
                r8[0] = g_dev.session; r8[1] = 1; r8[2] = q->a1; r8[3] = 0; r8[4] = q->a2; r8[5] = 1800; r8[6] = 5;
                rsp(S2_CMD_IQ_FIELD_FM, S2_FM_OK, r8, 32);
                g_dev.streaming = 1; g_dev.seq = 0; g_dev.inst = 0; g_dev.rec_no = 0;
                g_dev.t_last = g_now; g_dev.t_stat = g_now;
                s2_fm_s8_reset(&g_dev.st, 1);
            } else {
                rsp(S2_CMD_IQ_FIELD_FM, S2_FM_ERR_NO_SESSION, NULL, 0);
            }
            return bt->len;
        }
        /* synchronous IN read */
        size_t avail = g_dev.in_len - g_dev.in_rd;
        if (avail == 0) return -110;
        size_t n = avail < bt->len ? avail : bt->len;
        memcpy(bt->data, g_dev.in + g_dev.in_rd, n);
        g_dev.in_rd += n;
        return (int64_t)n;
    }
    if (req == S2_USBDEVFS_SUBMITURB) {
        g_dev.disc[g_dev.qt % FQ] = 0;
        g_dev.q[g_dev.qt++ % FQ] = (s2_usbdevfs_urb_t *)arg;
        return 0;
    }
    if (req == S2_USBDEVFS_DISCARDURB) {
        for (unsigned i = g_dev.qh; i != g_dev.qt; i++) if (g_dev.q[i % FQ] == arg) { g_dev.disc[i % FQ] = 1; return 0; }
        return -22;
    }
    if (req == S2_USBDEVFS_REAPURB || req == S2_USBDEVFS_REAPURBNDELAY) {
        if (g_dev.qh == g_dev.qt) return -11;
        unsigned slot = g_dev.qh % FQ;
        s2_usbdevfs_urb_t *u = g_dev.q[slot];
        if (g_dev.disc[slot]) { g_dev.qh++; u->status = -2; u->actual_length = 0; *(void **)arg = u; return 0; }
        size_t avail = g_dev.in_len - g_dev.in_rd;
        if (avail == 0) return -11;
        size_t n = avail < (size_t)u->buffer_length ? avail : (size_t)u->buffer_length;
        memcpy(u->buffer, g_dev.in + g_dev.in_rd, n);
        g_dev.in_rd += n;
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
typedef struct { int pubs, valid, color_at_pub; } pub_t;
static pub_t g_pub;
static uint64_t v_now(void *u) { (void)u; return g_now; }
static void v_sleep(void *u, uint32_t us) { (void)u; g_now += us; dev_produce(g_now); }
static void on_publish(void *u, const fm_cvbs_demod_t *d, int valid)
{
    (void)u;
    g_pub.pubs++;
    if (valid) g_pub.valid++;
    g_pub.color_at_pub = d->color_locked;
}

static uint8_t g_urbs[32u * 65536u];
static uint8_t g_ringbuf[8u << 20];
static fm_cvbs_demod_t g_d;
static s2_fm_rx_t g_rx;

static s2_fm_rx_cfg_t mkcfg(uint32_t max_fps)
{
    s2_fm_rx_cfg_t c;
    memset(&c, 0, sizeof(c));
    c.ops = &g_ops; c.fd = 7; c.now_us = v_now; c.sleep_us = v_sleep; c.publish = on_publish; c.max_fps = max_fps;
    return c;
}
static void dev_reset(int caps_mode)
{
    uint8_t *in = g_dev.in; size_t cap = g_dev.in_cap;
    const uint32_t *src = g_dev.src; uint32_t src_n = g_dev.src_n;
    memset(&g_dev, 0, sizeof(g_dev));
    g_dev.in = in; g_dev.in_cap = cap; g_dev.src = src; g_dev.src_n = src_n;
    g_dev.caps_mode = caps_mode;
    g_dev.drop_rec_from = -1;
    memset(&g_pub, 0, sizeof(g_pub));
}
static int has(const char *st, const char *kv) { return strstr(st, kv) != NULL; }
static uint64_t kv_u(const char *st, const char *k)
{
    const char *p = strstr(st, k);
    return p ? strtoull(p + strlen(k), NULL, 10) : 0u;
}
/* run the daemon loop for `ms` virtual ms in 5 ms steps; returns -1 if the session failed */
static int run_ms(int ms)
{
    for (int t = 0; t < ms; t += 5) {
        g_now += 5000;
        dev_produce(g_now);
        if (s2_fm_rx_service(&g_rx, 1u << 20) != 0) return -1;
    }
    return 0;
}

int main(void)
{
    printf("test_s2_fm_rx (daemon FM-S8 session vs fake hook, virtual clock):\n");
    static uint32_t ref[640 * 240];
    make_ref(ref);
    vstd_t ntsc = { 0, 15734.2657, 3579545.45, 9.6, 52.4, 262, 20, 240 };
    g_dev.src = synth_words(ref, &ntsc, 8, 22.0, 150e3, 4.0e6, 2500.0, 200.0, -150.0, &g_dev.src_n);
    g_now = 1000000;
    char st[4096];

    /* 1. old hook: CAPS answered with "unknown command" -> fail-closed, reason caps */
    dev_reset(1);
    s2_fm_rx_cfg_t cfg = mkcfg(60);
    int rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == -1 && strcmp(g_rx.reason, "caps") == 0 && !g_rx.active, "old hook -> caps refused (%s)", g_rx.reason);

    /* 2. CAPS ok but START rejected (no DMA) */
    dev_reset(2);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == -1 && strcmp(g_rx.reason, "start-rejected") == 0, "START rejected -> start-rejected (%s)", g_rx.reason);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x0c, CVBS_STD_AUTO);
    CHECK(rc == -1 && strcmp(g_rx.reason, "ant-mask") == 0, "dual-antenna mask refused before any I/O");

    /* 3. healthy 4 s session, max 60 publications/s */
    dev_reset(0);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == 0 && g_rx.active && g_rx.session == 0x46001234u, "START ok, session %08x", g_rx.session);
    rc = run_ms(4000);
    char *e = s2_fm_rx_status(&g_rx, st, st + sizeof(st) - 1); *e = 0;
    printf("  healthy 4 s: fields=%llu valid=%llu published=%llu skipped=%llu fields/s=%u pub/s=%u bytes/s=%u keepalives(dev)=%d color=%d urbs=%llu\n",
           (unsigned long long)g_rx.fields_total, (unsigned long long)g_rx.valid_fields,
           (unsigned long long)g_rx.published_fields, (unsigned long long)g_rx.publish_skipped,
           g_rx.fields_per_s, g_rx.published_per_s, g_rx.bytes_per_s, g_dev.keepalives, g_d.color_locked,
           (unsigned long long)g_rx.us.urbs_done);
    CHECK(rc == 0 && !g_rx.failed, "no failure (%s)", g_rx.reason);
    CHECK(g_rx.fields_per_s >= 58 && g_rx.fields_per_s <= 61, "~59.94 fields/s (%u)", g_rx.fields_per_s);
    CHECK(g_rx.valid_fields >= 230, ">= 230 valid fields in 4 s (%llu)", (unsigned long long)g_rx.valid_fields);
    CHECK(g_pub.pubs >= 230 && g_pub.color_at_pub, "published every valid field with color (%d)", g_pub.pubs);
    CHECK(g_rx.bytes_per_s > 15300000 && g_rx.bytes_per_s < 15500000, "~15.4 MB/s transport (%u)", g_rx.bytes_per_s);
    CHECK(g_dev.keepalives >= 3, "keepalive every second (%d)", g_dev.keepalives);
    CHECK(strstr(st, "transport_state=streaming") && strstr(st, "color_locked=1") && strstr(st, "m7_rate_hz=15360000"),
          "status exposes state/color/m7 rate");
    rc = s2_fm_rx_stop(&g_rx, 500);
    CHECK(rc == 0 && g_rx.end_seen && g_rx.ack_seen && g_rx.us.in_flight == 0 && !g_rx.active,
          "STOP: END + ACK, every URB reaped");
    CHECK(g_dev.in_len == g_dev.in_rd, "nothing left in the IN pipe after STOP");

    /* 4. publish cap 30/s */
    dev_reset(0);
    cfg = mkcfg(30);
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_NTSC);
    run_ms(3000);
    printf("  cap 30/s: published/s=%u skipped=%llu fields/s=%u\n", g_rx.published_per_s,
           (unsigned long long)g_rx.publish_skipped, g_rx.fields_per_s);
    CHECK(g_rx.published_per_s >= 28 && g_rx.published_per_s <= 31, "publication capped at ~30/s (%u)", g_rx.published_per_s);
    s2_fm_rx_stop(&g_rx, 500);

    /* 5. lost records (USB loss) -> gaps, resync, decoding continues */
    dev_reset(0);
    cfg = mkcfg(60);
    g_dev.drop_rec_from = 500; g_dev.drop_rec_n = 4;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    rc = run_ms(2000);
    printf("  4 lost records: gap_events=%llu gap_samples=%llu resyncs=%u valid=%llu degraded=%llu color=%d\n",
           (unsigned long long)g_rx.p.gap_events, (unsigned long long)g_rx.p.gap_samples, g_d.resyncs,
           (unsigned long long)g_rx.valid_fields, (unsigned long long)g_rx.degraded_fields, g_d.color_locked);
    CHECK(rc == 0 && g_rx.p.gap_events == 1 && g_rx.p.gap_samples == 4u * 8192u, "one gap of 32768 samples");
    CHECK(g_d.resyncs == 1 && g_d.color_locked && g_rx.valid_fields > 100, "decoder resynced and kept color");
    s2_fm_rx_stop(&g_rx, 500);

    /* 6. M7 reports a wrong sample rate -> fail-closed */
    dev_reset(0);
    g_dev.stat_rate = 7680000u;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    rc = run_ms(3000);
    CHECK(rc == -1 && strcmp(g_rx.reason, "m7-rate") == 0, "rate 7.68 MHz -> m7-rate (%s)", g_rx.reason);
    CHECK(s2_fm_rx_stop(&g_rx, 500) == 0 && g_rx.us.in_flight == 0, "failed session still stops cleanly");

    /* 7. silent hook (no END) -> no-data after 1.5 s */
    dev_reset(0);
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    run_ms(500);
    g_dev.silent = 1;
    uint64_t t0 = g_now;
    rc = run_ms(3000);
    CHECK(rc == -1 && strcmp(g_rx.reason, "no-data") == 0, "silence -> no-data (%s)", g_rx.reason);
    printf("  silent hook detected after %.0f ms\n", (double)(g_now - t0) / 1000.0);
    g_dev.silent = 0;
    s2_fm_rx_stop(&g_rx, 500);

    /* 8. v2 hook, healthy: tick and DMA rate measured with the host clock */
    dev_reset(3);
    cfg = mkcfg(60);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == 0 && g_rx.caps_version == 2 && g_rx.caps_feat == 0xdfu && g_dev.start_a3 == 0u, "v2 hook: START (fast kernel)");
    rc = run_ms(4500);
    e = s2_fm_rx_status(&g_rx, st, st + sizeof(st) - 1); *e = 0;
    printf("  v2 healthy: tick_ns=%llu dma_hz_host=%llu cpu_mhz=%llu budget_x100=%llu rd_x100=%llu dm_x100=%llu tx_permille=%llu\n",
           (unsigned long long)kv_u(st, "m7_tick_ns="), (unsigned long long)kv_u(st, "m7_dma_hz_host="),
           (unsigned long long)kv_u(st, "m7_cpu_mhz="), (unsigned long long)kv_u(st, "m7_budget_cyc_x100="),
           (unsigned long long)kv_u(st, "m7_rd_cyc_x100="), (unsigned long long)kv_u(st, "m7_dm_cyc_x100="),
           (unsigned long long)kv_u(st, "m7_tx_permille="));
    CHECK(rc == 0 && !g_rx.failed && g_rx.m7x_stats >= 3, "v2 session healthy (%s, %u STAT2)", g_rx.reason, g_rx.m7x_stats);
    CHECK(has(st, "m7_caps_version=2\n") && has(st, "m7_kernel=fast\n") && has(st, "m7_lapsafe=1\n") &&
          has(st, "m7_ccr=0x00070200\n") && has(st, "m7_stack_addr=0x20012340\n"), "v2 status lines");
    { uint64_t t = kv_u(st, "m7_tick_ns="); CHECK(t > 990000u && t < 1010000u, "M7 tick = 1 ms by the host clock (%llu ns)", (unsigned long long)t); }
    { uint64_t h = kv_u(st, "m7_dma_hz_host="); CHECK(h > 15200000u && h < 15520000u, "DMA rate by the host clock (%llu)", (unsigned long long)h); }
    CHECK(kv_u(st, "m7_cpu_mhz=") == 600 && kv_u(st, "m7_rd_cyc_x100=") == 1200 && kv_u(st, "m7_dm_cyc_x100=") == 2000 &&
          kv_u(st, "m7_tx_permille=") == 100, "cycle breakdown decoded");
    CHECK(s2_fm_rx_stop(&g_rx, 500) == 0, "v2 STOP clean");

    /* 9. v2 hook whose tick is 2.94 ms: the host clock exposes it (hypothesis c) */
    dev_reset(3);
    g_dev.v2_tick_us = 2940u;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    run_ms(4500);
    e = s2_fm_rx_status(&g_rx, st, st + sizeof(st) - 1); *e = 0;
    { uint64_t t = kv_u(st, "m7_tick_ns="); CHECK(t > 2900000u && t < 2980000u, "slow tick detected: %llu ns per tick", (unsigned long long)t); }
    s2_fm_rx_stop(&g_rx, 500);

    /* 10. v2 hook falling behind the DMA -> m7-slow (fail-closed); allow_slow keeps it */
    dev_reset(3);
    g_dev.v2_ovr_per_stat = 3u;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    rc = run_ms(3500);
    CHECK(rc == -1 && strcmp(g_rx.reason, "m7-slow") == 0, "overruns every window -> m7-slow (%s)", g_rx.reason);
    s2_fm_rx_stop(&g_rx, 500);
    dev_reset(3);
    g_dev.v2_ovr_per_stat = 3u;
    cfg.allow_slow = 1;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    rc = run_ms(3500);
    CHECK(rc == 0 && !g_rx.failed, "allow_slow keeps the session for diagnosis (%s)", g_rx.reason);
    s2_fm_rx_stop(&g_rx, 500);
    cfg.allow_slow = 0;

    /* 11. v2 hook with an untrustworthy DMA count -> m7-poll */
    dev_reset(3);
    g_dev.v2_not_lapsafe = 1;
    s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    rc = run_ms(3500);
    CHECK(rc == -1 && strcmp(g_rx.reason, "m7-poll") == 0, "no LAPSAFE -> m7-poll (%s)", g_rx.reason);
    s2_fm_rx_stop(&g_rx, 500);

    /* 12. 7.68 MS/s: refused by a v1 hook, negotiated with v2; reference kernel flag */
    dev_reset(0);
    cfg.rate_hz = S2_FM_RATE_HALF_HZ;
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == -1 && strcmp(g_rx.reason, "rate-unsupported") == 0, "v1 hook: 7.68 MS/s refused (%s)", g_rx.reason);
    dev_reset(3);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == 0 && g_dev.rate == S2_FM_RATE_HALF_HZ && g_rx.out_rate == S2_FM_RATE_HALF_HZ, "v2 hook: START at 7.68 MS/s");
    rc = run_ms(3000);
    printf("  v2 7.68 MS/s: fields/s=%u valid=%llu bytes/s=%u gaps=%llu\n", g_rx.fields_per_s,
           (unsigned long long)g_rx.valid_fields, g_rx.bytes_per_s, (unsigned long long)g_rx.p.gap_events);
    CHECK(rc == 0 && g_rx.bytes_per_s > 7600000u && g_rx.bytes_per_s < 7800000u && g_rx.p.gap_events == 0,
          "7.68 MS/s stream parsed (%u B/s)", g_rx.bytes_per_s);
    s2_fm_rx_stop(&g_rx, 500);
    cfg.rate_hz = 0;
    cfg.kernel = S2_FM_KERNEL_REF;
    dev_reset(0);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == -1 && strcmp(g_rx.reason, "kernel-unsupported") == 0, "v1 hook: kernel selection refused (%s)", g_rx.reason);
    dev_reset(3);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == 0 && g_dev.start_a3 == S2_FM_START_REF_KERNEL, "v2 hook: START a3 asks for the reference kernel");
    s2_fm_rx_stop(&g_rx, 500);
    cfg.kernel = S2_FM_KERNEL_LUT6;
    dev_reset(3);
    rc = s2_fm_rx_start(&g_rx, &cfg, &g_d, g_urbs, 32, 65536, g_ringbuf, sizeof(g_ringbuf), 0x04, CVBS_STD_AUTO);
    CHECK(rc == 0 && g_dev.start_a3 == S2_FM_START_LUT6_KERNEL, "v2 hook: START a3 asks for the LUT kernel");
    s2_fm_rx_stop(&g_rx, 500);
    cfg.kernel = S2_FM_KERNEL_FAST;

    /* 13. DIAG: refused by a v1 hook; v2 reply decoded with the cycle budget */
    uint32_t dg[S2_FM_DIAG_WORDS];
    dev_reset(0);
    CHECK(s2_fm_rx_diag(&cfg, 0u, 0x04, dg) == -1, "v1 hook: no DIAG");
    dev_reset(3);
    rc = s2_fm_rx_diag(&cfg, S2_FM_DIAG_CACHED, 0x04, dg);
    e = s2_fm_rx_diag_str(dg, st, st + sizeof(st) - 1); *e = 0;
    CHECK(rc == 0 && (dg[1] >> 8) == S2_FM_DIAG_CACHED && (dg[15] ^ 0x0302002bu) == 0x04u, "DIAG request carries flags and mask");
    CHECK(has(st, "diag_cyc_per_tick=600000\n") && has(st, "diag_dma_hz_ticks=15360000\n") &&
          has(st, "diag_dma_hz_cycles=15360000\n") && has(st, "diag_rd_cached_cyc_x100=not-run\n") &&
          has(st, "diag_dma_still_max_us=50\n"), "DIAG rates decoded");
    CHECK(has(st, "diag_budget_cyc_x100=3906\n") && has(st, "diag_need_v1_cyc_x100=13000\n") &&
          has(st, "diag_need_fast_cyc_x100=3900\n") && has(st, "diag_need_lut6_cyc_x100=2900\n") &&
          has(st, "diag_need_fast_half_cyc_x100=2500\n") && has(st, "diag_need_lut6_half_cyc_x100=2000\n") &&
          has(st, "diag_fits_v1=0\n") && has(st, "diag_fits_fast=0\n") && has(st, "diag_fits_lut6=1\n") &&
          has(st, "diag_fits_fast_half=1\n") && has(st, "diag_fits_lut6_half=1\n"), "DIAG budget and verdicts");
    printf("  DIAG (fake 600 MHz M7): budget 39.06 cyc/instant; v1 130, fast 39, lut6 29, fast/2 25, lut6/2 20 -> fast does not fit\n");

    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
