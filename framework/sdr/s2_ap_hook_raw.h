/*
 * s2_ap_hook_raw.h — G3-only RAW1 continuous zero-copy I/Q streaming for the Sparrow2 AP hook.
 *
 * SPDX-License-Identifier: MIT
 *
 * Included by s2_ap_hook.c ONLY under TARGET_G3_1400, after s2_ap_hook_fm.h (it reuses the
 * DMA programming, the lap-safe DMA pointer tracking and the M7 primitives of that header),
 * and by test_s2_ap_hook_raw.c, which runs this exact code on the host.
 *
 * The M7 never reads a sample: one task follows the RXDFE dump DMA write pointer and hands
 * contiguous windows of the SHARERAM ring to DEV_WRITE (the USB controller reads the ring
 * directly, like CMD_IQ_STREAM_RAW). Each window is announced by a 32-byte RAW1 header sent
 * from HOOK_RAM. Contract: s2_raw_iq.h; design and numbers: docs/temas/ANALOG_RAW_A53.md.
 *
 *   command task : CAPS/START reply while idle; while a session runs it only sets flags
 *                  (STOP, KEEPALIVE) and never writes IN.
 *   raw task     : the single IN writer during a session: DATA/STAT/END records and the
 *                  STOP ACK. Falls behind -> jumps forward and counts (GAP); a payload the DMA
 *                  may have overwritten while it was being sent is flagged (TORN).
 * The task is created on the first START and stays parked (FreeRTOS tasks must not return).
 */

#ifndef WTFG3_S2_AP_HOOK_RAW_H
#define WTFG3_S2_AP_HOOK_RAW_H

#include "s2_raw_iq.h"

#ifndef WTFG3_S2_AP_HOOK_FM_H
#error "s2_ap_hook_raw.h needs s2_ap_hook_fm.h (DMA programming, fm_poll, M7 primitives)"
#endif

#define RAW_PRIO        0x1bu
#define RAW_ST_IDLE     0u
#define RAW_ST_RUN      1u

static uint8_t  g_raw_ctl[S2_RAW_HDR_BYTES + S2_RAW_STAT_BYTES] __attribute__((aligned(32)));
static volatile uint32_t g_raw_state;
static volatile uint32_t g_raw_go;
static volatile uint32_t g_raw_stop_req;
static volatile uint32_t g_raw_lease_tick;
static volatile uint32_t g_raw_keepalives;
static volatile uint32_t g_raw_cmd_ignored;
static uint32_t g_raw_session, g_raw_session_ctr, g_raw_word, g_raw_batch, g_raw_big;
static uint32_t g_raw_base, g_raw_tx_fail, g_raw_tasks_ok;
static void    *g_raw_dev;
static void    *g_raw_handle;

/* One control/header record from HOOK_RAM. Returns 0 or -1 (USB failure). */
static int raw_put(uint32_t flags, uint32_t *seq, uint64_t first, uint32_t len, const void *pl, uint32_t pl_len)
{
    s2_raw_hdr_t *h = (s2_raw_hdr_t *)(void *)g_raw_ctl;
    h->magic        = S2_RAW_MAGIC;
    h->header_bytes = (uint16_t)S2_RAW_HDR_BYTES;
    h->version      = (uint8_t)S2_RAW_VERSION;
    h->flags        = (uint8_t)flags;
    h->session_id   = g_raw_session;
    h->seq          = (*seq)++;
    h->first_inst   = first;
    h->len          = len;
    h->check        = s2_raw_hdr_check(h);
    const uint8_t *s = (const uint8_t *)pl;
    for (uint32_t k = 0; k < pl_len; k++) g_raw_ctl[S2_RAW_HDR_BYTES + k] = s[k];
    if (usb_send_all(g_raw_dev, g_raw_ctl, S2_RAW_HDR_BYTES + pl_len) < 0) { g_raw_tx_fail = 1u; return -1; }
    return 0;
}

/* Payload straight from the ring. Big writes: one DEV_WRITE per batch; the first failure
 * switches the session back to the proven 64 KiB pieces (usb_send_all). */
static int raw_payload(uintptr_t addr, uint32_t len, uint32_t *calls)
{
    if (g_raw_big == 1u) {
        int n = DEV_WRITE(g_raw_dev, 0, (const uint8_t *)addr, len);
        (*calls)++;
        if (n > 0 && (uint32_t)n <= len) {
            addr += (uint32_t)n;
            len -= (uint32_t)n;
        } else {
            g_raw_big = 2u;                       /* requested, refused: 64 KiB from now on */
        }
    }
    if (len == 0u) return 0;
    *calls += (len + 65535u) >> 16;
    if (usb_send_all(g_raw_dev, (const uint8_t *)addr, len) < 0) { g_raw_tx_fail = 1u; return -1; }
    return 0;
}

static void raw_run_session(void)
{
    const uint32_t ring_len  = S2_IQ_RING_I8_LEN;
    const uint32_t ring_inst = ring_len / 8u;
    const uint32_t base = g_raw_base;
    volatile uint32_t stv[S2_RAW_STAT_BYTES / 4u];      /* no aggregate init (no memset) */
    s2_raw_stat_t *st = (s2_raw_stat_t *)(void *)stv;
    for (uint32_t k = 0; k < S2_RAW_STAT_BYTES / 4u; k++) stv[k] = 0u;
    st->word_sel = g_raw_word;
    st->batch_bytes = g_raw_batch;

    uint32_t t0 = XTASK_GET_TICK();
    fm_track_t tr;
    tr.wr_off = (REG32(base + 0x5cu) - S2_IQ_DUMP_DST) & ~7u;
    if (tr.wr_off >= ring_len) tr.wr_off = 0u;
    tr.dma_idx = ring_inst;
    tr.poll_t = t0;
    tr.poll_c = FM_CYC();
    tr.gap_max = 0u;
    tr.lap_risk = 0u;
    tr.lapsafe = 1u;
    uint64_t rd_idx = tr.dma_idx;          /* start at the writer: only fresh data is sent */
    uint32_t rd_off = tr.wr_off;
    const uint64_t idx0 = rd_idx;

    uint32_t seq = 0u, pend = S2_RAW_F_START, reason = 0u, last_prog = t0;
    uint32_t w_t = t0, w_c = FM_CYC();
    uint64_t w_dma = tr.dma_idx, w_sent = 0u;
    uint32_t w_calls = 0u, w_tt = 0u, w_tc = 0u, w_tmax = 0u;

    for (;;) {
        uint32_t now = XTASK_GET_TICK();
        if (g_raw_stop_req)                             { reason = S2_RAW_END_STOP;  break; }
        if ((now - g_raw_lease_tick) > S2_RAW_LEASE_MS) { reason = S2_RAW_END_LEASE; break; }
        if (g_raw_tx_fail)                              { reason = S2_RAW_END_USB;   break; }
        int pr = fm_poll(base, &tr);
        if (pr > 0) last_prog = now;
        else if ((now - last_prog) > 500u)              { reason = S2_RAW_END_DMA;   break; }

        if (pr >= 0) {
            uint64_t behind = tr.dma_idx > rd_idx ? tr.dma_idx - rd_idx : 0u;
            if (behind > ring_inst / 2u) {
                /* the USB side is slower than the DMA: jump to 1/4 ring behind the writer */
                uint32_t skip = (uint32_t)(behind - ring_inst / 4u);
                rd_idx += skip;
                rd_off = (rd_off + (skip % ring_inst) * 8u) % ring_len;   /* 32-bit: no libgcc */
                st->gap_inst += skip;
                st->overruns++;
                pend |= S2_RAW_F_GAP;
                behind = ring_inst / 4u;
            }
            uint32_t n = (ring_len - rd_off) / 8u;            /* contiguous up to the ring end */
            if (n > g_raw_batch / 8u) n = g_raw_batch / 8u;
            if (n > behind) n = (uint32_t)behind;
            if (n >= 8192u || (n > 0u && rd_off + n * 8u == ring_len)) {
                if (raw_put(S2_RAW_F_DATA | pend, &seq, rd_idx - idx0, n * 8u, 0, 0u) != 0) continue;
                pend = 0u;
                uint32_t tt = XTASK_GET_TICK(), tc = FM_CYC();
                if (raw_payload(FM_RING_ADDR(rd_off), n * 8u, &w_calls) != 0) continue;
                uint32_t dc = g_fm_dwt ? FM_CYC() - tc : XTASK_GET_TICK() - tt;
                w_tt += XTASK_GET_TICK() - tt;
                w_tc += g_fm_dwt ? dc : 0u;
                if (dc > w_tmax) w_tmax = dc;
                /* this poll also proves DMA progress: back-to-back sends never see a move
                 * at the top of the loop (the pointer advances in steps) */
                if (fm_poll(base, &tr) > 0) last_prog = XTASK_GET_TICK();
                if (tr.dma_idx > rd_idx + ring_inst) { st->torn++; pend |= S2_RAW_F_TORN; }
                rd_idx += n;
                rd_off = (rd_off + n * 8u) % ring_len;
                st->sent_inst += n;
                w_sent += n;
            } else {
                VTASK_DELAY(1);
            }
        } else {
            VTASK_DELAY(1);
        }

        now = XTASK_GET_TICK();
        if (now - w_t >= 1000u) {
            st->tick_ms = now;
            st->elapsed_ms = now - t0;
            st->flags = (tr.lapsafe ? S2_RAW_ST_LAPSAFE : 0u) | (g_fm_dwt ? S2_RAW_ST_DWT : 0u) |
                        (g_raw_big == 1u ? S2_RAW_ST_BIGWRITE : 0u) | (g_raw_big == 2u ? S2_RAW_ST_BIGWRITE_OFF : 0u);
            st->ticks_win = now - w_t;
            st->cyc_win = FM_CYC() - w_c;
            st->dma_inst_win = (uint32_t)(tr.dma_idx - w_dma);
            st->sent_inst_win = (uint32_t)w_sent;
            st->tx_calls_win = w_calls;
            st->tx_ticks_win = w_tt;
            st->tx_cyc_win = w_tc;
            st->tx_cyc_max = w_tmax;
            st->poll_gap_max = tr.gap_max;
            st->lap_risk = tr.lap_risk;
            st->keepalives = g_raw_keepalives;
            st->cmd_ignored = g_raw_cmd_ignored;
            (void)raw_put(S2_RAW_F_STAT, &seq, rd_idx - idx0, S2_RAW_STAT_BYTES, st, S2_RAW_STAT_BYTES);
            w_t = now; w_c = FM_CYC(); w_dma = tr.dma_idx; w_sent = 0u;
            w_calls = w_tt = w_tc = w_tmax = 0u;
            tr.gap_max = 0u;
            tr.lapsafe = 1u;
        }
    }

    fm_dma_stop(base);
    if (!g_raw_tx_fail) {
        /* final STAT: the last full window as sent (the parser treats the copy as a repeat);
         * the cumulative overrun/gap/sent/torn counters are current */
        if (raw_put(S2_RAW_F_STAT, &seq, rd_idx - idx0, S2_RAW_STAT_BYTES, st, S2_RAW_STAT_BYTES) == 0) {
            uint32_t endp[2];
            endp[0] = reason;
            endp[1] = 0u;
            if (raw_put(S2_RAW_F_END, &seq, rd_idx - idx0, S2_RAW_END_BYTES, endp, S2_RAW_END_BYTES) == 0 &&
                reason == S2_RAW_END_STOP) {
                uint32_t sid = g_raw_session;
                send_rsp(g_raw_dev, S2_CMD_IQ_RAW_CONT, S2_RAW_OK, &sid, 4u);
            }
        }
    }
    fm_dmb();
    g_raw_state = RAW_ST_IDLE;
}

static void raw_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!g_raw_go) { VTASK_DELAY(5); continue; }
        g_raw_go = 0u;
        raw_run_session();
    }
}

static void raw_cmd_idle(void *dev, const struct wtfg3_req *req)
{
    volatile uint32_t res_v[8];
    uint32_t *res = (uint32_t *)res_v;
    for (uint32_t k = 0; k < 8u; k++) res_v[k] = 0u;
    if (req->a0 == S2_RAW_OP_CAPS) {
        g_fm_priv = fm_priv();
        res[0] = S2_RAW_CAPS_VERSION;
        res[1] = S2_IQ_RING_I8_LEN;
        res[2] = S2_RAW_RATE_HZ;
        res[3] = S2_RAW_INST_BYTES;
        res[4] = S2_IQ_RING_I8_LEN / 2u;
        res[5] = S2_RAW_LEASE_MS;
        res[6] = S2_RAW_FEAT_BIGWRITE | ((g_fm_dwt || fm_dwt_present()) ? S2_RAW_FEAT_DWT : 0u) |
                 (g_fm_priv ? S2_RAW_FEAT_PRIV : 0u);
        res[7] = S2_IQ_DUMP_DST;
        send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_OK, res, (uint32_t)sizeof(res_v));
        return;
    }
    if (req->a0 == S2_RAW_OP_START) {
        uint32_t mask = req->a1 & 0xffu;
        uint32_t batch = req->a2 ? req->a2 : S2_RAW_BATCH_DEFAULT;
        if (!fm_is_single_ant(mask) || (batch % S2_RAW_BATCH_MIN) != 0u || batch > S2_IQ_RING_I8_LEN / 2u ||
            (req->a3 & ~S2_RAW_START_BIGWRITE) != 0u) {
            send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_ERR_BAD_ARG, NULL, 0u);
            return;
        }
        if (!g_raw_tasks_ok) {
            struct kal_task_attr attr;
            attr.name = "wtfg3_raw"; attr.stack_buf = NULL; attr.stack_size = 0x1000u;
            attr.priority = RAW_PRIO; attr.flags = 0u; attr.entry = raw_task; attr.arg = NULL;
            attr.rsv[0] = attr.rsv[1] = attr.rsv[2] = 0u;
            if (KAL_TASK_CREATE(&g_raw_handle, &attr) != 0 || !g_raw_handle) {
                send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_ERR_TASK, NULL, 0u);
                return;
            }
            g_raw_tasks_ok = 1u;
        }
        g_fm_priv = fm_priv();
        g_fm_dwt = fm_dwt_ensure();
        uint32_t base = get_live_dump_base();
        fm_dma_start(base, mask);
        if (fm_dma_wait(base) == 0u) {
            fm_dma_stop(base);
            send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_ERR_NO_DMA, NULL, 0u);
            return;
        }
        VTASK_DELAY(2);
        /* one-time word choice (512 reads at START, never per sample) */
        uint32_t wr_off = (REG32(base + 0x5cu) - S2_IQ_DUMP_DST) & ~7u;
        uint32_t ac0 = fm_word_ac(wr_off, 0u), ac1 = fm_word_ac(wr_off, 1u);
        g_raw_word = (ac1 > ac0) ? 1u : 0u;
        g_raw_base = base;
        g_raw_batch = batch;
        g_raw_big = (req->a3 & S2_RAW_START_BIGWRITE) ? 1u : 0u;
        g_raw_dev = dev;
        g_raw_session = (XTASK_GET_TICK() << 8) ^ (++g_raw_session_ctr) ^ 0x52000000u;
        if (g_raw_session == 0u) g_raw_session = 1u;
        g_raw_stop_req = 0u; g_raw_tx_fail = 0u; g_raw_keepalives = 0u; g_raw_cmd_ignored = 0u;
        res[0] = g_raw_session; res[1] = S2_RAW_INST_BYTES; res[2] = S2_RAW_RATE_HZ; res[3] = g_raw_word;
        res[4] = mask; res[5] = ac0; res[6] = ac1; res[7] = batch;
        send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_OK, res, (uint32_t)sizeof(res_v));
        /* reply fully written before any record: then IN belongs to the raw task */
        g_raw_lease_tick = XTASK_GET_TICK();
        g_raw_state = RAW_ST_RUN;
        fm_dmb();
        g_raw_go = 1u;
        return;
    }
    if (req->a0 == S2_RAW_OP_STOP && g_raw_session != 0u && req->a1 == g_raw_session) {
        uint32_t sid = g_raw_session;                   /* idempotent ACK for the last session */
        send_rsp(dev, S2_CMD_IQ_RAW_CONT, S2_RAW_OK, &sid, 4u);
        return;
    }
    send_rsp(dev, S2_CMD_IQ_RAW_CONT,
             (req->a0 == S2_RAW_OP_STOP || req->a0 == S2_RAW_OP_KEEPALIVE) ? S2_RAW_ERR_NO_SESSION : S2_RAW_ERR_BAD_OP,
             NULL, 0u);
}

/* Command-task entry, called BEFORE fm_dispatch: returns 1 when consumed here.
 * While a RAW session runs every request is consumed without a reply (only flags);
 * while an FM-S8 session runs RAW requests are left to fm_dispatch (which ignores them). */
static int raw_dispatch(void *dev, const struct wtfg3_req *req)
{
    if (g_raw_state != RAW_ST_IDLE) {
        if (req->cmd == S2_CMD_IQ_RAW_CONT && req->a1 == g_raw_session) {
            if (req->a0 == S2_RAW_OP_STOP)      { g_raw_stop_req = 1u; return 1; }
            if (req->a0 == S2_RAW_OP_KEEPALIVE) { g_raw_lease_tick = XTASK_GET_TICK(); g_raw_keepalives = g_raw_keepalives + 1u; return 1; }
        }
        g_raw_cmd_ignored = g_raw_cmd_ignored + 1u;
        return 1;
    }
    if (req->cmd == S2_CMD_IQ_RAW_CONT && g_fm_state == FM_ST_IDLE) {
        raw_cmd_idle(dev, req);
        return 1;
    }
    return 0;
}

#endif /* WTFG3_S2_AP_HOOK_RAW_H */
