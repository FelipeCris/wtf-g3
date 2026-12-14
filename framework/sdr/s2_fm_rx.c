/*
 * s2_fm_rx.c — Daemon-side FM-S8 receive session (see s2_fm_rx.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "s2_fm_rx.h"

static const s2_usb_bulk_ops_t *rx_ops(const s2_fm_rx_cfg_t *c)
{
    return c->ops ? c->ops : s2_usb_default_ops();
}

static uint64_t rx_now(const s2_fm_rx_t *rx)
{
    return rx->cfg.now_us ? rx->cfg.now_us(rx->cfg.user) : 0u;
}

static void rx_fail(s2_fm_rx_t *rx, const char *why)
{
    if (!rx->failed) {
        rx->failed = 1;
        rx->reason = why;
    }
}

/* OUT-only request: never reads IN (IN belongs to the URB reader while streaming). */
static int rx_send_out(s2_fm_rx_t *rx, uint32_t op, uint32_t a1)
{
    s2_wtfg3_req_t q;
    q.magic = S2_WTFG3_MAGIC;
    q.cmd = S2_CMD_IQ_FIELD_FM;
    q.a0 = op;
    q.a1 = a1;
    q.a2 = 0u;
    q.a3 = 0u;
    int64_t n = s2_usb_bulk_xfer_ops(rx_ops(&rx->cfg), rx->cfg.fd, S2_USB_EP_OUT, &q,
                                     (uint32_t)sizeof(q), 200u);
    return n == (int64_t)sizeof(q) ? 0 : -1;
}

/* ---------------------------------------------------------------- parser callbacks */
static void rx_field_done(s2_fm_rx_t *rx)
{
    fm_cvbs_demod_t *d = rx->d;
    rx->fields_total++;
    int valid = (d->vsync_count != rx->vsync_at_last_field) && d->hsync_locked && !d->resync_wait_vsync;
    rx->vsync_at_last_field = d->vsync_count;
    if (valid) rx->valid_fields++;
    else rx->degraded_fields++;

    uint64_t now = rx_now(rx);
    int pub = 1;
    if (!valid && rx->last_pub_us && (now - rx->last_pub_us) < 200000u) pub = 0;  /* prefer valid */
    /* rate cap on a schedule with +/- half a period of tolerance (decode bursts jitter) */
    uint64_t period = rx->cfg.max_fps ? (1000000u / rx->cfg.max_fps) : 0u;
    if (pub && period && rx->next_pub_us && now + period / 2u < rx->next_pub_us) pub = 0;
    if (pub && s2_ring_used(&rx->ring) > rx->ring.cap / 4u) pub = 0;               /* shed: catch up */
    if (!pub) { rx->publish_skipped++; return; }
    if (period) {
        uint64_t base = rx->next_pub_us;
        if (base + period / 2u < now) base = now - period / 2u;
        rx->next_pub_us = base + period;
    }
    if (rx->cfg.publish) rx->cfg.publish(rx->cfg.user, d, valid);
    rx->published_fields++;
    rx->last_pub_us = now;
}

static void cb_samples(void *u, const int8_t *s, uint32_t n, uint64_t first)
{
    (void)first;
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    while (n > 0u) {
        uint32_t k = n > S2_FM_RX_CHUNK ? S2_FM_RX_CHUNK : n;
        if (fm_cvbs_process_fm_s8(rx->d, s, k) > 0) rx_field_done(rx);
        s += k;
        n -= k;
    }
}

static void cb_gap(void *u, uint64_t lost, int reason)
{
    (void)lost; (void)reason;
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    fm_cvbs_resync(rx->d);
}

static int rate_ok(uint32_t hz)
{
    uint32_t lo = S2_FM_RATE_HZ - (uint32_t)(((uint64_t)S2_FM_RATE_HZ * S2_FM_RX_RATE_TOL_PPM) / 1000000u);
    uint32_t hi = S2_FM_RATE_HZ + (uint32_t)(((uint64_t)S2_FM_RATE_HZ * S2_FM_RX_RATE_TOL_PPM) / 1000000u);
    return hz >= lo && hz <= hi;
}

static void cb_stat(void *u, const s2_fms8_stat_t *st)
{
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    rx->m7 = *st;
    rx->m7_stats++;
    /* host-clock cross-check of the M7 tick (c): STAT arrival time vs its tick_ms */
    uint64_t now = rx_now(rx);
    if (rx->m7_stats == 1u) { rx->stat_host_first_us = now; rx->stat_tick_first = st->tick_ms; }
    rx->stat_host_last_us = now;
    rx->stat_tick_last = st->tick_ms;
    if (rx->caps_version >= S2_FM_CAPS_VERSION2) return;      /* judged in cb_stat2 */
    /* v1 hook: the first STAT may cover a partial window; judge the rate from the 2nd on */
    if (rx->m7_stats >= 2u && st->rate_meas_hz != 0u && !rx->end_seen) {
        if (!rate_ok(st->rate_meas_hz)) rx_fail(rx, "m7-rate");
    }
}

/* v2 hook: the rate is counted per block (lap-safe) and comes with its window. */
static void cb_stat2(void *u, const s2_fms8_stat2_t *x)
{
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    uint32_t ovr = rx->m7.dma_overruns - rx->prev_dma_overruns;
    rx->prev_dma_overruns = rx->m7.dma_overruns;
    rx->m7x = *x;
    rx->m7x_stats++;
    if (rx->m7_stats >= 2u && x->ticks_win >= 900u) rx->dma_inst_after_first += x->dma_inst_win;
    if (rx->m7_stats < 2u || rx->end_seen || x->ticks_win < 900u) return;
    if (!(x->flags & S2_FM_ST2_LAPSAFE)) { rx_fail(rx, "m7-poll"); return; }
    if (!rate_ok(rx->m7.rate_meas_hz)) { rx_fail(rx, "m7-rate"); return; }
    if (ovr >= 2u && !rx->cfg.allow_slow) rx_fail(rx, "m7-slow");
}

static void cb_end(void *u, uint32_t reason)
{
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    rx->end_seen = 1;
    rx->end_reason = reason;
    if (reason == S2_FMS8_END_LEASE) rx_fail(rx, "end-lease");
    else if (reason == S2_FMS8_END_USB) rx_fail(rx, "end-usb");
    else if (reason == S2_FMS8_END_DMA) rx_fail(rx, "end-dma");
    else if (rx->active && reason != S2_FMS8_END_STOP) rx_fail(rx, "end-unknown");
}

static void cb_wtfg3(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len)
{
    s2_fm_rx_t *rx = (s2_fm_rx_t *)u;
    if (cmd == S2_CMD_IQ_FIELD_FM && status == S2_FM_OK && len == 4u) {
        uint32_t sid = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        if (sid == rx->session) rx->ack_seen = 1;
    }
}

static s2_fms_cb_t rx_cb(s2_fm_rx_t *rx)
{
    s2_fms_cb_t cb;
    cb.on_samples = cb_samples;
    cb.on_gap = cb_gap;
    cb.on_stat = cb_stat;
    cb.on_end = cb_end;
    cb.on_wtfg3 = cb_wtfg3;
    cb.user = rx;
    cb.on_stat2 = cb_stat2;
    return cb;
}

/* ---------------------------------------------------------------- API */
int s2_fm_rx_caps_any(const s2_fm_rx_cfg_t *cfg, uint32_t caps_out[8])
{
    s2_wtfg3_rsp_t rsp;
    for (int k = 0; k < 8; k++) caps_out[k] = 0u;
    if (s2_usb_cmd_ops(rx_ops(cfg), cfg->fd, S2_CMD_IQ_FIELD_FM, S2_FM_OP_CAPS, 0, 0, 0,
                       &rsp, caps_out, 8u * 4u, 1500u) != 0) return -1;
    if (rsp.status != S2_FM_OK || rsp.len != 32u) return -1;
    if (caps_out[0] != S2_FM_CAPS_VERSION && caps_out[0] != S2_FM_CAPS_VERSION2) return -1;
    if ((caps_out[1] & (1u << (S2_FM_FMT_S8 - 1u))) == 0u) return -1;
    if (caps_out[2] != S2_FM_RATE_HZ || caps_out[3] != S2_FM_PAYLOAD_MAX) return -1;
    if (caps_out[0] == S2_FM_CAPS_VERSION) caps_out[7] = 0u;   /* v1: no feature word */
    return 0;
}

int s2_fm_rx_caps(const s2_fm_rx_cfg_t *cfg, uint32_t caps_out[8])
{
    return s2_fm_rx_caps_any(cfg, caps_out);
}

int s2_fm_rx_start(s2_fm_rx_t *rx, const s2_fm_rx_cfg_t *cfg, fm_cvbs_demod_t *d,
                   uint8_t *urb_bufs, uint32_t nurbs, uint32_t urb_bytes,
                   uint8_t *ring_buf, uint64_t ring_cap, uint32_t ant_mask, cvbs_std_t std)
{
    uint8_t *z = (uint8_t *)rx;
    for (size_t k = 0; k < sizeof(*rx); k++) z[k] = 0u;
    rx->cfg = *cfg;
    rx->d = d;
    rx->reason = "starting";
    if (ant_mask != 0x01u && ant_mask != 0x02u && ant_mask != 0x04u && ant_mask != 0x08u) {
        rx->reason = "ant-mask";
        return -1;
    }
    uint32_t caps[8];
    if (s2_fm_rx_caps_any(cfg, caps) != 0) { rx->reason = "caps"; return -1; }
    rx->caps_version = caps[0];
    rx->caps_feat = caps[7];
    uint32_t rate = cfg->rate_hz ? cfg->rate_hz : S2_FM_RATE_HZ;
    if (rate != S2_FM_RATE_HZ &&
        (rate != S2_FM_RATE_HALF_HZ || !(rx->caps_feat & S2_FM_FEAT_RATE_HALF) || cfg->kernel == S2_FM_KERNEL_REF)) {
        rx->reason = "rate-unsupported";
        return -1;
    }
    if (cfg->kernel > S2_FM_KERNEL_LUT6 ||
        (cfg->kernel == S2_FM_KERNEL_REF && !(rx->caps_feat & S2_FM_FEAT_KERNEL_SEL)) ||
        (cfg->kernel == S2_FM_KERNEL_LUT6 && !(rx->caps_feat & S2_FM_FEAT_LUT6))) {
        rx->reason = "kernel-unsupported";
        return -1;
    }
    if (s2_ring_init(&rx->ring, ring_buf, ring_cap) != 0) { rx->reason = "ring"; return -1; }

    s2_wtfg3_rsp_t rsp;
    uint32_t res[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    uint32_t a3 = cfg->kernel == S2_FM_KERNEL_REF ? S2_FM_START_REF_KERNEL :
                  (cfg->kernel == S2_FM_KERNEL_LUT6 ? S2_FM_START_LUT6_KERNEL : 0u);
    if (s2_usb_cmd_ops(rx_ops(cfg), cfg->fd, S2_CMD_IQ_FIELD_FM, S2_FM_OP_START, rate,
                       ant_mask, a3, &rsp, res, sizeof(res), 1500u) != 0) {
        rx->reason = "start-io";
        return -1;
    }
    if (rsp.status != S2_FM_OK || rsp.len != 32u || res[0] == 0u || res[1] != S2_FM_FMT_S8 ||
        res[2] != rate) {
        rx->reason = "start-rejected";
        return -1;
    }
    rx->out_rate = rate;
    rx->session = res[0];
    rx->word_sel = res[3];
    rx->ant_mask = res[4];
    rx->word_ac[0] = res[5];
    rx->word_ac[1] = res[6];

    fm_cvbs_init(d, rate, rate == S2_FM_RATE_HZ ? 1 : 0);   /* 7.68 MS/s: Nyquist 3.84 MHz, B/W */
    fm_cvbs_enable_stream_mode(d);
    fm_cvbs_set_std(d, std);
    s2_fms_init(&rx->p, rx->session, rate);

    if (s2_ustream_init(&rx->us, rx_ops(cfg), cfg->fd, (uint8_t)S2_USB_EP_IN, urb_bufs, nurbs,
                        urb_bytes, &rx->ring) != 0 ||
        s2_ustream_start(&rx->us) != (int)nurbs) {
        rx->reason = "urb-submit";
        (void)s2_ustream_stop_drain(&rx->us, 4u * S2_USTREAM_MAX_URBS);
        (void)rx_send_out(rx, S2_FM_OP_STOP, rx->session);
        return -1;
    }
    rx->active = 1;
    rx->reason = "ok";
    uint64_t now = rx_now(rx);
    rx->start_us = now;
    rx->last_data_us = now;
    rx->last_keepalive_us = now;
    rx->win_us = now;
    if (cfg->spawn_reader) {
        rx->threaded = 1;
        if (cfg->spawn_reader(cfg->user, s2_fm_rx_reader_main, rx) != 0) {
            rx->threaded = 0;      /* fall back to pumping from service() */
        }
    }
    return 0;
}

int s2_fm_rx_reader_main(void *arg)
{
    s2_fm_rx_t *rx = (s2_fm_rx_t *)arg;
    while (rx->us.in_flight > 0u) {
        if (s2_ustream_pump(&rx->us, 1, S2_USTREAM_MAX_URBS) < 0) break;
    }
    __atomic_store_n(&rx->reader_done, 1, __ATOMIC_RELEASE);
    return 0;
}

static uint32_t rx_feed(s2_fm_rx_t *rx, uint32_t budget)
{
    s2_fms_cb_t cb = rx_cb(rx);
    uint32_t consumed = 0u;
    while (consumed < budget) {
        const uint8_t *p;
        uint64_t n = s2_ring_peek(&rx->ring, &p);
        if (n == 0u) break;
        if (n > (uint64_t)(budget - consumed)) n = budget - consumed;
        s2_fms_feed(&rx->p, p, (size_t)n, &cb);
        s2_ring_consume(&rx->ring, n);
        consumed += (uint32_t)n;
    }
    rx->seen_bytes += consumed;
    return consumed;
}

int s2_fm_rx_service(s2_fm_rx_t *rx, uint32_t budget_bytes)
{
    if (!rx->active) return -1;
    if (!rx->threaded) (void)s2_ustream_pump(&rx->us, 0, rx->us.nurbs);
    if (rx->us.fatal) rx_fail(rx, "usb-fatal");
    uint32_t got = rx_feed(rx, budget_bytes);
    uint64_t now = rx_now(rx);
    if (got) rx->last_data_us = now;
    if (now - rx->last_keepalive_us >= S2_FM_RX_KEEPALIVE_US) {
        if (rx_send_out(rx, S2_FM_OP_KEEPALIVE, rx->session) != 0) rx_fail(rx, "keepalive-io");
        rx->last_keepalive_us = now;
    }
    if (now - rx->last_data_us > S2_FM_RX_NODATA_US) rx_fail(rx, "no-data");
    if (now - rx->win_us >= 1000000u) {
        uint64_t dt = now - rx->win_us;
        rx->bytes_per_s = (uint32_t)(((rx->seen_bytes - rx->win_bytes) * 1000000u) / dt);
        rx->fields_per_s = (uint32_t)(((rx->fields_total - rx->win_fields) * 1000000u) / dt);
        rx->published_per_s = (uint32_t)(((rx->published_fields - rx->win_pub) * 1000000u) / dt);
        rx->win_us = now;
        rx->win_bytes = rx->seen_bytes;
        rx->win_fields = rx->fields_total;
        rx->win_pub = rx->published_fields;
    }
    return rx->failed ? -1 : 0;
}

int s2_fm_rx_stop(s2_fm_rx_t *rx, uint32_t timeout_ms)
{
    if (!rx->active) return 0;
    int out_ok = (rx->us.fatal == 0) ? (rx_send_out(rx, S2_FM_OP_STOP, rx->session) == 0) : 0;
    /* drain until END + ACK (bounded); the session no longer counts END(stop) as failure */
    uint32_t loops = timeout_ms;   /* 1 ms per loop */
    while (out_ok && !(rx->end_seen && rx->ack_seen) && loops-- > 0u) {
        if (!rx->threaded) (void)s2_ustream_pump(&rx->us, 0, rx->us.nurbs);
        uint32_t got = rx_feed(rx, 1u << 20);
        if (rx->us.fatal) break;
        if (!got && rx->cfg.sleep_us) rx->cfg.sleep_us(rx->cfg.user, 1000u);
    }
    int clean = rx->end_seen && rx->ack_seen;
    if (rx->threaded) {
        s2_ustream_request_stop(&rx->us);
        uint32_t w = 2000u;
        while (!__atomic_load_n(&rx->reader_done, __ATOMIC_ACQUIRE) && w-- > 0u) {
            if (rx->cfg.sleep_us) rx->cfg.sleep_us(rx->cfg.user, 500u);
        }
        if (!__atomic_load_n(&rx->reader_done, __ATOMIC_ACQUIRE)) clean = 0;
    } else {
        if (s2_ustream_stop_drain(&rx->us, 8u * S2_USTREAM_MAX_URBS) != 0) clean = 0;
    }
    (void)rx_feed(rx, 1u << 24);     /* whatever arrived before the cancel */
    rx->active = 0;
    if (!clean && !rx->failed) rx->reason = "stop-unclean";
    else if (!rx->failed) rx->reason = "stopped";
    return clean ? 0 : -1;
}

/* ---------------------------------------------------------------- status */
static char *st_str(char *p, char *end, const char *s) { while (*s && p < end) *p++ = *s++; return p; }
static char *st_u64(char *p, char *end, uint64_t v)
{
    char t[24];
    int i = 0;
    if (v == 0u) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i-- && p < end) *p++ = t[i];
    return p;
}
static char *st_s64(char *p, char *end, int64_t v)
{
    if (v < 0) { if (p < end) *p++ = '-'; v = -v; }
    return st_u64(p, end, (uint64_t)v);
}
static char *st_kv(char *p, char *end, const char *k, uint64_t v)
{
    p = st_str(p, end, k); p = st_str(p, end, "="); p = st_u64(p, end, v); return st_str(p, end, "\n");
}
static char *st_kx(char *p, char *end, const char *k, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    p = st_str(p, end, k); p = st_str(p, end, "=0x");
    for (int sh = 28; sh >= 0; sh -= 4) if (p < end) *p++ = hx[(v >> sh) & 15u];
    return st_str(p, end, "\n");
}
static uint64_t st_div(uint64_t a, uint64_t b) { return b ? a / b : 0u; }

char *s2_fm_rx_status(const s2_fm_rx_t *rx, char *p, char *end)
{
    const fm_cvbs_demod_t *d = rx->d;
    p = st_str(p, end, "transport_state="); p = st_str(p, end, rx->active ? "streaming" : "stopped"); p = st_str(p, end, "\n");
    p = st_str(p, end, "transport_reason="); p = st_str(p, end, rx->reason ? rx->reason : "-"); p = st_str(p, end, "\n");
    p = st_kv(p, end, "sample_rate_hz", S2_FM_RATE_HZ);
    p = st_kv(p, end, "stream_id", rx->session);
    p = st_kv(p, end, "fm_ant_mask", rx->ant_mask);
    p = st_kv(p, end, "fm_word", rx->word_sel);
    p = st_kv(p, end, "reader_thread", (uint64_t)rx->threaded);
    p = st_kv(p, end, "bytes_rx", rx->us.bytes);
    p = st_kv(p, end, "bytes_per_s", rx->bytes_per_s);
    p = st_kv(p, end, "urbs_done", rx->us.urbs_done);
    p = st_kv(p, end, "urb_errors", rx->us.errors);
    p = st_kv(p, end, "usb_drops", rx->us.dropped_bytes);
    p = st_kv(p, end, "ring_high_water", rx->ring.high_water);
    p = st_kv(p, end, "records", rx->p.records);
    p = st_kv(p, end, "last_seq", rx->p.last_seq);
    p = st_kv(p, end, "gap_events", rx->p.gap_events);
    p = st_kv(p, end, "gap_samples", rx->p.gap_samples);
    p = st_kv(p, end, "resync_bytes", rx->p.resync_bytes);
    p = st_kv(p, end, "m7_rate_hz", rx->m7.rate_meas_hz);
    p = st_kv(p, end, "m7_busy_permille", rx->m7.busy_permille);
    p = st_kv(p, end, "dma_overruns", rx->m7.dma_overruns);
    p = st_kv(p, end, "tx_overruns", rx->m7.tx_overruns);
    p = st_kv(p, end, "m7_gap_samples", rx->m7.gap_samples);
    p = st_kv(p, end, "m7_caps_version", rx->caps_version);
    if (rx->caps_version >= S2_FM_CAPS_VERSION2) {
        const s2_fms8_stat2_t *x = &rx->m7x;
        uint64_t host_dt = rx->stat_host_last_us - rx->stat_host_first_us;
        uint32_t tick_dt = rx->stat_tick_last - rx->stat_tick_first;
        uint64_t tick_ns = (tick_dt >= 1000u) ? st_div(host_dt * 1000u, tick_dt) : 0u;
        uint64_t samples = (uint64_t)x->blocks_win * S2_FM_PAYLOAD_MAX;
        uint64_t cpt = st_div(x->cyc_win, x->ticks_win);
        p = st_kx(p, end, "m7_features", rx->caps_feat);
        p = st_kv(p, end, "m7_out_rate_hz", rx->out_rate);
        p = st_str(p, end, "m7_kernel=");
        p = st_str(p, end, !rx->m7x_stats ? "-" : (x->flags & S2_FM_ST2_LUT6) ? "lut6" :
                           (x->flags & S2_FM_ST2_FAST) ? "fast" : "ref");
        p = st_str(p, end, "\n");
        p = st_kv(p, end, "m7_stat_v2", rx->m7x_stats);
        p = st_kv(p, end, "m7_lapsafe", (x->flags & S2_FM_ST2_LAPSAFE) ? 1u : 0u);
        p = st_kv(p, end, "m7_dwt", (x->flags & S2_FM_ST2_DWT) ? 1u : 0u);
        p = st_kv(p, end, "m7_win_ticks", x->ticks_win);
        p = st_kv(p, end, "m7_dma_inst_win", x->dma_inst_win);
        /* (c) M7 tick measured with the host clock; (b) DMA rate with the host clock */
        p = st_kv(p, end, "m7_tick_ns", tick_ns);
        p = st_kv(p, end, "m7_dma_hz_host", host_dt ? st_div(rx->dma_inst_after_first * 1000000u, host_dt) : 0u);
        p = st_kv(p, end, "m7_cyc_per_tick", cpt);
        p = st_kv(p, end, "m7_cpu_mhz", tick_ns ? st_div(cpt * 1000u, tick_ns) : 0u);
        /* (a) where the cycles go: x100 per DMA instant (budget) / per processed instant */
        p = st_kv(p, end, "m7_budget_cyc_x100", st_div((uint64_t)x->cyc_win * 100u, x->dma_inst_win));
        p = st_kv(p, end, "m7_rd_cyc_x100", st_div((uint64_t)x->rd_cyc_win * 100u, samples));
        p = st_kv(p, end, "m7_dm_cyc_x100", st_div((uint64_t)x->dm_cyc_win * 100u, samples));
        p = st_kv(p, end, "m7_blk_cyc_max", x->blk_cyc_max);
        p = st_kv(p, end, "m7_blocks_win", x->blocks_win);
        p = st_kv(p, end, "m7_tx_permille", st_div((uint64_t)x->tx_cyc_win * 1000u, x->cyc_win));
        p = st_kv(p, end, "m7_tx_bytes_per_s", st_div((uint64_t)x->tx_bytes_win * 1000u, x->ticks_win));
        p = st_kv(p, end, "m7_poll_gap_max", x->poll_gap_max);
        p = st_kv(p, end, "m7_lap_risk", x->lap_risk);
        p = st_kx(p, end, "m7_ccr", x->ccr);
        p = st_kx(p, end, "m7_slot_attr", x->slot_attr);
        p = st_kx(p, end, "m7_stack_attr", x->stack_attr);
        p = st_kx(p, end, "m7_stack_addr", x->stack_addr);
    }
    p = st_str(p, end, "m7_dc="); p = st_s64(p, end, rx->m7.dc_i); p = st_str(p, end, ","); p = st_s64(p, end, rx->m7.dc_q); p = st_str(p, end, "\n");
    p = st_kv(p, end, "fields_total", rx->fields_total);
    p = st_kv(p, end, "valid_fields", rx->valid_fields);
    p = st_kv(p, end, "degraded_fields", rx->degraded_fields);
    p = st_kv(p, end, "published_fields", rx->published_fields);
    p = st_kv(p, end, "publish_skipped", rx->publish_skipped);
    p = st_kv(p, end, "fields_per_s", rx->fields_per_s);
    p = st_kv(p, end, "published_per_s", rx->published_per_s);
    if (d) {
        p = st_kv(p, end, "color_locked", (uint64_t)(d->color_locked ? 1 : 0));
        p = st_kv(p, end, "color_line_pct", d->drawn_lines ? ((uint64_t)d->color_lines * 100u) / d->drawn_lines : 0u);
        p = st_kv(p, end, "decoder_resyncs", d->resyncs);
    }
    return p;
}

/* ---------------------------------------------------------------- DIAG */
int s2_fm_rx_diag(const s2_fm_rx_cfg_t *cfg, uint32_t flags, uint32_t ant_mask,
                  uint32_t d[S2_FM_DIAG_WORDS])
{
    uint32_t caps[8];
    for (uint32_t k = 0; k < S2_FM_DIAG_WORDS; k++) d[k] = 0u;
    if (s2_fm_rx_caps_any(cfg, caps) != 0) return -1;
    if (caps[0] < S2_FM_CAPS_VERSION2 || !(caps[7] & S2_FM_FEAT_DIAG)) return -1;
    s2_wtfg3_rsp_t rsp;
    if (s2_usb_cmd_ops(rx_ops(cfg), cfg->fd, S2_CMD_IQ_FIELD_FM, S2_FM_OP_DIAG, flags, ant_mask, 0u,
                       &rsp, d, S2_FM_DIAG_WORDS * 4u, 3000u) != 0) return -1;
    if (rsp.status != S2_FM_OK || rsp.len != S2_FM_DIAG_WORDS * 4u || d[S2_FMD_VERSION] != S2_FM_DIAG_VERSION)
        return -1;
    return 0;
}

static char *diag_x16(char *p, char *end, const char *k, uint32_t v)
{
    if (v == S2_FM_DIAG_NOT_RUN) { p = st_str(p, end, k); return st_str(p, end, "=not-run\n"); }
    return st_kv(p, end, k, ((uint64_t)v * 100u) / 16u);     /* cycles x100 */
}

char *s2_fm_rx_diag_str(const uint32_t d[S2_FM_DIAG_WORDS], char *p, char *end)
{
    uint64_t cpt = d[S2_FMD_CYC_PER_TICK];
    p = st_kv(p, end, "diag_version", d[S2_FMD_VERSION]);
    p = st_kx(p, end, "diag_features", d[S2_FMD_FEATURES]);
    p = st_kx(p, end, "diag_ccr", d[S2_FMD_CCR]);
    p = st_kv(p, end, "diag_dcache", (d[S2_FMD_CCR] >> 16) & 1u);
    p = st_kv(p, end, "diag_cyc_per_tick", cpt);
    p = st_kv(p, end, "diag_cpu_mhz_if_1ms_tick", cpt / 1000u);
    p = st_kv(p, end, "diag_dma_inst", d[S2_FMD_DMA_INST]);
    p = st_kv(p, end, "diag_dma_ticks", d[S2_FMD_DMA_TICKS]);
    p = st_kv(p, end, "diag_dma_hz_ticks", st_div((uint64_t)d[S2_FMD_DMA_INST] * 1000u, d[S2_FMD_DMA_TICKS]));
    p = st_kv(p, end, "diag_dma_hz_cycles", st_div((uint64_t)d[S2_FMD_DMA_INST] * cpt * 1000u, d[S2_FMD_DMA_CYC]));
    p = st_kv(p, end, "diag_dma_still_max_us", st_div((uint64_t)d[S2_FMD_DMA_STILL_MAX] * 1000u, cpt));
    p = diag_x16(p, end, "diag_rd_ldr_cyc_x100", d[S2_FMD_RD_LDR_X16]);
    p = diag_x16(p, end, "diag_rd_ldm_cyc_x100", d[S2_FMD_RD_LDM_X16]);
    p = diag_x16(p, end, "diag_rd_cached_cyc_x100", d[S2_FMD_RD_CACHED_X16]);
    p = diag_x16(p, end, "diag_dm_ref_cyc_x100", d[S2_FMD_DM_REF_X16]);
    p = diag_x16(p, end, "diag_dm_fast_cyc_x100", d[S2_FMD_DM_FAST_X16]);
    p = diag_x16(p, end, "diag_dm_fast_ram_cyc_x100", d[S2_FMD_DM_FAST_RAM_X16]);
    p = diag_x16(p, end, "diag_dm_lut6_cyc_x100", d[S2_FMD_DM_LUT6_X16]);
    p = diag_x16(p, end, "diag_dm_fast_half_cyc_x100", d[S2_FMD_DM_FAST_HALF_X16]);
    p = diag_x16(p, end, "diag_dm_lut6_half_cyc_x100", d[S2_FMD_DM_LUT6_HALF_X16]);
    p = st_kx(p, end, "diag_slot_attr", d[S2_FMD_SLOT_ATTR]);
    p = st_kx(p, end, "diag_stack_attr", d[S2_FMD_STACK_ATTR]);
    if (cpt) {
        /* cycles available per DMA instant at 15.36 MS/s, and what each path needs (x100) */
        /* per DMA instant: read (gather) + discriminator; half-rate kernels are already
         * measured per input instant */
        uint64_t budget = (cpt * 1000u * 100u) / S2_FM_RATE_HZ;
        uint64_t ldm    = d[S2_FMD_RD_LDM_X16];
        uint64_t v1     = ((uint64_t)d[S2_FMD_RD_LDR_X16] + d[S2_FMD_DM_REF_X16]) * 100u / 16u;
        uint64_t fast   = (ldm + d[S2_FMD_DM_FAST_X16]) * 100u / 16u;
        uint64_t lut6   = (ldm + d[S2_FMD_DM_LUT6_X16]) * 100u / 16u;
        uint64_t fhalf  = (ldm + d[S2_FMD_DM_FAST_HALF_X16]) * 100u / 16u;
        uint64_t lhalf  = (ldm + d[S2_FMD_DM_LUT6_HALF_X16]) * 100u / 16u;
        p = st_kv(p, end, "diag_budget_cyc_x100", budget);
        p = st_kv(p, end, "diag_need_v1_cyc_x100", v1);
        p = st_kv(p, end, "diag_need_fast_cyc_x100", fast);
        p = st_kv(p, end, "diag_need_lut6_cyc_x100", lut6);
        p = st_kv(p, end, "diag_need_fast_half_cyc_x100", fhalf);
        p = st_kv(p, end, "diag_need_lut6_half_cyc_x100", lhalf);
        /* the producer gets ~85 % of the CPU (TX, USB and stock tasks take the rest) */
        p = st_kv(p, end, "diag_fits_v1", v1 * 100u <= budget * 85u);
        p = st_kv(p, end, "diag_fits_fast", fast * 100u <= budget * 85u);
        p = st_kv(p, end, "diag_fits_lut6", lut6 * 100u <= budget * 85u);
        p = st_kv(p, end, "diag_fits_fast_half", fhalf * 100u <= budget * 85u);
        p = st_kv(p, end, "diag_fits_lut6_half", lhalf * 100u <= budget * 85u);
    }
    return p;
}
