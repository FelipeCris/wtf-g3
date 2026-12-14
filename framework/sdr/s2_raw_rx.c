/*
 * s2_raw_rx.c — Daemon-side RAW1 session (see s2_raw_rx.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "s2_raw_rx.h"

static const s2_usb_bulk_ops_t *rr_ops(const s2_raw_rx_cfg_t *c) { return c->ops ? c->ops : s2_usb_default_ops(); }
static uint64_t rr_now(const s2_raw_rx_t *rx) { return rx->cfg.now_us ? rx->cfg.now_us(rx->cfg.user) : 0u; }
static uint64_t rr_cpu(const s2_raw_rx_t *rx) { return rx->cfg.cpu_us ? rx->cfg.cpu_us(rx->cfg.user) : rr_now(rx); }
static void rr_fail(s2_raw_rx_t *rx, const char *why) { if (!rx->failed) { rx->failed = 1; rx->reason = why; } }

static int rr_send_out(s2_raw_rx_t *rx, uint32_t op)
{
    s2_wtfg3_req_t q;
    q.magic = S2_WTFG3_MAGIC;
    q.cmd = S2_CMD_IQ_RAW_CONT;
    q.a0 = op;
    q.a1 = rx->session;
    q.a2 = 0u;
    q.a3 = 0u;
    int64_t n = s2_usb_bulk_xfer_ops(rr_ops(&rx->cfg), rx->cfg.fd, S2_USB_EP_OUT, &q, (uint32_t)sizeof(q), 200u);
    return n == (int64_t)sizeof(q) ? 0 : -1;
}

/* ------------------------------------------------------------------ decode */
static void rr_field_done(s2_raw_rx_t *rx)
{
    fm_cvbs_demod_t *d = rx->d;
    rx->fields_total++;
    int valid = (d->vsync_count != rx->vsync_at_last_field) && d->hsync_locked && !d->resync_wait_vsync;
    rx->vsync_at_last_field = d->vsync_count;
    if (valid) rx->valid_fields++;
    else rx->degraded_fields++;
    uint64_t now = rr_now(rx);
    int pub = 1;
    if (!valid && rx->last_pub_us && (now - rx->last_pub_us) < 200000u) pub = 0;
    uint64_t period = rx->cfg.max_fps ? (1000000u / rx->cfg.max_fps) : 0u;
    if (pub && period && rx->next_pub_us && now + period / 2u < rx->next_pub_us) pub = 0;
    if (pub && s2_ring_used(&rx->ring) > rx->ring.cap / 4u) pub = 0;          /* shed: catch up */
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

static inline uint32_t rr_ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ninst instants (8 B each) -> FM-S8 (bit-exact with the M7 kernels) -> CVBS decoder */
static void rr_decode(s2_raw_rx_t *rx, const uint8_t *p, uint32_t ninst)
{
    const uint32_t w = rx->word & 1u;
    while (ninst > 0u) {
        uint32_t k = ninst > S2_RAW_RX_BLOCK ? S2_RAW_RX_BLOCK : ninst;
        uint32_t *g = rx->g;
        if (((uintptr_t)p & 3u) == 0u) {
            const uint32_t *s = (const uint32_t *)(const void *)p + w;
            for (uint32_t i = 0; i < k; i++) g[i] = s[2u * i];
        } else {
            for (uint32_t i = 0; i < k; i++) g[i] = rr_ld32(p + 8u * i + 4u * w);
        }
        uint32_t i0 = 0u, o = 0u;
        if (!rx->fm.have_prev) { s2_fm_s8_seed(&rx->fm, g[0]); i0 = 1u; }
        uint32_t n4 = (k - i0) & ~3u;
        if (n4) {
            o = s2_fm_s8_demod_fast(&rx->fm, g + i0, n4, rx->s8, &rx->dc_si, &rx->dc_sq);
            rx->dc_n += n4;
        }
        uint32_t tail = k - i0 - n4;
        if (tail) o += s2_fm_s8_demod(&rx->fm, g + i0 + n4, 1u, tail, rx->s8 + o);
        if (rx->dc_n >= 8192u) {                       /* DC once per 8192, like the M7 */
            s2_fm_s8_dc_update(&rx->fm, rx->dc_si, rx->dc_sq, rx->dc_n);
            rx->dc_si = rx->dc_sq = 0;
            rx->dc_n = 0u;
        }
        rx->disc_samples += o;
        if (o && fm_cvbs_process_fm_s8(rx->d, rx->s8, o) > 0) rr_field_done(rx);
        p += 8u * k;
        ninst -= k;
    }
}

/* ------------------------------------------------------------------ parser callbacks */
static void cb_data(void *u, const uint8_t *p, uint32_t ninst, uint64_t first)
{
    (void)first;
    s2_raw_rx_t *rx = (s2_raw_rx_t *)u;
    if (!rx->cfg.bench && rx->d) rr_decode(rx, p, ninst);
}

static void cb_gap(void *u, uint64_t lost, int reason)
{
    (void)lost; (void)reason;
    s2_raw_rx_t *rx = (s2_raw_rx_t *)u;
    s2_fm_s8_discontinuity(&rx->fm);
    rx->dc_si = rx->dc_sq = 0;
    rx->dc_n = 0u;
    if (!rx->cfg.bench && rx->d) fm_cvbs_resync(rx->d);
}

static int rr_rate_ok(uint32_t hz)
{
    uint32_t tol = (uint32_t)(((uint64_t)S2_RAW_RATE_HZ * S2_RAW_RX_RATE_TOL_PPM) / 1000000u);
    return hz >= S2_RAW_RATE_HZ - tol && hz <= S2_RAW_RATE_HZ + tol;
}

static void cb_stat(void *u, const s2_raw_stat_t *st)
{
    s2_raw_rx_t *rx = (s2_raw_rx_t *)u;
    int repeat = rx->m7_stats > 0u && st->tick_ms == rx->last_stat_tick;  /* STAT before END */
    rx->m7 = *st;
    rx->m7_stats++;
    rx->last_stat_tick = st->tick_ms;
    uint32_t ovr = st->overruns - rx->prev_overruns;
    rx->prev_overruns = st->overruns;
    if (repeat || st->ticks_win < 900u) return;
    rx->m7_dma_total += st->dma_inst_win;
    rx->m7_sent_total += st->sent_inst_win;
    if (rx->m7_stats < 2u || rx->end_seen) return;     /* the 1st window may be partial */
    rx->m7_judged++;
    if (!(st->flags & S2_RAW_ST_LAPSAFE)) { rr_fail(rx, "raw-poll"); return; }
    if (!rr_rate_ok((uint32_t)(((uint64_t)st->dma_inst_win * 1000u) / st->ticks_win))) { rr_fail(rx, "raw-rate"); return; }
    if (ovr >= 2u && !rx->cfg.allow_slow) rr_fail(rx, "raw-slow");
}

static void cb_end(void *u, uint32_t reason)
{
    s2_raw_rx_t *rx = (s2_raw_rx_t *)u;
    rx->end_seen = 1;
    rx->end_reason = reason;
    if (reason == S2_RAW_END_LEASE) rr_fail(rx, "end-lease");
    else if (reason == S2_RAW_END_USB) rr_fail(rx, "end-usb");
    else if (reason == S2_RAW_END_DMA) rr_fail(rx, "end-dma");
    else if (reason != S2_RAW_END_STOP) rr_fail(rx, "end-unknown");
}

static void cb_wtfg3(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len)
{
    s2_raw_rx_t *rx = (s2_raw_rx_t *)u;
    if (cmd == S2_CMD_IQ_RAW_CONT && status == S2_RAW_OK && len == 4u && rr_ld32(p) == rx->session) rx->ack_seen = 1;
}

static s2_rawp_cb_t rr_cb(s2_raw_rx_t *rx)
{
    s2_rawp_cb_t cb;
    cb.on_data = cb_data;
    cb.on_gap = cb_gap;
    cb.on_stat = cb_stat;
    cb.on_end = cb_end;
    cb.on_wtfg3 = cb_wtfg3;
    cb.user = rx;
    return cb;
}

/* ------------------------------------------------------------------ API */
int s2_raw_rx_caps(const s2_raw_rx_cfg_t *cfg, uint32_t caps_out[8])
{
    s2_wtfg3_rsp_t rsp;
    for (int k = 0; k < 8; k++) caps_out[k] = 0u;
    if (s2_usb_cmd_ops(rr_ops(cfg), cfg->fd, S2_CMD_IQ_RAW_CONT, S2_RAW_OP_CAPS, 0, 0, 0,
                       &rsp, caps_out, 32u, 1500u) != 0) return -1;
    if (rsp.status != S2_RAW_OK || rsp.len != 32u || caps_out[0] != S2_RAW_CAPS_VERSION) return -1;
    if (caps_out[2] != S2_RAW_RATE_HZ || caps_out[3] != S2_RAW_INST_BYTES || caps_out[1] < 2u * S2_RAW_BATCH_MIN) return -1;
    return 0;
}

int s2_raw_rx_start(s2_raw_rx_t *rx, const s2_raw_rx_cfg_t *cfg, fm_cvbs_demod_t *d,
                    uint8_t *urb_bufs, uint32_t nurbs, uint32_t urb_bytes,
                    uint8_t *ring_buf, uint64_t ring_cap, uint32_t ant_mask, cvbs_std_t std)
{
    uint8_t *z = (uint8_t *)rx;
    for (size_t k = 0; k < sizeof(*rx); k++) z[k] = 0u;
    rx->cfg = *cfg;
    rx->d = d;
    rx->reason = "starting";
    if (ant_mask != 0x01u && ant_mask != 0x02u && ant_mask != 0x04u && ant_mask != 0x08u) { rx->reason = "ant-mask"; return -1; }
    uint32_t caps[8];
    if (s2_raw_rx_caps(cfg, caps) != 0) { rx->reason = "raw-caps"; return -1; }
    rx->caps_feat = caps[6];
    if (s2_ring_init(&rx->ring, ring_buf, ring_cap) != 0) { rx->reason = "ring"; return -1; }
    uint32_t a3 = (cfg->bigwrite && (caps[6] & S2_RAW_FEAT_BIGWRITE)) ? S2_RAW_START_BIGWRITE : 0u;
    s2_wtfg3_rsp_t rsp;
    uint32_t res[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    if (s2_usb_cmd_ops(rr_ops(cfg), cfg->fd, S2_CMD_IQ_RAW_CONT, S2_RAW_OP_START, ant_mask, cfg->batch, a3,
                       &rsp, res, sizeof(res), 1500u) != 0) { rx->reason = "start-io"; return -1; }
    if (rsp.status != S2_RAW_OK || rsp.len != 32u || res[0] == 0u || res[1] != S2_RAW_INST_BYTES) {
        rx->reason = "start-rejected";
        return -1;
    }
    rx->session = res[0];
    rx->word = res[3] & 1u;
    rx->ant_mask = res[4];
    rx->word_ac[0] = res[5];
    rx->word_ac[1] = res[6];
    rx->batch = res[7];
    s2_fm_s8_reset(&rx->fm, 1);
    if (d && !cfg->bench) {
        fm_cvbs_init(d, S2_RAW_RATE_HZ, 1);
        fm_cvbs_enable_stream_mode(d);
        fm_cvbs_set_std(d, std);
    }
    s2_rawp_init(&rx->p, rx->session);
    if (s2_ustream_init(&rx->us, rr_ops(cfg), cfg->fd, (uint8_t)S2_USB_EP_IN, urb_bufs, nurbs, urb_bytes, &rx->ring) != 0 ||
        s2_ustream_start(&rx->us) != (int)nurbs) {
        rx->reason = "urb-submit";
        (void)s2_ustream_stop_drain(&rx->us, 4u * S2_USTREAM_MAX_URBS);
        (void)rr_send_out(rx, S2_RAW_OP_STOP);
        return -1;
    }
    rx->active = 1;
    rx->reason = "ok";
    uint64_t now = rr_now(rx);
    rx->start_us = rx->last_data_us = rx->last_keepalive_us = rx->win_us = now;
    rx->win_cpu = rr_cpu(rx);
    if (cfg->spawn_reader) {
        rx->threaded = 1;
        if (cfg->spawn_reader(cfg->user, s2_raw_rx_reader_main, rx) != 0) rx->threaded = 0;
    }
    return 0;
}

int s2_raw_rx_reader_main(void *arg)
{
    s2_raw_rx_t *rx = (s2_raw_rx_t *)arg;
    while (rx->us.in_flight > 0u) {
        if (s2_ustream_pump(&rx->us, 1, S2_USTREAM_MAX_URBS) < 0) break;
    }
    __atomic_store_n(&rx->reader_done, 1, __ATOMIC_RELEASE);
    return 0;
}

static uint32_t rr_feed(s2_raw_rx_t *rx, uint32_t budget)
{
    s2_rawp_cb_t cb = rr_cb(rx);
    uint32_t consumed = 0u;
    uint64_t c0 = (budget && s2_ring_used(&rx->ring)) ? rr_cpu(rx) : 0u;
    while (consumed < budget) {
        const uint8_t *p;
        uint64_t n = s2_ring_peek(&rx->ring, &p);
        if (n == 0u) break;
        if (n > (uint64_t)(budget - consumed)) n = budget - consumed;
        s2_rawp_feed(&rx->p, p, (size_t)n, &cb);
        s2_ring_consume(&rx->ring, n);
        consumed += (uint32_t)n;
    }
    if (consumed) rx->cpu_total += rr_cpu(rx) - c0;
    rx->seen_bytes += consumed;
    return consumed;
}

int s2_raw_rx_service(s2_raw_rx_t *rx, uint32_t budget_bytes)
{
    if (!rx->active) return -1;
    /* poll mode: reap until the kernel has nothing more (at 122.88 MB/s with 2048 B + ZLP
     * pieces that is ~120 000 completions/s, more than one round of nurbs per call) */
    for (uint32_t r = 0; !rx->threaded && r < 64u; r++)
        if (s2_ustream_pump(&rx->us, 0, rx->us.nurbs) <= 0) break;
    if (rx->us.fatal) rr_fail(rx, "usb-fatal");
    uint32_t got = rr_feed(rx, budget_bytes);
    uint64_t now = rr_now(rx);
    if (got) rx->last_data_us = now;
    if (rx->us.dropped_bytes != rx->prev_drops) {
        rx->prev_drops = rx->us.dropped_bytes;
        if (!rx->cfg.allow_slow) rr_fail(rx, "raw-host-slow");
    }
    if (now - rx->last_keepalive_us >= S2_RAW_RX_KEEPALIVE_US) {
        if (rr_send_out(rx, S2_RAW_OP_KEEPALIVE) != 0) rr_fail(rx, "keepalive-io");
        rx->last_keepalive_us = now;
    }
    if (now - rx->last_data_us > S2_RAW_RX_NODATA_US) rr_fail(rx, "no-data");
    if (now - rx->win_us >= 1000000u) {
        uint64_t dt = now - rx->win_us;
        uint64_t cpu = rx->cpu_total;
        uint64_t fw = rx->fields_total - rx->win_fields;
        rx->bytes_per_s = (uint32_t)(((rx->seen_bytes - rx->win_bytes) * 1000000u) / dt);
        rx->inst_per_s = (uint32_t)(((rx->p.inst - rx->win_inst) * 1000000u) / dt);
        rx->fields_per_s = (uint32_t)((fw * 1000000u) / dt);
        rx->published_per_s = (uint32_t)(((rx->published_fields - rx->win_pub) * 1000000u) / dt);
        rx->dsp_load_permille = (uint32_t)(((cpu - rx->win_cpu) * 1000u) / dt);
        rx->dsp_us_per_field = fw ? (uint32_t)((cpu - rx->win_cpu) / fw) : 0u;
        rx->win_us = now;
        rx->win_bytes = rx->seen_bytes;
        rx->win_inst = rx->p.inst;
        rx->win_fields = rx->fields_total;
        rx->win_pub = rx->published_fields;
        rx->win_cpu = cpu;
    }
    return rx->failed ? -1 : 0;
}

int s2_raw_rx_stop(s2_raw_rx_t *rx, uint32_t timeout_ms)
{
    if (!rx->active) return 0;
    int out_ok = (rx->us.fatal == 0) ? (rr_send_out(rx, S2_RAW_OP_STOP) == 0) : 0;
    uint32_t loops = timeout_ms;
    while (out_ok && !(rx->end_seen && rx->ack_seen) && loops-- > 0u) {
        if (!rx->threaded) (void)s2_ustream_pump(&rx->us, 0, rx->us.nurbs);
        uint32_t got = rr_feed(rx, 1u << 22);
        if (rx->us.fatal) break;
        if (!got && rx->cfg.sleep_us) rx->cfg.sleep_us(rx->cfg.user, 1000u);
    }
    int clean = rx->end_seen && rx->ack_seen;
    if (rx->threaded) {
        s2_ustream_request_stop(&rx->us);
        uint32_t w = 2000u;
        while (!__atomic_load_n(&rx->reader_done, __ATOMIC_ACQUIRE) && w-- > 0u)
            if (rx->cfg.sleep_us) rx->cfg.sleep_us(rx->cfg.user, 500u);
        if (!__atomic_load_n(&rx->reader_done, __ATOMIC_ACQUIRE)) clean = 0;
    } else if (s2_ustream_stop_drain(&rx->us, 8u * S2_USTREAM_MAX_URBS) != 0) {
        clean = 0;
    }
    (void)rr_feed(rx, 1u << 26);
    rx->active = 0;
    if (!clean && !rx->failed) rx->reason = "stop-unclean";
    else if (!rx->failed) rx->reason = "stopped";
    return clean ? 0 : -1;
}

/* ------------------------------------------------------------------ status */
static char *rs_str(char *p, char *end, const char *s) { while (*s && p < end) *p++ = *s++; return p; }
static char *rs_u64(char *p, char *end, uint64_t v)
{
    char t[24];
    int i = 0;
    if (v == 0u) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i-- && p < end) *p++ = t[i];
    return p;
}
static char *rs_kv(char *p, char *end, const char *k, uint64_t v)
{
    p = rs_str(p, end, k); p = rs_str(p, end, "="); p = rs_u64(p, end, v); return rs_str(p, end, "\n");
}
static uint64_t rs_div(uint64_t a, uint64_t b) { return b ? a / b : 0u; }

/* M7 DEV_WRITE time per call in microseconds (cycles with DWT, ticks otherwise) */
static uint64_t rs_tx_us(const s2_raw_stat_t *m, uint32_t v_cyc_or_ticks, uint32_t calls)
{
    if (m->flags & S2_RAW_ST_DWT) {
        uint64_t cyc_per_ms = rs_div(m->cyc_win, m->ticks_win);
        return rs_div((uint64_t)v_cyc_or_ticks * 1000u, cyc_per_ms * (calls ? calls : 1u));
    }
    return rs_div((uint64_t)v_cyc_or_ticks * 1000u, calls ? calls : 1u);
}

char *s2_raw_rx_status(const s2_raw_rx_t *rx, char *p, char *end)
{
    const s2_raw_stat_t *m = &rx->m7;
    p = rs_str(p, end, "transport_state="); p = rs_str(p, end, rx->active ? "streaming" : "stopped"); p = rs_str(p, end, "\n");
    p = rs_str(p, end, "transport_reason="); p = rs_str(p, end, rx->reason ? rx->reason : "-"); p = rs_str(p, end, "\n");
    p = rs_kv(p, end, "sample_rate_hz", S2_RAW_RATE_HZ);
    p = rs_kv(p, end, "stream_id", rx->session);
    p = rs_kv(p, end, "raw_ant_mask", rx->ant_mask);
    p = rs_kv(p, end, "raw_word", rx->word);
    p = rs_kv(p, end, "raw_batch", rx->batch);
    p = rs_kv(p, end, "reader_thread", (uint64_t)rx->threaded);
    p = rs_kv(p, end, "raw_rt_reader", (uint64_t)rx->rt_reader);
    p = rs_kv(p, end, "raw_rt_dsp", (uint64_t)rx->rt_dsp);
    p = rs_kv(p, end, "bytes_rx", rx->us.bytes);
    p = rs_kv(p, end, "bytes_per_s", rx->bytes_per_s);
    p = rs_kv(p, end, "raw_need_bytes_per_s", (uint64_t)S2_RAW_RATE_HZ * S2_RAW_INST_BYTES);
    p = rs_kv(p, end, "raw_inst_per_s", rx->inst_per_s);
    p = rs_kv(p, end, "urbs_done", rx->us.urbs_done);
    p = rs_kv(p, end, "urb_errors", rx->us.errors);
    p = rs_kv(p, end, "urb_short", rx->us.short_urbs);
    p = rs_kv(p, end, "urb_zero_len", rx->us.zero_len);
    p = rs_kv(p, end, "usb_drops", rx->us.dropped_bytes);
    p = rs_kv(p, end, "ring_high_water", rx->ring.high_water);
    p = rs_kv(p, end, "raw_records", rx->p.records);
    p = rs_kv(p, end, "raw_data_records", rx->p.data_records);
    p = rs_kv(p, end, "gap_events", rx->p.gap_events);
    p = rs_kv(p, end, "raw_gap_inst", rx->p.gap_inst);
    p = rs_kv(p, end, "raw_seq_gaps", rx->p.seq_gaps);
    p = rs_kv(p, end, "raw_torn", rx->p.torn);
    p = rs_kv(p, end, "raw_resyncs", rx->p.resyncs);
    p = rs_kv(p, end, "raw_resync_bytes", rx->p.resync_bytes);
    p = rs_kv(p, end, "raw_m7_stats", rx->m7_stats);
    p = rs_kv(p, end, "raw_m7_dma_hz", rs_div((uint64_t)m->dma_inst_win * 1000u, m->ticks_win));
    p = rs_kv(p, end, "raw_m7_sent_hz", rs_div((uint64_t)m->sent_inst_win * 1000u, m->ticks_win));
    p = rs_kv(p, end, "raw_coverage_permille", rs_div((uint64_t)m->sent_inst_win * 1000u, m->dma_inst_win));
    p = rs_kv(p, end, "raw_m7_tx_bytes_per_s", rs_div((uint64_t)m->sent_inst_win * 8000u, m->ticks_win));
    p = rs_kv(p, end, "raw_m7_tx_busy_permille", rs_div((uint64_t)m->tx_ticks_win * 1000u, m->ticks_win));
    p = rs_kv(p, end, "raw_m7_tx_calls_win", m->tx_calls_win);
    p = rs_kv(p, end, "raw_m7_tx_us_avg", rs_tx_us(m, (m->flags & S2_RAW_ST_DWT) ? m->tx_cyc_win : m->tx_ticks_win, m->tx_calls_win));
    p = rs_kv(p, end, "raw_m7_tx_us_max", rs_tx_us(m, m->tx_cyc_max, 1u));
    p = rs_kv(p, end, "raw_m7_cpu_mhz", rs_div(m->cyc_win, (uint64_t)m->ticks_win * 1000u));
    p = rs_kv(p, end, "raw_m7_overruns", m->overruns);
    p = rs_kv(p, end, "raw_m7_gap_inst", m->gap_inst);
    p = rs_kv(p, end, "raw_m7_torn", m->torn);
    p = rs_kv(p, end, "raw_m7_lap_risk", m->lap_risk);
    p = rs_kv(p, end, "raw_m7_lapsafe", (m->flags & S2_RAW_ST_LAPSAFE) ? 1u : 0u);
    p = rs_kv(p, end, "raw_m7_bigwrite", (m->flags & S2_RAW_ST_BIGWRITE) ? 1u : ((m->flags & S2_RAW_ST_BIGWRITE_OFF) ? 2u : 0u));
    p = rs_kv(p, end, "raw_m7_wfail", m->wfail);
    p = rs_kv(p, end, "raw_m7_keepalives", m->keepalives);
    p = rs_kv(p, end, "dsp_load_permille", rx->dsp_load_permille);
    p = rs_kv(p, end, "dsp_us_per_field", rx->dsp_us_per_field);
    p = rs_kv(p, end, "fields_total", rx->fields_total);
    p = rs_kv(p, end, "valid_fields", rx->valid_fields);
    p = rs_kv(p, end, "degraded_fields", rx->degraded_fields);
    p = rs_kv(p, end, "published_fields", rx->published_fields);
    p = rs_kv(p, end, "publish_skipped", rx->publish_skipped);
    p = rs_kv(p, end, "fields_per_s", rx->fields_per_s);
    p = rs_kv(p, end, "published_per_s", rx->published_per_s);
    if (rx->d && !rx->cfg.bench) {
        const fm_cvbs_demod_t *d = rx->d;
        p = rs_kv(p, end, "color_locked", (uint64_t)(d->color_locked ? 1 : 0));
        p = rs_kv(p, end, "color_line_pct", d->drawn_lines ? ((uint64_t)d->color_lines * 100u) / d->drawn_lines : 0u);
        p = rs_kv(p, end, "decoder_resyncs", d->resyncs);
    }
    return p;
}

char *s2_raw_rx_bench_str(const s2_raw_rx_t *rx, uint64_t wall_us, char *p, char *end)
{
    uint64_t need = (uint64_t)S2_RAW_RATE_HZ * S2_RAW_INST_BYTES;
    uint64_t bps = rs_div(rx->seen_bytes * 1000000u, wall_us);
    uint64_t data_bps = rs_div(rx->p.data_bytes * 1000000u, wall_us);
    uint64_t cov = rs_div(rx->m7_sent_total * 1000u, rx->m7_dma_total);
    p = rs_kv(p, end, "rawbench_wall_ms", wall_us / 1000u);
    p = rs_kv(p, end, "rawbench_bytes", rx->seen_bytes);
    p = rs_kv(p, end, "rawbench_bytes_per_s", bps);
    p = rs_kv(p, end, "rawbench_mb_per_s_x100", rs_div(bps, 10000u));
    p = rs_kv(p, end, "rawbench_data_bytes_per_s", data_bps);
    p = rs_kv(p, end, "rawbench_need_bytes_per_s", need);
    p = rs_kv(p, end, "rawbench_need_ratio_x100", rs_div(need * 100u, data_bps));
    p = rs_kv(p, end, "rawbench_inst", rx->p.inst);
    p = rs_kv(p, end, "rawbench_m7_dma_inst", rx->m7_dma_total);
    p = rs_kv(p, end, "rawbench_m7_sent_inst", rx->m7_sent_total);
    p = rs_kv(p, end, "rawbench_coverage_permille", cov);
    p = rs_kv(p, end, "rawbench_gap_events", rx->p.gap_events);
    p = rs_kv(p, end, "rawbench_gap_inst", rx->p.gap_inst);
    p = rs_kv(p, end, "rawbench_torn", rx->p.torn);
    p = rs_kv(p, end, "rawbench_seq_gaps", rx->p.seq_gaps);
    p = rs_kv(p, end, "rawbench_usb_drops", rx->us.dropped_bytes);
    p = rs_kv(p, end, "rawbench_urb_errors", rx->us.errors);
    p = rs_kv(p, end, "rawbench_urbs", rx->us.urbs_done);
    p = rs_kv(p, end, "rawbench_urb_short", rx->us.short_urbs);
    p = rs_kv(p, end, "rawbench_urb_zero_len", rx->us.zero_len);
    p = rs_kv(p, end, "rawbench_avg_urb_bytes", rs_div(rx->us.bytes, rx->us.urbs_done - rx->us.zero_len));
    p = s2_raw_rx_status(rx, p, end);
    int fits = rx->m7_judged > 0u && cov >= 995u && rx->p.gap_events == 0u && rx->us.dropped_bytes == 0u &&
               rx->p.torn == 0u;
    p = rs_kv(p, end, "rawbench_fits_realtime", (uint64_t)fits);
    return p;
}
