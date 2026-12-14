/*
 * s2_fm_stream.c — Incremental FM-S8 record parser (see s2_fm_stream.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "s2_fm_stream.h"

enum { ST_HDR = 0, ST_PAYLOAD = 1, ST_WTFG3 = 2, ST_SKIP = 3, ST_STAT = 4 };

static uint32_t rd32(const uint8_t *b) { return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24); }
static uint16_t rd16(const uint8_t *b) { return (uint16_t)(b[0] | (b[1] << 8)); }
static uint64_t rd64(const uint8_t *b) { return (uint64_t)rd32(b) | ((uint64_t)rd32(b + 4) << 32); }

void s2_fms_init(s2_fms_parser_t *p, uint32_t session, uint32_t sample_rate)
{
    uint8_t *q = (uint8_t *)p;
    for (size_t k = 0; k < sizeof(*p); k++) q[k] = 0u;
    p->session = session;
    p->sample_rate = sample_rate;
    p->state = ST_HDR;
}

/* Reject the first byte of the header accumulator and re-scan the rest through the
 * full state machine (a real header or its payload may already be buffered). */
static void hdr_reject(s2_fms_parser_t *p, const s2_fms_cb_t *cb)
{
    uint8_t tmp[32];
    uint32_t n = p->hdr_have ? p->hdr_have - 1u : 0u;
    for (uint32_t k = 0; k < n; k++) tmp[k] = p->hdr[k + 1u];
    p->hdr_have = 0u;
    p->resync_bytes++;
    p->resync_pending = 1;
    p->state = ST_HDR;
    if (n) (void)s2_fms_feed(p, tmp, n, cb);
}

static void report_gap(s2_fms_parser_t *p, const s2_fms_cb_t *cb, uint64_t lost, int reason)
{
    p->gap_events++;
    p->gap_samples += lost;
    if (cb && cb->on_gap) cb->on_gap(cb->user, lost, reason);
}

/* Validate and dispatch a full FMS8 header in p->hdr. */
static void handle_fms8_header(s2_fms_parser_t *p, const s2_fms_cb_t *cb)
{
    const uint8_t *h = p->hdr;
    uint16_t hb = rd16(h + 4);
    uint8_t ver = h[6], flags = h[7];
    uint32_t session = rd32(h + 8), seq = rd32(h + 12);
    uint64_t first = rd64(h + 16);
    uint32_t count = rd32(h + 24), rate = rd32(h + 28);
    int is_stat = (flags & S2_FMS8_F_STAT) != 0;
    int is_end = (flags & S2_FMS8_F_END) != 0;

    int ok = (hb == S2_FMS8_HDR_BYTES && ver == S2_FMS8_VERSION && count <= S2_FM_PAYLOAD_MAX);
    if (ok && is_stat && count != sizeof(s2_fms8_stat_t) && count != S2_FM_STAT_V2_BYTES) ok = 0;
    if (ok && is_end && count != 0u) ok = 0;
    if (ok && !is_stat && rate != p->sample_rate) ok = 0;
    if (!ok) {
        /* not a real header: resume scanning one byte later */
        p->bad_headers++;
        hdr_reject(p, cb);
        return;
    }
    p->hdr_have = 0u;
    if (session != p->session) {
        p->foreign_records++;
        p->need = count;
        p->state = count ? ST_SKIP : ST_HDR;
        return;
    }
    p->records++;
    p->last_seq = seq;

    int seq_jump = (p->have_seq && seq != p->next_seq);
    if (seq_jump) p->seq_gaps++;
    if (!is_stat && !is_end) {
        uint64_t lost = (p->have_seq && first > p->next_sample) ? (first - p->next_sample) : 0u;
        if (p->resync_pending) {
            report_gap(p, cb, lost, S2_FMS_GAP_RESYNC);
        } else if (seq_jump) {
            report_gap(p, cb, lost, S2_FMS_GAP_SEQ);
        } else if ((flags & S2_FMS8_F_GAP) || (p->have_seq && first != p->next_sample)) {
            report_gap(p, cb, lost, S2_FMS_GAP_FLAG);
        }
        p->resync_pending = 0;
        p->next_sample = first + count;
        p->cur_sample = first;
    } else if (p->resync_pending || seq_jump) {
        report_gap(p, cb, 0u, p->resync_pending ? S2_FMS_GAP_RESYNC : S2_FMS_GAP_SEQ);
        p->resync_pending = 0;
    }
    p->have_seq = 1;
    p->next_seq = seq + 1u;
    p->cur_flags = flags;

    if (is_end) {
        p->ended = 1;
        p->end_reason = (uint32_t)(flags >> S2_FMS8_REASON_SHIFT);
        if (cb && cb->on_end) cb->on_end(cb->user, p->end_reason);
        p->state = ST_HDR;
        return;
    }
    if (is_stat) {
        p->stat_have = 0u;
        p->need = count;
        p->state = ST_STAT;
        return;
    }
    p->need = count;
    p->state = count ? ST_PAYLOAD : ST_HDR;
}

size_t s2_fms_feed(s2_fms_parser_t *p, const uint8_t *data, size_t len, const s2_fms_cb_t *cb)
{
    size_t pos = 0u;
    while (pos < len) {
        switch (p->state) {
        case ST_HDR: {
            p->hdr[p->hdr_have++] = data[pos++];
            if (p->hdr_have == 4u) {
                uint32_t m = rd32(p->hdr);
                if (m != S2_FMS8_MAGIC && m != S2_FMS_WTFG3_MAGIC) hdr_reject(p, cb);
            } else if (p->hdr_have == 16u && rd32(p->hdr) == S2_FMS_WTFG3_MAGIC) {
                p->wtfg3_cmd = rd32(p->hdr + 4);
                p->wtfg3_status = rd32(p->hdr + 8);
                p->wtfg3_len = rd32(p->hdr + 12);
                if (p->wtfg3_len > S2_FMS_WTFG3_PAYLOAD_MAX) {
                    p->bad_headers++;
                    hdr_reject(p, cb);
                    break;
                }
                p->hdr_have = 0u;
                p->wtfg3_have = 0u;
                p->wtfg3_msgs++;
                if (p->wtfg3_len == 0u) {
                    if (cb && cb->on_wtfg3) cb->on_wtfg3(cb->user, p->wtfg3_cmd, p->wtfg3_status, p->wtfg3_buf, 0u);
                } else {
                    p->state = ST_WTFG3;
                }
            } else if (p->hdr_have == 32u) {
                handle_fms8_header(p, cb);
            }
            break;
        }
        case ST_PAYLOAD: {
            size_t n = len - pos;
            if (n > p->need) n = p->need;
            if (cb && cb->on_samples) cb->on_samples(cb->user, (const int8_t *)(data + pos), (uint32_t)n, p->cur_sample);
            p->cur_sample += n;
            p->samples += n;
            p->need -= (uint32_t)n;
            pos += n;
            if (p->need == 0u) p->state = ST_HDR;
            break;
        }
        case ST_STAT: {
            size_t n = len - pos;
            if (n > p->need) n = p->need;
            for (size_t k = 0; k < n; k++) p->stat_buf[p->stat_have++] = data[pos + k];
            p->need -= (uint32_t)n;
            pos += n;
            if (p->need == 0u) {
                p->stats++;
                if (cb && cb->on_stat) {
                    s2_fms8_stat_t st;
                    uint8_t *d = (uint8_t *)&st;
                    for (uint32_t k = 0; k < sizeof(st); k++) d[k] = p->stat_buf[k];
                    cb->on_stat(cb->user, &st);
                }
                if (p->stat_have == S2_FM_STAT_V2_BYTES) {
                    p->stats_v2++;
                    if (cb && cb->on_stat2) {
                        s2_fms8_stat2_t x;
                        uint8_t *d = (uint8_t *)&x;
                        for (uint32_t k = 0; k < sizeof(x); k++) d[k] = p->stat_buf[sizeof(s2_fms8_stat_t) + k];
                        cb->on_stat2(cb->user, &x);
                    }
                }
                p->state = ST_HDR;
            }
            break;
        }
        case ST_WTFG3: {
            while (pos < len && p->wtfg3_have < p->wtfg3_len) p->wtfg3_buf[p->wtfg3_have++] = data[pos++];
            if (p->wtfg3_have == p->wtfg3_len) {
                if (cb && cb->on_wtfg3) cb->on_wtfg3(cb->user, p->wtfg3_cmd, p->wtfg3_status, p->wtfg3_buf, p->wtfg3_len);
                p->state = ST_HDR;
            }
            break;
        }
        default: { /* ST_SKIP: payload of a foreign session */
            size_t n = len - pos;
            if (n > p->need) n = p->need;
            p->need -= (uint32_t)n;
            pos += n;
            if (p->need == 0u) p->state = ST_HDR;
            break;
        }
        }
    }
    return len;
}
