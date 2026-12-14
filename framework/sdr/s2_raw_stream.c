/*
 * s2_raw_stream.c — RAW1 byte-stream parser (see s2_raw_stream.h).
 *
 * SPDX-License-Identifier: MIT
 */

#include "s2_raw_stream.h"

#define RAWP_WTFG3_MAGIC 0x494a444fu

enum { K_NONE = 0, K_DATA = 1, K_STAT = 2, K_END = 3, K_WTFG3 = 4, K_SKIP = 5 };

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void s2_rawp_init(s2_rawp_t *p, uint32_t session)
{
    uint8_t *z = (uint8_t *)p;
    for (size_t k = 0; k < sizeof(*p); k++) z[k] = 0u;
    p->session = session;
}

/* drop the first header-window byte (garbage), counting one resync per garbage run */
static void rawp_shift(s2_rawp_t *p, const s2_rawp_cb_t *cb)
{
    if (!p->in_garbage) {
        p->in_garbage = 1;
        p->resyncs++;
        p->carry_n = 0u;
        if (cb->on_gap) cb->on_gap(cb->user, 0u, S2_RAWP_GAP_RESYNC);
    }
    p->resync_bytes++;
    for (uint32_t k = 1; k < p->wn; k++) p->w[k - 1] = p->w[k];
    p->wn--;
}

static int rawp_hdr_ok(const s2_rawp_t *p, const s2_raw_hdr_t *h)
{
    if (h->magic != S2_RAW_MAGIC || h->header_bytes != S2_RAW_HDR_BYTES || h->version != S2_RAW_VERSION) return 0;
    if (h->session_id != p->session || h->check != s2_raw_hdr_check(h)) return 0;
    if ((h->len & 7u) != 0u || h->len > (4u << 20)) return 0;
    if ((h->flags & S2_RAW_F_STAT) && h->len != S2_RAW_STAT_BYTES) return 0;
    if ((h->flags & S2_RAW_F_END) && h->len != S2_RAW_END_BYTES) return 0;
    return 1;
}

static void rawp_header(s2_rawp_t *p, const s2_rawp_cb_t *cb)
{
    s2_raw_hdr_t h;
    uint8_t *d = (uint8_t *)&h;
    for (uint32_t k = 0; k < sizeof(h); k++) d[k] = p->w[k];
    p->wn = 0u;
    p->in_garbage = 0;
    p->records++;
    if (p->have_seq && h.seq != p->next_seq) {
        p->seq_gaps++;
        if (!(h.flags & S2_RAW_F_DATA) && cb->on_gap) cb->on_gap(cb->user, 0u, S2_RAWP_GAP_SEQ);
    }
    int seq_gap = p->have_seq && h.seq != p->next_seq;
    p->have_seq = 1;
    p->next_seq = h.seq + 1u;
    p->pay_left = h.len;
    p->ctl_n = 0u;
    p->ctl_len = h.len;
    if (h.flags & S2_RAW_F_DATA) {
        p->data_records++;
        if (h.flags & S2_RAW_F_TORN) {
            p->torn++;
            if (cb->on_gap) cb->on_gap(cb->user, 0u, S2_RAWP_GAP_TORN);
        }
        if (p->have_next && h.first_inst != p->next_inst) {
            uint64_t lost = h.first_inst > p->next_inst ? h.first_inst - p->next_inst : 0u;
            p->gap_events++;
            p->gap_inst += lost;
            if (cb->on_gap) cb->on_gap(cb->user, lost, (h.flags & S2_RAW_F_GAP) && !seq_gap ? S2_RAWP_GAP_SKIP : S2_RAWP_GAP_SEQ);
        } else if (seq_gap && cb->on_gap) {
            cb->on_gap(cb->user, 0u, S2_RAWP_GAP_SEQ);
        }
        p->carry_n = 0u;
        p->cur_inst = h.first_inst;
        p->next_inst = h.first_inst + h.len / 8u;
        p->have_next = 1;
        p->kind = K_DATA;
    } else if (h.flags & S2_RAW_F_STAT) {
        p->kind = K_STAT;
    } else if (h.flags & S2_RAW_F_END) {
        p->kind = K_END;
    } else {
        p->kind = K_SKIP;
    }
    if (p->pay_left == 0u) p->kind = K_NONE;
}

static void rawp_ctl_done(s2_rawp_t *p, const s2_rawp_cb_t *cb)
{
    if (p->kind == K_STAT) {
        s2_raw_stat_t st;
        uint8_t *d = (uint8_t *)&st;
        for (uint32_t k = 0; k < sizeof(st); k++) d[k] = p->ctl[k];
        p->stat_records++;
        if (cb->on_stat) cb->on_stat(cb->user, &st);
    } else if (p->kind == K_END) {
        p->ends++;
        if (cb->on_end) cb->on_end(cb->user, rd32(p->ctl));
    } else if (p->kind == K_WTFG3) {
        p->wtfg3++;
        if (cb->on_wtfg3) cb->on_wtfg3(cb->user, p->wtfg3_cmd, p->wtfg3_status, p->ctl, p->ctl_len);
    }
    p->kind = K_NONE;
}

static void rawp_emit(s2_rawp_t *p, const uint8_t *s, uint32_t ninst, const s2_rawp_cb_t *cb)
{
    if (ninst == 0u) return;
    if (cb->on_data) cb->on_data(cb->user, s, ninst, p->cur_inst);
    p->cur_inst += ninst;
    p->inst += ninst;
}

void s2_rawp_feed(s2_rawp_t *p, const uint8_t *buf, size_t n, const s2_rawp_cb_t *cb)
{
    while (n > 0u) {
        if (p->pay_left > 0u) {
            uint32_t take = p->pay_left;
            if ((size_t)take > n) take = (uint32_t)n;
            if (p->kind == K_DATA) {
                p->data_bytes += take;
                const uint8_t *s = buf;
                uint32_t left = take;
                if (p->carry_n) {
                    while (p->carry_n < 8u && left) { p->carry[p->carry_n++] = *s++; left--; }
                    if (p->carry_n == 8u) { rawp_emit(p, p->carry, 1u, cb); p->carry_n = 0u; }
                }
                uint32_t whole = left / 8u;
                rawp_emit(p, s, whole, cb);
                s += whole * 8u;
                left -= whole * 8u;
                while (left) { p->carry[p->carry_n++] = *s++; left--; }
            } else if (p->kind == K_STAT || p->kind == K_END || p->kind == K_WTFG3) {
                for (uint32_t k = 0; k < take; k++)
                    if (p->ctl_n < sizeof(p->ctl)) p->ctl[p->ctl_n++] = buf[k];
            }
            buf += take;
            n -= take;
            p->pay_left -= take;
            if (p->pay_left == 0u && p->kind != K_DATA) rawp_ctl_done(p, cb);
            else if (p->pay_left == 0u) p->kind = K_NONE;
            continue;
        }
        /* header window: RAW1 records are 32 B, WTFG3 responses 16 B */
        uint32_t target = 32u;
        if (p->wn >= 4u && rd32(p->w) == RAWP_WTFG3_MAGIC) target = 16u;
        uint32_t take = p->wn < target ? target - p->wn : 0u;
        if ((size_t)take > n) take = (uint32_t)n;
        if (p->wn < 4u && take > 4u - p->wn) take = 4u - p->wn;     /* decide the size first */
        for (uint32_t k = 0; k < take; k++) p->w[p->wn++] = buf[k];
        buf += take;
        n -= take;
        if (p->wn < 4u) continue;
        uint32_t m = rd32(p->w);
        if (m != S2_RAW_MAGIC && m != RAWP_WTFG3_MAGIC) { rawp_shift(p, cb); continue; }
        if (m == RAWP_WTFG3_MAGIC) {
            if (p->wn < 16u) continue;
            uint32_t len = rd32(p->w + 12);
            if (len > 64u) { rawp_shift(p, cb); continue; }
            p->wtfg3_cmd = rd32(p->w + 4);
            p->wtfg3_status = rd32(p->w + 8);
            uint8_t extra[16];                 /* bytes past the 16-B header (after a shift) */
            uint32_t nx = p->wn - 16u;
            for (uint32_t k = 0; k < nx; k++) extra[k] = p->w[16u + k];
            p->wn = 0u;
            p->in_garbage = 0;
            p->ctl_n = 0u;
            p->ctl_len = len;
            p->kind = K_WTFG3;
            p->pay_left = len;
            if (len == 0u) rawp_ctl_done(p, cb);
            if (nx) s2_rawp_feed(p, extra, nx, cb);
            continue;
        }
        if (p->wn < 32u) continue;
        s2_raw_hdr_t h;
        uint8_t *d = (uint8_t *)&h;
        for (uint32_t k = 0; k < sizeof(h); k++) d[k] = p->w[k];
        if (!rawp_hdr_ok(p, &h)) { rawp_shift(p, cb); continue; }
        rawp_header(p, cb);
    }
}
