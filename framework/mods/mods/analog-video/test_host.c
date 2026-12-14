/*
 * test_host.c — Host unit & 4-stage pipeline integration tests for mod_analog_video.
 *
 * SPDX-License-Identifier: MIT
 *
 * Runs completely offline on host (Windows MSYS2 gcc or Linux/WSL gcc) with zero
 * device headers, zero hardware, and zero libm dependency:
 *   1. G3 build gate (e3t_zv902 32055 / 38460 fail-closed; rejects N3 & unknown).
 *   2. Band 4 NF conversion, G3 bandwidth guard (bw in {4,5}; rejects bw=3),
 *      and circular SHARERAM DMA wrap offset math.
 *   3. Config validation, analog-video.conf parser, and analog.cmd parser.
 *   4. State machine fault & recovery paths (unverified target, ping fail,
 *      tune fail, VOP open fail, SMPTE fallback).
 *   5. End-to-end 4-stage pipeline integration:
 *        synthetic 15.36 MSPS FM-CVBS NTSC I/Q (8-byte Sparrow2 SHARERAM layout
 *        on ANT3 with DC offset + circular wrap)
 *        -> Stage 1 BRINGUP (mock bulk10 CMD_PING)
 *        -> Stage 2 RXDFE_CAPTURE (CMD_SET_BW + CMD_TUNE_5G + CMD_IQ_CAPTURE)
 *        -> Stage 3 DEMOD_CVBS (REAL framework/sdr/fm_cvbs_demod.c)
 *        -> Stage 4 VOP_DISPLAY (REAL framework/sdr/dji_vop_display.c + mock VOP/ION)
 *        -> Clean teardown (dji_vop_close + CMD_RESTORE_DIGITAL + USB close).
 *
 * Host-only proof of orchestration, state transitions, and SDR->VOP glue.
 * Does NOT replace on-device hardware verification.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WTFG3_ANALOG_VIDEO_HOST_TEST 1
#define WTFG3_VOP_HOST_TEST          1
#include "analog_video.c"

/* ============================================================================
 * Minimal test harness
 * ============================================================================ */

static int g_checks   = 0;
static int g_failures = 0;

#define CHECK(cond) do {                                                      \
        g_checks++;                                                           \
        if (!(cond)) {                                                        \
            g_failures++;                                                     \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                     \
    } while (0)

/* ============================================================================
 * Mock VOP + ION kernel (minimal faithful mock for dji_vop_ops_t)
 * ============================================================================ */

#define MOCK_FD_ION        10
#define MOCK_FD_DISP       11
#define MOCK_FD_SHARE_BASE 100
#define MOCK_MAX_HANDLES   16

typedef struct {
    int     in_use;
    size_t  len;
    uint8_t *buf;
} mock_ion_buf_t;

typedef struct {
    /* Behavior knobs */
    int      fail_acquire_all;
    /* Counters / state */
    int      open_fds;
    int      ion_allocs;
    int      ion_frees;
    int      mmaps;
    int      munmaps;
    int      next_handle;
    int      query_calls;
    int      push_calls;
    int      release_calls;
    int      forbidden_ioctls; /* timing or port_enable must always stay 0 */
    int32_t  last_push_plane;
    int32_t  last_push_kapi_fmt;
    uint32_t last_push_w;
    uint32_t last_push_h;
    int32_t  last_blend_order;
    uint32_t last_scale_w;
    uint32_t last_scale_h;
    uint64_t inflight[8];
    int      n_inflight;
    mock_ion_buf_t bufs[MOCK_MAX_HANDLES];
} mock_vop_t;

static int mock_vop_open_dev(const char *path, int flags, void *user)
{
    (void)flags;
    mock_vop_t *m = (mock_vop_t *)user;
    if (strcmp(path, DJI_VOP_DEV_ION) == 0) {
        m->open_fds++;
        return MOCK_FD_ION;
    }
    if (strcmp(path, DJI_VOP_DEV_DISPLAY) == 0) {
        m->open_fds++;
        return MOCK_FD_DISP;
    }
    return DJI_VOP_ERR_ENOENT;
}

static int mock_vop_close_fd(int fd, void *user)
{
    mock_vop_t *m = (mock_vop_t *)user;
    if (fd == MOCK_FD_ION || fd == MOCK_FD_DISP || fd >= MOCK_FD_SHARE_BASE) {
        m->open_fds--;
        return 0;
    }
    return DJI_VOP_ERR_EINVAL;
}

static int mock_vop_ioctl(int fd, uint32_t req, void *arg, void *user)
{
    mock_vop_t *m = (mock_vop_t *)user;

    if (fd == MOCK_FD_ION) {
        if (req == DJI_ION_IOC_ALLOC) {
            dji_ion_alloc_data_t *a = (dji_ion_alloc_data_t *)arg;
            int h = ++m->next_handle;
            if (h <= 0 || h >= MOCK_MAX_HANDLES) return DJI_VOP_ERR_ENOMEM;
            uint8_t *mem = (uint8_t *)calloc(1u, (size_t)a->len);
            if (!mem) return DJI_VOP_ERR_ENOMEM;
            m->bufs[h].in_use = 1;
            m->bufs[h].len    = (size_t)a->len;
            m->bufs[h].buf    = mem;
            a->handle = h;
            m->ion_allocs++;
            return 0;
        }
        if (req == DJI_ION_IOC_FREE) {
            dji_ion_handle_data_t *hd = (dji_ion_handle_data_t *)arg;
            if (hd->handle > 0 && hd->handle < MOCK_MAX_HANDLES && m->bufs[hd->handle].in_use) {
                free(m->bufs[hd->handle].buf);
                m->bufs[hd->handle].buf    = NULL;
                m->bufs[hd->handle].in_use = 0;
                m->ion_frees++;
                return 0;
            }
            return DJI_VOP_ERR_EINVAL;
        }
        if (req == DJI_ION_IOC_SHARE) {
            dji_ion_fd_data_t *fd_d = (dji_ion_fd_data_t *)arg;
            fd_d->fd = MOCK_FD_SHARE_BASE + fd_d->handle;
            m->open_fds++;
            return 0;
        }
        if (req == DJI_ION_IOC_CUSTOM) {
            dji_ion_custom_data_t *cd = (dji_ion_custom_data_t *)arg;
            if (cd->cmd == DJI_ION_CUSTOM_GET_PA) {
                dji_ion_get_pa_t *pa = (dji_ion_get_pa_t *)(uintptr_t)cd->arg;
                int h = (int)pa->share_fd - MOCK_FD_SHARE_BASE;
                if (h <= 0 || h >= MOCK_MAX_HANDLES || !m->bufs[h].in_use) return DJI_VOP_ERR_EINVAL;
                pa->phys_addr = 0x80000000ULL + (uint64_t)h * 0x00200000ULL;
                pa->size      = (uint64_t)m->bufs[h].len;
                return 0;
            }
            if (cd->cmd == DJI_ION_CUSTOM_EXPORT_SHARE_HANDLE) {
                dji_ion_share_handle_t *sh = (dji_ion_share_handle_t *)(uintptr_t)cd->arg;
                sh->share_handle = 0x55aa0000ULL + (uint64_t)(uint32_t)sh->share_fd;
                return 0;
            }
            if (cd->cmd == DJI_ION_CUSTOM_PART_SYNC) {
                return 0;
            }
            return DJI_VOP_ERR_EINVAL;
        }
        return DJI_VOP_ERR_EINVAL;
    }

    if (fd == MOCK_FD_DISP) {
        /* Guard safety invariants: timing (0xc4204421) and port_enable (0xc4204430/31) */
        if (req == 0xc4204421u || req == 0xc4204430u || req == 0xc4204431u) {
            m->forbidden_ioctls++;
            return DJI_VOP_ERR_EPERM;
        }
        dji_disp_ioctl_buf_t *b = (dji_disp_ioctl_buf_t *)arg;
        switch (req) {
        case DJI_DISP_IOC_INIT:
        case DJI_DISP_IOC_CLOSE:
        case DJI_DISP_IOC_VOP_INIT:
        case DJI_DISP_IOC_VOP_CLOSE:
        case DJI_DISP_IOC_VOP_GET_VSYNC:
            return 0;
        case DJI_DISP_IOC_GET_FEATURE:
            m->query_calls++;
            if (b->hdr.vop_id == DJI_VOP_QUERY_ALL && b->hdr.plane_id == DJI_VOP_PLANE_QUERY_VOP) {
                b->feat_global.vop_nums   = 1u;
                b->feat_global.vop_bitmap = 0x1u;
                return 0;
            }
            if (b->hdr.plane_id == DJI_VOP_PLANE_QUERY_VOP) {
                b->feat_vop.vop_id_out    = (uint32_t)b->hdr.vop_id;
                b->feat_vop.plane_nums    = 5u;
                b->feat_vop.planes_bitmap = (1u << DJI_VOP_PLANE_VIDEO0) |
                                            (1u << DJI_VOP_PLANE_OSD0) |
                                            (1u << DJI_VOP_PLANE_GRAPH0);
                return 0;
            }
            b->feat_plane.plane_id_out = (uint32_t)b->hdr.plane_id;
            b->feat_plane.fmt_bitmap   = (1ULL << DJI_VOP_KAPI_NV12) |
                                         (1ULL << DJI_VOP_KAPI_ARGB8888) |
                                         (1ULL << DJI_VOP_KAPI_Y_ONLY);
            b->feat_plane.caps         = (b->hdr.plane_id == DJI_VOP_PLANE_VIDEO0) ? DJI_VOP_CAP_SCALE : 0u;
            return 0;
        case DJI_DISP_IOC_OVL_ACQUIRE:
            if (m->fail_acquire_all) return DJI_VOP_ERR_EBUSY;
            return 0;
        case DJI_DISP_IOC_OVL_SET_BLENDING:
            m->last_blend_order = b->blending.order;
            return 0;
        case DJI_DISP_IOC_OVL_SET_SCALE:
            m->last_scale_w = b->scale.hsize;
            m->last_scale_h = b->scale.vsize;
            return 0;
        case DJI_DISP_IOC_OVL_SET_CROP:
            return 0;
        case DJI_DISP_IOC_OVL_PUSH_FRAME:
            m->push_calls++;
            m->last_push_plane    = b->hdr.plane_id;
            m->last_push_kapi_fmt = b->push_frame.kapi_fmt;
            m->last_push_w        = b->push_frame.width;
            m->last_push_h        = b->push_frame.height;
            if (m->n_inflight < 8) {
                m->inflight[m->n_inflight++] = b->push_frame.user_cookie;
            }
            return 0;
        case DJI_DISP_IOC_OVL_POP_FRAME:
            b->pop_release.num_frames = 0u;
            if (m->n_inflight > 1) {
                b->pop_release.num_frames = 1u;
                b->pop_release.cookies[0] = m->inflight[0];
                for (int i = 1; i < m->n_inflight; i++) m->inflight[i - 1] = m->inflight[i];
                m->n_inflight--;
            }
            return 0;
        case DJI_DISP_IOC_OVL_RELEASE:
            m->release_calls++;
            b->pop_release.num_frames = (uint32_t)m->n_inflight;
            for (int i = 0; i < m->n_inflight && i < (int)DJI_VOP_MAX_POP_FRAMES; i++) {
                b->pop_release.cookies[i] = m->inflight[i];
            }
            m->n_inflight = 0;
            return 0;
        default:
            return DJI_VOP_ERR_EINVAL;
        }
    }
    return DJI_VOP_ERR_EINVAL;
}

static void *mock_vop_mmap(size_t len, int prot, int flags, int fd, int64_t offset, void *user)
{
    (void)len; (void)prot; (void)flags; (void)offset;
    mock_vop_t *m = (mock_vop_t *)user;
    int h = fd - MOCK_FD_SHARE_BASE;
    if (h <= 0 || h >= MOCK_MAX_HANDLES || !m->bufs[h].in_use) return NULL;
    m->mmaps++;
    return m->bufs[h].buf;
}

static int mock_vop_munmap(void *addr, size_t len, void *user)
{
    (void)addr; (void)len;
    mock_vop_t *m = (mock_vop_t *)user;
    m->munmaps++;
    return 0;
}

static void mock_vop_sleep_ms(uint32_t ms, void *user) { (void)ms; (void)user; }
static uint64_t mock_vop_now_us(void *user) { (void)user; return 1000000ULL; }

static dji_vop_ops_t make_mock_vop_ops(mock_vop_t *m)
{
    dji_vop_ops_t ops;
    ops.open_dev   = mock_vop_open_dev;
    ops.close_fd   = mock_vop_close_fd;
    ops.ioctl_fd   = mock_vop_ioctl;
    ops.mmap_fd    = mock_vop_mmap;
    ops.munmap_mem = mock_vop_munmap;
    ops.sleep_ms   = mock_vop_sleep_ms;
    ops.now_us     = mock_vop_now_us;
    ops.user       = m;
    return ops;
}

/* ============================================================================
 * Mock Sparrow2 usb0bulk10 radio backend
 * ============================================================================ */

typedef struct {
    int            fail_bringup;
    int            fail_ping;
    int            fail_tune;
    int            open_count;
    int            close_count;
    int            ping_calls;
    int            set_bw_calls;
    int            tune_calls;
    int            capture_calls;
    int            restore_calls;
    int            health_frames;
    uint32_t       last_bw;
    uint32_t       last_nf;
    uint32_t       last_cap_a0;
    uint32_t       last_cap_a1;
    uint32_t       last_cap_a2;
    uint32_t       last_cap_a3;
    uint64_t       fake_clock_us;
    const uint8_t *synth_iq;
    uint32_t       synth_iq_len;
    uint32_t       synth_status_reg;
} mock_radio_t;

static int mock_r_bringup(void *user)
{
    mock_radio_t *r = (mock_radio_t *)user;
    return r->fail_bringup ? AV_ERR_BRINGUP_REQUIRED : AV_OK;
}

static int mock_r_open(void *user)
{
    mock_radio_t *r = (mock_radio_t *)user;
    r->open_count++;
    return AV_OK;
}

static void mock_r_close(void *user)
{
    mock_radio_t *r = (mock_radio_t *)user;
    r->close_count++;
}

static int mock_r_cmd(void *user, uint32_t cmd,
                      uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                      av_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
                      uint32_t timeout_ms)
{
    (void)timeout_ms;
    mock_radio_t *r = (mock_radio_t *)user;
    rsp->magic  = AV_WTFG3_MAGIC;
    rsp->cmd    = cmd;
    rsp->status = 0u;
    rsp->len    = 0u;

    switch (cmd) {
    case AV_CMD_PING:
        r->ping_calls++;
        if (r->fail_ping) {
            rsp->status = 1u;
        }
        return AV_OK;
    case AV_CMD_SET_BW:
        r->set_bw_calls++;
        r->last_bw = a0;
        return AV_OK;
    case AV_CMD_TUNE_5G:
        r->tune_calls++;
        r->last_nf = a0;
        return r->fail_tune ? AV_ERR_RF_TUNE : AV_OK;
    case AV_CMD_IQ_CAPTURE:
        r->capture_calls++;
        r->last_cap_a0 = a0;
        r->last_cap_a1 = a1;
        r->last_cap_a2 = a2;
        r->last_cap_a3 = a3;
        if (r->synth_iq && r->synth_iq_len <= max_len) {
            memcpy(payload, r->synth_iq, r->synth_iq_len);
            rsp->len    = r->synth_iq_len;
            rsp->status = r->synth_status_reg;
            return AV_OK;
        }
        /* Return low-amplitude noise if no synthetic IQ provided */
        if (max_len >= 8192u) {
            memset(payload, 0, 8192u);
            rsp->len = 8192u;
            return AV_OK;
        }
        return AV_ERR_USB_IO;
    case AV_CMD_RESTORE_DIGITAL:
        r->restore_calls++;
        return AV_OK;
    default:
        return AV_ERR_INVAL;
    }
}

static uint64_t mock_r_now(void *user)
{
    mock_radio_t *r = (mock_radio_t *)user;
    r->fake_clock_us += 16667ULL;
    return r->fake_clock_us;
}

static void mock_r_sleep(uint32_t ms, void *user) { (void)ms; (void)user; }

static void mock_r_health(void *user)
{
    mock_radio_t *r = (mock_radio_t *)user;
    r->health_frames++;
}

static av_radio_ops_t make_mock_radio_ops(mock_radio_t *r)
{
    av_radio_ops_t ops;
    ops.ensure_bringup  = mock_r_bringup;
    ops.open_bulk10     = mock_r_open;
    ops.close_bulk10    = mock_r_close;
    ops.s2_cmd          = mock_r_cmd;
    ops.now_us          = mock_r_now;
    ops.sleep_ms        = mock_r_sleep;
    ops.on_frame_pushed = mock_r_health;
    ops.user            = r;
    return ops;
}

/* ============================================================================
 * Synthetic 15.36 MSPS FM-CVBS NTSC generator (8-byte Sparrow2 SHARERAM layout)
 * Zero libm: reuses fast_sinf / fast_cosf already brought in by fm_cvbs_demod.c.
 * ============================================================================ */

static void synth_ntsc_sparrow2_iq(uint8_t *out_buf, uint32_t nbytes,
                                   uint32_t wrap_off, int use_ant3,
                                   int16_t dc_i, int16_t dc_q)
{
    uint32_t npairs = nbytes / 8u;
    uint32_t wrap_pairs = (wrap_off / 8u) % npairs;
    const float fs = 15360000.0f;
    const float line_us = 63.5555f;
    const float samples_per_line = fs * (line_us * 1e-6f); /* ~976.21 */
    const float df_per_ire = (4.0e6f / 140.0f);            /* ~4 MHz p-p FM deviation */
    float phase = 0.0f;

    memset(out_buf, 0, nbytes);
    int16_t *dst = (int16_t *)(void *)out_buf;

    for (uint32_t n = 0u; n < npairs; n++) {
        float line_f = (float)n / samples_per_line;
        int line = (int)line_f;
        float t_us = (line_f - (float)line) * line_us;

        /* NTSC composite baseband in IRE [-40 .. +100]:
         *   lines 0..2: broad V-sync pulses (~27 us at -40 IRE)
         *   lines 3..19: vertical blanking (H-sync + 0 IRE)
         *   lines 20..260: H-sync (-40 IRE, 4.7 us) + back porch (0 IRE) +
         *                  active 8-bar luma staircase (15..95 IRE). */
        float ire = 0.0f;
        if (line < 3) {
            ire = (t_us < 27.1f || (t_us >= 31.8f && t_us < 58.9f)) ? -40.0f : 0.0f;
        } else if (t_us < 4.7f) {
            ire = -40.0f; /* H-sync tip */
        } else if (t_us < 9.4f) {
            ire = 0.0f;   /* back porch */
        } else if (line >= 20 && t_us < 62.0f) {
            int bar = (int)(((t_us - 9.4f) / 52.6f) * 8.0f);
            if (bar < 0) bar = 0;
            if (bar > 7) bar = 7;
            ire = 95.0f - (float)bar * 11.0f;
        } else {
            ire = 0.0f;
        }

        /* Standard FPV FM polarity: sync = lower freq, white = higher freq */
        float freq_hz = (ire - 30.0f) * df_per_ire;
        phase += TWO_PI_F * freq_hz / fs;
        if (phase > PI_F)  phase -= TWO_PI_F;
        if (phase < -PI_F) phase += TWO_PI_F;

        int16_t si = (int16_t)(fast_cosf(phase) * 2400.0f) + dc_i;
        int16_t sq = (int16_t)(fast_sinf(phase) * 2400.0f) + dc_q;

        /* Place sample into circularly wrapped SHARERAM position */
        uint32_t phys_idx = (wrap_pairs + n) % npairs;
        uint32_t slot = use_ant3 ? 2u : 0u;
        dst[4u * phys_idx + slot + 0u] = si;
        dst[4u * phys_idx + slot + 1u] = sq;
    }
}

/* ============================================================================
 * Unit & integration test suites
 * ============================================================================ */

static void test_g3_build_gate(void)
{
    /* Verify stage name mapping for all declared pipeline stages */
    CHECK(strcmp(av_stage_name(AV_STAGE_IDLE), "IDLE") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_BRINGUP), "BRINGUP") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_RXDFE_CAPTURE), "RXDFE_CAPTURE") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_DEMOD_CVBS), "DEMOD_CVBS") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_VOP_DISPLAY), "VOP_DISPLAY") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_STOPPING), "STOPPING") == 0);
    CHECK(strcmp(av_stage_name(AV_STAGE_FAULT), "FAULT") == 0);
    CHECK(strcmp(av_stage_name((av_stage_t)99), "UNKNOWN") == 0);

    av_build_info_t info;

    const char *g3_1400 =
        "ro.product.device=e3t_zv902\n"
        "ro.build.version.incremental=32055\n";
    CHECK(av_check_g3_buildprop(g3_1400, &info) == 1);
    CHECK(info.supported == 1);
    CHECK(info.incremental == 32055u);
    CHECK(strcmp(info.device, "e3t_zv902") == 0);

    const char *g3_1600 =
        "ro.build.version.incremental=38460\r\n"
        "ro.product.device=e3t_zv902\r\n";
    CHECK(av_check_g3_buildprop(g3_1600, &info) == 1);
    CHECK(info.incremental == 38460u);

    /* N3 must be rejected (G3-only scope) */
    const char *n3_0900 =
        "ro.product.device=e3t_zv300\n"
        "ro.build.version.incremental=29024\n";
    CHECK(av_check_g3_buildprop(n3_0900, &info) == 0);
    CHECK(info.supported == 0);

    /* Unknown G3 build must fail closed */
    const char *g3_unknown =
        "ro.product.device=e3t_zv902\n"
        "ro.build.version.incremental=99999\n";
    CHECK(av_check_g3_buildprop(g3_unknown, &info) == 0);
    CHECK(av_check_g3_buildprop(NULL, &info) == 0);
}

static void test_rf_math_and_wrap(void)
{
    /* Band 4 expanded edges & Raceband channels */
    CHECK(av_mhz_to_nf(5470u) == 0x08ecu);
    CHECK(av_mhz_to_nf(5658u) == 0x09a8u); /* R1 */
    CHECK(av_mhz_to_nf(5806u) == 0x0a3cu); /* R5 */
    CHECK(av_mhz_to_nf(5917u) == 0x0aabu); /* R8 */
    CHECK(av_mhz_to_nf(5969u) == 0x0adfu);
    /* Lower 5G sub-band */
    CHECK(av_mhz_to_nf(5130u) == 0x0810u);
    CHECK(av_mhz_to_nf(5249u) == 0x0887u);
    /* Out-of-band rejected */
    CHECK(av_mhz_to_nf(5469u) == 0u);
    CHECK(av_mhz_to_nf(5970u) == 0u);
    CHECK(av_mhz_to_nf(2400u) == 0u);

    /* G3 bandwidth safety: only {4, 5}; bw=3 MUST be rejected */
    CHECK(av_bw_to_sample_rate(4u) == 15360000u);
    CHECK(av_bw_to_sample_rate(5u) == 30720000u);
    CHECK(av_bw_to_sample_rate(3u) == 0u);
    CHECK(av_bw_to_sample_rate(0u) == 0u);

    /* G3 SHARERAM window invariants (must avoid L1C/RXDFE 0x731d8000..0x73277fff and DMA Ch0 0x733c0000+) */
    CHECK(AV_SHARERAM_IQ_BASE == 0x73278000u);
    CHECK(AV_IQ_DUMP_MAX == 0x00140000u);
    CHECK(AV_IQ_DEFAULT_BYTES == 0x00140000u);
    CHECK(AV_SHARERAM_IQ_BASE + AV_IQ_DUMP_MAX <= 0x733c0000u);

    /* Circular DMA wrap offset */
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, 0u) == 0u);
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, AV_SHARERAM_IQ_BASE + 0x00040000u) == 0u); /* bit0=0 */
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, (AV_SHARERAM_IQ_BASE + 0x00040005u) | 1u) == 0x00040000u);
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, (AV_SHARERAM_IQ_BASE + AV_IQ_DEFAULT_BYTES) | 1u) == 0u);
    /* Addresses inside the colliding N3/L1C/RXDFE range must yield 0 on G3 */
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, 0x731d8000u | 1u) == 0u);
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, 0x73200000u | 1u) == 0u);
    CHECK(av_calc_wrap_off(AV_IQ_DEFAULT_BYTES, 0x73277ff8u | 1u) == 0u);
}

static void test_config_and_cmd_parsers(void)
{
    av_config_t cfg;
    av_config_default(&cfg);
    CHECK(av_config_validate(&cfg) == AV_OK);

    CHECK(av_parse_config_line(&cfg, "# comment line") == 0);
    CHECK(av_parse_config_line(&cfg, "freq_mhz=5880") == 1);
    CHECK(cfg.freq_mhz == 5880u);
    CHECK(av_parse_config_line(&cfg, "bw_code=5") == 1);
    CHECK(cfg.bw_code == 5u && cfg.sample_rate_hz == 30720000u);
    CHECK(av_parse_config_line(&cfg, "bw_code=3") < 0); /* G3 guard */
    CHECK(cfg.bw_code == 5u);                           /* unchanged */
    CHECK(av_parse_config_line(&cfg, "ant=ant3") == 1 && cfg.ant_mode == AV_ANT_ANT3);
    CHECK(av_parse_config_line(&cfg, "color=0") == 1 && cfg.enable_color == 0);
    CHECK(av_parse_config_line(&cfg, "std=pal") == 1 && cfg.force_std == CVBS_STD_PAL);
    CHECK(av_parse_config_line(&cfg, "aspect=16:9") == 1 && cfg.vop_aspect == DJI_VOP_ASPECT_16_9);
    CHECK(av_parse_config_line(&cfg, "smpte_fallback=1") == 1 && cfg.allow_smpte_fallback == 1);
    CHECK(av_parse_config_line(&cfg, "freq_mhz=6100") < 0);
    CHECK(av_config_validate(&cfg) == AV_OK);

    /* Reject legacy N3 capture size (0x001e0000 > G3 max 0x00140000) */
    {
        av_config_t bad = cfg;
        bad.iq_bytes = 0x001e0000u;
        CHECK(av_config_validate(&bad) == AV_ERR_INVAL);
    }

    /* Command parser (analog.cmd contract) */
    av_cmd_action_t act = AV_CMD_ACT_NONE;
    CHECK(av_parse_cmd_line(&cfg, "set-mode analog band R ch 1 freq 5658", &act) == AV_OK);
    CHECK(act == AV_CMD_ACT_START_ANALOG && cfg.freq_mhz == 5658u);
    CHECK(av_parse_cmd_line(&cfg, "set-bw 4", &act) == AV_OK);
    CHECK(act == AV_CMD_ACT_RETUNE && cfg.bw_code == 4u && cfg.sample_rate_hz == 15360000u);
    CHECK(av_parse_cmd_line(&cfg, "set-bw 3", &act) < 0);
    CHECK(av_parse_cmd_line(&cfg, "set-antenna 1", &act) == AV_OK && cfg.ant_mode == AV_ANT_ANT2);
    CHECK(av_parse_cmd_line(&cfg, "set-aspect 4:3", &act) == AV_OK && cfg.vop_aspect == DJI_VOP_ASPECT_4_3);
    CHECK(av_parse_cmd_line(&cfg, "set-mode digital", &act) == AV_OK && act == AV_CMD_ACT_STOP_DIGITAL);
    CHECK(av_parse_cmd_line(&cfg, "status", &act) == AV_OK && act == AV_CMD_ACT_STATUS);
}

static void test_state_machine_faults_and_smpte(void)
{
    av_pipeline_t *p = (av_pipeline_t *)calloc(1u, sizeof(*p));
    uint8_t *iq = (uint8_t *)calloc(1u, 16384u);
    CHECK(p != NULL && iq != NULL);
    if (!p || !iq) { free(p); free(iq); return; }

    mock_vop_t mv;
    mock_radio_t mr;
    memset(&mv, 0, sizeof(mv));
    memset(&mr, 0, sizeof(mr));
    dji_vop_ops_t vops = make_mock_vop_ops(&mv);
    av_radio_ops_t rops = make_mock_radio_ops(&mr);

    av_config_t cfg;
    av_config_default(&cfg);
    cfg.iq_bytes = 8192u;

    /* 1. Unverified G3 target fails closed */
    av_pipeline_init(p, &cfg, &rops, &vops, iq, 16384u);
    CHECK(av_pipeline_start(p) == AV_ERR_UNSUPPORTED_TARGET);
    CHECK(p->stage == AV_STAGE_FAULT && p->fault_stage == AV_STAGE_BRINGUP);

    /* 2. Ping failure faults at Stage 1 without calling CMD_RESTORE_DIGITAL */
    mr.fail_ping = 1;
    p->g3_verified = 1;
    CHECK(av_pipeline_start(p) == AV_OK && p->stage == AV_STAGE_BRINGUP);
    CHECK(av_pipeline_step(p) == AV_ERR_BRINGUP_REQUIRED);
    CHECK(p->stage == AV_STAGE_FAULT && p->fault_stage == AV_STAGE_BRINGUP);
    av_stage_stop(p);
    CHECK(p->stage == AV_STAGE_IDLE);
    CHECK(mr.close_count == 1 && mr.restore_calls == 0);

    /* 3. VOP open failure (all planes busy) faults at Stage 4 cleanly */
    mr.fail_ping = 0;
    mv.fail_acquire_all = 1;
    CHECK(av_pipeline_start(p) == AV_OK);
    CHECK(av_pipeline_step(p) == AV_OK && p->stage == AV_STAGE_RXDFE_CAPTURE);
    CHECK(av_pipeline_step(p) == AV_ERR_VOP_OPEN);
    CHECK(p->stage == AV_STAGE_FAULT && p->fault_stage == AV_STAGE_VOP_DISPLAY);
    av_stage_stop(p);
    CHECK(p->stage == AV_STAGE_IDLE && mv.open_fds == 0);
    CHECK(mr.restore_calls == 1); /* RF was tuned before VOP open failed */

    /* 4. SMPTE fallback path when RF buffer has no signal */
    mv.fail_acquire_all = 0;
    p->cfg.allow_smpte_fallback = 1;
    CHECK(av_pipeline_start(p) == AV_OK);
    CHECK(av_pipeline_step(p) == AV_OK && p->stage == AV_STAGE_RXDFE_CAPTURE);
    CHECK(av_pipeline_step(p) == AV_OK && p->stage == AV_STAGE_DEMOD_CVBS);
    CHECK(av_pipeline_step(p) == AV_OK && p->stage == AV_STAGE_VOP_DISPLAY);
    CHECK(p->last_demod.cvbs_locked == 0);
    CHECK(av_pipeline_step(p) == AV_OK && p->stage == AV_STAGE_RXDFE_CAPTURE);
    CHECK(p->frames_smpte_pushed == 1u);
    CHECK(mv.push_calls == 1 && mr.health_frames == 1);
    av_stage_stop(p);
    CHECK(mv.open_fds == 0 && mv.ion_allocs == mv.ion_frees && mv.mmaps == mv.munmaps);
    CHECK(mv.forbidden_ioctls == 0);

    free(iq);
    free(p);
}

static void test_end_to_end_synthetic_iq_cvbs_vop(void)
{
    av_pipeline_t *p = (av_pipeline_t *)calloc(1u, sizeof(*p));
    uint8_t *synth   = (uint8_t *)malloc(AV_IQ_DEFAULT_BYTES);
    uint8_t *iq_work = (uint8_t *)malloc(AV_IQ_DEFAULT_BYTES);
    CHECK(p != NULL && synth != NULL && iq_work != NULL);
    if (!p || !synth || !iq_work) { free(p); free(synth); free(iq_work); return; }

    /* Synthesize 10.67 ms (0x140000 B) @ 15.36 MSPS NTSC FM-CVBS on ANT3 with DC offset + circular wrap */
    const uint32_t wrap_off = 0x00078000u;
    synth_ntsc_sparrow2_iq(synth, AV_IQ_DEFAULT_BYTES, wrap_off, 1 /* ANT3 */, 420, -310);

    mock_vop_t mv;
    mock_radio_t mr;
    memset(&mv, 0, sizeof(mv));
    memset(&mr, 0, sizeof(mr));
    mr.synth_iq         = synth;
    mr.synth_iq_len     = AV_IQ_DEFAULT_BYTES;
    mr.synth_status_reg = (AV_SHARERAM_IQ_BASE + wrap_off) | 1u;

    dji_vop_ops_t vops  = make_mock_vop_ops(&mv);
    av_radio_ops_t rops = make_mock_radio_ops(&mr);

    av_config_t cfg;
    av_config_default(&cfg);
    cfg.freq_mhz     = 5806u; /* Raceband R5 -> NF 0x0a3c */
    cfg.bw_code      = AV_BW_10MHZ;
    cfg.ant_mode     = AV_ANT_ANT3;
    cfg.enable_color = 0;     /* synthetic luma bars */
    cfg.force_std    = CVBS_STD_NTSC;

    av_pipeline_init(p, &cfg, &rops, &vops, iq_work, AV_IQ_DEFAULT_BYTES);
    p->g3_verified = 1;

    /* Start -> Stage 1: BRINGUP */
    CHECK(av_pipeline_start(p) == AV_OK);
    CHECK(p->stage == AV_STAGE_BRINGUP);
    CHECK(av_pipeline_step(p) == AV_OK);
    CHECK(mr.ping_calls == 1 && mr.open_count == 1);
    CHECK(p->stage == AV_STAGE_RXDFE_CAPTURE);

    /* Stage 2: RXDFE CAPTURE (also lazily configures RF + demod + VOP) */
    CHECK(av_pipeline_step(p) == AV_OK);
    CHECK(mr.set_bw_calls == 1 && mr.last_bw == AV_BW_10MHZ);
    CHECK(mr.tune_calls == 1 && mr.last_nf == 0x0a3cu);
    CHECK(mr.capture_calls == 1);
    CHECK(mr.last_cap_a0 == AV_RXDFE_CFG_TAP1);
    CHECK(mr.last_cap_a1 == AV_IQ_DEFAULT_BYTES);
    CHECK(mr.last_cap_a2 == AV_ANT_MASK_ANT3);
    CHECK(mr.last_cap_a3 == (AV_IQ_FLAG_WAIT_ACTIVE | 0xffffu));
    CHECK(p->last_iq.wrap_off == wrap_off);
    CHECK(p->last_iq.slot_offset_i16 == 2u); /* auto-selected ANT3 word1 */
    CHECK(p->last_iq.rms_x10 >= 1000u);
    CHECK(p->vop_ready == 1 && mv.query_calls > 0);
    CHECK(p->vop.plane_id == DJI_VOP_PLANE_VIDEO0);
    CHECK(mv.last_blend_order == 0);
    CHECK(mv.last_scale_w == 1440u && mv.last_scale_h == 1080u); /* 4:3 on 1920x1080 */
    CHECK(p->stage == AV_STAGE_DEMOD_CVBS);

    /* Stage 3: DEMOD CVBS (REAL fm_cvbs_demod.c across circularly wrapped buffer) */
    CHECK(av_pipeline_step(p) == AV_OK);
    CHECK(p->last_demod.cvbs_locked == 1);
    CHECK(p->last_demod.hsync_gain >= 140u); /* ~167 NTSC lines in 10.67 ms (0x140000 B) */
    CHECK(p->last_demod.out_w == CVBS_OUT_W && p->last_demod.out_h == 240u);
    CHECK(p->frames_demod_locked == 1u);
    CHECK(p->stage == AV_STAGE_VOP_DISPLAY);

    /* Stage 4: VOP DISPLAY (REAL dji_vop_display.c ARGB8888 -> NV12 + PUSH_FRAME) */
    CHECK(av_pipeline_step(p) == AV_OK);
    CHECK(p->frames_vop_pushed == 1u);
    CHECK(mv.push_calls == 1);
    CHECK(mv.last_push_plane == DJI_VOP_PLANE_VIDEO0);
    CHECK(mv.last_push_kapi_fmt == DJI_VOP_KAPI_NV12);
    CHECK(mv.last_push_w == 640u && mv.last_push_h == 240u);
    CHECK(mr.health_frames == 1);
    CHECK(p->stage == AV_STAGE_RXDFE_CAPTURE); /* loops back to capture */

    /* Verify actual NV12 luma pixels written into ION slot 0 have real contrast */
    const uint8_t *y_plane = (const uint8_t *)p->vop.ring[0].vaddr;
    CHECK(y_plane != NULL);
    if (y_plane) {
        uint8_t ymin = 255u, ymax = 0u;
        uint32_t row_off = 120u * p->vop.planes[0].stride;
        for (uint32_t x = 40u; x < 600u; x++) {
            uint8_t yv = y_plane[row_off + x];
            if (yv < ymin) ymin = yv;
            if (yv > ymax) ymax = yv;
        }
        CHECK((int)ymax - (int)ymin >= 60); /* 8-bar staircase survived FM->CVBS->NV12 */
    }

    /* Clean teardown: VOP drain/free + CMD_RESTORE_DIGITAL + USB close */
    av_stage_stop(p);
    CHECK(p->stage == AV_STAGE_IDLE);
    CHECK(p->vop_ready == 0 && p->radio_open == 0);
    CHECK(mv.release_calls == 1 && mv.n_inflight == 0);
    CHECK(mv.open_fds == 0 && mv.ion_allocs == 4 && mv.ion_frees == 4);
    CHECK(mv.mmaps == 4 && mv.munmaps == 4);
    CHECK(mv.forbidden_ioctls == 0);
    CHECK(mr.restore_calls == 1 && mr.close_count == 1);

    free(iq_work);
    free(synth);
    free(p);
}

int main(void)
{
    test_g3_build_gate();
    test_rf_math_and_wrap();
    test_config_and_cmd_parsers();
    test_state_machine_faults_and_smpte();
    test_end_to_end_synthetic_iq_cvbs_vop();

    printf("analog-video host test: %d checks, %d failures (%s)\n",
           g_checks, g_failures, g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
