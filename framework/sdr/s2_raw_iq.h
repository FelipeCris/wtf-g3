/*
 * s2_raw_iq.h — RAW1 continuous zero-copy I/Q streaming contract (G3 only), header-only.
 *
 * SPDX-License-Identifier: MIT
 *
 * Shared, freestanding (only <stdint.h>, no libc, no libgcc helpers):
 *   - framework/sdr/s2_ap_hook_raw.h (Cortex-M7, included only with TARGET_G3_1400)
 *   - framework/sdr/s2_raw_stream.c  (aarch64 daemon parser) and s2_raw_rx.c (session)
 *   - host tests (test_s2_raw_rx.c, test_s2_ap_hook_raw.c)
 *
 * Design: docs/temas/ANALOG_RAW_A53.md. The M7 only manages the RXDFE dump DMA pointer and
 * hands contiguous windows of the SHARERAM ring to DEV_WRITE (zero-copy); it never reads a
 * sample. FM discrimination and CVBS decoding run on the A53.
 *
 * Stream on usb0bulk10 IN while a session runs (byte stream; the USB transfer boundaries
 * carry no meaning, the IN path may be chopped into 2048 B + ZLP pieces):
 *   record = 32-byte header (s2_raw_hdr_t) + `len` payload bytes, len % 8 == 0.
 *   DATA  : payload = `len` bytes of the DMA ring = len/8 instants of 8 B
 *           ([word0 I:s16|Q:s16][word1 I:s16|Q:s16]) starting at session instant first_inst.
 *   STAT  : payload = s2_raw_stat_t (~1/s and just before END).
 *   END   : payload = 8 B {reason, 0}; for END(stop) the hook then sends the WTFG3 ACK
 *           (cmd = S2_CMD_IQ_RAW_CONT, status 0, payload = session id).
 * Losses are counted, never filled: when the sender falls behind the DMA it jumps forward
 * and the next DATA record has a larger first_inst (and the GAP flag).
 */

#ifndef WTFG3_S2_RAW_IQ_H
#define WTFG3_S2_RAW_IQ_H

#include <stdint.h>

#define S2_CMD_IQ_RAW_CONT        16u

#define S2_RAW_OP_CAPS            0u
#define S2_RAW_OP_START           1u
#define S2_RAW_OP_STOP            2u
#define S2_RAW_OP_KEEPALIVE       3u

#define S2_RAW_CAPS_VERSION       1u
#define S2_RAW_RATE_HZ            15360000u  /* nominal instants/s (bw=4, tap=1) */
#define S2_RAW_INST_BYTES         8u
#define S2_RAW_BATCH_DEFAULT      262144u    /* ring bytes announced per DATA header */
#define S2_RAW_BATCH_MIN          65536u
#ifndef S2_RAW_LEASE_MS
#define S2_RAW_LEASE_MS           5000u
#endif

/* CAPS payload (8 x u32): [0]=version [1]=ring_bytes [2]=rate_hz [3]=inst_bytes
 * [4]=batch_max [5]=lease_ms [6]=features [7]=ring_base */
#define S2_RAW_FEAT_BIGWRITE      0x01u      /* START a3 bit0: DEV_WRITE of a whole batch */
#define S2_RAW_FEAT_DWT           0x02u      /* cycle fields valid */
#define S2_RAW_FEAT_PRIV          0x04u      /* hook tasks privileged */

/* START: a1 = single-antenna mask (0x01/0x02/0x04/0x08), a2 = batch bytes (0 = default,
 * multiple of 64 KiB, <= ring/2), a3 = flags. Reply (8 x u32): [0]=session [1]=inst_bytes
 * [2]=rate_hz [3]=word_sel [4]=ant_mask [5]=word0_ac [6]=word1_ac [7]=batch bytes */
#define S2_RAW_START_BIGWRITE     0x01u

/* Status codes (wtfg3_rsp.status) */
#define S2_RAW_OK                 0u
#define S2_RAW_ERR_BAD_OP         0xe0000020u
#define S2_RAW_ERR_BAD_ARG        0xe0000021u
#define S2_RAW_ERR_NO_DMA         0xe0000023u
#define S2_RAW_ERR_NO_SESSION     0xe0000024u
#define S2_RAW_ERR_TASK           0xe0000025u

/* ---- record header ------------------------------------------------------------- */
#define S2_RAW_MAGIC              0x31574152u   /* "RAW1" little-endian */
#define S2_RAW_HDR_BYTES          32u
#define S2_RAW_VERSION            1u
#define S2_RAW_F_DATA             0x01u
#define S2_RAW_F_GAP              0x02u   /* instants were skipped before this record */
#define S2_RAW_F_END              0x04u
#define S2_RAW_F_STAT             0x08u
#define S2_RAW_F_START            0x10u   /* first DATA record of the session */
#define S2_RAW_F_TORN             0x20u   /* the previous DATA payload may have been overwritten
                                           * by the DMA while it was being sent */

#define S2_RAW_END_STOP           1u
#define S2_RAW_END_LEASE          2u
#define S2_RAW_END_USB            3u
#define S2_RAW_END_DMA            4u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t header_bytes;
    uint8_t  version;
    uint8_t  flags;
    uint32_t session_id;
    uint32_t seq;
    uint64_t first_inst;     /* DATA: instant of payload byte 0; STAT/END: next instant */
    uint32_t len;            /* payload bytes (multiple of 8) */
    uint32_t check;          /* s2_raw_hdr_check() */
} s2_raw_hdr_t;

static inline uint32_t s2_raw_hdr_check(const s2_raw_hdr_t *h)
{
    return h->magic ^ ((uint32_t)h->header_bytes | ((uint32_t)h->version << 16) | ((uint32_t)h->flags << 24)) ^
           h->session_id ^ (h->seq * 0x9e3779b9u) ^ (uint32_t)h->first_inst ^
           (uint32_t)(h->first_inst >> 32) ^ (h->len * 0x85ebca6bu) ^ 0x5a5aa5a5u;
}

/* STAT payload (96 B). Window fields cover ticks_win (>= 1000 ticks except the STAT before
 * END, which repeats the last full window); cumulative counters are session totals. */
#define S2_RAW_ST_LAPSAFE         0x01u   /* every DMA poll gap in the window < FM_LAP_RISK_TICKS */
#define S2_RAW_ST_DWT             0x02u
#define S2_RAW_ST_BIGWRITE        0x04u   /* whole-batch DEV_WRITE in use */
#define S2_RAW_ST_BIGWRITE_OFF    0x08u   /* big writes were requested but failed -> 64 KiB */

typedef struct __attribute__((packed)) {
    uint32_t tick_ms;
    uint32_t elapsed_ms;
    uint32_t flags;          /* S2_RAW_ST_* */
    uint32_t ticks_win;
    uint32_t cyc_win;        /* DWT cycles in the window (0 without DWT) */
    uint32_t dma_inst_win;   /* instants written by the DMA in the window (lap-safe count) */
    uint32_t sent_inst_win;  /* instants sent in DATA payloads in the window */
    uint32_t tx_calls_win;   /* DEV_WRITE calls (data) in the window */
    uint32_t tx_ticks_win;   /* ticks spent inside data DEV_WRITEs */
    uint32_t tx_cyc_win;     /* cycles spent inside data DEV_WRITEs */
    uint32_t tx_cyc_max;     /* longest single data DEV_WRITE (cycles; ticks w/o DWT) */
    uint32_t poll_gap_max;   /* longest gap between two DMA polls (cycles; ticks w/o DWT) */
    uint32_t overruns;       /* cumulative: sender fell behind, jumped forward */
    uint32_t torn;           /* cumulative: payload possibly overwritten while sending */
    uint32_t lap_risk;       /* cumulative polls with a gap >= FM_LAP_RISK_TICKS */
    uint32_t wfail;          /* cumulative failed DEV_WRITE attempts */
    uint64_t gap_inst;       /* cumulative instants skipped */
    uint64_t sent_inst;      /* cumulative instants sent */
    uint32_t keepalives;
    uint32_t cmd_ignored;
    uint32_t word_sel;
    uint32_t batch_bytes;
} s2_raw_stat_t;

#define S2_RAW_STAT_BYTES         96u
#define S2_RAW_END_BYTES          8u

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(s2_raw_hdr_t) == 32u, "RAW1 header must be 32 bytes");
_Static_assert(sizeof(s2_raw_stat_t) == S2_RAW_STAT_BYTES, "RAW1 STAT must be 96 bytes");
#endif

#endif /* WTFG3_S2_RAW_IQ_H */
