/*
 * s2_ap_hook_fm.h — G3-only FM-S8 continuous streaming for the Sparrow2 AP hook.
 *
 * SPDX-License-Identifier: MIT
 *
 * Included by s2_ap_hook.c ONLY under TARGET_G3_1400 (the N3 hook never sees it), and
 * by test_s2_ap_hook_fm.c, which runs this exact code on the host with pthreads, a
 * simulated RXDFE DMA ring and a fake USB device (FM_HOST_TEST provides the M7
 * primitives: privilege, IRQ mask, DWT cycles, CCR, MPU snapshot).
 *
 * The includer must provide: <stdint.h>, REG32(), VTASK_DELAY(), XTASK_GET_TICK(),
 * KAL_TASK_CREATE(), struct kal_task_attr, struct wtfg3_req, L1C_RXDFE_DUMP_CTL,
 * S2_IQ_DUMP_DST, S2_IQ_RING_I8_LEN, usb_send_all(), send_rsp().
 * get_live_dump_base() may be defined after this header.
 *
 * Contract v2 (docs/temas/FM_S8_M7_RATE.md): CAPS version 2 with feature bits, STAT
 * records of 128 B (v1 + lap-safe DMA rate, cycle breakdown, memory attributes), DIAG
 * op (DMA-rate probe + read/discriminator micro-benchmarks), fast kernel (LDM gather +
 * DSP discriminator), 7.68 MS/s output mode, reference kernel selectable for A/B.
 */

#ifndef WTFG3_S2_AP_HOOK_FM_H
#define WTFG3_S2_AP_HOOK_FM_H

/* Barriers and SHARERAM ring addressing (host tests override these). */
#ifndef FM_DMB
#define FM_DMB()          __asm__ volatile("dmb sy" ::: "memory")
#endif
#ifndef FM_DSB
#define FM_DSB()          __asm__ volatile("dsb sy\n\t" ::: "memory")
#endif
#ifndef FM_DSB_ISB
#define FM_DSB_ISB()      __asm__ volatile("dsb sy\n\tisb sy\n\t" ::: "memory")
#endif
#ifndef FM_ISB_DSB
#define FM_ISB_DSB()      __asm__ volatile("isb sy\n\tdsb sy\n\t" ::: "memory")
#endif
#ifndef FM_RING_ADDR
#define FM_RING_ADDR(off) ((uintptr_t)(S2_IQ_DUMP_DST + (off)))
#endif
#ifndef FM_HOST_BLOCK_HOOK
#define FM_HOST_BLOCK_HOOK()  do { } while (0)
#endif

static uint32_t get_live_dump_base(void);
/* =====================================================================================
 * G3-only continuous FM-S8 streaming (CMD_IQ_FIELD_FM = 15), phase 2.
 * docs/temas/ANALOG_FASE2_FM_STREAMING.md. Never compiled for N3.
 *
 *   command task (wtfg3_sdr_task) : CAPS/START/DIAG reply while idle; while a session runs
 *                                  it only sets flags (STOP, KEEPALIVE), never writes IN.
 *   producer task (fm_prod)      : RXDFE DMA ring -> discriminator -> FMS8 records in
 *                                  FM_SLOTS slots (SPSC); STAT ~1/s; END on stop/lease/
 *                                  USB failure/DMA stall. Skips are counted, never filled.
 *   TX task (fm_tx)              : the single IN writer during a session; coalesces full
 *                                  contiguous slots up to 64 KiB; sends the STOP ACK
 *                                  after END, then returns the hook to idle.
 * Tasks are created on the first START and stay parked (FreeRTOS tasks must not return).
 * ===================================================================================== */
#include "s2_fm_s8.h"

#define FM_SLOTS        16u
#define FM_SLOT_BYTES   (S2_FMS8_HDR_BYTES + S2_FM_PAYLOAD_MAX)   /* 8224 */
#define FM_BLOCK_INST   S2_FM_PAYLOAD_MAX                         /* instants per block */
/* instants per record: a full 8192-sample slot at either rate (7.68 MS/s takes two
 * blocks), so the TX task can keep coalescing full slots into 64 KiB writes */
#define FM_REC_INST()   (g_fm_half ? 2u * FM_BLOCK_INST : FM_BLOCK_INST)
#define FM_MAX_BLOCKS   16u                                       /* per pass (~8.5 ms) */
#define FM_GATHER       256u      /* instants per gather chunk (1 KiB on the producer stack) */
#define FM_LAP_RISK_TICKS 6u      /* a poll gap this long could hide a lap (ring = 10.67 ms) */
#define FM_PRIO_PROD    0x1au
#define FM_PRIO_TX      0x1bu
#define FM_ST_IDLE      0u
#define FM_ST_RUN       1u
#define FM_ST_DRAIN     2u

#if (S2_IQ_RING_I8_LEN % (2u * S2_FM_PAYLOAD_MAX * 8u)) != 0
#error "FM-S8 v2 needs a DMA ring made of whole 16384-instant records"
#endif

static uint8_t  g_fm_slot[FM_SLOTS][FM_SLOT_BYTES] __attribute__((aligned(32)));
static uint32_t g_fm_slot_len[FM_SLOTS];
static volatile uint32_t g_fm_wr;          /* producer: slots published */
static volatile uint32_t g_fm_rd;          /* TX: slots sent */
static volatile uint32_t g_fm_state;
static volatile uint32_t g_fm_go;
static volatile uint32_t g_fm_stop_req;
static volatile uint32_t g_fm_lease_tick;
static volatile uint32_t g_fm_keepalives;
static volatile uint32_t g_fm_cmd_ignored;
static volatile uint32_t g_fm_tx_fail;
static volatile uint32_t g_fm_ack_stop;
static volatile uint32_t g_fm_tx_records;
static volatile uint32_t g_fm_tx_cyc;      /* TX task: cycles inside usb_send_all (cumulative) */
static volatile uint32_t g_fm_tx_bytes;    /* TX task: bytes written (cumulative) */
static uint32_t g_fm_session;
static uint32_t g_fm_session_ctr;
static uint32_t g_fm_word;
static uint32_t g_fm_dc_track;
static uint32_t g_fm_base;
static uint32_t g_fm_kernel;               /* S2_FM_KERNEL_FAST / _REF / _LUT6 */
static uint32_t g_fm_half;                 /* 1 = 7.68 MS/s output */
static uint32_t g_fm_out_rate;
static uint32_t g_fm_priv;                 /* tasks privileged: PPB (DWT/SCB/MPU) reachable */
static uint32_t g_fm_dwt;                  /* DWT CYCCNT running */
static uint32_t g_fm_mpu_rbar[16], g_fm_mpu_rasr[16], g_fm_mpu_n;
static uint32_t g_fm_bench_in[FM_GATHER] __attribute__((aligned(32)));  /* DIAG: HOOK_RAM kernel input */
static void    *g_fm_dev;
static void    *g_fm_prod_handle;
static void    *g_fm_tx_handle;
static uint32_t g_fm_tasks_ok;

/* ------------------------------------------------------------------ M7 primitives */
#ifndef FM_HOST_TEST
#define FM_PPB_DEMCR     0xe000edfcu
#define FM_PPB_DWT_CTRL  0xe0001000u
#define FM_PPB_DWT_CYC   0xe0001004u
#define FM_PPB_DWT_LAR   0xe0001fb0u
#define FM_PPB_CCR       0xe000ed14u
#define FM_PPB_MPU_TYPE  0xe000ed90u
#define FM_PPB_MPU_RNR   0xe000ed98u
#define FM_PPB_MPU_RBAR  0xe000ed9cu
#define FM_PPB_MPU_RASR  0xe000eda0u
#define FM_PPB_DCIMVAC   0xe000ef5cu

/* Privileged thread (CONTROL.nPRIV = 0) or handler mode: PPB accesses do not fault. */
static uint32_t fm_priv(void)
{
    uint32_t c, ipsr;
    __asm__ volatile("mrs %0, control" : "=r"(c));
    __asm__ volatile("mrs %0, ipsr" : "=r"(ipsr));
    return (ipsr != 0u || (c & 1u) == 0u) ? 1u : 0u;
}
static inline uint32_t fm_irq_save(void)
{
    uint32_t p;
    __asm__ volatile("mrs %0, primask\n\tcpsid i" : "=r"(p) :: "memory");
    return p;
}
static inline void fm_irq_restore(uint32_t p) { __asm__ volatile("msr primask, %0" :: "r"(p) : "memory"); }
static inline uint32_t fm_cyc(void) { return REG32(FM_PPB_DWT_CYC); }
static inline uint32_t fm_sp(void) { uint32_t s; __asm__ volatile("mov %0, sp" : "=r"(s)); return s; }
static uint32_t fm_ccr(void) { return g_fm_priv ? REG32(FM_PPB_CCR) : 0u; }

/* CAPS (read-only): CYCCNT implemented? Does not enable anything. */
static uint32_t fm_dwt_present(void)
{
    return (g_fm_priv && (REG32(FM_PPB_DWT_CTRL) & (1u << 25)) == 0u) ? 1u : 0u;
}

/* START/DIAG: enable the cycle counter (TRCENA + CYCCNTENA) and check it counts.
 * Debug-unit configuration only; nothing else depends on it. Fail-closed: 0. */
static uint32_t fm_dwt_ensure(void)
{
    if (!g_fm_priv) return 0u;
    REG32(FM_PPB_DEMCR) = REG32(FM_PPB_DEMCR) | (1u << 24);
    REG32(FM_PPB_DWT_LAR) = 0xc5acce55u;
    if (REG32(FM_PPB_DWT_CTRL) & (1u << 25)) return 0u;          /* NOCYCCNT */
    REG32(FM_PPB_DWT_CTRL) = REG32(FM_PPB_DWT_CTRL) | 1u;
    uint32_t a = REG32(FM_PPB_DWT_CYC);
    for (volatile uint32_t k = 0; k < 64u; k++) { }
    return (REG32(FM_PPB_DWT_CYC) != a) ? 1u : 0u;
}

/* Copy of the MPU regions (read with IRQs masked, RNR restored). */
static void fm_mpu_snapshot(void)
{
    if (!g_fm_priv) { g_fm_mpu_n = 0u; return; }
    uint32_t n = (REG32(FM_PPB_MPU_TYPE) >> 8) & 0xffu;
    if (n > 16u) n = 16u;
    uint32_t pm = fm_irq_save();
    uint32_t prev = REG32(FM_PPB_MPU_RNR);
    for (uint32_t r = 0; r < n; r++) {
        REG32(FM_PPB_MPU_RNR) = r;
        g_fm_mpu_rbar[r] = REG32(FM_PPB_MPU_RBAR);
        g_fm_mpu_rasr[r] = REG32(FM_PPB_MPU_RASR);
    }
    REG32(FM_PPB_MPU_RNR) = prev;
    fm_irq_restore(pm);
    g_fm_mpu_n = n;
}

#endif /* !FM_HOST_TEST */

#define FM_CYC()  (g_fm_dwt ? fm_cyc() : 0u)

/* MPU RASR that governs `addr` (highest enabled region, honouring subregions), 0 if
 * unknown (no snapshot) or uncovered. */
static uint32_t fm_mpu_attr(uint32_t addr)
{
    for (uint32_t r = g_fm_mpu_n; r-- > 0u; ) {
        uint32_t rasr = g_fm_mpu_rasr[r];
        if ((rasr & 1u) == 0u) continue;
        uint32_t lg = ((rasr >> 1) & 0x1fu) + 1u;
        if (lg < 5u) continue;
        uint32_t off;
        if (lg >= 32u) {
            off = addr;
        } else {
            uint32_t size = 1u << lg;
            uint32_t base = g_fm_mpu_rbar[r] & ~(size - 1u);
            off = addr - base;
            if (off >= size) continue;
        }
        if (lg >= 8u && lg < 32u && ((rasr >> (8u + ((off >> (lg - 3u)) & 7u))) & 1u)) continue;
        return rasr;
    }
    return 0u;
}

/* num * scale / den without 64-bit division (no libgcc on the M7). */
static uint32_t fm_div_scale(uint32_t num, uint32_t den, uint32_t scale)
{
    while (den > 0x00400000u) { den >>= 1; num >>= 1; }   /* keep (num % den) * scale < 2^32 */
    if (den == 0u) return 0u;
    return (num / den) * scale + ((num % den) * scale) / den;
}

static uint32_t fm_features(void)
{
    uint32_t f = S2_FM_FEAT_STAT2 | S2_FM_FEAT_DIAG | S2_FM_FEAT_RATE_HALF | S2_FM_FEAT_KERNEL_SEL |
                 S2_FM_FEAT_LUT6;
    if (g_fm_priv) f |= S2_FM_FEAT_PRIV;
    if (g_fm_dwt || fm_dwt_present()) f |= S2_FM_FEAT_DWT;
    if (fm_ccr() & (1u << 16)) f |= S2_FM_FEAT_DCACHE;
    return f;
}

static inline void fm_dmb(void) { FM_DMB(); }

static void fm_dma_stop(uint32_t base)
{
    REG32(L1C_RXDFE_DUMP_CTL + 0x00u) = 0u;
    REG32(base + 0x38u) = 1u;
    FM_DSB_ISB();
}

/* Same ring programming as run_iq_stream_i8 (continuous wrap at S2_IQ_DUMP_DST). */
static void fm_dma_start(uint32_t base, uint32_t ant_mask)
{
    REG32(L1C_RXDFE_DUMP_CTL + 0x00u) = 0u;
    REG32(base + 0x38u) = 1u;
    FM_DSB_ISB();
    REG32(base + 0x38u) = 0u;
    REG32(base + 0x20u) = 0x55aau;
    REG32(base + 0x24u) = 0x00103100u;
    REG32(base + 0x28u) = S2_IQ_RING_I8_LEN;
    REG32(base + 0x2cu) = S2_IQ_DUMP_DST;
    (void)REG32(base + 0x5cu);
    REG32(base + 0x5cu) = 0u;
    REG32(base + 0x30u) = 1u;
    FM_ISB_DSB();
    REG32(base + 0x30u) = 0u;
    REG32(L1C_RXDFE_DUMP_CTL + 0x04u) = 0u;
    REG32(L1C_RXDFE_DUMP_CTL + 0x08u) = 0xffffu;
    REG32(L1C_RXDFE_DUMP_CTL + 0x0cu) = 0u;
    REG32(L1C_RXDFE_DUMP_CTL + 0x10u) = 0u;
    REG32(L1C_RXDFE_DUMP_CTL + 0x14u) = 0u;
    REG32(L1C_RXDFE_DUMP_CTL + 0x20u) = 0u;
    FM_DSB();
    REG32(L1C_RXDFE_DUMP_CTL + 0x00u) = 1u | (1u << 8) | ((ant_mask & 0xffu) << 16);
}

/* Wait (<= 100 ticks) until the DMA write pointer is inside the ring. */
static uint32_t fm_dma_wait(uint32_t base)
{
    uint32_t wr = 0u;
    for (uint32_t w = 0; w < 100u; w++) {
        wr = REG32(base + 0x5cu);
        if (wr >= S2_IQ_DUMP_DST + 4096u && wr < S2_IQ_DUMP_DST + S2_IQ_RING_I8_LEN) break;
        VTASK_DELAY(1);
    }
    return (wr >= S2_IQ_DUMP_DST && wr < S2_IQ_DUMP_DST + S2_IQ_RING_I8_LEN) ? wr : 0u;
}

/* Mean |AC| of word w over 256 instants ending just behind the DMA write offset. */
static uint32_t fm_word_ac(uint32_t wr_off, uint32_t w)
{
    const uint32_t ring_len = S2_IQ_RING_I8_LEN;
    uint32_t start = (wr_off + ring_len - 256u * 8u - 64u) % ring_len;
    int32_t si = 0, sq = 0;
    for (uint32_t k = 0; k < 256u; k++) {
        uint32_t x = *(const volatile uint32_t *)FM_RING_ADDR(((start + k * 8u) % ring_len) + w * 4u);
        si += (int16_t)(x & 0xffffu);
        sq += (int16_t)(x >> 16);
    }
    int32_t mi = si / 256, mq = sq / 256;
    uint32_t acc = 0u;
    for (uint32_t k = 0; k < 256u; k++) {
        uint32_t x = *(const volatile uint32_t *)FM_RING_ADDR(((start + k * 8u) % ring_len) + w * 4u);
        int32_t di = (int16_t)(x & 0xffffu) - mi;
        int32_t dq = (int16_t)(x >> 16) - mq;
        acc += (uint32_t)(di < 0 ? -di : di) + (uint32_t)(dq < 0 ? -dq : dq);
    }
    return acc / 256u;
}

static int fm_slot_acquire(uint32_t wait_ms)
{
    for (;;) {
        if (g_fm_wr - g_fm_rd < FM_SLOTS) return (int)(g_fm_wr % FM_SLOTS);
        if (wait_ms == 0u || g_fm_tx_fail) return -1;
        VTASK_DELAY(1);
        wait_ms--;
    }
}

static void fm_slot_publish(int slot, uint32_t len)
{
    g_fm_slot_len[slot] = len;
    fm_dmb();
    g_fm_wr = g_fm_wr + 1u;
}

static void fm_put_hdr(uint8_t *dst, uint8_t flags, uint32_t seq, uint64_t first, uint32_t count)
{
    s2_fms8_hdr_t *h = (s2_fms8_hdr_t *)(void *)dst;
    h->magic        = S2_FMS8_MAGIC;
    h->header_bytes = (uint16_t)S2_FMS8_HDR_BYTES;
    h->version      = (uint8_t)S2_FMS8_VERSION;
    h->flags        = flags;
    h->session_id   = g_fm_session;
    h->seq          = seq;
    h->first_sample = first;
    h->count        = count;
    h->sample_rate  = g_fm_out_rate;
}

/* ------------------------------------------------------------------ kernels */
static uint32_t __attribute__((noinline, optimize("O2")))
fm_kernel_fast(s2_fm_s8_state_t *st, const uint32_t *g, uint32_t n, int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_fast(st, g, n, out, si, sq);
}

static uint32_t __attribute__((noinline, optimize("O2")))
fm_kernel_half(s2_fm_s8_state_t *st, const uint32_t *g, uint32_t n, int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_fast_half(st, g, n, out, si, sq);
}

static uint32_t __attribute__((noinline, optimize("O2")))
fm_kernel_lut6(s2_fm_s8_state_t *st, const uint32_t *g, uint32_t n, int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_lut6(st, g, n, out, si, sq);
}

static uint32_t __attribute__((noinline, optimize("O2")))
fm_kernel_lut6_half(s2_fm_s8_state_t *st, const uint32_t *g, uint32_t n, int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_lut6_half(st, g, n, out, si, sq);
}

typedef uint32_t (*fm_kernel_fn)(s2_fm_s8_state_t *, const uint32_t *, uint32_t, int8_t *, int32_t *, int32_t *);

static fm_kernel_fn fm_pick_kernel(uint32_t kernel, uint32_t half)
{
    if (kernel == S2_FM_KERNEL_LUT6) return half ? fm_kernel_lut6_half : fm_kernel_lut6;
    return half ? fm_kernel_half : fm_kernel_fast;
}

static inline uint32_t fm_ring_word(uint32_t off)
{
    return *(const volatile uint32_t *)FM_RING_ADDR((off % S2_IQ_RING_I8_LEN) + g_fm_word * 4u);
}

/* One record (FM_REC_INST() instants) at rd_off (record-aligned, so it never wraps)
 * into out (32-bit aligned). After a discontinuity `prev` is seeded from the instant(s) just before the
 * block, which the DMA already wrote, so every block yields a full record and no
 * sample is fabricated. Returns the number of output samples. */
static uint32_t fm_block(s2_fm_s8_state_t *st, uint32_t rd_off, int8_t *out,
                         uint32_t *rd_cyc, uint32_t *dm_cyc)
{
    const uint32_t ring_len = S2_IQ_RING_I8_LEN;
    if (!st->have_prev) {
        if (g_fm_half) s2_fm_s8_seed(st, s2_fm_shadd16(fm_ring_word(rd_off + ring_len - 16u),
                                                       fm_ring_word(rd_off + ring_len - 8u)));
        else           s2_fm_s8_seed(st, fm_ring_word(rd_off + ring_len - 8u));
    }
    if (g_fm_kernel == S2_FM_KERNEL_REF) {
        /* reference: one uncached LDR per instant interleaved with the math (v1 path) */
        uint32_t c0 = FM_CYC();
        __asm__ volatile("" ::: "memory");
        uint32_t n = s2_fm_s8_demod(st, (const uint32_t *)FM_RING_ADDR(rd_off + g_fm_word * 4u), 2u,
                                    FM_BLOCK_INST, out);
        *dm_cyc += FM_CYC() - c0;
        FM_HOST_BLOCK_HOOK();
        return n;
    }
    uint32_t g[FM_GATHER] __attribute__((aligned(32)));
    int32_t si = 0, sq = 0;
    uint32_t o = 0u;
    const fm_kernel_fn kern = fm_pick_kernel(g_fm_kernel, g_fm_half);
    const uint32_t rec = FM_REC_INST();
    for (uint32_t k = 0; k < rec; k += FM_GATHER) {
        uint32_t c0 = FM_CYC();
        __asm__ volatile("" ::: "memory");
        s2_fm_gather(g, (const uint32_t *)FM_RING_ADDR(rd_off + k * 8u), FM_GATHER, g_fm_word);
        uint32_t c1 = FM_CYC();
        o += kern(st, g, FM_GATHER, out + o, &si, &sq);
        *rd_cyc += c1 - c0;
        *dm_cyc += FM_CYC() - c1;
    }
    s2_fm_s8_dc_update(st, si, sq, g_fm_half ? rec / 2u : rec);
    FM_HOST_BLOCK_HOOK();
    return o;
}

/* ------------------------------------------------------------------ DMA tracking */
typedef struct {
    uint32_t wr_off;           /* last write offset seen */
    uint64_t dma_idx;          /* writer instant index (lap-safe while polls are frequent) */
    uint32_t poll_t, poll_c;   /* tick / cycle of the last poll */
    uint32_t gap_max;          /* longest poll gap in the window (cycles, or ticks w/o DWT) */
    uint32_t lap_risk;         /* polls with a gap >= FM_LAP_RISK_TICKS (cumulative) */
    uint32_t lapsafe;          /* no lap risk in the current window */
} fm_track_t;

/* Read the DMA write pointer and add its advance. Called after every block, so the
 * gap between polls is one block (~0.5-2 ms) << one ring lap (10.67 ms): unlike the v1
 * "inst + avail" estimate, whole laps cannot disappear. Returns 1 moved, 0 still,
 * -1 pointer outside the ring. */
static int fm_poll(uint32_t base, fm_track_t *t)
{
    const uint32_t ring_len = S2_IQ_RING_I8_LEN;
    uint32_t wr = REG32(base + 0x5cu);
    uint32_t now_t = XTASK_GET_TICK(), now_c = FM_CYC();
    uint32_t gap_t = now_t - t->poll_t;
    uint32_t gap = g_fm_dwt ? (now_c - t->poll_c) : gap_t;
    t->poll_t = now_t;
    t->poll_c = now_c;
    if (gap > t->gap_max) t->gap_max = gap;
    if (gap_t >= FM_LAP_RISK_TICKS) { t->lap_risk++; t->lapsafe = 0u; }
    if (wr < S2_IQ_DUMP_DST || wr >= S2_IQ_DUMP_DST + ring_len) return -1;
    uint32_t off = (wr - S2_IQ_DUMP_DST) & ~7u;
    uint32_t adv = ((off + ring_len - t->wr_off) % ring_len) / 8u;
    t->wr_off = off;
    t->dma_idx += adv;
    return adv != 0u;
}

/* ------------------------------------------------------------------ producer */
typedef struct {
    uint32_t last_stat, c_win0, tx_c0, tx_b0;
    uint64_t dma0;
    uint32_t busy_ticks, busy_cyc;
    uint32_t blocks, rd_cyc, dm_cyc, blk_max;
} fm_win_t;

static void fm_win_reset(fm_win_t *w, uint32_t now, const fm_track_t *tr)
{
    w->last_stat = now;
    w->c_win0 = FM_CYC();
    w->tx_c0 = g_fm_tx_cyc;
    w->tx_b0 = g_fm_tx_bytes;
    w->dma0 = tr->dma_idx;
    w->busy_ticks = w->busy_cyc = 0u;
    w->blocks = w->rd_cyc = w->dm_cyc = w->blk_max = 0u;
}

/* STAT v2 record: the 64-B v1 payload followed by the 64-B extension. */
/* The window fields (rate, busy, cycle breakdown) are only recomputed over a full
 * window (>= 1000 ticks); the STAT just before END keeps the last full-window values
 * and refreshes the cumulative counters, so a short tail never looks like a bad rate. */
static int fm_emit_stat(s2_fms8_stat_t *stat, s2_fms8_stat2_t *x, fm_track_t *tr, fm_win_t *w,
                        const s2_fm_s8_state_t *st, uint32_t now, uint32_t t0, uint32_t *seq,
                        uint64_t first, uint32_t wait_ms)
{
    int slot = fm_slot_acquire(wait_ms);
    if (slot < 0) return -1;
    uint32_t dt = now - w->last_stat;
    stat->tick_ms       = now;
    stat->elapsed_ms    = now - t0;
    if (dt >= 1000u) {
        uint32_t cyc = FM_CYC() - w->c_win0;
        uint32_t dma = (uint32_t)(tr->dma_idx - w->dma0);
        stat->rate_meas_hz  = fm_div_scale(dma, dt, 1000u);      /* lap-safe DMA rate */
        stat->busy_permille = (g_fm_dwt && cyc) ? fm_div_scale(w->busy_cyc, cyc, 1000u)
                                                : fm_div_scale(w->busy_ticks, dt, 1000u);
        x->flags = (g_fm_dwt ? S2_FM_ST2_DWT : 0u) | (tr->lapsafe ? S2_FM_ST2_LAPSAFE : 0u) |
                   (g_fm_kernel != S2_FM_KERNEL_REF ? S2_FM_ST2_FAST : 0u) |
                   (g_fm_kernel == S2_FM_KERNEL_LUT6 ? S2_FM_ST2_LUT6 : 0u) | (g_fm_half ? S2_FM_ST2_HALF : 0u);
        x->ticks_win    = dt;
        x->cyc_win      = cyc;
        x->dma_inst_win = dma;
        x->poll_gap_max = tr->gap_max;
        x->blocks_win   = w->blocks;
        x->rd_cyc_win   = w->rd_cyc;
        x->dm_cyc_win   = w->dm_cyc;
        x->blk_cyc_max  = w->blk_max;
        x->tx_cyc_win   = g_fm_tx_cyc - w->tx_c0;
        x->tx_bytes_win = g_fm_tx_bytes - w->tx_b0;
    }
    x->lap_risk         = tr->lap_risk;
    stat->tx_records    = g_fm_tx_records;
    stat->keepalives    = g_fm_keepalives;
    stat->dc_i          = st->dc_i;
    stat->dc_q          = st->dc_q;
    stat->word_sel      = g_fm_word;
    stat->cmd_ignored   = g_fm_cmd_ignored;
    fm_put_hdr(g_fm_slot[slot], (uint8_t)S2_FMS8_F_STAT, (*seq)++, first, S2_FM_STAT_V2_BYTES);
    const uint8_t *sp = (const uint8_t *)stat;
    for (uint32_t k = 0; k < sizeof(*stat); k++) g_fm_slot[slot][S2_FMS8_HDR_BYTES + k] = sp[k];
    sp = (const uint8_t *)x;
    for (uint32_t k = 0; k < sizeof(*x); k++) g_fm_slot[slot][S2_FMS8_HDR_BYTES + sizeof(*stat) + k] = sp[k];
    fm_slot_publish(slot, S2_FMS8_HDR_BYTES + S2_FM_STAT_V2_BYTES);
    return 0;
}

static void fm_run_session(void)
{
    const uint32_t ring_base = S2_IQ_DUMP_DST;
    const uint32_t ring_len  = S2_IQ_RING_I8_LEN;
    const uint32_t ring_inst = ring_len / 8u;
    const uint32_t rec_inst  = FM_REC_INST();
    const uint32_t blk_bytes = rec_inst * 8u;
    const uint32_t base = g_fm_base;
    const uint32_t osh = g_fm_half ? 1u : 0u;          /* output samples = instants >> osh */
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, (int)g_fm_dc_track);
    s2_fms8_stat_t stat;
    s2_fms8_stat2_t x;
    for (uint32_t k = 0; k < sizeof(stat); k++) ((volatile uint8_t *)&stat)[k] = 0u;
    for (uint32_t k = 0; k < sizeof(x); k++) ((volatile uint8_t *)&x)[k] = 0u;
    x.ccr        = fm_ccr();
    x.slot_attr  = fm_mpu_attr((uint32_t)(uintptr_t)g_fm_slot);
    x.stack_addr = fm_sp();
    x.stack_attr = fm_mpu_attr(x.stack_addr);

    uint32_t t0 = XTASK_GET_TICK();
    fm_track_t tr;
    uint32_t wr0 = REG32(base + 0x5cu);
    tr.wr_off = (wr0 - ring_base) & ~7u;
    if (tr.wr_off >= ring_len) tr.wr_off = 0u;
    tr.dma_idx = ring_inst;               /* origin: the reader may start up to 1 block ahead */
    tr.poll_t = t0;
    tr.poll_c = FM_CYC();
    tr.gap_max = 0u;
    tr.lap_risk = 0u;
    tr.lapsafe = 1u;
    /* start on the next block boundary at or after the writer */
    uint32_t rd_off = tr.wr_off;
    if (rd_off % blk_bytes) rd_off = (rd_off - rd_off % blk_bytes + blk_bytes) % ring_len;
    uint64_t rd_idx = tr.dma_idx + ((rd_off + ring_len - tr.wr_off) % ring_len) / 8u;
    const uint64_t idx0 = rd_idx;         /* first_sample origin */

    uint32_t seq = 0u;
    uint8_t  pend = (uint8_t)S2_FMS8_F_START;
    uint32_t last_prog = t0;
    uint32_t reason = 0u;
    fm_win_t w;
    fm_win_reset(&w, t0, &tr);

    for (;;) {
        uint32_t now = XTASK_GET_TICK();
        if (g_fm_stop_req)                              { reason = S2_FMS8_END_STOP;  break; }
        if ((now - g_fm_lease_tick) > S2_FM_LEASE_MS)   { reason = S2_FMS8_END_LEASE; break; }
        if (g_fm_tx_fail)                               { reason = S2_FMS8_END_USB;   break; }

        int pr = fm_poll(base, &tr);
        if (pr > 0) last_prog = now;
        else if ((now - last_prog) > 500u)              { reason = S2_FMS8_END_DMA;   break; }
        if (pr < 0) { VTASK_DELAY(1); continue; }

        uint32_t tb = XTASK_GET_TICK();
        uint32_t cb = FM_CYC();
        uint32_t blocks = 0u;
        while (blocks < FM_MAX_BLOCKS) {
            uint64_t behind = (tr.dma_idx > rd_idx) ? tr.dma_idx - rd_idx : 0u;
            if (behind > (ring_inst * 3u) / 4u) {
                /* fell behind the DMA: jump to ~1/4 ring behind the writer, on a block
                 * boundary; the skip is exact (multiple of 8192) and counted */
                uint32_t skip = (uint32_t)(behind - ring_inst / 4u);
                uint32_t new_off = (rd_off + skip * 8u) % ring_len;
                uint32_t up = (blk_bytes - new_off % blk_bytes) % blk_bytes;
                rd_off = (new_off + up) % ring_len;
                skip += up / 8u;
                rd_idx += skip;
                stat.gap_samples += skip >> osh;
                stat.dma_overruns++;
                s2_fm_s8_discontinuity(&st);
                pend |= (uint8_t)S2_FMS8_F_GAP;
                continue;
            }
            if (behind < rec_inst) break;
            uint32_t c0 = FM_CYC();
            int slot = fm_slot_acquire(0u);
            if (slot < 0) {
                /* TX behind: drop one whole block, mark the gap */
                stat.tx_overruns++;
                stat.gap_samples += rec_inst >> osh;
                s2_fm_s8_discontinuity(&st);
                pend |= (uint8_t)S2_FMS8_F_GAP;
            } else {
                int8_t *out = (int8_t *)(void *)(g_fm_slot[slot] + S2_FMS8_HDR_BYTES);
                uint32_t cnt = fm_block(&st, rd_off, out, &w.rd_cyc, &w.dm_cyc);
                fm_put_hdr(g_fm_slot[slot], pend, seq++, (rd_idx - idx0) >> osh, cnt);
                pend = 0u;
                fm_slot_publish(slot, S2_FMS8_HDR_BYTES + cnt);
                stat.samples_out += cnt;
                w.blocks++;
            }
            uint32_t c1 = FM_CYC();
            if (c1 - c0 > w.blk_max) w.blk_max = c1 - c0;
            rd_off = (rd_off + blk_bytes) % ring_len;
            rd_idx += rec_inst;
            blocks++;
            (void)fm_poll(base, &tr);       /* lap-safe tracking between blocks */
        }
        w.busy_ticks += XTASK_GET_TICK() - tb;
        w.busy_cyc += FM_CYC() - cb;

        now = XTASK_GET_TICK();
        if ((now - w.last_stat) >= 1000u) {
            (void)fm_emit_stat(&stat, &x, &tr, &w, &st, now, t0, &seq, (rd_idx - idx0) >> osh, 0u);
            tr.gap_max = 0u;
            tr.lapsafe = 1u;
            fm_win_reset(&w, now, &tr);
        }
        VTASK_DELAY(1);
    }

    fm_dma_stop(base);
    if (!g_fm_tx_fail) {
        uint32_t now = XTASK_GET_TICK();
        (void)fm_emit_stat(&stat, &x, &tr, &w, &st, now, t0, &seq, (rd_idx - idx0) >> osh, 200u);
        int slot = fm_slot_acquire(200u);
        if (slot >= 0) {
            fm_put_hdr(g_fm_slot[slot], (uint8_t)(S2_FMS8_F_END | (reason << S2_FMS8_REASON_SHIFT)),
                       seq++, (rd_idx - idx0) >> osh, 0u);
            fm_slot_publish(slot, S2_FMS8_HDR_BYTES);
        }
    }
    g_fm_ack_stop = (reason == S2_FMS8_END_STOP) ? 1u : 0u;
    fm_dmb();
    g_fm_state = FM_ST_DRAIN;
}

static void fm_prod_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!g_fm_go) { VTASK_DELAY(5); continue; }
        g_fm_go = 0u;
        fm_run_session();
    }
}

static void fm_tx_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t rd = g_fm_rd, wr = g_fm_wr;
        if (rd == wr) {
            if (g_fm_state == FM_ST_DRAIN) {
                if (g_fm_ack_stop && !g_fm_tx_fail) {
                    uint32_t sid = g_fm_session;
                    send_rsp(g_fm_dev, S2_CMD_IQ_FIELD_FM, S2_FM_OK, &sid, 4u);
                }
                g_fm_ack_stop = 0u;
                fm_dmb();
                g_fm_state = FM_ST_IDLE;
            }
            VTASK_DELAY(1);
            continue;
        }
        fm_dmb();
        if (g_fm_tx_fail) { g_fm_rd = wr; continue; }
        uint32_t slot = rd % FM_SLOTS;
        uint32_t len = g_fm_slot_len[slot];
        uint32_t n = 1u;
        /* coalesce: a full slot is immediately followed by the next record in memory */
        while (rd + n != wr && slot + n < FM_SLOTS &&
               g_fm_slot_len[slot + n - 1u] == FM_SLOT_BYTES &&
               len + g_fm_slot_len[slot + n] <= 65536u) {
            len += g_fm_slot_len[slot + n];
            n++;
        }
        uint32_t c0 = FM_CYC();
        int rc = usb_send_all(g_fm_dev, g_fm_slot[slot], len);
        g_fm_tx_cyc = g_fm_tx_cyc + (FM_CYC() - c0);
        if (rc < 0) {
            g_fm_tx_fail = 1u;
            g_fm_rd = wr;
            continue;
        }
        g_fm_tx_bytes = g_fm_tx_bytes + len;
        g_fm_tx_records = g_fm_tx_records + n;
        fm_dmb();
        g_fm_rd = rd + n;
    }
}

static int fm_tasks_ensure(void)
{
    if (g_fm_tasks_ok) return 0;
    struct kal_task_attr attr;
    attr.name = "wtfg3_fm_tx";  attr.stack_buf = NULL; attr.stack_size = 0x1000u;
    attr.priority = FM_PRIO_TX; attr.flags = 0u; attr.entry = fm_tx_task; attr.arg = NULL;
    attr.rsv[0] = attr.rsv[1] = attr.rsv[2] = 0u;
    if (KAL_TASK_CREATE(&g_fm_tx_handle, &attr) != 0 || !g_fm_tx_handle) return -1;
    attr.name = "wtfg3_fm_prod"; attr.priority = FM_PRIO_PROD; attr.entry = fm_prod_task;
    if (KAL_TASK_CREATE(&g_fm_prod_handle, &attr) != 0 || !g_fm_prod_handle) return -1;
    g_fm_tasks_ok = 1u;
    return 0;
}

static int fm_is_single_ant(uint32_t m)
{
    return m == 0x01u || m == 0x02u || m == 0x04u || m == 0x08u;
}

/* ------------------------------------------------------------------ DIAG */
#ifndef FM_HOST_TEST
/* Cached-read bench (opt-in): a temporary write-through MPU region over 256 KiB of the
 * ring, only if the D-cache is on and a region above R12 is free. Lines are invalidated
 * by address (never set/way) before and after; IRQs are masked only around the MPU
 * register writes. Returns cycles x16 per instant (invalidate + read), or NOT_RUN. */
static uint32_t fm_bench_cached(uint32_t word)
{
    if (!g_fm_priv || !g_fm_dwt || (fm_ccr() & (1u << 16)) == 0u) return S2_FM_DIAG_NOT_RUN;
    uint32_t n = 0u;
    for (uint32_t r = g_fm_mpu_n; r-- > 13u; ) {
        if ((g_fm_mpu_rasr[r] & 1u) == 0u) { n = r; break; }
    }
    if (n == 0u) return S2_FM_DIAG_NOT_RUN;
    const uint32_t win = 0x73280000u;                 /* inside 0x73278000..0x733b7fff */
    const uint32_t len = 4096u * 8u;
    uint32_t pm = fm_irq_save();
    uint32_t prev = REG32(FM_PPB_MPU_RNR);
    REG32(FM_PPB_MPU_RNR)  = n;
    REG32(FM_PPB_MPU_RBAR) = win | 0x10u | n;
    REG32(FM_PPB_MPU_RASR) = 0x13020023u;              /* XN, AP=3, TEX0 C1 B0 (WT), 256 KiB */
    REG32(FM_PPB_MPU_RNR)  = prev;
    FM_DSB_ISB();
    fm_irq_restore(pm);
    uint32_t c0 = fm_cyc();
    for (uint32_t a = win; a < win + len; a += 32u) REG32(FM_PPB_DCIMVAC) = a;
    FM_DSB();
    uint32_t acc = 0u;
    for (uint32_t k = 0; k < 4096u; k++) acc += *(const volatile uint32_t *)(uintptr_t)(win + k * 8u + word * 4u);
    uint32_t c1 = fm_cyc();
    pm = fm_irq_save();
    prev = REG32(FM_PPB_MPU_RNR);
    REG32(FM_PPB_MPU_RNR)  = n;
    REG32(FM_PPB_MPU_RASR) = 0u;
    REG32(FM_PPB_MPU_RNR)  = prev;
    FM_DSB_ISB();
    fm_irq_restore(pm);
    for (uint32_t a = win; a < win + len; a += 32u) REG32(FM_PPB_DCIMVAC) = a;
    FM_DSB();
    (void)acc;
    return (c1 - c0) >> 8;                              /* x16 / 4096 */
}
#endif

/* Probes + micro-benchmarks, idle only (~0.45 s). a1 bit0: cached-read bench; a2: single
 * antenna mask for the DMA probe (0 = skip DMA; the read benches then read stale ring
 * data, which is fine for timing). Leaves the DMA stopped. */
static void fm_diag(void *dev, const struct wtfg3_req *req)
{
    volatile uint32_t dv[S2_FM_DIAG_WORDS];
    uint32_t *d = (uint32_t *)dv;
    for (uint32_t k = 0; k < S2_FM_DIAG_WORDS; k++) dv[k] = 0u;
    g_fm_priv = fm_priv();
    g_fm_dwt = fm_dwt_ensure();
    fm_mpu_snapshot();
    d[S2_FMD_VERSION]    = S2_FM_DIAG_VERSION;
    d[S2_FMD_FEATURES]   = fm_features();
    d[S2_FMD_CCR]        = fm_ccr();
    d[S2_FMD_SLOT_ATTR]  = fm_mpu_attr((uint32_t)(uintptr_t)g_fm_slot);
    d[S2_FMD_STACK_ATTR] = fm_mpu_attr(fm_sp());
    d[S2_FMD_RD_CACHED_X16] = S2_FM_DIAG_NOT_RUN;

    /* cycles per tick over 200 ticks, both reads right after a tick wake-up */
    if (g_fm_dwt) {
        VTASK_DELAY(1);
        uint32_t t0 = XTASK_GET_TICK(), c0 = fm_cyc();
        VTASK_DELAY(200);
        uint32_t t1 = XTASK_GET_TICK(), c1 = fm_cyc();
        if (t1 != t0) d[S2_FMD_CYC_PER_TICK] = (c1 - c0) / (t1 - t0);
    }

    uint32_t base = get_live_dump_base();
    uint32_t mask = req->a2 & 0xffu;
    uint32_t word = (mask == 0x02u || mask == 0x08u) ? 1u : 0u;
    if (fm_is_single_ant(mask)) {
        fm_dma_start(base, mask);
        uint32_t wr = fm_dma_wait(base);
        if (wr) {
            const uint32_t ring_len = S2_IQ_RING_I8_LEN;
            uint32_t last = (wr - S2_IQ_DUMP_DST) & ~7u;
            /* (1) 5 ticks of tight polling: longest stretch without pointer movement */
            uint32_t ts = XTASK_GET_TICK(), cm = FM_CYC(), still_max = 0u;
            while (XTASK_GET_TICK() - ts < 5u) {
                uint32_t v = REG32(base + 0x5cu);
                if (v < S2_IQ_DUMP_DST || v >= S2_IQ_DUMP_DST + ring_len) continue;
                uint32_t off = (v - S2_IQ_DUMP_DST) & ~7u;
                if (off != last) {
                    uint32_t c = FM_CYC();
                    if (c - cm > still_max) still_max = c - cm;
                    cm = c;
                    last = off;
                }
            }
            d[S2_FMD_DMA_STILL_MAX] = still_max;
            /* (2) 200 ticks, one poll per tick (<< 10.67 ms ring lap): lap-safe count */
            VTASK_DELAY(1);
            uint32_t t0 = XTASK_GET_TICK(), c0 = FM_CYC(), inst = 0u;
            last = (REG32(base + 0x5cu) - S2_IQ_DUMP_DST) & ~7u;
            while (XTASK_GET_TICK() - t0 < 200u) {
                VTASK_DELAY(1);
                uint32_t v = REG32(base + 0x5cu);
                if (v < S2_IQ_DUMP_DST || v >= S2_IQ_DUMP_DST + ring_len) continue;
                uint32_t off = (v - S2_IQ_DUMP_DST) & ~7u;
                inst += ((off + ring_len - last) % ring_len) / 8u;
                last = off;
            }
            d[S2_FMD_DMA_INST]  = inst;
            d[S2_FMD_DMA_TICKS] = XTASK_GET_TICK() - t0;
            d[S2_FMD_DMA_CYC]   = FM_CYC() - c0;
        }
    }

    if (g_fm_dwt) {
        uint32_t g[FM_GATHER] __attribute__((aligned(32)));
        int8_t out[FM_GATHER] __attribute__((aligned(4)));
        const uint32_t off = 0x00080000u;               /* block-aligned, 32-B aligned */
        uint32_t acc = 0u, c0, c1;
        /* one uncached LDR per instant (v1 pattern), 4096 instants */
        c0 = fm_cyc();
        for (uint32_t k = 0; k < 4096u; k++) acc += *(const volatile uint32_t *)FM_RING_ADDR(off + k * 8u + word * 4u);
        c1 = fm_cyc();
        d[S2_FMD_RD_LDR_X16] = (c1 - c0) >> 8;
        /* LDM 32-B bursts into the stack buffer, 4096 instants */
        c0 = fm_cyc();
        for (uint32_t k = 0; k < 4096u; k += FM_GATHER)
            s2_fm_gather(g, (const uint32_t *)FM_RING_ADDR(off + k * 8u), FM_GATHER, word);
        c1 = fm_cyc();
        d[S2_FMD_RD_LDM_X16] = (c1 - c0) >> 8;
        /* discriminators on cached/fast memory: 16 x 256 samples */
        s2_fm_s8_state_t st;
        s2_fm_s8_reset(&st, 1);
        s2_fm_s8_seed(&st, g[0]);
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)s2_fm_s8_demod(&st, g, 1u, FM_GATHER, out);
        c1 = fm_cyc();
        d[S2_FMD_DM_REF_X16] = (c1 - c0) >> 8;
        int32_t si = 0, sq = 0;
        s2_fm_s8_seed(&st, g[0]);
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)fm_kernel_fast(&st, g, FM_GATHER, out, &si, &sq);
        c1 = fm_cyc();
        d[S2_FMD_DM_FAST_X16] = (c1 - c0) >> 8;
        for (uint32_t k = 0; k < FM_GATHER; k++) g_fm_bench_in[k] = g[k];
        int8_t *ram_out = (int8_t *)(void *)(g_fm_slot[0] + S2_FMS8_HDR_BYTES);
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)fm_kernel_fast(&st, g_fm_bench_in, FM_GATHER, ram_out, &si, &sq);
        c1 = fm_cyc();
        d[S2_FMD_DM_FAST_RAM_X16] = (c1 - c0) >> 8;
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)fm_kernel_lut6(&st, g, FM_GATHER, out, &si, &sq);
        c1 = fm_cyc();
        d[S2_FMD_DM_LUT6_X16] = (c1 - c0) >> 8;
        /* 7.68 MS/s kernels: cycles per INPUT instant (256 in -> 128 out per call) */
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)fm_kernel_half(&st, g, FM_GATHER, out, &si, &sq);
        c1 = fm_cyc();
        d[S2_FMD_DM_FAST_HALF_X16] = (c1 - c0) >> 8;
        c0 = fm_cyc();
        for (uint32_t r = 0; r < 16u; r++) (void)fm_kernel_lut6_half(&st, g, FM_GATHER, out, &si, &sq);
        c1 = fm_cyc();
        d[S2_FMD_DM_LUT6_HALF_X16] = (c1 - c0) >> 8;
        (void)acc;
        if (req->a1 & S2_FM_DIAG_CACHED) d[S2_FMD_RD_CACHED_X16] = fm_bench_cached(word);
    }
    if (fm_is_single_ant(mask)) fm_dma_stop(base);
    send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_OK, d, (uint32_t)sizeof(dv));
}

/* ------------------------------------------------------------------ commands */
/* While a session runs: only flags, never a reply (single IN writer = TX task). */
static void fm_cmd_while_streaming(const struct wtfg3_req *req)
{
    if (req->cmd == S2_CMD_IQ_FIELD_FM && req->a1 == g_fm_session) {
        if (req->a0 == S2_FM_OP_STOP)      { g_fm_stop_req = 1u; return; }
        if (req->a0 == S2_FM_OP_KEEPALIVE) { g_fm_lease_tick = XTASK_GET_TICK(); g_fm_keepalives = g_fm_keepalives + 1u; return; }
    }
    g_fm_cmd_ignored = g_fm_cmd_ignored + 1u;
}

static void fm_cmd_idle(void *dev, const struct wtfg3_req *req)
{
    /* no aggregate zero-init: -nostdlib has no memset and GCC would emit one */
    volatile uint32_t res_v[8];
    uint32_t *res = (uint32_t *)res_v;
    for (uint32_t k = 0; k < 8u; k++) res_v[k] = 0u;
    switch (req->a0) {
    case S2_FM_OP_CAPS:
        g_fm_priv = fm_priv();
        res[0] = S2_FM_CAPS_VERSION2;
        res[1] = 1u << (S2_FM_FMT_S8 - 1u);
        res[2] = S2_FM_RATE_HZ;
        res[3] = S2_FM_PAYLOAD_MAX;
        res[4] = FM_SLOTS;
        res[5] = S2_FM_LEASE_MS;
        res[6] = S2_IQ_RING_I8_LEN;
        res[7] = fm_features();
        send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_OK, res, (uint32_t)sizeof(res_v));
        return;
    case S2_FM_OP_START: {
        uint32_t ref = (req->a3 & S2_FM_START_REF_KERNEL) ? 1u : 0u;
        uint32_t lut = (req->a3 & S2_FM_START_LUT6_KERNEL) ? 1u : 0u;
        uint32_t half = (req->a1 == S2_FM_RATE_HALF_HZ) ? 1u : 0u;
        if ((req->a1 != S2_FM_RATE_HZ && !half) || (half && ref) || (ref && lut) ||
            !fm_is_single_ant(req->a2 & 0xffu)) {
            send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_BAD_ARG, NULL, 0u);
            return;
        }
        if (fm_tasks_ensure() != 0) {
            send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_TASK, NULL, 0u);
            return;
        }
        g_fm_priv = fm_priv();
        g_fm_dwt = fm_dwt_ensure();
        fm_mpu_snapshot();
        uint32_t base = get_live_dump_base();
        fm_dma_start(base, req->a2 & 0xffu);
        if (fm_dma_wait(base) == 0u) {
            fm_dma_stop(base);
            send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_NO_DMA, NULL, 0u);
            return;
        }
        VTASK_DELAY(2);
        uint32_t wr_off = (REG32(base + 0x5cu) - S2_IQ_DUMP_DST) & ~7u;
        uint32_t ac0 = fm_word_ac(wr_off, 0u), ac1 = fm_word_ac(wr_off, 1u);
        g_fm_word      = (ac1 > ac0) ? 1u : 0u;
        g_fm_base      = base;
        g_fm_dc_track  = (req->a3 & S2_FM_START_NO_DC) ? 0u : 1u;
        g_fm_kernel    = ref ? S2_FM_KERNEL_REF : (lut ? S2_FM_KERNEL_LUT6 : S2_FM_KERNEL_FAST);
        g_fm_half      = half;
        g_fm_out_rate  = half ? S2_FM_RATE_HALF_HZ : S2_FM_RATE_HZ;
        g_fm_dev       = dev;
        g_fm_session   = (XTASK_GET_TICK() << 8) ^ (++g_fm_session_ctr) ^ 0x46000000u;
        if (g_fm_session == 0u) g_fm_session = 1u;
        g_fm_wr = 0u; g_fm_rd = 0u;
        g_fm_stop_req = 0u; g_fm_tx_fail = 0u; g_fm_ack_stop = 0u;
        g_fm_keepalives = 0u; g_fm_cmd_ignored = 0u; g_fm_tx_records = 0u;
        res[0] = g_fm_session; res[1] = S2_FM_FMT_S8; res[2] = g_fm_out_rate; res[3] = g_fm_word;
        res[4] = req->a2 & 0xffu; res[5] = ac0; res[6] = ac1; res[7] = S2_IQ_RING_I8_LEN;
        send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_OK, res, (uint32_t)sizeof(res_v));
        /* reply fully written before any record: then hand IN over to the TX task */
        g_fm_lease_tick = XTASK_GET_TICK();
        g_fm_state = FM_ST_RUN;
        fm_dmb();
        g_fm_go = 1u;
        return;
    }
    case S2_FM_OP_STOP:
        if (g_fm_session != 0u && req->a1 == g_fm_session) {
            uint32_t sid = g_fm_session;       /* idempotent ACK for the last session */
            send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_OK, &sid, 4u);
        } else {
            send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_NO_SESSION, NULL, 0u);
        }
        return;
    case S2_FM_OP_KEEPALIVE:
        send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_NO_SESSION, NULL, 0u);
        return;
    case S2_FM_OP_DIAG:
        fm_diag(dev, req);
        return;
    default:
        send_rsp(dev, S2_CMD_IQ_FIELD_FM, S2_FM_ERR_BAD_OP, NULL, 0u);
        return;
    }
}

/* Command-task entry: returns 1 when the request was handled by the FM-S8 code.
 * While a session runs or drains, every request is consumed here without a reply. */
static int fm_dispatch(void *dev, const struct wtfg3_req *req)
{
    if (g_fm_state != FM_ST_IDLE) {
        fm_cmd_while_streaming(req);
        return 1;
    }
    if (req->cmd == S2_CMD_IQ_FIELD_FM) {
        fm_cmd_idle(dev, req);
        return 1;
    }
    return 0;
}

#endif /* WTFG3_S2_AP_HOOK_FM_H */
