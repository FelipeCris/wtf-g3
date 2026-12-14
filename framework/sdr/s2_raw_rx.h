/*
 * s2_raw_rx.h — Daemon-side RAW1 session: continuous zero-copy I/Q from the hook, FM
 * discrimination and CVBS decoding on the A53 (G3 only).
 *
 * SPDX-License-Identifier: MIT
 *
 *   CAPS/START (synchronous) -> async URBs (s2_usb_stream) -> lossless ring -> RAW1 parser
 *   -> one antenna word per instant -> integer FM discriminator (s2_fm_s8.h, the kernel the
 *   M7 runs in FM-S8 mode, here compiled for the A53) -> fm_cvbs_process_fm_s8 -> publish.
 * Bench mode (cfg.bench) skips the decode: it only measures throughput, gaps and drops.
 * Fail-closed (the daemon stops the session and returns to the legacy burst capture):
 * CAPS/START refused, no data 1.5 s, END(lease/usb/dma), STAT not lap-safe (raw-poll), DMA
 * rate outside +/-3 % (raw-rate), the hook falling behind the DMA (raw-slow, >= 2 overruns
 * per STAT window) or the host ring dropping URBs (raw-host-slow); the last two can be kept
 * for diagnosis with cfg.allow_slow. Design: docs/temas/ANALOG_RAW_A53.md.
 * Freestanding (no libc). USB, clocks and threads are injected for host tests.
 */

#ifndef WTFG3_S2_RAW_RX_H
#define WTFG3_S2_RAW_RX_H

#include <stddef.h>
#include <stdint.h>
#include "s2_usb_bulk.h"
#include "s2_usb_stream.h"
#include "s2_ring.h"
#include "s2_raw_iq.h"
#include "s2_raw_stream.h"
#include "s2_fm_s8.h"
#include "fm_cvbs_demod.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S2_RAW_RX_KEEPALIVE_US  1000000ull
#define S2_RAW_RX_NODATA_US     1500000ull
#define S2_RAW_RX_RATE_TOL_PPM  30000u
#define S2_RAW_RX_BLOCK         4096u      /* instants per gather/discriminate step */

typedef struct {
    const s2_usb_bulk_ops_t *ops;   /* NULL = default Linux syscalls */
    int       fd;
    uint64_t (*now_us)(void *user);
    void     (*sleep_us)(void *user, uint32_t us);
    uint64_t (*cpu_us)(void *user);  /* CPU time of the decoding thread (NULL = wall clock) */
    void     (*publish)(void *user, const fm_cvbs_demod_t *d, int valid);
    int      (*spawn_reader)(void *user, int (*fn)(void *), void *arg);
    void     *user;
    uint32_t  max_fps;
    uint32_t  batch;                /* ring bytes per DATA header (0 = hook default) */
    int       bigwrite;             /* ask the hook for whole-batch DEV_WRITEs (experimental) */
    int       allow_slow;           /* keep the session on raw-slow / raw-host-slow */
    int       bench;                /* 1 = no decoding (throughput bench) */
} s2_raw_rx_cfg_t;

typedef struct {
    s2_raw_rx_cfg_t cfg;
    fm_cvbs_demod_t *d;
    int         active, failed, threaded;
    const char *reason;
    volatile int reader_done;
    uint32_t    session, ant_mask, word, batch, caps_feat;
    uint32_t    word_ac[2];

    s2_ustream_t us;
    s2_ring_t    ring;
    s2_rawp_t    p;

    /* A53 FM discriminator state (same integer kernel as the M7 FM-S8 mode) */
    s2_fm_s8_state_t fm;
    int32_t     dc_si, dc_sq;
    uint32_t    dc_n;
    uint32_t    g[S2_RAW_RX_BLOCK] __attribute__((aligned(16)));
    int8_t      s8[S2_RAW_RX_BLOCK] __attribute__((aligned(16)));

    /* hook STAT */
    s2_raw_stat_t m7;
    uint32_t    m7_stats, m7_judged, prev_overruns, last_stat_tick;
    uint64_t    m7_dma_total, m7_sent_total;
    uint64_t    prev_drops;

    int         end_seen, ack_seen;
    uint32_t    end_reason;

    /* fields */
    uint32_t    vsync_at_last_field;
    uint64_t    fields_total, valid_fields, degraded_fields, published_fields, publish_skipped;
    uint64_t    disc_samples;

    /* timing */
    uint64_t    start_us, last_data_us, last_keepalive_us, last_pub_us, next_pub_us;
    uint64_t    win_us, win_bytes, win_inst, win_fields, win_pub, win_cpu;
    uint64_t    seen_bytes, cpu_total;
    uint32_t    bytes_per_s, inst_per_s, fields_per_s, published_per_s;
    uint32_t    dsp_load_permille, dsp_us_per_field;
    int         rt_reader, rt_dsp;  /* set by the daemon: 1 = SCHED_FIFO granted */
} s2_raw_rx_t;

int  s2_raw_rx_caps(const s2_raw_rx_cfg_t *cfg, uint32_t caps_out[8]);
int  s2_raw_rx_start(s2_raw_rx_t *rx, const s2_raw_rx_cfg_t *cfg, fm_cvbs_demod_t *d,
                     uint8_t *urb_bufs, uint32_t nurbs, uint32_t urb_bytes,
                     uint8_t *ring_buf, uint64_t ring_cap, uint32_t ant_mask, cvbs_std_t std);
int  s2_raw_rx_service(s2_raw_rx_t *rx, uint32_t budget_bytes);
int  s2_raw_rx_stop(s2_raw_rx_t *rx, uint32_t timeout_ms);
int  s2_raw_rx_reader_main(void *rx);
char *s2_raw_rx_status(const s2_raw_rx_t *rx, char *p, char *end);
/* Bench summary (key=value lines + verdict) over `wall_us` of streaming. */
char *s2_raw_rx_bench_str(const s2_raw_rx_t *rx, uint64_t wall_us, char *p, char *end);

#ifdef __cplusplus
}
#endif

#endif /* WTFG3_S2_RAW_RX_H */
