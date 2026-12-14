/*
 * s2_fm_rx.h — Daemon-side FM-S8 receive session (phase 2, G3 only).
 *
 * SPDX-License-Identifier: MIT
 *
 * Glue between the M7 FM-S8 stream (s2_ap_hook_fm.h) and the CVBS decoder:
 *   CAPS/START (synchronous s2_usb_cmd) -> continuous async URBs (s2_usb_stream) ->
 *   lossless ring -> FMS8 parser (s2_fm_stream) -> fm_cvbs_process_fm_s8 -> publish a
 *   canvas per finished field (rate cap + backlog shedding) -> KEEPALIVE/STOP.
 * Fail-closed: any CAPS/START error, a measured M7 rate outside +/-3 % of 15.36 MHz,
 * an unexpected END, or no data for 1.5 s marks the session failed; the daemon then
 * stops it and goes back to the legacy burst capture. With a v2 hook the DMA rate is
 * lap-safe and the session also fails when that measure is not trustworthy
 * (m7-poll) or when the M7 keeps falling behind the DMA (m7-slow, >= 2 overruns per
 * STAT window, unless cfg.allow_slow).
 * Freestanding (no libc). USB and clock are injected, so host tests drive it fully.
 */

#ifndef WTFG3_S2_FM_RX_H
#define WTFG3_S2_FM_RX_H

#include <stddef.h>
#include <stdint.h>
#include "s2_usb_bulk.h"
#include "s2_usb_stream.h"
#include "s2_ring.h"
#include "s2_fm_s8.h"
#include "s2_fm_stream.h"
#include "fm_cvbs_demod.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S2_FM_RX_KEEPALIVE_US   1000000ull
#define S2_FM_RX_NODATA_US      1500000ull
#define S2_FM_RX_RATE_TOL_PPM   30000u      /* +/-3 % */
#define S2_FM_RX_CHUNK          4096u       /* decoder feed granularity (samples) */

typedef struct {
    const s2_usb_bulk_ops_t *ops;   /* NULL = default Linux syscalls */
    int       fd;                   /* claimed usb0bulk10 */
    uint64_t (*now_us)(void *user);
    void     (*sleep_us)(void *user, uint32_t us);   /* used by the bounded STOP wait */
    void     (*publish)(void *user, const fm_cvbs_demod_t *d, int valid);
    /* optional dedicated reader: spawn(fn,arg) runs fn(arg) on its own thread; NULL =
     * the reader is pumped from s2_fm_rx_service() (single-threaded). */
    int      (*spawn_reader)(void *user, int (*fn)(void *), void *arg);
    void     *user;
    uint32_t  max_fps;              /* publish cap (0 = every field) */
    /* v2 (hook CAPS version 2): */
    uint32_t  rate_hz;              /* 0/15360000, or 7680000 (needs S2_FM_FEAT_RATE_HALF) */
    uint32_t  kernel;               /* S2_FM_KERNEL_FAST (0), _REF (A/B), _LUT6 (division-free) */
    int       allow_slow;           /* 1 = keep the session when the M7 overruns (diagnosis) */
} s2_fm_rx_cfg_t;

typedef struct {
    s2_fm_rx_cfg_t cfg;
    fm_cvbs_demod_t *d;

    /* state */
    int         active;             /* streaming session open */
    int         failed;             /* fail-closed: daemon must stop + fall back */
    const char *reason;             /* last failure / transport reason */
    uint32_t    session;
    uint32_t    ant_mask;
    uint32_t    word_sel;
    uint32_t    word_ac[2];
    int         threaded;
    volatile int reader_done;

    s2_ustream_t       us;
    s2_ring_t          ring;
    s2_fms_parser_t    p;
    s2_fms8_stat_t     m7;
    uint32_t           m7_stats;
    /* v2: CAPS, STAT extension and host-clock cross-checks */
    uint32_t           caps_version;
    uint32_t           caps_feat;
    uint32_t           out_rate;    /* FM-S8 output rate of the session */
    s2_fms8_stat2_t    m7x;
    uint32_t           m7x_stats;
    uint32_t           prev_dma_overruns;
    uint64_t           stat_host_first_us, stat_host_last_us;
    uint32_t           stat_tick_first, stat_tick_last;
    uint64_t           dma_inst_after_first;   /* sum of dma_inst_win of STATs 2..N */

    /* stop handshake */
    int         end_seen;
    uint32_t    end_reason;
    int         ack_seen;

    /* field accounting */
    uint32_t    vsync_at_last_field;
    uint64_t    fields_total;
    uint64_t    valid_fields;
    uint64_t    degraded_fields;
    uint64_t    published_fields;
    uint64_t    publish_skipped;

    /* timing */
    uint64_t    start_us, last_data_us, last_keepalive_us, last_pub_us, next_pub_us;
    uint64_t    win_us, win_bytes, win_fields, win_pub;
    uint32_t    bytes_per_s, fields_per_s, published_per_s;
    uint64_t    seen_bytes;
} s2_fm_rx_t;

/* CAPS probe (synchronous). Returns 0 when the hook offers FM-S8 v1 at 15.36 MHz. */
int s2_fm_rx_caps(const s2_fm_rx_cfg_t *cfg, uint32_t caps_out[8]);

/* START a session on a single-antenna mask and begin streaming. urb_bufs must hold
 * nurbs*urb_bytes, ring_buf ring_cap (power of two). d is (re)initialised for FM-S8
 * colour at 15.36 MHz with `std` forced/auto. Returns 0 or -1 (rx->reason set). */
int s2_fm_rx_start(s2_fm_rx_t *rx, const s2_fm_rx_cfg_t *cfg, fm_cvbs_demod_t *d,
                   uint8_t *urb_bufs, uint32_t nurbs, uint32_t urb_bytes,
                   uint8_t *ring_buf, uint64_t ring_cap, uint32_t ant_mask, cvbs_std_t std);

/* Pump (if not threaded), parse and decode up to budget_bytes; keepalive; watchdogs.
 * Returns 0 while healthy, -1 when the session failed (call s2_fm_rx_stop). */
int s2_fm_rx_service(s2_fm_rx_t *rx, uint32_t budget_bytes);

/* STOP handshake (END + ACK, bounded), cancel/reap every URB, join the reader. After
 * this, synchronous s2_usb_cmd() is safe again. Returns 0 when cleanly drained. */
int s2_fm_rx_stop(s2_fm_rx_t *rx, uint32_t timeout_ms);

/* Reader thread body (used through cfg.spawn_reader). */
int s2_fm_rx_reader_main(void *rx);

/* Append FM transport telemetry as key=value lines. Returns new end pointer. */
char *s2_fm_rx_status(const s2_fm_rx_t *rx, char *p, char *end);

/* CAPS (accepts version 1 and 2); caps_out[7] holds the v2 feature bits (0 on v1). */
int s2_fm_rx_caps_any(const s2_fm_rx_cfg_t *cfg, uint32_t caps_out[8]);

/* DIAG (idle only, synchronous, ~0.5 s): flags = S2_FM_DIAG_CACHED to add the cached
 * bench; ant_mask = single antenna for the DMA probe (0 = none). Returns 0 or -1
 * (hook without CAPS v2/DIAG, I/O error, bad reply). */
int s2_fm_rx_diag(const s2_fm_rx_cfg_t *cfg, uint32_t flags, uint32_t ant_mask,
                  uint32_t d[S2_FM_DIAG_WORDS]);

/* DIAG reply as key=value lines, with derived MHz, DMA rate and cycle budget. */
char *s2_fm_rx_diag_str(const uint32_t d[S2_FM_DIAG_WORDS], char *p, char *end);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_FM_RX_H */
