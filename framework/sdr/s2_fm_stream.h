/*
 * s2_fm_stream.h — Incremental FM-S8 record parser (daemon side).
 *
 * SPDX-License-Identifier: MIT
 *
 * Feeds arbitrary byte fragments (USB URB boundaries are meaningless here: one URB
 * may carry several records, a record may span URBs). Validates every header,
 * tracks session/sequence/sample index, reports gaps, and passes WTFG3 control
 * responses that the M7 serialises into the same IN stream (STOP ACK).
 * Freestanding: no libc.
 */

#ifndef WTFG3_S2_FM_STREAM_H
#define WTFG3_S2_FM_STREAM_H

#include <stddef.h>
#include <stdint.h>
#include "s2_fm_s8.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S2_FMS_WTFG3_MAGIC        0x494a444fu
#define S2_FMS_WTFG3_PAYLOAD_MAX  128u   /* in-stream control replies (STOP ACK 4 B, DIAG 80 B) */

/* gap reasons passed to on_gap */
#define S2_FMS_GAP_FLAG          1  /* producer flagged GAP (lost count known) */
#define S2_FMS_GAP_SEQ           2  /* sequence jump (records lost on the way) */
#define S2_FMS_GAP_RESYNC        3  /* garbage/bad header skipped (unknown loss) */

typedef struct {
    void (*on_samples)(void *user, const int8_t *s, uint32_t n, uint64_t first_sample);
    void (*on_gap)(void *user, uint64_t lost_samples, int reason);
    void (*on_stat)(void *user, const s2_fms8_stat_t *st);
    void (*on_end)(void *user, uint32_t reason);
    void (*on_wtfg3)(void *user, uint32_t cmd, uint32_t status,
                    const uint8_t *payload, uint32_t len);
    void *user;
    /* STAT v2 (128-B payload): called right after on_stat with the extension. */
    void (*on_stat2)(void *user, const s2_fms8_stat2_t *x);
} s2_fms_cb_t;

typedef struct {
    /* configuration */
    uint32_t session;          /* expected session id (from the START ack) */
    uint32_t sample_rate;      /* expected sample rate */

    /* state machine */
    int      state;            /* 0 header, 1 payload, 2 wtfg3 payload, 3 skip */
    uint8_t  hdr[32];
    uint32_t hdr_have;
    uint32_t need;             /* payload bytes left */
    uint32_t cur_flags;
    uint64_t cur_sample;       /* sample index of the next payload byte */
    uint8_t  stat_buf[S2_FM_STAT_V2_BYTES];
    uint32_t stat_have;
    uint8_t  wtfg3_buf[S2_FMS_WTFG3_PAYLOAD_MAX];
    uint32_t wtfg3_have, wtfg3_len, wtfg3_cmd, wtfg3_status;
    int      have_seq;
    uint32_t next_seq;
    uint64_t next_sample;
    int      ended;
    int      resync_pending;   /* bytes were skipped since the last good record */

    /* counters */
    uint64_t records;
    uint64_t samples;
    uint64_t gap_events;
    uint64_t gap_samples;      /* known lost samples */
    uint64_t seq_gaps;
    uint64_t resync_bytes;     /* bytes skipped looking for a header */
    uint64_t bad_headers;
    uint64_t foreign_records;  /* other session id (skipped) */
    uint64_t wtfg3_msgs;
    uint64_t stats;
    uint64_t stats_v2;         /* STAT records carrying the v2 extension */
    uint32_t last_seq;
    uint32_t end_reason;
} s2_fms_parser_t;

void   s2_fms_init(s2_fms_parser_t *p, uint32_t session, uint32_t sample_rate);
/* Consume len bytes; callbacks fire synchronously. Returns bytes consumed (= len). */
size_t s2_fms_feed(s2_fms_parser_t *p, const uint8_t *data, size_t len, const s2_fms_cb_t *cb);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_FM_STREAM_H */
