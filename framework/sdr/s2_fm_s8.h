/*
 * s2_fm_s8.h — FM-S8 streaming contract + integer FM discriminator (header-only).
 *
 * SPDX-License-Identifier: MIT
 *
 * Shared, freestanding (only <stdint.h>, no libc, no libgcc helpers):
 *   - framework/sdr/s2_ap_hook.c   (Cortex-M7, G3 only: TARGET_G3_1400)
 *   - framework/sdr/s2_fm_stream.c (aarch64 daemon record parser)
 *   - framework/sdr/test_fm_s8.c   (host tests)
 *
 * Contract: docs/temas/THIRDPARTY_ANALOG_OBSERVE.md "Especificación propuesta"
 * and docs/temas/ANALOG_FASE2_FM_STREAMING.md (deviations documented there).
 * Principle (FM discrimination on the M7, 1 byte/sample) taken from AnalG3N's
 * documented snapshot (MIT); this code is an independent implementation.
 *
 * FM-S8 sample: int8 two's complement, delta-phase between consecutive I/Q
 * instants in units of pi/128 rad/sample:
 *     s8 = clamp(round(arg(z[n] * conj(z[n-1])) * 128/pi), -128, 127)
 * Decoder side: radians = s8 * pi/128.
 */

#ifndef WTFG3_S2_FM_S8_H
#define WTFG3_S2_FM_S8_H

#include <stdint.h>
#include "s2_fm_atan2_lut6.h"

/* ---- Command (CMD_IQ_FIELD_FM, request a0 = operation) ---------------------- */
#define S2_CMD_IQ_FIELD_FM        15u
#define S2_FM_OP_CAPS             0u
#define S2_FM_OP_START            1u
#define S2_FM_OP_STOP             2u
#define S2_FM_OP_KEEPALIVE        3u

#define S2_FM_CAPS_VERSION        1u
#define S2_FM_FMT_S8              1u        /* format id; format_mask bit0 */
#define S2_FM_RATE_HZ             15360000u
#define S2_FM_PAYLOAD_MAX         8192u     /* samples (= bytes) per record */
#ifndef S2_FM_LEASE_MS
#define S2_FM_LEASE_MS            5000u     /* stream stops without KEEPALIVE */
#endif

/* Response status codes (wtfg3_rsp.status) */
#define S2_FM_OK                  0u
#define S2_FM_ERR_BAD_OP          0xe0000010u
#define S2_FM_ERR_BAD_ARG         0xe0000011u
#define S2_FM_ERR_BUSY            0xe0000012u
#define S2_FM_ERR_NO_DMA          0xe0000013u
#define S2_FM_ERR_NO_SESSION      0xe0000014u
#define S2_FM_ERR_TASK            0xe0000015u

/* CAPS payload (8 x u32) */
#define S2_FM_CAPS_WORDS          8u
/* [0]=version [1]=format_mask [2]=sample_rate [3]=max_payload [4]=tx_slots
 * [5]=lease_ms [6]=dma_ring_bytes [7]=reserved */

/* START payload (8 x u32): [0]=session_id [1]=format [2]=sample_rate [3]=word_sel
 * [4]=ant_mask [5]=word0_ac [6]=word1_ac [7]=dma_ring_bytes */
#define S2_FM_START_WORDS         8u

/* ---- Stream record: 32-byte LE header + `count` payload bytes ---------------- */
#define S2_FMS8_MAGIC             0x38534d46u   /* "FMS8" little-endian */
#define S2_FMS8_HDR_BYTES         32u
#define S2_FMS8_VERSION           1u
#define S2_FMS8_F_START           0x01u   /* first record of a session */
#define S2_FMS8_F_GAP             0x02u   /* samples were lost before this record */
#define S2_FMS8_F_END             0x04u   /* last record (count = 0) */
#define S2_FMS8_F_STAT            0x08u   /* payload is s2_fms8_stat_t, not samples */
#define S2_FMS8_REASON_SHIFT      4u      /* END reason in flags[7:4] */
#define S2_FMS8_END_STOP          1u
#define S2_FMS8_END_LEASE         2u
#define S2_FMS8_END_USB           3u
#define S2_FMS8_END_DMA           4u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t header_bytes;
    uint8_t  version;
    uint8_t  flags;
    uint32_t session_id;
    uint32_t seq;
    uint64_t first_sample;   /* index in the M7 sample clock */
    uint32_t count;          /* payload bytes */
    uint32_t sample_rate;
} s2_fms8_hdr_t;

/* STAT record payload (64 B), emitted ~1/s and just before END */
typedef struct __attribute__((packed)) {
    uint32_t tick_ms;          /* M7 tick at emission */
    uint32_t elapsed_ms;       /* since START */
    uint64_t samples_out;      /* FM-S8 samples produced */
    uint64_t gap_samples;      /* instants skipped (DMA lag or TX overrun) */
    uint32_t dma_overruns;     /* producer fell > 3/4 ring behind the DMA */
    uint32_t tx_overruns;      /* TX slot queue full -> record dropped */
    uint32_t rate_meas_hz;     /* instants/s measured from the DMA pointer */
    uint32_t busy_permille;    /* producer demod time / wall time */
    uint32_t tx_records;
    uint32_t keepalives;
    int32_t  dc_i;
    int32_t  dc_q;
    uint32_t word_sel;
    uint32_t cmd_ignored;      /* commands ignored while streaming */
} s2_fms8_stat_t;

/* ---- Contract v2 (G3 hook answering CAPS version 2) ----------------------------
 * docs/temas/FM_S8_M7_RATE.md. A v1 daemon refuses CAPS v2 (version != 1) and keeps
 * the legacy capture, so an old daemon never meets a 128-B STAT (fail-closed). */
#define S2_FM_CAPS_VERSION2       2u
#define S2_FM_OP_DIAG             4u        /* idle only: probes + micro-benchmarks */
#define S2_FM_RATE_HALF_HZ        7680000u  /* START a1: 2-instant average, 7.68 MS/s out */

/* CAPS v2 payload word [7]: feature bits */
#define S2_FM_FEAT_STAT2          0x01u     /* STAT payload = 64-B v1 + 64-B s2_fms8_stat2_t */
#define S2_FM_FEAT_DIAG           0x02u     /* S2_FM_OP_DIAG implemented */
#define S2_FM_FEAT_RATE_HALF      0x04u     /* START accepts S2_FM_RATE_HALF_HZ */
#define S2_FM_FEAT_KERNEL_SEL     0x08u     /* START a3 bit1 selects the reference kernel */
#define S2_FM_FEAT_DWT            0x10u     /* DWT CYCCNT running: cycle fields are valid */
#define S2_FM_FEAT_DCACHE         0x20u     /* SCB CCR.DC = 1 (data cache enabled) */
#define S2_FM_FEAT_PRIV           0x40u     /* hook tasks are privileged (PPB reachable) */
#define S2_FM_FEAT_LUT6           0x80u     /* START a3 bit2 selects the LUT (division-free) kernel */

/* START a3 flags */
#define S2_FM_START_NO_DC         0x01u     /* disable DC tracking */
#define S2_FM_START_REF_KERNEL    0x02u     /* v1 discriminator: one uncached LDR per instant */
#define S2_FM_START_LUT6_KERNEL   0x04u     /* division-free 64x64 atan2 LUT discriminator */

/* STAT v2 extension (payload bytes 64..127), same window as the v1 STAT it follows */
#define S2_FM_ST2_DWT             0x01u     /* cycle fields valid */
#define S2_FM_ST2_LAPSAFE         0x02u     /* every DMA poll gap in the window < ring/2 */
#define S2_FM_ST2_FAST            0x04u     /* fast kernel (LDM gather + DSP discriminator) */
#define S2_FM_ST2_HALF            0x08u     /* 7.68 MS/s output */
#define S2_FM_ST2_LUT6            0x10u     /* LUT (division-free) kernel */
#define S2_FM_STAT_V2_BYTES       128u

typedef struct __attribute__((packed)) {
    uint32_t flags;            /* S2_FM_ST2_* */
    uint32_t ticks_win;        /* M7 ticks in this window */
    uint32_t cyc_win;          /* DWT cycles in this window (0 without DWT) */
    uint32_t dma_inst_win;     /* DMA instants written in the window, counted per poll */
    uint32_t poll_gap_max;     /* longest gap between two DMA polls (cycles, or ticks w/o DWT) */
    uint32_t lap_risk;         /* cumulative polls with a gap >= FM_LAP_RISK_TICKS */
    uint32_t blocks_win;       /* 8192-instant blocks demodulated in the window */
    uint32_t rd_cyc_win;       /* cycles reading the ring (gather or in-loop loads) */
    uint32_t dm_cyc_win;       /* cycles in the discriminator (fast kernel only) */
    uint32_t blk_cyc_max;      /* worst block, read + demod, cycles */
    uint32_t tx_cyc_win;       /* TX task cycles inside usb_send_all */
    uint32_t tx_bytes_win;     /* bytes written by the TX task */
    uint32_t ccr;              /* SCB->CCR (0 if not privileged) */
    uint32_t slot_attr;        /* MPU RASR covering the TX slots (0 = unknown) */
    uint32_t stack_attr;       /* MPU RASR covering the producer stack (0 = unknown) */
    uint32_t stack_addr;       /* producer stack address (where KAL placed it) */
} s2_fms8_stat2_t;

/* DIAG response: S2_FM_DIAG_WORDS x u32. Request: a1 bit0 = also run the cached-read
 * bench (temporary MPU region, needs CCR.DC); a2 = single-antenna mask for the DMA
 * probe (0 = no DMA probe). Fields reading 0 are unavailable; 0xffffffff = not run. */
#define S2_FM_DIAG_WORDS          20u
#define S2_FM_DIAG_VERSION        1u
#define S2_FM_DIAG_CACHED         0x01u
#define S2_FM_DIAG_NOT_RUN        0xffffffffu
enum {
    S2_FMD_VERSION = 0,        /* S2_FM_DIAG_VERSION */
    S2_FMD_FEATURES,           /* S2_FM_FEAT_* */
    S2_FMD_CCR,                /* SCB->CCR */
    S2_FMD_CYC_PER_TICK,       /* DWT cycles per M7 tick (over 20 ticks) */
    S2_FMD_DMA_INST,           /* DMA instants during the probe (tight polling, lap-safe) */
    S2_FMD_DMA_TICKS,          /* probe length in ticks */
    S2_FMD_DMA_CYC,            /* probe length in cycles */
    S2_FMD_DMA_STILL_MAX,      /* longest time the DMA pointer did not move (cycles) */
    S2_FMD_RD_LDR_X16,         /* cycles x16 per instant: one uncached LDR per instant */
    S2_FMD_RD_LDM_X16,         /* cycles x16 per instant: LDM 32-B bursts (gather) */
    S2_FMD_RD_CACHED_X16,      /* cycles x16 per instant: cached window incl. invalidate */
    S2_FMD_DM_REF_X16,         /* cycles x16 per sample: reference discriminator (stack buf) */
    S2_FMD_DM_FAST_X16,        /* cycles x16 per sample: fast discriminator (stack buf) */
    S2_FMD_DM_FAST_RAM_X16,    /* cycles x16 per sample: fast discriminator, HOOK_RAM buffers */
    S2_FMD_SLOT_ATTR,          /* MPU RASR covering HOOK_RAM (TX slots) */
    S2_FMD_STACK_ATTR,         /* MPU RASR covering the command-task stack */
    S2_FMD_DM_LUT6_X16,        /* cycles x16 per sample: LUT kernel (stack buf) */
    S2_FMD_DM_FAST_HALF_X16,   /* cycles x16 per INPUT instant: exact kernel, 7.68 MS/s */
    S2_FMD_DM_LUT6_HALF_X16,   /* cycles x16 per INPUT instant: LUT kernel, 7.68 MS/s */
    S2_FMD_RESERVED19
};

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(s2_fms8_hdr_t) == 32u, "FMS8 header must be 32 bytes");
_Static_assert(sizeof(s2_fms8_stat_t) == 64u, "FMS8 stat must be 64 bytes");
_Static_assert(sizeof(s2_fms8_stat2_t) == 64u, "FMS8 stat v2 extension must be 64 bytes");
#endif

/* ---- Integer discriminator ---------------------------------------------------- */
/* atan(k/256) in units of (pi/128)/64, k = 0..256 (2048 = pi/4). Generated with
 * round(atan(k/256)*128/pi*64); verified against libm in test_fm_s8.c. */
static const uint16_t S2_FM_ATAN_LUT[257] = {
       0,   10,   20,   31,   41,   51,   61,   71,   81,   92,  102,  112,  122,  132,  142,  153,
     163,  173,  183,  193,  203,  213,  224,  234,  244,  254,  264,  274,  284,  294,  304,  314,
     324,  334,  344,  354,  364,  374,  384,  394,  404,  414,  424,  434,  444,  454,  464,  473,
     483,  493,  503,  513,  523,  532,  542,  552,  562,  571,  581,  591,  600,  610,  620,  629,
     639,  648,  658,  667,  677,  687,  696,  705,  715,  724,  734,  743,  753,  762,  771,  781,
     790,  799,  808,  818,  827,  836,  845,  854,  863,  872,  882,  891,  900,  909,  918,  927,
     936,  944,  953,  962,  971,  980,  989,  997, 1006, 1015, 1024, 1032, 1041, 1050, 1058, 1067,
    1075, 1084, 1092, 1101, 1109, 1118, 1126, 1135, 1143, 1151, 1160, 1168, 1176, 1184, 1193, 1201,
    1209, 1217, 1225, 1233, 1241, 1249, 1257, 1265, 1273, 1281, 1289, 1297, 1305, 1313, 1321, 1328,
    1336, 1344, 1352, 1359, 1367, 1374, 1382, 1390, 1397, 1405, 1412, 1420, 1427, 1435, 1442, 1449,
    1457, 1464, 1471, 1478, 1486, 1493, 1500, 1507, 1514, 1521, 1529, 1536, 1543, 1550, 1557, 1564,
    1571, 1577, 1584, 1591, 1598, 1605, 1612, 1618, 1625, 1632, 1638, 1645, 1652, 1658, 1665, 1671,
    1678, 1684, 1691, 1697, 1704, 1710, 1717, 1723, 1729, 1736, 1742, 1748, 1754, 1761, 1767, 1773,
    1779, 1785, 1791, 1798, 1804, 1810, 1816, 1822, 1828, 1833, 1839, 1845, 1851, 1857, 1863, 1869,
    1874, 1880, 1886, 1892, 1897, 1903, 1909, 1914, 1920, 1925, 1931, 1937, 1942, 1948, 1953, 1958,
    1964, 1969, 1975, 1980, 1985, 1991, 1996, 2001, 2007, 2012, 2017, 2022, 2027, 2033, 2038, 2043,
    2048
};

static inline int32_t s2_fm_sat16(int32_t v)
{
    if (v > 32767) return 32767;
    if (v < -32767) return -32767;
    return v;
}

/* Delta phase prev->cur as FM-S8. Inputs must be within [-32767, 32767]
 * (s2_fm_sat16) so every product and sum fits in int32. One UDIV + one CLZ. */
static inline int8_t s2_fm_disc_s8(int32_t pi, int32_t pq, int32_t ci, int32_t cq)
{
    int32_t cross = pi * cq - pq * ci;
    int32_t dot   = pi * ci + pq * cq;
    uint32_t ay = (uint32_t)(cross < 0 ? -cross : cross);
    uint32_t ax = (uint32_t)(dot < 0 ? -dot : dot);
    uint32_t mx = ax > ay ? ax : ay;
    uint32_t mn = ax > ay ? ay : ax;
    if (mx == 0u) return 0;
    int sh = 9 - __builtin_clz(mx);          /* keep mx < 2^23 so mn*256 < 2^31 */
    if (sh > 0) { mx >>= sh; mn >>= sh; }
    uint32_t idx = (mn * 256u + (mx >> 1)) / mx;
    int32_t a = (int32_t)S2_FM_ATAN_LUT[idx];   /* 0..2048 */
    if (ay > ax) a = 4096 - a;                  /* pi/2 - a */
    if (dot < 0) a = 8192 - a;                  /* pi - a */
    if (cross < 0) a = -a;
    int32_t r = (a >= 0) ? ((a + 32) >> 6) : -(((-a) + 32) >> 6);
    if (r > 127) r = 127;
    if (r < -128) r = -128;
    return (int8_t)r;
}

/* Streaming state across blocks (one antenna word of the 8-B DMA instant). */
typedef struct {
    int32_t  pi, pq;        /* previous DC-corrected sample */
    int32_t  dc_i, dc_q;    /* DC estimate (raw LSB) */
    int32_t  have_prev;     /* 0 after reset/discontinuity */
    int32_t  dc_track;      /* 1 = update DC from block means */
} s2_fm_s8_state_t;

static inline void s2_fm_s8_reset(s2_fm_s8_state_t *s, int dc_track)
{
    s->pi = 0; s->pq = 0;
    s->dc_i = 0; s->dc_q = 0;
    s->have_prev = 0;
    s->dc_track = dc_track ? 1 : 0;
}

/* Mark a discontinuity (DMA skip, retune): the next instant only seeds `prev`. */
static inline void s2_fm_s8_discontinuity(s2_fm_s8_state_t *s) { s->have_prev = 0; }

/* Demodulate n instants (n <= 32768) read from w[0], w[stride], ... where each word
 * packs I in bits[15:0] and Q in bits[31:16]. Writes FM-S8 to out[]. Returns the
 * number of output samples: n, or n-1 when the first instant only seeded `prev`
 * after a discontinuity (no fabricated sample). */
static inline uint32_t s2_fm_s8_demod(s2_fm_s8_state_t *s, const uint32_t *w, uint32_t stride,
                                      uint32_t n, int8_t *out)
{
    if (n == 0u) return 0u;
    if (n > 32768u) n = 32768u;
    int32_t pi = s->pi, pq = s->pq;
    const int32_t di = s->dc_i, dq = s->dc_q;
    int32_t si = 0, sq = 0;
    uint32_t k = 0u, o = 0u;
    if (!s->have_prev) {
        uint32_t x = w[0];
        int32_t ri = (int16_t)(x & 0xffffu), rq = (int16_t)(x >> 16);
        si += ri; sq += rq;
        pi = s2_fm_sat16(ri - di);
        pq = s2_fm_sat16(rq - dq);
        s->have_prev = 1;
        k = 1u;
    }
    for (; k < n; k++) {
        uint32_t x = w[k * stride];
        int32_t ri = (int16_t)(x & 0xffffu), rq = (int16_t)(x >> 16);
        si += ri; sq += rq;
        int32_t ci = s2_fm_sat16(ri - di);
        int32_t cq = s2_fm_sat16(rq - dq);
        out[o++] = s2_fm_disc_s8(pi, pq, ci, cq);
        pi = ci; pq = cq;
    }
    s->pi = pi; s->pq = pq;
    if (s->dc_track && n >= 256u) {
        int32_t mi = si / (int32_t)n, mq = sq / (int32_t)n;
        s->dc_i += (mi - s->dc_i) / 4;
        s->dc_q += (mq - s->dc_q) / 4;
    }
    return o;
}

/* ---- v2 helpers + fast kernel (docs/temas/FM_S8_M7_RATE.md) -------------------- */

/* Seed `prev` from one packed instant (the one just before a block), as the
 * reference does with the first instant after a discontinuity. */
static inline void s2_fm_s8_seed(s2_fm_s8_state_t *s, uint32_t x)
{
    s->pi = s2_fm_sat16((int16_t)(x & 0xffffu) - s->dc_i);
    s->pq = s2_fm_sat16((int16_t)(x >> 16) - s->dc_q);
    s->have_prev = 1;
}

/* Block DC update from the raw sums of n inputs (same rule as s2_fm_s8_demod). */
static inline void s2_fm_s8_dc_update(s2_fm_s8_state_t *s, int32_t si, int32_t sq, uint32_t n)
{
    if (s->dc_track && n >= 256u) {
        int32_t mi = si / (int32_t)n, mq = sq / (int32_t)n;
        s->dc_i += (mi - s->dc_i) / 4;
        s->dc_q += (mq - s->dc_q) / 4;
    }
}

/* Packed 16-bit DSP primitives: Cortex-M7 instructions, portable C elsewhere
 * (host tests, aarch64 daemon). Lane lo = I (bits 15:0), hi = Q (bits 31:16). */
#if defined(__ARM_FEATURE_DSP) && defined(__thumb2__)
static inline uint32_t s2_fm_qsub16(uint32_t a, uint32_t b) { uint32_t r; __asm__("qsub16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
static inline uint32_t s2_fm_shadd16(uint32_t a, uint32_t b) { uint32_t r; __asm__("shadd16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
static inline uint32_t s2_fm_shsub16(uint32_t a, uint32_t b) { uint32_t r; __asm__("shsub16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
static inline int32_t s2_fm_smuad(uint32_t a, uint32_t b) { int32_t r; __asm__("smuad %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
static inline int32_t s2_fm_smusdx(uint32_t a, uint32_t b) { int32_t r; __asm__("smusdx %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
static inline int32_t s2_fm_ssat8(int32_t v) { int32_t r; __asm__("ssat %0, #8, %1" : "=r"(r) : "r"(v)); return r; }
/* per-lane max(x, -32767): SSUB16 sets GE where x >= -32767, SEL keeps x there */
static inline uint32_t s2_fm_floor16(uint32_t x)
{
    uint32_t r;
    __asm__("ssub16 %0, %1, %2\n\tsel %0, %1, %2" : "=&r"(r) : "r"(x), "r"(0x80018001u));
    return r;
}
#else
static inline int32_t s2_fm_lo16(uint32_t x) { return (int16_t)(x & 0xffffu); }
static inline int32_t s2_fm_hi16(uint32_t x) { return (int16_t)(x >> 16); }
static inline uint32_t s2_fm_pack16(int32_t lo, int32_t hi) { return ((uint32_t)(uint16_t)hi << 16) | (uint16_t)lo; }
static inline int32_t s2_fm_q16(int32_t v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }
static inline uint32_t s2_fm_qsub16(uint32_t a, uint32_t b)
{
    return s2_fm_pack16(s2_fm_q16(s2_fm_lo16(a) - s2_fm_lo16(b)), s2_fm_q16(s2_fm_hi16(a) - s2_fm_hi16(b)));
}
static inline uint32_t s2_fm_shadd16(uint32_t a, uint32_t b)
{
    return s2_fm_pack16((s2_fm_lo16(a) + s2_fm_lo16(b)) >> 1, (s2_fm_hi16(a) + s2_fm_hi16(b)) >> 1);
}
static inline uint32_t s2_fm_shsub16(uint32_t a, uint32_t b)
{
    return s2_fm_pack16((s2_fm_lo16(a) - s2_fm_lo16(b)) >> 1, (s2_fm_hi16(a) - s2_fm_hi16(b)) >> 1);
}
static inline int32_t s2_fm_smuad(uint32_t a, uint32_t b)
{   /* wraps like the instruction (only if every lane is -32768, which dcsub excludes) */
    uint32_t r = (uint32_t)(s2_fm_lo16(a) * s2_fm_lo16(b)) + (uint32_t)(s2_fm_hi16(a) * s2_fm_hi16(b));
    return (int32_t)r;
}
static inline int32_t s2_fm_smusdx(uint32_t a, uint32_t b)
{
    return s2_fm_lo16(a) * s2_fm_hi16(b) - s2_fm_hi16(a) * s2_fm_lo16(b);
}
static inline int32_t s2_fm_ssat8(int32_t v) { return v > 127 ? 127 : (v < -128 ? -128 : v); }
static inline uint32_t s2_fm_floor16(uint32_t x)
{
    int32_t lo = s2_fm_lo16(x), hi = s2_fm_hi16(x);
    return s2_fm_pack16(lo < -32767 ? -32767 : lo, hi < -32767 ? -32767 : hi);
}
#endif
/* sat16() on both lanes of x - dc: QSUB16 clamps to [-32768, 32767], floor16 lifts
 * -32768 to -32767, so the result equals s2_fm_sat16 exactly (and SMUAD cannot wrap). */
static inline uint32_t s2_fm_dcsub(uint32_t x, uint32_t dcp) { return s2_fm_floor16(s2_fm_qsub16(x, dcp)); }

/* Discriminator on packed DC-corrected samples p (prev) and c (cur). Same LUT, CLZ
 * normalisation, UDIV index and rounding as s2_fm_disc_s8; dot/cross come from
 * SMUAD/SMUSDX, and every sign/octant/zero case is branchless (masks, ssat #8): the
 * signs of an FM signal are unpredictable, so branches would mispredict. */
static inline __attribute__((always_inline)) int8_t s2_fm_disc_fast(uint32_t p, uint32_t c)
{
    int32_t dot   = s2_fm_smuad(p, c);       /* pi*ci + pq*cq */
    int32_t cross = s2_fm_smusdx(p, c);      /* pi*cq - pq*ci */
    uint32_t md = (uint32_t)(dot >> 31), mc = (uint32_t)(cross >> 31);
    uint32_t ax = ((uint32_t)dot ^ md) - md;
    uint32_t ay = ((uint32_t)cross ^ mc) - mc;
    uint32_t ms = 0u - (uint32_t)(ay > ax);  /* all ones when |cross| > |dot| */
    uint32_t mx = ax ^ ((ax ^ ay) & ms);
    uint32_t mn = ay ^ ((ax ^ ay) & ms);
    mx |= (uint32_t)(mx == 0u);              /* 0/0 -> idx 0 -> output 0, as the reference */
    int32_t sh = 9 - __builtin_clz(mx);
    sh &= ~(sh >> 31);                       /* max(sh, 0) */
    mx >>= sh;
    mn >>= sh;
    uint32_t idx = (mn * 256u + (mx >> 1)) / mx;
    int32_t a = (int32_t)S2_FM_ATAN_LUT[idx];
    a = ((a ^ (int32_t)ms) - (int32_t)ms) + ((int32_t)ms & 4096);   /* ay > ax: pi/2 - a */
    a = ((a ^ (int32_t)md) - (int32_t)md) + ((int32_t)md & 8192);   /* dot < 0: pi - a */
    a = (a ^ (int32_t)mc) - (int32_t)mc;                      /* cross < 0: -a */
    return (int8_t)s2_fm_ssat8((a + 32 + (a >> 31)) >> 6);   /* round half away from 0 */
}

typedef uint32_t __attribute__((may_alias)) s2_fm_u32a;

/* Keep one 32-bit word of each 8-byte DMA instant: dst[k] = src[2k + word].
 * Cortex-M7: LDM of 8 registers (32 B = 4 instants, one burst on the AXI bus instead
 * of 4 single loads), then STM of the even (word 0) or odd (word 1) registers; r7 (frame
 * pointer) is not used. src 32-B aligned, n % 4 == 0, n > 0. */
#if defined(__ARM_FEATURE_DSP) && defined(__thumb2__)
static inline void s2_fm_gather(uint32_t *dst, const uint32_t *src, uint32_t n, uint32_t word)
{
    if (word == 0u) {
        __asm__ volatile(
            "1:\n\t"
            "ldmia %[s]!, {r4, r5, r6, r8, r9, r10, r11, r12}\n\t"
            "stmia %[d]!, {r4, r6, r9, r11}\n\t"
            "subs %[n], %[n], #4\n\t"
            "bne 1b\n\t"
            : [s] "+r"(src), [d] "+r"(dst), [n] "+r"(n)
            :
            : "r4", "r5", "r6", "r8", "r9", "r10", "r11", "r12", "memory", "cc");
    } else {
        __asm__ volatile(
            "1:\n\t"
            "ldmia %[s]!, {r4, r5, r6, r8, r9, r10, r11, r12}\n\t"
            "stmia %[d]!, {r5, r8, r10, r12}\n\t"
            "subs %[n], %[n], #4\n\t"
            "bne 1b\n\t"
            : [s] "+r"(src), [d] "+r"(dst), [n] "+r"(n)
            :
            : "r4", "r5", "r6", "r8", "r9", "r10", "r11", "r12", "memory", "cc");
    }
}
#else
static inline void s2_fm_gather(uint32_t *dst, const uint32_t *src, uint32_t n, uint32_t word)
{
    for (uint32_t k = 0; k < n; k++) dst[k] = src[2u * k + word];
}
#endif

/* Kernel selector (START a3 bits, daemon cfg.kernel). */
#define S2_FM_KERNEL_FAST         0u        /* exact, LDM gather + DSP + UDIV (default) */
#define S2_FM_KERNEL_REF          1u        /* exact, v1 loop: one uncached LDR per instant */
#define S2_FM_KERNEL_LUT6         2u        /* approximate, no division: 64x64 atan2 LUT */

/* Division-free discriminator, for samples from s2_fm_shsub16 (DC removed and halved:
 * no saturation case, and atan2 does not care about the scale). (|dot|, |cross|) are
 * normalised by one shift so the larger has 6 significant bits, both truncated to 6 bits,
 * first-quadrant angle from the 64x64 table (bin centre, quarter-LSB units; entry 0 is the
 * zero vector), dot < 0 -> pi - a, rounded to LSB and capped at 127, cross < 0 -> negated.
 * Approximate (error vs libm measured in test_fm_s8.c); no division, ~30 instructions in
 * the M7 asm core (s2_fm_lut6_core), which test_fm_s8_m7.c proves bit-exact with this. */
static inline __attribute__((always_inline)) int8_t s2_fm_disc_lut6(uint32_t p, uint32_t c)
{
    int32_t dot   = s2_fm_smuad(p, c);
    int32_t cross = s2_fm_smusdx(p, c);
    uint32_t ax = ((uint32_t)dot ^ (uint32_t)(dot >> 31)) - (uint32_t)(dot >> 31);
    uint32_t ay = ((uint32_t)cross ^ (uint32_t)(cross >> 31)) - (uint32_t)(cross >> 31);
    int32_t sh = 26 - __builtin_clz(ax | ay | 1u);
    sh &= ~(sh >> 31);                                        /* usat #5: max(sh, 0) */
    int32_t a = (int32_t)S2_FM_ATAN2_LUT6[((ay >> sh) << 6) | (ax >> sh)];
    if (dot < 0) a = 512 - a;                                 /* pi - a */
    int32_t r = (a + 2) >> 2;                                 /* quarter LSB -> LSB, half up */
    if (r > 127) r = 127;
    return (int8_t)(cross < 0 ? -r : r);
}

/* Kernel bodies, shared by the exact (disc_fast) and the LUT (disc_lut6) variants.
 *  - w[] is a gathered word array (stride 1), out 4-byte aligned;
 *  - prev is valid (s2_fm_s8_seed); the caller adds the raw sums to si and sq and runs
 *    s2_fm_s8_dc_update once per block (the reference does it once per call).
 * Full rate: n % 4 == 0, one output per input; with disc_fast it is bit-exact with
 * s2_fm_s8_demod (test_fm_s8.c, test_fm_s8_m7.c).
 * Half rate (7.68 MS/s): each output instant is the halving average (SHADD16, [1,1]/2)
 * of two consecutive instants; n % 8 == 0 -> n/2 outputs; the sums cover the n/2
 * averaged values (s2_fm_s8_dc_update with n/2). */
#define S2_FM_DEF_KERNELS(NAME, DISC, DCSUB)                                                      \
static inline uint32_t s2_fm_s8_demod_##NAME(s2_fm_s8_state_t *s, const uint32_t *w,       \
                                             uint32_t n, int8_t *out, int32_t *si, int32_t *sq) \
{                                                                                            \
    const uint32_t dcp = ((uint32_t)(uint16_t)s->dc_q << 16) | (uint16_t)s->dc_i;            \
    uint32_t p = ((uint32_t)(uint16_t)s->pq << 16) | (uint16_t)s->pi;                        \
    int32_t ai = 0, aq = 0;                                                                  \
    s2_fm_u32a *o = (s2_fm_u32a *)(void *)out;                                               \
    for (uint32_t k = 0; k < n; k += 4u) {                                                   \
        uint32_t x0 = w[k], x1 = w[k + 1u], x2 = w[k + 2u], x3 = w[k + 3u];                  \
        ai += (int16_t)x0 + (int16_t)x1 + (int16_t)x2 + (int16_t)x3;                         \
        aq += ((int32_t)x0 >> 16) + ((int32_t)x1 >> 16) + ((int32_t)x2 >> 16) + ((int32_t)x3 >> 16); \
        uint32_t c0 = DCSUB(x0, dcp), c1 = DCSUB(x1, dcp);                       \
        uint32_t c2 = DCSUB(x2, dcp), c3 = DCSUB(x3, dcp);                       \
        o[k >> 2] = (uint32_t)(uint8_t)DISC(p, c0) | ((uint32_t)(uint8_t)DISC(c0, c1) << 8) | \
                    ((uint32_t)(uint8_t)DISC(c1, c2) << 16) | ((uint32_t)(uint8_t)DISC(c2, c3) << 24); \
        p = c3;                                                                              \
    }                                                                                        \
    s->pi = (int16_t)(p & 0xffffu);                                                          \
    s->pq = (int16_t)(p >> 16);                                                              \
    *si += ai;                                                                               \
    *sq += aq;                                                                               \
    return n;                                                                                \
}                                                                                            \
static inline uint32_t s2_fm_s8_demod_##NAME##_half(s2_fm_s8_state_t *s, const uint32_t *w, \
                                                    uint32_t n, int8_t *out, int32_t *si, int32_t *sq) \
{                                                                                            \
    const uint32_t dcp = ((uint32_t)(uint16_t)s->dc_q << 16) | (uint16_t)s->dc_i;            \
    uint32_t p = ((uint32_t)(uint16_t)s->pq << 16) | (uint16_t)s->pi;                        \
    int32_t ai = 0, aq = 0;                                                                  \
    s2_fm_u32a *o = (s2_fm_u32a *)(void *)out;                                               \
    for (uint32_t k = 0; k < n; k += 8u) {                                                   \
        uint32_t z0 = s2_fm_shadd16(w[k], w[k + 1u]), z1 = s2_fm_shadd16(w[k + 2u], w[k + 3u]); \
        uint32_t z2 = s2_fm_shadd16(w[k + 4u], w[k + 5u]), z3 = s2_fm_shadd16(w[k + 6u], w[k + 7u]); \
        ai += (int16_t)z0 + (int16_t)z1 + (int16_t)z2 + (int16_t)z3;                         \
        aq += ((int32_t)z0 >> 16) + ((int32_t)z1 >> 16) + ((int32_t)z2 >> 16) + ((int32_t)z3 >> 16); \
        uint32_t c0 = DCSUB(z0, dcp), c1 = DCSUB(z1, dcp);                       \
        uint32_t c2 = DCSUB(z2, dcp), c3 = DCSUB(z3, dcp);                       \
        o[k >> 3] = (uint32_t)(uint8_t)DISC(p, c0) | ((uint32_t)(uint8_t)DISC(c0, c1) << 8) | \
                    ((uint32_t)(uint8_t)DISC(c1, c2) << 16) | ((uint32_t)(uint8_t)DISC(c2, c3) << 24); \
        p = c3;                                                                              \
    }                                                                                        \
    s->pi = (int16_t)(p & 0xffffu);                                                          \
    s->pq = (int16_t)(p >> 16);                                                              \
    *si += ai;                                                                               \
    *sq += aq;                                                                               \
    return n / 2u;                                                                           \
}

S2_FM_DEF_KERNELS(fast, s2_fm_disc_fast, s2_fm_dcsub)
S2_FM_DEF_KERNELS(lut6c, s2_fm_disc_lut6, s2_fm_shsub16)

/* LUT kernel, full rate. Cortex-M7: hand-scheduled Thumb-2 core (one sample per 30
 * instructions, no division, no stack traffic in the loop); elsewhere the C body above.
 * io[0] = prev (packed), io[1] = DC (packed), io[2]/io[3] = I/Q sums, io[4] = LUT. */
#if defined(__ARM_FEATURE_DSP) && defined(__thumb2__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"   /* naked: the asm reads r0-r3 */
__attribute__((naked, noinline, noipa))
static void s2_fm_lut6_core(const uint32_t *w, uint32_t n, int8_t *out, uint32_t *io)
{
    __asm__ volatile(
        "push   {r4-r11, lr}\n\t"
        "ldr    r4, [r3, #4]\n\t"          /* dcp */
        "ldr    r5, [r3, #16]\n\t"         /* LUT */
        "ldr    r7, [r3, #8]\n\t"          /* sum I */
        "ldr    r8, [r3, #12]\n\t"         /* sum Q */
        "push   {r3}\n\t"
        "ldr    r3, [r3, #0]\n\t"          /* p */
        "movs   r6, #0\n\t"
        "cmp    r1, #0\n\t"
        "beq    9f\n"
        "1:\n\t"
        "ldr    r9, [r0], #4\n\t"          /* x */
        "sxtah  r7, r7, r9\n\t"
        "add    r8, r8, r9, asr #16\n\t"
        "shsub16 r9, r9, r4\n\t"           /* c = (x - dc) / 2 */
        "smuad  r10, r3, r9\n\t"           /* dot */
        "smusdx r11, r3, r9\n\t"           /* cross */
        "mov    r3, r9\n\t"                /* p = c */
        "eor    r12, r10, r10, asr #31\n\t"
        "sub    r12, r12, r10, asr #31\n\t" /* ax */
        "eor    lr, r11, r11, asr #31\n\t"
        "sub    lr, lr, r11, asr #31\n\t"  /* ay */
        "orr    r9, r12, lr\n\t"
        "orr    r9, r9, #1\n\t"
        "clz    r9, r9\n\t"
        "rsb    r9, r9, #26\n\t"
        "usat   r9, #5, r9\n\t"            /* sh */
        "lsr    r12, r12, r9\n\t"
        "lsr    lr, lr, r9\n\t"
        "orr    r12, r12, lr, lsl #6\n\t"
        "ldrb   r12, [r5, r12]\n\t"        /* a, quarter LSB */
        "cmp    r10, #0\n\t"
        "it     lt\n\t"
        "rsblt  r12, r12, #512\n\t"        /* dot < 0: pi - a */
        "add    r12, r12, #2\n\t"
        "lsr    r12, r12, #2\n\t"
        "usat   r12, #7, r12\n\t"          /* 0..127 */
        "cmp    r11, #0\n\t"
        "it     lt\n\t"
        "rsblt  r12, r12, #0\n\t"          /* cross < 0: -r */
        "lsr    r6, r6, #8\n\t"
        "orr    r6, r6, r12, lsl #24\n\t"  /* pack, first sample in the low byte */
        "tst    r0, #15\n\t"
        "it     eq\n\t"
        "streq  r6, [r2], #4\n\t"          /* every 4 samples (w is 16-B aligned) */
        "subs   r1, r1, #1\n\t"
        "bne    1b\n"
        "9:\n\t"
        "pop    {r9}\n\t"
        "str    r3, [r9, #0]\n\t"
        "str    r7, [r9, #8]\n\t"
        "str    r8, [r9, #12]\n\t"
        "pop    {r4-r11, pc}\n\t");
}
#pragma GCC diagnostic pop

static inline uint32_t s2_fm_s8_demod_lut6(s2_fm_s8_state_t *s, const uint32_t *w, uint32_t n,
                                           int8_t *out, int32_t *si, int32_t *sq)
{
    if (((uintptr_t)w & 15u) != 0u || (n & 3u) != 0u) return s2_fm_s8_demod_lut6c(s, w, n, out, si, sq);
    volatile uint32_t io[5];
    io[0] = ((uint32_t)(uint16_t)s->pq << 16) | (uint16_t)s->pi;
    io[1] = ((uint32_t)(uint16_t)s->dc_q << 16) | (uint16_t)s->dc_i;
    io[2] = 0u;
    io[3] = 0u;
    io[4] = (uint32_t)(uintptr_t)S2_FM_ATAN2_LUT6;
    s2_fm_lut6_core(w, n, out, (uint32_t *)io);
    s->pi = (int16_t)(io[0] & 0xffffu);
    s->pq = (int16_t)(io[0] >> 16);
    *si += (int32_t)io[2];
    *sq += (int32_t)io[3];
    return n;
}
#else
static inline uint32_t s2_fm_s8_demod_lut6(s2_fm_s8_state_t *s, const uint32_t *w, uint32_t n,
                                           int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_lut6c(s, w, n, out, si, sq);
}
#endif

/* LUT kernel, 7.68 MS/s (C body on every target). */
static inline uint32_t s2_fm_s8_demod_lut6_half(s2_fm_s8_state_t *s, const uint32_t *w, uint32_t n,
                                                int8_t *out, int32_t *si, int32_t *sq)
{
    return s2_fm_s8_demod_lut6c_half(s, w, n, out, si, sq);
}

#endif /* WTFG3_S2_FM_S8_H */
