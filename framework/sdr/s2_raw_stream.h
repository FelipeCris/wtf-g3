/*
 * s2_raw_stream.h — Incremental parser for the RAW1 byte stream (G3, daemon side).
 *
 * SPDX-License-Identifier: MIT
 *
 * Input: the usb0bulk10 IN byte stream of a RAW1 session (s2_raw_iq.h), in fragments of
 * any size (USB pieces, ring spans). Output through callbacks:
 *   on_data : whole 8-byte instants of DATA payloads, in order, with their session index
 *             (p points into the caller's buffer or into the parser's 8-byte carry);
 *   on_gap  : a discontinuity (instants skipped by the hook, lost records, torn payload,
 *             resynchronisation after garbage) -> the consumer resets its FM state;
 *   on_stat / on_end / on_wtfg3 : control records and the WTFG3 ACK after END.
 * Never fabricates samples. Resynchronises on the next valid header (magic + session +
 * check). Freestanding (no libc).
 */

#ifndef WTFG3_S2_RAW_STREAM_H
#define WTFG3_S2_RAW_STREAM_H

#include <stddef.h>
#include <stdint.h>
#include "s2_raw_iq.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S2_RAWP_GAP_SKIP    1   /* the hook jumped forward (lost = exact instants) */
#define S2_RAWP_GAP_SEQ     2   /* records missing (host-side drop); lost from first_inst */
#define S2_RAWP_GAP_TORN    3   /* previous payload may be corrupt */
#define S2_RAWP_GAP_RESYNC  4   /* garbage skipped / misalignment */

typedef struct {
    void (*on_data)(void *u, const uint8_t *p, uint32_t ninst, uint64_t first_inst);
    void (*on_gap)(void *u, uint64_t lost_inst, int reason);
    void (*on_stat)(void *u, const s2_raw_stat_t *st);
    void (*on_end)(void *u, uint32_t reason);
    void (*on_wtfg3)(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len);
    void *user;
} s2_rawp_cb_t;

typedef struct {
    uint32_t session;
    /* header window */
    uint8_t  w[32];
    uint32_t wn;
    /* current record */
    uint32_t pay_left;
    uint32_t kind;            /* 0 none, 1 data, 2 stat, 3 end, 4 wtfg3 payload, 5 skip */
    uint8_t  ctl[128];
    uint32_t ctl_n, ctl_len;
    uint32_t wtfg3_cmd, wtfg3_status;
    uint8_t  carry[8];
    uint32_t carry_n;
    uint64_t cur_inst;        /* instant index of the next data byte group */
    uint64_t next_inst;       /* expected first_inst of the next DATA record */
    uint32_t next_seq;
    int      have_next, have_seq, in_garbage;
    /* counters */
    uint64_t records, data_records, stat_records, data_bytes, inst;
    uint64_t gap_events, gap_inst, seq_gaps, torn, resync_bytes, resyncs, ends, wtfg3;
} s2_rawp_t;

void s2_rawp_init(s2_rawp_t *p, uint32_t session);
void s2_rawp_feed(s2_rawp_t *p, const uint8_t *buf, size_t n, const s2_rawp_cb_t *cb);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_RAW_STREAM_H */
