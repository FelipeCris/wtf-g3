/*
 * mod_analog_video — Skeleton plugin for internal 5.8 GHz analog video on
 * DJI Goggles 3 (e3t_zv902, fw 01.00.1400 / 01.00.1600).
 *
 * SPDX-License-Identifier: MIT
 *
 * Loaded as a standard plugin by framework/mods/loader/loader.c (self_lib) via
 * wtfg3_mod_entry(). Orchestrates the 4-stage pipeline by reusing existing
 * framework/sdr/ building blocks rather than reimplementing DSP or VOP ioctls:
 *
 *   Stage 1 (AV_STAGE_BRINGUP):       G3 build gate + Sparrow2 AP hook liveness
 *                                     check (usb0bulk10, 2ca3:1020 iface 10).
 *                                     Reference: framework/sdr/s2_ap_bringup.py,
 *                                     framework/sdr/s2_ap_hook.c.
 *   Stage 2 (AV_STAGE_RXDFE_CAPTURE): Band 4 tune (CMD_SET_BW in {4,5},
 *                                     CMD_TUNE_5G) + single-antenna 15.36 MSPS
 *                                     RXDFE I/Q capture (CMD_IQ_CAPTURE).
 *                                     Reference: framework/sdr/s2_usb3_ctl.c,
 *                                     framework/sdr/s2_sdr_daemon.c.
 *   Stage 3 (AV_STAGE_DEMOD_CVBS):    Direct reuse of fm_cvbs_init() and
 *                                     fm_cvbs_process_i16_strided() from
 *                                     framework/sdr/fm_cvbs_demod.{h,c}.
 *   Stage 4 (AV_STAGE_VOP_DISPLAY):   Direct reuse of dji_vop_cfg_default(),
 *                                     dji_vop_query_features(), dji_vop_open(),
 *                                     dji_vop_push_argb(), dji_vop_close() from
 *                                     framework/sdr/dji_vop_display.{h,c} +
 *                                     wtfg3_health_frame() from api.h.
 *
 * Build compatibility:
 *   - Single-TU plugin builders (Build-Plugin.ps1, Build-ModsBundle.ps1):
 *     embeds fm_cvbs_demod.c and dji_vop_display.c directly with hidden
 *     visibility so only wtfg3_mod_entry is exported and zero SDR symbols are
 *     left undefined.
 *   - Multi-TU builds (Makefile / build.sh): pass -DWTFG3_ANALOG_VIDEO_EXTERNAL_SDR
 *     and link ../../../sdr/fm_cvbs_demod.c ../../../sdr/dji_vop_display.c.
 *   - Host tests (test_host.c): define WTFG3_ANALOG_VIDEO_HOST_TEST and
 *     WTFG3_VOP_HOST_TEST to test pure logic + synthetic I/Q -> CVBS -> mock VOP
 *     end-to-end without device headers or hardware.
 *
 * Scope: DJI Goggles 3 (e3t_zv902, builds 32055 / 38460) only; fail-closed on
 * unsupported devices/builds. Untested on physical hardware.
 */

#ifndef WTFG3_ANALOG_VIDEO_HOST_TEST
#define _GNU_SOURCE
#endif

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Reused SDR modules (headers always included; .c embedded unless multi-TU). */
#include "../../../sdr/s2_shareram.h"
#include "../../../sdr/s2_diversity.h"
#include "../../../sdr/s2_usb_bulk.h"
#include "../../../sdr/fm_cvbs_demod.h"
#include "../../../sdr/dji_vop_display.h"

#ifndef WTFG3_ANALOG_VIDEO_EXTERNAL_SDR
#ifdef WTFG3_ANALOG_VIDEO_HOST_TEST
#ifndef S2_USB_BULK_HOST_TEST
#define S2_USB_BULK_HOST_TEST 1
#endif
#endif
#include "../../../sdr/s2_usb_bulk.c"
#include "../../../sdr/fm_cvbs_demod.c"
#include "../../../sdr/dji_vop_display.c"
#endif

#ifndef WTFG3_ANALOG_VIDEO_HOST_TEST
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "../../api.h"
#endif

/* ============================================================================
 * Constants: Sparrow2 USB 3.0 (usb0bulk10) & RXDFE protocol (from RE / sdr/)
 * ============================================================================ */

#define AV_MOD_NAME                "analog-video"
#define AV_MOD_VERSION             "0.1.0"

/* Device-side state/flag paths following framework/mods/api.h conventions */
#define AV_STATE_DIR               "/data/local/tmp/wtfg3"
#define AV_RT_FLAG_PATH            AV_STATE_DIR "/rt-analog-video-on"
#define AV_PERSIST_FLAG_PATH       AV_STATE_DIR "/analog-video-on"
#define AV_CONF_PATH               AV_STATE_DIR "/analog-video.conf"
#define AV_CMD_PATH                AV_STATE_DIR "/analog.cmd"
#define AV_STATUS_PATH             AV_STATE_DIR "/analog-video.status"
#define AV_STATUS_TMP_PATH         AV_STATE_DIR "/analog-video.status.tmp"
#define AV_LOG_PATH                AV_STATE_DIR "/analog-video.log"

/* Sparrow2 USB 3.0 & wire protocol aliases (shared via framework/sdr/s2_usb_bulk.h) */
#define AV_VID_DJI                 S2_USB_VID_DJI
#define AV_PID_SPARROW2            S2_USB_PID_SPARROW2
#define AV_IFACE_BULK10            S2_USB_IFACE_BULK10
#define AV_EP_OUT                  S2_USB_EP_OUT
#define AV_EP_IN                   S2_USB_EP_IN

#define AV_WTFG3_MAGIC              S2_WTFG3_MAGIC
#define AV_CMD_PING                S2_CMD_PING
#define AV_CMD_IQ_CAPTURE          S2_CMD_IQ_CAPTURE
#define AV_CMD_TUNE_5G             S2_CMD_TUNE_5G
#define AV_CMD_SET_BW              S2_CMD_SET_BW
#define AV_CMD_SCAN_CH             S2_CMD_SCAN_CH
#define AV_CMD_IQ_STREAM_RAW       S2_CMD_IQ_STREAM_RAW
#define AV_CMD_RESTORE_DIGITAL     S2_CMD_RESTORE_DIGITAL

/* RXDFE capture parameters (G3-only SHARERAM window from s2_shareram.h:
 * 0x73278000, max 0x00140000 to avoid live L1C RAM 0x731d8000..0x731effff &
 * stock RXDFE buffer 0x73200000..0x73277fff; finding adopted from AnalG3N MIT / 0x796935) */
#define AV_RXDFE_CFG_TAP1          0x00103100u /* post-decimation baseband */
#define AV_SHARERAM_IQ_BASE        S2_IQ_DUMP_DST_G3
#define AV_IQ_DUMP_MAX             S2_IQ_DUMP_MAX_G3
#define AV_IQ_DEFAULT_BYTES        S2_IQ_CAPTURE_BYTES_G3 /* 163,840 pairs = 10.67 ms @ 15.36 MSPS */
#define AV_IQ_FLAG_WAIT_ACTIVE     0x80000000u /* wait out 60 ms O4 idle mute */
#define AV_ANT_MASK_ANT2           S2_ANT_MASK_ANT2 /* single-ant RXDFE2 (no ZOH dup) */
#define AV_ANT_MASK_ANT3           S2_ANT_MASK_ANT3 /* single-ant RXDFE3 (no ZOH dup) */
#define AV_ANT_MASK_RX0            S2_ANT_MASK_RX0  /* single-ant RXDFE0 (G3-only) */
#define AV_ANT_MASK_RX1            S2_ANT_MASK_RX1  /* single-ant RXDFE1 (G3-only) */

/* Stage 2 diversity & 3-stage FPV holdover tuning (matching s2_sdr_daemon.c) */
#define AV_HOLDOVER_SOFT_US        350000ULL        /* 350 ms micro-fade window */
#define AV_HOLDOVER_TOTAL_US       1500000ULL       /* 1500 ms total holdover before fallback */
#define AV_DIV_PROBE_FAST_N        6u               /* probe every 6 frames when weak (<-68 dBm) */
#define AV_DIV_PROBE_SLOW_N        18u              /* probe every 18 frames when strong (>=-68 dBm) */
#define AV_DIV_SCAN_CAP_BYTES      0x0003c000u      /* 2 ms on-die RSSI scan window */

/* Band 4 expanded range (5470.5..5969.5 MHz) & lower 5G sub-band */
#define AV_NF_LOW_MIN              0x0810u     /* 5130 MHz */
#define AV_NF_LOW_MAX              0x0887u     /* 5249 MHz */
#define AV_NF_BAND4_MIN            0x08ecu     /* 5470 MHz */
#define AV_NF_BAND4_MAX            0x0adfu     /* 5969 MHz */

/* Bandwidth codes allowed on G3 (bw=3 triggers L1C assert/reset on G3!) */
#define AV_BW_10MHZ                4u          /* 15.36 MSPS (ideal for analog FPV) */
#define AV_BW_20MHZ                5u          /* 30.72 MSPS */

/* Stage 1 on-device Sparrow2 G3 bringup paths & constants (mirroring s2_ap_bringup.py) */
#define AV_SPARROW2_ROOT           "/vendor/modem_firmware/sparrow2"
#define AV_NVRAM_ROOT              "/cali/sdr/nvram"
#define AV_PIGEON_TYPE_PATH        AV_NVRAM_ROOT "/pigeon_current_type"
#define AV_DIE_PROBE_PATH_1        AV_STATE_DIR "/die_probe"
#define AV_DIE_PROBE_PATH_2        "/data/local/tmp/die_probe"
#define AV_HOOK_BIN_PATH_1         AV_STATE_DIR "/s2_ap_hook_g3.bin"
#define AV_HOOK_BIN_PATH_2         "/data/local/tmp/s2_ap_hook.bin"
#define AV_BRINGUP_HELPER_PATH     AV_STATE_DIR "/s2_ap_bringup.sh"
#define AV_LK_UART_DEV             "/dev/ttyS1"
#define AV_HOOK_ITCM_MAX_BYTES     24576u      /* 24 KiB HOOK_ITCM in s2_ap_hook.ld */
#define AV_G3_OMC_CHECK_ADDR       0x00000894u
#define AV_G3_OMC_SLOT             0x00000898u
#define AV_G3_OMC_EXPECTED         "0000a625"
#define AV_G3_L1C_BAND4_CHECK      0x71047084u
#define AV_G3_L1C_BAND4_MAGIC      "0a8009eb"
#define AV_G3_STAGE_COUNT          12u

/* Verified IM*H v2 plain_checksum (@0x98, u32 LE) across G3 1400 & 1600 */
#define AV_IMH_PLAIN_CK_OFF        0x98u
#define AV_CK_ZA530_PRO_AP         0xbc2e9631u
#define AV_CK_ZA530_PRO_L1C        0x4e891ef0u
#define AV_CK_ZA530_LITE_AP        0xc529992du
#define AV_CK_ZA530_LITE_L1C       0x47831be8u
#define AV_CK_WA521_AP             0xada4fc24u
#define AV_CK_WA521_L1C            0x2bdb249cu
#define AV_CK_WA520_AP             0x97e878cau
#define AV_CK_WA520_L1C            0x88dc0350u

/* Error codes (negated) */
#define AV_OK                      0
#define AV_ERR_INVAL               (-1)
#define AV_ERR_UNSUPPORTED_TARGET  (-2)
#define AV_ERR_BRINGUP_REQUIRED    (-3)
#define AV_ERR_USB_OPEN            (-4)
#define AV_ERR_USB_IO              (-5)
#define AV_ERR_RF_TUNE             (-6)
#define AV_ERR_IQ_SHORT            (-7)
#define AV_ERR_VOP_OPEN            (-8)
#define AV_ERR_VOP_PUSH            (-9)
#define AV_ERR_NOMEM               (-10)
#define AV_ERR_STATE               (-11)

/* ============================================================================
 * Wire structs (shared via framework/sdr/s2_usb_bulk.h)
 * ============================================================================ */

typedef s2_wtfg3_req_t av_wtfg3_req_t;
typedef s2_wtfg3_rsp_t av_wtfg3_rsp_t;

/* ============================================================================
 * Pipeline stages, build gate, configuration & command types
 * ============================================================================ */

typedef enum {
    AV_STAGE_IDLE = 0,          /* Loaded, waiting for opt-in flag / analog mode */
    AV_STAGE_BRINGUP = 1,       /* Stage 1: G3 gate + Sparrow2 AP hook liveness  */
    AV_STAGE_RXDFE_CAPTURE = 2, /* Stage 2: BW/NF tune + RXDFE I/Q capture       */
    AV_STAGE_DEMOD_CVBS = 3,    /* Stage 3: fm_cvbs_demod I/Q -> ARGB8888 field  */
    AV_STAGE_VOP_DISPLAY = 4,   /* Stage 4: dji_vop_display push to OLED VOP     */
    AV_STAGE_STOPPING = 5,      /* Teardown: VOP close -> RESTORE_DIGITAL -> USB */
    AV_STAGE_FAULT = 6          /* Recoverable error; inspect fault_stage/err    */
} av_stage_t;

typedef enum {
    AV_ANT_AUTO = 0,            /* Automatic CMD_SCAN_CH diversity (ANT2/ANT3 + G3 RX0/RX1) */
    AV_ANT_ANT2 = 1,            /* RXDFE2 (mask 0x04)                                       */
    AV_ANT_ANT3 = 2,            /* RXDFE3 (mask 0x08)                                       */
    AV_ANT_RX0  = 3,            /* RXDFE0 (mask 0x01, G3-only)                              */
    AV_ANT_RX1  = 4             /* RXDFE1 (mask 0x02, G3-only)                              */
} av_ant_mode_t;

typedef enum {
    AV_CMD_ACT_NONE = 0,
    AV_CMD_ACT_START_ANALOG = 1,
    AV_CMD_ACT_STOP_DIGITAL = 2,
    AV_CMD_ACT_RETUNE = 3,
    AV_CMD_ACT_STATUS = 4
} av_cmd_action_t;

typedef struct {
    int      supported;         /* 1 only for G3 e3t_zv902 build 32055 or 38460  */
    uint32_t incremental;       /* 32055 (01.00.1400) or 38460 (01.00.1600)      */
    char     device[32];
} av_build_info_t;

typedef struct {
    const char *partition;
    char        path[160];
} av_g3_stage_entry_t;

typedef struct {
    char                effective_profile[36];
    char                stage_dir[128];
    av_g3_stage_entry_t stages[AV_G3_STAGE_COUNT];
    uint32_t            ap_idx;
    uint32_t            l1c_idx;
    uint32_t            dsp_idx;
} av_g3_stage_plan_t;

typedef struct {
    /* RF / RXDFE settings */
    uint32_t            freq_mhz;           /* default 5806 (Raceband R5)        */
    uint32_t            bw_code;            /* 4 (10 MHz) or 5 (20 MHz) only     */
    uint32_t            sample_rate_hz;     /* 15360000 (bw=4) / 30720000 (bw=5) */
    av_ant_mode_t       ant_mode;           /* default AV_ANT_ANT2               */
    uint32_t            iq_bytes;           /* <= AV_IQ_DUMP_MAX, 8-byte aligned */
    int                 wait_active_window; /* 1 = set AV_IQ_FLAG_WAIT_ACTIVE    */

    /* FM-CVBS demodulator settings (passed directly to fm_cvbs_demod_t) */
    int                 enable_color;       /* 1 = color + killer, 0 = luma only */
    cvbs_std_t          force_std;          /* AUTO / NTSC / PAL                 */
    int                 invert_fm;          /* 0 = standard FPV                  */
    uint32_t            min_rms_x10;        /* default 80 (~ -84 dBm)            */
    uint32_t            min_hsync_gain;     /* default 20 pulses / capture       */

    /* VOP display settings (passed directly to dji_vop_cfg_t) */
    int32_t             vop_id;             /* default DJI_VOP_LCDC0 (0)         */
    int32_t             vop_plane;          /* default DJI_VOP_PLANE_AUTO (-1)   */
    dji_vop_kapi_fmt_t  vop_fmt;            /* default DJI_VOP_KAPI_NV12 (2)     */
    dji_vop_aspect_t    vop_aspect;         /* default DJI_VOP_ASPECT_4_3        */
    int8_t              vop_z_order;        /* default 0 (under stock GRAPH0=2)  */
    int                 allow_smpte_fallback; /* 1 = push SMPTE bars if unlocked */
    int                 require_g3_gate;    /* 1 = enforce e3t_zv902 1400/1600   */
} av_config_t;

typedef struct {
    const uint8_t *raw;
    uint32_t       nbytes;
    uint32_t       wrap_off;
    uint32_t       slot_offset_i16; /* 0 = word0 (ANT2), 2 = word1 (ANT3) */
    int32_t        dc_i;
    int32_t        dc_q;
    uint32_t       rms_x10;
    int32_t        est_dbm;
} av_iq_frame_t;

typedef struct {
    int        cvbs_locked;
    int        fields_completed;
    uint32_t   hsync_gain;
    uint32_t   out_w;
    uint32_t   out_h;
    cvbs_std_t std;
    int        color_locked;
} av_demod_result_t;

/* Injectable Stage 1 & Stage 2 radio/transport backend (device usbfs or host mock) */
typedef struct {
    int      (*ensure_bringup)(void *user);
    int      (*open_bulk10)(void *user);
    void     (*close_bulk10)(void *user);
    int      (*s2_cmd)(void *user, uint32_t cmd,
                       uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                       av_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
                       uint32_t timeout_ms);
    uint64_t (*now_us)(void *user);
    void     (*sleep_ms)(uint32_t ms, void *user);
    void     (*on_frame_pushed)(void *user);
    void    *user;
} av_radio_ops_t;

typedef struct {
    av_config_t          cfg;
    av_radio_ops_t       radio_ops;
    const dji_vop_ops_t *vop_ops;

    av_stage_t           stage;
    av_stage_t           fault_stage;
    int                  last_err;

    int                  g3_verified;
    int                  radio_open;
    int                  rf_configured;
    int                  demod_ready;
    int                  vop_ready;

    uint32_t             tuned_nf;
    uint32_t             active_bw_code;
    dji_vop_features_t   vop_features;

    /* Caller-owned IQ capture buffer (e.g. 2 MiB BSS/heap, never on stack) */
    uint8_t             *iq_buf;
    uint32_t             iq_buf_cap;

    /* Last step artifacts */
    av_iq_frame_t        last_iq;
    av_demod_result_t    last_demod;

    /* Reused SDR subsystems (allocated inside pipeline struct -> keep off stack) */
    fm_cvbs_demod_t      demod;
    dji_vop_ctx_t        vop;

    /* Stage 2 automatic diversity (CMD_SCAN_CH via s2_diversity.h) & 3-stage FPV holdover */
    struct s2_diversity_ctx div;
    int                  ever_had_cvbs;
    uint64_t             last_cvbs_us;
    int                  holdover_stage;     /* 0=live/expired, 1=micro-fade, 2=holdover snow */
    uint32_t             snow_rng;
    uint32_t             holdover_fb[CVBS_OUT_W * CVBS_OUT_H_MAX];

    /* Telemetry counters */
    uint32_t             bringup_attempts;
    uint32_t             frames_captured;
    uint32_t             frames_demod_locked;
    uint32_t             frames_vop_pushed;
    uint32_t             frames_holdover_pushed;
    uint32_t             frames_smpte_pushed;
    uint32_t             div_probes;
    uint32_t             restore_digital_calls;
} av_pipeline_t;

/* ============================================================================
 * Pure helpers (zero OS deps — tested directly in test_host.c)
 * ============================================================================ */

static const char *av_stage_name(av_stage_t st)
{
    switch (st) {
    case AV_STAGE_IDLE:          return "IDLE";
    case AV_STAGE_BRINGUP:       return "BRINGUP";
    case AV_STAGE_RXDFE_CAPTURE: return "RXDFE_CAPTURE";
    case AV_STAGE_DEMOD_CVBS:    return "DEMOD_CVBS";
    case AV_STAGE_VOP_DISPLAY:   return "VOP_DISPLAY";
    case AV_STAGE_STOPPING:      return "STOPPING";
    case AV_STAGE_FAULT:         return "FAULT";
    default:                     return "UNKNOWN";
    }
}

static uint32_t av_isqrt32(uint32_t x)
{
    uint32_t r = 0u;
    uint32_t bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0u) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static int32_t av_approx_20log10(uint32_t x)
{
    if (x <= 1u) return 0;
    uint32_t bit = 0u;
    uint32_t t = x;
    while (t > 1u) { t >>= 1; bit++; }
    uint32_t base = 1u << bit;
    uint32_t frac = (bit >= 10u) ? ((x - base) >> (bit - 10u))
                                 : ((x - base) << (10u - bit));
    uint32_t db_x10 = bit * 60u + (frac * 60u) / 1024u;
    return (int32_t)(db_x10 / 10u);
}

static uint32_t av_parse_u32(const char *s, int *ok)
{
    if (ok) *ok = 0;
    if (!s) return 0u;
    while (*s == ' ' || *s == '\t') s++;
    if (*s < '0' || *s > '9') return 0u;
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        uint32_t d = (uint32_t)(*s - '0');
        if (v > (0xffffffffu - d) / 10u) return 0u;
        v = v * 10u + d;
        s++;
    }
    if (ok) *ok = 1;
    return v;
}

static int av_starts_with(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (*s++ != *prefix++) return 0;
    }
    return 1;
}

static int av_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *a == *b) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

/* Band 4 / 5 GHz NF conversion matching framework/sdr/s2_sdr_daemon.c:294-299
 * and findings/sdr/rxdfe-and-iq-streaming.md:76. */
static uint32_t av_mhz_to_nf(uint32_t mhz)
{
    if (mhz >= 5130u && mhz <= 5249u) return AV_NF_LOW_MIN + (mhz - 5130u);
    if (mhz >= 5470u && mhz <= 5969u) return AV_NF_BAND4_MIN + (mhz - 5470u);
    return 0u;
}

static int av_is_valid_g3_nf(uint32_t nf)
{
    if (nf >= AV_NF_LOW_MIN && nf <= AV_NF_LOW_MAX) return 1;
    if (nf >= AV_NF_BAND4_MIN && nf <= AV_NF_BAND4_MAX) return 1;
    return 0;
}

static uint32_t av_bw_to_sample_rate(uint32_t bw_code)
{
    if (bw_code == AV_BW_10MHZ) return 15360000u;
    if (bw_code == AV_BW_20MHZ) return 30720000u;
    return 0u;
}

/* Zero-copy circular DMA wrap offset using G3 SHARERAM base (0x73278000). */
static uint32_t av_calc_wrap_off(uint32_t nbytes, uint32_t st_reg)
{
    return s2_calc_wrap_off(AV_SHARERAM_IQ_BASE, nbytes, st_reg);
}

/* Strict G3 build.prop gate (e3t_zv902 + incremental 32055 or 38460).
 * Fail-closed: rejects N3 (e3t_zv300) and unknown devices/builds. */
static int av_check_g3_buildprop(const char *prop_text, av_build_info_t *out)
{
    av_build_info_t info;
    memset(&info, 0, sizeof(info));

    if (!prop_text) {
        if (out) *out = info;
        return 0;
    }

    int have_dev = 0;
    int have_inc = 0;
    const char *p = prop_text;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        size_t len = (size_t)(eol - p);

        if (len > 18u && av_starts_with(p, "ro.product.device=")) {
            size_t vlen = len - 18u;
            if (vlen >= sizeof(info.device)) vlen = sizeof(info.device) - 1u;
            memcpy(info.device, p + 18u, vlen);
            info.device[vlen] = '\0';
            have_dev = 1;
        } else if (len > 29u && av_starts_with(p, "ro.build.version.incremental=")) {
            char tmp[16];
            size_t vlen = len - 29u;
            if (vlen >= sizeof(tmp)) vlen = sizeof(tmp) - 1u;
            memcpy(tmp, p + 29u, vlen);
            tmp[vlen] = '\0';
            int ok = 0;
            uint32_t inc = av_parse_u32(tmp, &ok);
            if (ok) {
                info.incremental = inc;
                have_inc = 1;
            }
        }

        p = eol;
        while (*p == '\n' || *p == '\r') p++;
    }

    if (have_dev && have_inc &&
        av_streq(info.device, "e3t_zv902") &&
        (info.incremental == 32055u || info.incremental == 38460u)) {
        info.supported = 1;
    }

    if (out) *out = info;
    return info.supported;
}

/* ============================================================================
 * Stage 1 G3 Sparrow2 bringup preflight & stage-plan helpers (pure, host-testable)
 * Mirrors framework/sdr/s2_ap_bringup.py for e3t_zv902 MULTI_BIN safety.
 * ============================================================================ */

static inline size_t av_str_append(char *dst, size_t pos, size_t cap, const char *src)
{
    if (!dst || cap == 0u || !src) return pos;
    while (*src && pos + 1u < cap) {
        dst[pos++] = *src++;
    }
    dst[pos] = '\0';
    return pos;
}

/* Strictly validate a MULTI_BIN profile name ([A-Za-z0-9_], 1..32 chars; rejects '../'). */
static inline int av_parse_profile_name(const char *raw, char *out, size_t out_cap)
{
    if (out && out_cap > 0u) out[0] = '\0';
    if (!raw || !out || out_cap < 2u) return 0;

    while (*raw == ' ' || *raw == '\t' || *raw == '\r' || *raw == '\n') raw++;
    size_t len = 0u;
    while (raw[len] != '\0') len++;
    while (len > 0u && (raw[len - 1u] == ' ' || raw[len - 1u] == '\t' ||
                        raw[len - 1u] == '\r' || raw[len - 1u] == '\n')) {
        len--;
    }
    if (len == 0u || len > 32u || len >= out_cap) return 0;

    for (size_t i = 0u; i < len; i++) {
        char c = raw[i];
        int ok = ((c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') ||
                  (c == '_'));
        if (!ok) return 0;
        out[i] = c;
    }
    out[len] = '\0';
    return 1;
}

/* Extract build-invariant IM*H v2 plain_checksum (@0x98, u32 LE). Returns 1 on valid IM*H. */
static inline int av_imh_extract_plain_checksum(const uint8_t *hdr, size_t len, uint32_t *out_ck)
{
    if (out_ck) *out_ck = 0u;
    if (!hdr || len < AV_IMH_PLAIN_CK_OFF + 4u) return 0;
    if (hdr[0] != 'I' || hdr[1] != 'M' || hdr[2] != '*' || hdr[3] != 'H') return 0;
    uint32_t ck = ((uint32_t)hdr[AV_IMH_PLAIN_CK_OFF + 0u]) |
                  ((uint32_t)hdr[AV_IMH_PLAIN_CK_OFF + 1u] << 8) |
                  ((uint32_t)hdr[AV_IMH_PLAIN_CK_OFF + 2u] << 16) |
                  ((uint32_t)hdr[AV_IMH_PLAIN_CK_OFF + 3u] << 24);
    if (out_ck) *out_ck = ck;
    return 1;
}

/* Verify G3 IM*H v2 plain_checksum pair against verified 1400/1600 references.
 * Returns 1 if profile+checksums match a verified reference, 0 otherwise.
 * Sets *out_is_lite_warn = 1 on za530_lite (identical-size pitfall vs za530_pro). */
static inline int av_g3_verify_plain_checksums(const char *profile,
                                               uint32_t ap_ck, uint32_t l1c_ck,
                                               int *out_is_lite_warn)
{
    if (out_is_lite_warn) *out_is_lite_warn = 0;
    if (!profile || !profile[0]) return 0;

    if (av_streq(profile, "za530_pro")) {
        return (ap_ck == AV_CK_ZA530_PRO_AP && l1c_ck == AV_CK_ZA530_PRO_L1C) ? 1 : 0;
    }
    if (av_streq(profile, "za530_lite")) {
        if (out_is_lite_warn) *out_is_lite_warn = 1;
        return (ap_ck == AV_CK_ZA530_LITE_AP && l1c_ck == AV_CK_ZA530_LITE_L1C) ? 1 : 0;
    }
    if (av_streq(profile, "wa521")) {
        return (ap_ck == AV_CK_WA521_AP && l1c_ck == AV_CK_WA521_L1C) ? 1 : 0;
    }
    if (av_streq(profile, "wa520")) {
        return (ap_ck == AV_CK_WA520_AP && l1c_ck == AV_CK_WA520_L1C) ? 1 : 0;
    }
    return 0;
}

/* Build the 12-image Sparrow2 G3 fastboot stage plan (mirrors s2_ap_bringup.py STAGE_SPEC). */
static inline int av_build_g3_stage_plan(const char *detected_profile,
                                         int (*file_exists)(const char *path, void *user),
                                         void *user,
                                         av_g3_stage_plan_t *out)
{
    static const struct {
        const char *part;
        uint8_t     kind; /* 0 = root, 1 = nvram, 2 = profile-with-root-fallback */
        const char *fname;
    } k_spec[AV_G3_STAGE_COUNT] = {
        { "modem-pub_key",         0u, "bootarea.img"   },
        { "modem-sparrow-scp",     2u, "scp.img"        },
        { "modem-sparrow-info",    1u, "share_info.bin" },
        { "modem-sparrow-amt",     1u, "amt.bin"        },
        { "modem-sparrow-pwr",     2u, "pwr.bin"        },
        { "modem-sparrow-cpnvram", 1u, "cp_nvram.bin"   },
        { "modem-sparrow-rfnvram", 1u, "rf_nvram.bin"   },
        { "modem-sparrow-ipc",     2u, "ipc.bin"        },
        { "modem-sparrow-dsp",     2u, "dsp.img"        },
        { "modem-sparrow-l1c",     2u, "l1c.img"        },
        { "modem-sparrow-cp",      2u, "cp.img"         },
        { "modem-sparrow-ap",      2u, "ap.img"         },
    };

    if (!out) return AV_ERR_INVAL;
    memset(out, 0, sizeof(*out));
    out->dsp_idx = 8u;
    out->l1c_idx = 9u;
    out->ap_idx  = 11u;

    char prof[36];
    int use_prof = 0;
    if (av_parse_profile_name(detected_profile, prof, sizeof(prof))) {
        char ap_cand[160], l1c_cand[160];
        size_t p1 = 0u, p2 = 0u;
        p1 = av_str_append(ap_cand, p1, sizeof(ap_cand), AV_SPARROW2_ROOT "/");
        p1 = av_str_append(ap_cand, p1, sizeof(ap_cand), prof);
        (void)av_str_append(ap_cand, p1, sizeof(ap_cand), "/ap.img");
        p2 = av_str_append(l1c_cand, p2, sizeof(l1c_cand), AV_SPARROW2_ROOT "/");
        p2 = av_str_append(l1c_cand, p2, sizeof(l1c_cand), prof);
        (void)av_str_append(l1c_cand, p2, sizeof(l1c_cand), "/l1c.img");

        if (!file_exists || (file_exists(ap_cand, user) && file_exists(l1c_cand, user))) {
            use_prof = 1;
            (void)av_str_append(out->effective_profile, 0u, sizeof(out->effective_profile), prof);
        }
    }

    size_t dpos = 0u;
    dpos = av_str_append(out->stage_dir, dpos, sizeof(out->stage_dir), AV_SPARROW2_ROOT);
    if (use_prof) {
        dpos = av_str_append(out->stage_dir, dpos, sizeof(out->stage_dir), "/");
        (void)av_str_append(out->stage_dir, dpos, sizeof(out->stage_dir), out->effective_profile);
    }

    for (uint32_t i = 0u; i < AV_G3_STAGE_COUNT; i++) {
        out->stages[i].partition = k_spec[i].part;
        const char *base_dir = AV_SPARROW2_ROOT;
        if (k_spec[i].kind == 1u) {
            base_dir = AV_NVRAM_ROOT;
        } else if (k_spec[i].kind == 2u && use_prof) {
            char cand[160];
            size_t cp = 0u;
            cp = av_str_append(cand, cp, sizeof(cand), out->stage_dir);
            cp = av_str_append(cand, cp, sizeof(cand), "/");
            (void)av_str_append(cand, cp, sizeof(cand), k_spec[i].fname);
            if (!file_exists || file_exists(cand, user)) {
                base_dir = out->stage_dir;
            }
        }
        size_t pos = 0u;
        pos = av_str_append(out->stages[i].path, pos, sizeof(out->stages[i].path), base_dir);
        pos = av_str_append(out->stages[i].path, pos, sizeof(out->stages[i].path), "/");
        (void)av_str_append(out->stages[i].path, pos, sizeof(out->stages[i].path), k_spec[i].fname);
    }
    return AV_OK;
}

static void av_config_default(av_config_t *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->freq_mhz             = 5806u; /* Raceband R5 */
    cfg->bw_code              = AV_BW_10MHZ;
    cfg->sample_rate_hz       = 15360000u;
    cfg->ant_mode             = AV_ANT_ANT2;
    cfg->iq_bytes             = AV_IQ_DEFAULT_BYTES;
    cfg->wait_active_window   = 1;

    cfg->enable_color         = 1;
    cfg->force_std            = CVBS_STD_AUTO;
    cfg->invert_fm            = 0;
    cfg->min_rms_x10          = 80u;
    cfg->min_hsync_gain       = 20u;

    cfg->vop_id               = DJI_VOP_LCDC0;
    cfg->vop_plane            = DJI_VOP_PLANE_AUTO;
    cfg->vop_fmt              = DJI_VOP_KAPI_NV12;
    cfg->vop_aspect           = DJI_VOP_ASPECT_4_3;
    cfg->vop_z_order          = 0; /* Under stock GRAPH0 (order=2) & GRAPH1 (order=1) */
    cfg->allow_smpte_fallback = 0;
    cfg->require_g3_gate      = 1;
}

static int av_config_validate(const av_config_t *cfg)
{
    if (!cfg) return AV_ERR_INVAL;
    if (av_mhz_to_nf(cfg->freq_mhz) == 0u) return AV_ERR_INVAL;
    uint32_t expected_fs = av_bw_to_sample_rate(cfg->bw_code);
    if (expected_fs == 0u || cfg->sample_rate_hz != expected_fs) return AV_ERR_INVAL;
    if (cfg->ant_mode != AV_ANT_AUTO &&
        cfg->ant_mode != AV_ANT_ANT2 &&
        cfg->ant_mode != AV_ANT_ANT3 &&
        cfg->ant_mode != AV_ANT_RX0 &&
        cfg->ant_mode != AV_ANT_RX1) {
        return AV_ERR_INVAL;
    }
    if (cfg->iq_bytes < 4096u || cfg->iq_bytes > AV_IQ_DUMP_MAX || (cfg->iq_bytes & 7u) != 0u) {
        return AV_ERR_INVAL;
    }
    if (cfg->vop_id < 0 || cfg->vop_id >= (int32_t)DJI_VOP_MAX_VOPS) return AV_ERR_INVAL;
    if (cfg->vop_z_order < 0 || cfg->vop_z_order > 8) return AV_ERR_INVAL;
    return AV_OK;
}

/* Parse a single key=value config line (analog-video.conf).
 * Returns 1 if recognized & applied, 0 if ignored/comment, negative on invalid value. */
static int av_parse_config_line(av_config_t *cfg, const char *line)
{
    if (!cfg || !line) return AV_ERR_INVAL;
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '#' || *line == '\n' || *line == '\r') return 0;

    char buf[128];
    size_t n = 0u;
    while (line[n] && line[n] != '\n' && line[n] != '\r' && n < sizeof(buf) - 1u) {
        buf[n] = line[n];
        n++;
    }
    while (n > 0u && (buf[n - 1u] == ' ' || buf[n - 1u] == '\t')) n--;
    buf[n] = '\0';

    char *eq = strchr(buf, '=');
    if (!eq) return AV_ERR_INVAL;
    *eq = '\0';
    const char *k = buf;
    const char *v = eq + 1;
    while (*v == ' ' || *v == '\t') v++;

    int ok = 0;
    if (av_streq(k, "freq_mhz")) {
        uint32_t f = av_parse_u32(v, &ok);
        if (!ok || av_mhz_to_nf(f) == 0u) return AV_ERR_INVAL;
        cfg->freq_mhz = f;
        return 1;
    }
    if (av_streq(k, "bw_code")) {
        uint32_t bw = av_parse_u32(v, &ok);
        uint32_t fs = av_bw_to_sample_rate(bw);
        if (!ok || fs == 0u) return AV_ERR_INVAL;
        cfg->bw_code = bw;
        cfg->sample_rate_hz = fs;
        return 1;
    }
    if (av_streq(k, "ant")) {
        if (av_streq(v, "auto") || av_streq(v, "0")) { cfg->ant_mode = AV_ANT_AUTO; return 1; }
        if (av_streq(v, "ant2") || av_streq(v, "1")) { cfg->ant_mode = AV_ANT_ANT2; return 1; }
        if (av_streq(v, "ant3") || av_streq(v, "2")) { cfg->ant_mode = AV_ANT_ANT3; return 1; }
        if (av_streq(v, "rx0")  || av_streq(v, "3")) { cfg->ant_mode = AV_ANT_RX0;  return 1; }
        if (av_streq(v, "rx1")  || av_streq(v, "4")) { cfg->ant_mode = AV_ANT_RX1;  return 1; }
        return AV_ERR_INVAL;
    }
    if (av_streq(k, "color")) {
        uint32_t c = av_parse_u32(v, &ok);
        if (!ok || c > 1u) return AV_ERR_INVAL;
        cfg->enable_color = (int)c;
        return 1;
    }
    if (av_streq(k, "std")) {
        if (av_streq(v, "auto")) { cfg->force_std = CVBS_STD_AUTO; return 1; }
        if (av_streq(v, "ntsc")) { cfg->force_std = CVBS_STD_NTSC; return 1; }
        if (av_streq(v, "pal"))  { cfg->force_std = CVBS_STD_PAL;  return 1; }
        return AV_ERR_INVAL;
    }
    if (av_streq(k, "aspect")) {
        if (av_streq(v, "4:3"))  { cfg->vop_aspect = DJI_VOP_ASPECT_4_3;  return 1; }
        if (av_streq(v, "16:9")) { cfg->vop_aspect = DJI_VOP_ASPECT_16_9; return 1; }
        return AV_ERR_INVAL;
    }
    if (av_streq(k, "smpte_fallback")) {
        uint32_t f = av_parse_u32(v, &ok);
        if (!ok || f > 1u) return AV_ERR_INVAL;
        cfg->allow_smpte_fallback = (int)f;
        return 1;
    }
    if (av_streq(k, "wait_active")) {
        uint32_t f = av_parse_u32(v, &ok);
        if (!ok || f > 1u) return AV_ERR_INVAL;
        cfg->wait_active_window = (int)f;
        return 1;
    }
    return 0;
}

/* Parse IPC command line compatible with s2_sdr_daemon / analog-menu analog.cmd. */
static int av_parse_cmd_line(av_config_t *cfg, const char *line, av_cmd_action_t *out_act)
{
    if (out_act) *out_act = AV_CMD_ACT_NONE;
    if (!cfg || !line) return AV_ERR_INVAL;
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '\n' || *line == '\r') return AV_OK;

    if (av_starts_with(line, "set-mode analog")) {
        const char *fp = strstr(line, "freq ");
        if (fp) {
            int ok = 0;
            uint32_t f = av_parse_u32(fp + 5, &ok);
            if (!ok || av_mhz_to_nf(f) == 0u) return AV_ERR_INVAL;
            cfg->freq_mhz = f;
        }
        if (out_act) *out_act = AV_CMD_ACT_START_ANALOG;
        return AV_OK;
    }
    if (av_starts_with(line, "set-mode digital")) {
        if (out_act) *out_act = AV_CMD_ACT_STOP_DIGITAL;
        return AV_OK;
    }
    if (av_starts_with(line, "set-antenna ")) {
        int ok = 0;
        uint32_t a = av_parse_u32(line + 12, &ok);
        if (!ok || a > 4u) return AV_ERR_INVAL;
        cfg->ant_mode = (av_ant_mode_t)a;
        return AV_OK;
    }
    if (av_starts_with(line, "set-bw ")) {
        int ok = 0;
        uint32_t bw = av_parse_u32(line + 7, &ok);
        uint32_t fs = av_bw_to_sample_rate(bw);
        if (!ok || fs == 0u) return AV_ERR_INVAL;
        cfg->bw_code = bw;
        cfg->sample_rate_hz = fs;
        if (out_act) *out_act = AV_CMD_ACT_RETUNE;
        return AV_OK;
    }
    if (av_starts_with(line, "set-aspect ")) {
        if (av_starts_with(line + 11, "16:9")) { cfg->vop_aspect = DJI_VOP_ASPECT_16_9; return AV_OK; }
        if (av_starts_with(line + 11, "4:3"))  { cfg->vop_aspect = DJI_VOP_ASPECT_4_3;  return AV_OK; }
        return AV_ERR_INVAL;
    }
    if (av_starts_with(line, "status")) {
        if (out_act) *out_act = AV_CMD_ACT_STATUS;
        return AV_OK;
    }
    return AV_ERR_INVAL;
}

/* ============================================================================
 * Pipeline lifecycle & 4-stage orchestrator (reuses fm_cvbs + dji_vop)
 * ============================================================================ */

static void av_set_fault(av_pipeline_t *p, av_stage_t where, int err)
{
    p->fault_stage = where;
    p->last_err    = err;
    p->stage       = AV_STAGE_FAULT;
}

static uint64_t av_now_us(const av_pipeline_t *p)
{
    if (p && p->radio_ops.now_us) {
        return p->radio_ops.now_us(p->radio_ops.user);
    }
    return 0ULL;
}

static void av_pipeline_init(av_pipeline_t *p,
                             const av_config_t *cfg,
                             const av_radio_ops_t *radio_ops,
                             const dji_vop_ops_t *vop_ops,
                             uint8_t *iq_buf,
                             uint32_t iq_buf_cap)
{
    memset(p, 0, sizeof(*p));
    if (cfg) {
        p->cfg = *cfg;
    } else {
        av_config_default(&p->cfg);
    }
    if (radio_ops) {
        p->radio_ops = *radio_ops;
    }
    p->vop_ops    = vop_ops;
    p->iq_buf     = iq_buf;
    p->iq_buf_cap = iq_buf_cap;
    p->snow_rng   = 0x9e3779b9u;
    s2_div_init(&p->div, 0); /* upgraded to G3 4CH at av_pipeline_start when g3_verified==1 */
    p->stage      = AV_STAGE_IDLE;
}

/* Begin running the pipeline from IDLE (or recover from FAULT). */
static int av_pipeline_start(av_pipeline_t *p)
{
    if (!p) return AV_ERR_INVAL;
    if (av_config_validate(&p->cfg) != AV_OK) {
        av_set_fault(p, AV_STAGE_IDLE, AV_ERR_INVAL);
        return AV_ERR_INVAL;
    }
    if (!p->iq_buf || p->iq_buf_cap < p->cfg.iq_bytes) {
        av_set_fault(p, AV_STAGE_IDLE, AV_ERR_NOMEM);
        return AV_ERR_NOMEM;
    }
    if (p->cfg.require_g3_gate && !p->g3_verified) {
        av_set_fault(p, AV_STAGE_BRINGUP, AV_ERR_UNSUPPORTED_TARGET);
        return AV_ERR_UNSUPPORTED_TARGET;
    }
    s2_div_init(&p->div, p->g3_verified ? 1 : 0);
    p->ever_had_cvbs  = 0;
    p->last_cvbs_us   = 0ULL;
    p->holdover_stage = 0;
    p->last_err       = AV_OK;
    p->fault_stage    = AV_STAGE_IDLE;
    p->stage          = AV_STAGE_BRINGUP;
    return AV_OK;
}

/* ----------------------------------------------------------------------------
 * STAGE 1: Bringup Sparrow2 AP hook & verify usb0bulk10 liveness (CMD_PING)
 * ---------------------------------------------------------------------------- */
static int av_stage_bringup(av_pipeline_t *p)
{
    if (!p || p->stage != AV_STAGE_BRINGUP) return AV_ERR_STATE;
    p->bringup_attempts++;

    if (!p->radio_ops.open_bulk10 || !p->radio_ops.s2_cmd) {
        av_set_fault(p, AV_STAGE_BRINGUP, AV_ERR_INVAL);
        return AV_ERR_INVAL;
    }

    /* Stage 1 on-device bringup: invokes av_dev_ensure_bringup() (or host mock),
     * which checks if Sparrow2 AP hook is already live via CMD_PING and otherwise
     * runs fail-closed G3 MULTI_BIN preflight + volatile hook bringup (port of
     * framework/sdr/s2_ap_bringup.py, or optional AV_BRINGUP_HELPER_PATH). */
    if (p->radio_ops.ensure_bringup) {
        int rc = p->radio_ops.ensure_bringup(p->radio_ops.user);
        if (rc != AV_OK) {
            av_set_fault(p, AV_STAGE_BRINGUP, rc);
            return rc;
        }
    }

    if (!p->radio_open) {
        int rc = p->radio_ops.open_bulk10(p->radio_ops.user);
        if (rc != AV_OK) {
            av_set_fault(p, AV_STAGE_BRINGUP, AV_ERR_USB_OPEN);
            return AV_ERR_USB_OPEN;
        }
        p->radio_open = 1;
    }

    av_wtfg3_rsp_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    uint32_t ping_payload[4] = {0};
    int prc = p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_PING,
                                  0u, 0u, 0u, 0u,
                                  &rsp, ping_payload, sizeof(ping_payload), 1500u);
    if (prc != AV_OK || rsp.magic != AV_WTFG3_MAGIC || rsp.cmd != AV_CMD_PING || rsp.status != 0u) {
        av_set_fault(p, AV_STAGE_BRINGUP, AV_ERR_BRINGUP_REQUIRED);
        return AV_ERR_BRINGUP_REQUIRED;
    }

    p->rf_configured = 0;
    p->stage = AV_STAGE_RXDFE_CAPTURE;
    return AV_OK;
}

/* Stage 2 automatic antenna diversity probe via CMD_SCAN_CH (ANT2/ANT3 + G3 RX0/RX1).
 * Strictly G3-gated via p->g3_verified == 1 (reuses framework/sdr/s2_diversity.h).
 * Returns 1 if active_ant switched, 0 otherwise. */
static int av_diversity_probe(av_pipeline_t *p, uint32_t nf, int force_failover)
{
    if (!p || !p->g3_verified || !nf || !p->radio_ops.s2_cmd) return 0;

    struct s2_div_metrics m;
    memset(&m, 0, sizeof(m));

    /* Pair 1: ANT2 (0x04) + ANT3 (0x08) via default a2=0 */
    av_wtfg3_rsp_t rsp;
    uint32_t res23[8] = {0};
    memset(&rsp, 0, sizeof(rsp));
    if (p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_SCAN_CH,
                            nf, AV_DIV_SCAN_CAP_BYTES, 0u, 0u,
                            &rsp, res23, sizeof(res23), 2000u) == AV_OK &&
        rsp.magic == AV_WTFG3_MAGIC && rsp.cmd == AV_CMD_SCAN_CH) {
        m.rms_x100[S2_CHAIN_ANT2] = res23[4];
        m.rms_x100[S2_CHAIN_ANT3] = res23[6];
        m.valid_mask |= (1u << S2_CHAIN_ANT2) | (1u << S2_CHAIN_ANT3);
    }

    /* Pair 2 (G3-only, requires echo-ack in res01[0] bits [23:16]): RX0 + RX1 */
    if (p->div.chain_count > S2_DIV_CHAINS_N3) {
        uint32_t res01[8] = {0};
        memset(&rsp, 0, sizeof(rsp));
        if (p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_SCAN_CH,
                                nf, AV_DIV_SCAN_CAP_BYTES, S2_ANT_MASK_RX01_PAIR, 0u,
                                &rsp, res01, sizeof(res01), 2000u) == AV_OK &&
            rsp.magic == AV_WTFG3_MAGIC && rsp.cmd == AV_CMD_SCAN_CH &&
            s2_div_scan_ack_matches(res01[0], S2_ANT_MASK_RX01_PAIR)) {
            p->div.rx01_probe_supported = 1u;
            m.rms_x100[S2_CHAIN_RX0] = res01[4];
            m.rms_x100[S2_CHAIN_RX1] = res01[6];
            m.valid_mask |= (1u << S2_CHAIN_RX0) | (1u << S2_CHAIN_RX1);
        } else {
            p->div.rx01_probe_supported = 0u;
        }
    }

    p->div_probes++;
    if (m.valid_mask == 0u) return 0;
    return s2_div_update(&p->div, &m, force_failover);
}

/* Blend animated analog snow from src ARGB8888 into dst (stage 1=25% snow, stage 2=55% snow). */
static void av_blend_holdover_snow(av_pipeline_t *p, const uint32_t *src, uint32_t *dst,
                                   uint32_t w, uint32_t h, int stage)
{
    uint32_t x = p->snow_rng ? p->snow_rng : 0x9e3779b9u;
    uint32_t total = w * h;
    if (total > (uint32_t)(CVBS_OUT_W * CVBS_OUT_H_MAX)) {
        total = (uint32_t)(CVBS_OUT_W * CVBS_OUT_H_MAX);
    }
    if (stage == 1) {
        for (uint32_t i = 0u; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            uint32_t n = x & 0xffu;
            uint32_t px = src[i];
            uint32_t r = (((px >> 16) & 0xffu) * 3u + n) >> 2;
            uint32_t g = (((px >>  8) & 0xffu) * 3u + n) >> 2;
            uint32_t b = (((px >>  0) & 0xffu) * 3u + n) >> 2;
            dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    } else {
        for (uint32_t i = 0u; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            uint32_t n = x & 0xffu;
            uint32_t px = src[i];
            uint32_t r = (((px >> 16) & 0xffu) * 3u + n * 5u) >> 3;
            uint32_t g = (((px >>  8) & 0xffu) * 3u + n * 5u) >> 3;
            uint32_t b = (((px >>  0) & 0xffu) * 3u + n * 5u) >> 3;
            dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
    p->snow_rng = x;
}

/* Lazy RF + Demod + VOP initialization executed once upon entering Stage 2. */
static int av_ensure_subsystems_ready(av_pipeline_t *p)
{
    uint32_t nf = av_mhz_to_nf(p->cfg.freq_mhz);
    if (!av_is_valid_g3_nf(nf)) {
        av_set_fault(p, AV_STAGE_RXDFE_CAPTURE, AV_ERR_RF_TUNE);
        return AV_ERR_RF_TUNE;
    }

    if (!p->rf_configured || p->tuned_nf != nf || p->active_bw_code != p->cfg.bw_code) {
        av_wtfg3_rsp_t rsp;
        uint32_t bw_rsp = 0u;
        uint32_t tune_rsp[2] = {0u, 0u};

        memset(&rsp, 0, sizeof(rsp));
        if (p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_SET_BW,
                                p->cfg.bw_code, 0u, 0u, 0u,
                                &rsp, &bw_rsp, sizeof(bw_rsp), 3000u) != AV_OK) {
            av_set_fault(p, AV_STAGE_RXDFE_CAPTURE, AV_ERR_RF_TUNE);
            return AV_ERR_RF_TUNE;
        }

        memset(&rsp, 0, sizeof(rsp));
        if (p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_TUNE_5G,
                                nf, 0u, 0u, 0u,
                                &rsp, tune_rsp, sizeof(tune_rsp), 3000u) != AV_OK) {
            av_set_fault(p, AV_STAGE_RXDFE_CAPTURE, AV_ERR_RF_TUNE);
            return AV_ERR_RF_TUNE;
        }

        p->tuned_nf       = nf;
        p->active_bw_code = p->cfg.bw_code;
        p->rf_configured  = 1;
        /* Reset demodulator, holdover & diversity cleanly on tune/BW change */
        p->demod_ready    = 0;
        p->ever_had_cvbs  = 0;
        p->last_cvbs_us   = 0ULL;
        p->holdover_stage = 0;
        s2_div_reset(&p->div);
        if (p->cfg.ant_mode == AV_ANT_AUTO && p->g3_verified) {
            (void)av_diversity_probe(p, nf, 1);
        }
    }

    if (!p->demod_ready) {
        /* REUSE framework/sdr/fm_cvbs_demod.c */
        fm_cvbs_init(&p->demod, p->cfg.sample_rate_hz, p->cfg.enable_color);
        p->demod.force_std = p->cfg.force_std;
        p->demod.invert_fm = p->cfg.invert_fm;
        p->demod_ready = 1;
    }

    if (!p->vop_ready) {
        /* REUSE framework/sdr/dji_vop_display.c */
        /* Read-only feature probe first (safe while dji_glasses is active). */
        (void)dji_vop_query_features(p->vop_ops, p->cfg.vop_id, &p->vop_features);

        dji_vop_cfg_t vcfg;
        dji_vop_cfg_default(&vcfg);
        vcfg.vop_id          = p->cfg.vop_id;
        vcfg.preferred_plane = p->cfg.vop_plane;
        vcfg.pix_fmt         = p->cfg.vop_fmt;
        vcfg.src_w           = CVBS_OUT_W;
        /* TODO(stage3-pal-resolution-switch): Handle NTSC (240) <-> PAL (288)
         * height changes dynamically (e.g. allocate CVBS_OUT_H_MAX=288 and use
         * DISP_VOP_OVL_SET_CROP or reopen VOP on std transition). */
        vcfg.src_h           = (p->cfg.force_std == CVBS_STD_PAL) ? 288u : 240u;
        vcfg.aspect          = p->cfg.vop_aspect;
        vcfg.z_order         = p->cfg.vop_z_order;
        vcfg.ops             = p->vop_ops;

        /* TODO(stage4-vop-coexistence): Confirm on G3 HW (via dji_vop_probe
         * --query/--bars) whether VIDEO0 is free or requires stock digital
         * decoder pause, and verify Z-order=0 under GRAPH0/GRAPH1. */
        int vrc = dji_vop_open(&p->vop, &vcfg);
        if (vrc != 0) {
            av_set_fault(p, AV_STAGE_VOP_DISPLAY, AV_ERR_VOP_OPEN);
            return AV_ERR_VOP_OPEN;
        }
        p->vop_ready = 1;
    }

    return AV_OK;
}

/* ----------------------------------------------------------------------------
 * STAGE 2: Capture RXDFE I/Q frame over usb0bulk10 (CMD_IQ_CAPTURE)
 * ---------------------------------------------------------------------------- */
static int av_stage_capture_iq(av_pipeline_t *p)
{
    if (!p || p->stage != AV_STAGE_RXDFE_CAPTURE) return AV_ERR_STATE;

    int rc = av_ensure_subsystems_ready(p);
    if (rc != AV_OK) return rc;

    /* Single-antenna capture avoids 50% ZOH duplicates at bw=4 (15.36 MSPS).
     * In AV_ANT_AUTO on G3, selects the active diversity chain resolved via
     * CMD_SCAN_CH (ANT2/ANT3 + G3 RX0/RX1 via s2_diversity.h). */
    uint32_t ant_mask = s2_div_manual_ant_mask((unsigned int)p->cfg.ant_mode,
                                               p->div.active_ant,
                                               p->g3_verified ? 1 : 0);
    uint32_t sf_arg = p->cfg.wait_active_window ? (AV_IQ_FLAG_WAIT_ACTIVE | 0xffffu)
                                                : 0xffffu;

    av_wtfg3_rsp_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    if (p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_IQ_CAPTURE,
                            AV_RXDFE_CFG_TAP1, p->cfg.iq_bytes, ant_mask, sf_arg,
                            &rsp, p->iq_buf, p->iq_buf_cap, 3000u) != AV_OK) {
        av_set_fault(p, AV_STAGE_RXDFE_CAPTURE, AV_ERR_USB_IO);
        return AV_ERR_USB_IO;
    }

    uint32_t npairs = rsp.len / 8u;
    if (npairs < 512u || rsp.len > p->iq_buf_cap) {
        av_set_fault(p, AV_STAGE_RXDFE_CAPTURE, AV_ERR_IQ_SHORT);
        return AV_ERR_IQ_SHORT;
    }

    /* Measure DC & RMS on up to 4096 strided pairs (matches s2_sdr_daemon.c:834-865) */
    const int16_t *s = (const int16_t *)(const void *)p->iq_buf;
    uint32_t stride = npairs / 4096u;
    if (stride == 0u) stride = 1u;
    uint32_t n_meas = npairs / stride;
    if (n_meas > 4096u) n_meas = 4096u;

    int64_t si2 = 0, sq2 = 0, si3 = 0, sq3 = 0;
    for (uint32_t k = 0u; k < n_meas; k++) {
        uint32_t idx = k * stride;
        si2 += s[4u * idx + 0u];
        sq2 += s[4u * idx + 1u];
        si3 += s[4u * idx + 2u];
        sq3 += s[4u * idx + 3u];
    }
    int32_t mi2 = (int32_t)(si2 / (int64_t)n_meas);
    int32_t mq2 = (int32_t)(sq2 / (int64_t)n_meas);
    int32_t mi3 = (int32_t)(si3 / (int64_t)n_meas);
    int32_t mq3 = (int32_t)(sq3 / (int64_t)n_meas);

    uint64_t e2 = 0ULL, e3 = 0ULL;
    for (uint32_t k = 0u; k < n_meas; k++) {
        uint32_t idx = k * stride;
        int32_t di2 = s[4u * idx + 0u] - mi2;
        int32_t dq2 = s[4u * idx + 1u] - mq2;
        int32_t di3 = s[4u * idx + 2u] - mi3;
        int32_t dq3 = s[4u * idx + 3u] - mq3;
        e2 += (uint64_t)((int64_t)di2 * di2 + (int64_t)dq2 * dq2);
        e3 += (uint64_t)((int64_t)di3 * di3 + (int64_t)dq3 * dq3);
    }
    uint32_t rms2 = av_isqrt32((uint32_t)((e2 * 100ULL) / n_meas));
    uint32_t rms3 = av_isqrt32((uint32_t)((e3 * 100ULL) / n_meas));

    /* Auto-select active 32-bit word slot (ANT2 word0 vs ANT3 word1) */
    int use_a3 = (rms3 > rms2);
    p->last_iq.raw             = p->iq_buf;
    p->last_iq.nbytes          = rsp.len;
    p->last_iq.wrap_off        = av_calc_wrap_off(rsp.len, rsp.status);
    p->last_iq.slot_offset_i16 = use_a3 ? 2u : 0u;
    p->last_iq.dc_i            = use_a3 ? mi3 : mi2;
    p->last_iq.dc_q            = use_a3 ? mq3 : mq2;
    p->last_iq.rms_x10         = use_a3 ? rms3 : rms2;
    p->last_iq.est_dbm         = -112 + av_approx_20log10(p->last_iq.rms_x10 + 1u) - 10;

    p->frames_captured++;
    p->stage = AV_STAGE_DEMOD_CVBS;
    return AV_OK;
}

/* ----------------------------------------------------------------------------
 * STAGE 3: FM-CVBS demodulation (REUSE fm_cvbs_process_i16_strided)
 * ---------------------------------------------------------------------------- */
static int av_stage_demod_cvbs(av_pipeline_t *p)
{
    if (!p || p->stage != AV_STAGE_DEMOD_CVBS) return AV_ERR_STATE;

    memset(&p->last_demod, 0, sizeof(p->last_demod));
    uint32_t npairs = p->last_iq.nbytes / 8u;

    if (p->last_iq.raw && npairs >= 512u && p->last_iq.rms_x10 >= p->cfg.min_rms_x10) {
        const int16_t *s = (const int16_t *)(const void *)p->last_iq.raw;
        uint32_t off = p->last_iq.slot_offset_i16;
        uint32_t h_before = p->demod.hsync_count;
        uint32_t wrap_pairs = p->last_iq.wrap_off / 8u;
        int fields = 0;

        /* Zero-copy 2-slice circular unroll directly into fm_cvbs_demod */
        if (wrap_pairs > 0u && wrap_pairs < npairs) {
            uint32_t tail_pairs = npairs - wrap_pairs;
            fields += fm_cvbs_process_i16_strided(&p->demod,
                                                  s + 4u * wrap_pairs + off,
                                                  tail_pairs, 4u,
                                                  p->last_iq.dc_i, p->last_iq.dc_q);
            fields += fm_cvbs_process_i16_strided(&p->demod,
                                                  s + off,
                                                  wrap_pairs, 4u,
                                                  p->last_iq.dc_i, p->last_iq.dc_q);
        } else {
            fields += fm_cvbs_process_i16_strided(&p->demod,
                                                  s + off,
                                                  npairs, 4u,
                                                  p->last_iq.dc_i, p->last_iq.dc_q);
        }

        uint32_t h_gain = p->demod.hsync_count - h_before;
        p->last_demod.hsync_gain       = h_gain;
        p->last_demod.fields_completed = fields;
        p->last_demod.out_w            = CVBS_OUT_W;
        p->last_demod.out_h            = (uint32_t)(p->demod.out_h > 0 ? p->demod.out_h : 240);
        p->last_demod.std              = p->demod.detected_std;
        p->last_demod.color_locked     = p->demod.color_locked;
        if (h_gain >= p->cfg.min_hsync_gain) {
            p->last_demod.cvbs_locked = 1;
            p->frames_demod_locked++;
        }
    }

    p->stage = AV_STAGE_VOP_DISPLAY;
    return AV_OK;
}

/* ----------------------------------------------------------------------------
 * STAGE 4: Push demodulated frame to VOP hardware plane (REUSE dji_vop_display)
 * ---------------------------------------------------------------------------- */
static int av_stage_push_vop(av_pipeline_t *p)
{
    if (!p || p->stage != AV_STAGE_VOP_DISPLAY) return AV_ERR_STATE;

    uint64_t ts = av_now_us(p);
    if (p->last_demod.cvbs_locked) {
        p->ever_had_cvbs  = 1;
        p->last_cvbs_us   = ts;
        p->holdover_stage = 0;
        p->div.unlock_streak = 0u;
        if (p->cfg.ant_mode == AV_ANT_AUTO && p->div.active_ant < S2_DIV_MAX_CHAINS) {
            uint32_t sc = (p->last_demod.hsync_gain * 100u) / 240u;
            p->div.last_hsync[p->div.active_ant] = sc > 100u ? 100u : sc;
        }

        uint32_t push_h = p->last_demod.out_h;
        if (push_h > p->vop.src_h) push_h = p->vop.src_h;
        int rc = dji_vop_push_argb(&p->vop, p->demod.fb, CVBS_OUT_W,
                                   CVBS_OUT_W, push_h, ts);
        if (rc != 0) {
            av_set_fault(p, AV_STAGE_VOP_DISPLAY, AV_ERR_VOP_PUSH);
            return AV_ERR_VOP_PUSH;
        }
        p->frames_vop_pushed++;
        if (p->radio_ops.on_frame_pushed) {
            p->radio_ops.on_frame_pushed(p->radio_ops.user);
        }

        /* Periodic automatic diversity probe via CMD_SCAN_CH (G3-gated) */
        if (p->cfg.ant_mode == AV_ANT_AUTO && p->g3_verified) {
            uint32_t interval = (p->last_iq.est_dbm < -68) ? AV_DIV_PROBE_FAST_N
                                                           : AV_DIV_PROBE_SLOW_N;
            if (++p->div.probe_ctr >= interval) {
                p->div.probe_ctr = 0u;
                (void)av_diversity_probe(p, p->tuned_nf, 0);
            }
        }
    } else {
        int is_rf_mute = (p->last_iq.rms_x10 < 50u);
        uint64_t since_cvbs = (p->ever_had_cvbs && ts >= p->last_cvbs_us)
                                  ? (ts - p->last_cvbs_us)
                                  : (AV_HOLDOVER_TOTAL_US + 1ULL);

        if (p->ever_had_cvbs && since_cvbs <= AV_HOLDOVER_TOTAL_US) {
            /* 3-stage FPV holdover (matching s2_sdr_daemon.c):
             *   Stage 1 (<=350 ms): skip brief O4 mute silently, or push 25% snow.
             *   Stage 2 (350..1500 ms): push 55% animated snow + trigger failover diversity. */
            if (is_rf_mute && since_cvbs <= AV_HOLDOVER_SOFT_US) {
                p->holdover_stage = 1;
            } else {
                int stage = (since_cvbs <= AV_HOLDOVER_SOFT_US) ? 1 : 2;
                p->holdover_stage = stage;
                uint32_t push_h = (p->demod.out_h > 0) ? (uint32_t)p->demod.out_h : 240u;
                if (push_h > p->vop.src_h) push_h = p->vop.src_h;
                av_blend_holdover_snow(p, p->demod.fb, p->holdover_fb, CVBS_OUT_W, push_h, stage);
                int rc = dji_vop_push_argb(&p->vop, p->holdover_fb, CVBS_OUT_W,
                                           CVBS_OUT_W, push_h, ts);
                if (rc != 0) {
                    av_set_fault(p, AV_STAGE_VOP_DISPLAY, AV_ERR_VOP_PUSH);
                    return AV_ERR_VOP_PUSH;
                }
                p->frames_holdover_pushed++;
                if (p->radio_ops.on_frame_pushed) {
                    p->radio_ops.on_frame_pushed(p->radio_ops.user);
                }
                if (p->cfg.ant_mode == AV_ANT_AUTO && p->g3_verified &&
                    !is_rf_mute && ++p->div.unlock_streak >= 2u) {
                    (void)av_diversity_probe(p, p->tuned_nf, 1);
                }
            }
        } else {
            /* Stage 3 (no prior lock or holdover expired > 1500 ms) */
            p->holdover_stage = 0;
            if (p->cfg.allow_smpte_fallback) {
                uint32_t slot = 0u;
                int rc = dji_vop_acquire_slot(&p->vop, &slot, 0);
                if (rc == 0) {
                    (void)dji_vop_fill_smpte_bars(p->vop.kapi_fmt,
                                                  (uint8_t *)p->vop.ring[slot].vaddr,
                                                  p->vop.planes,
                                                  p->vop.src_w, p->vop.src_h,
                                                  p->frames_smpte_pushed,
                                                  (int)p->vop.swap_uv);
                    rc = dji_vop_submit_slot(&p->vop, slot, p->vop.src_w, p->vop.src_h, ts);
                    if (rc != 0) {
                        av_set_fault(p, AV_STAGE_VOP_DISPLAY, AV_ERR_VOP_PUSH);
                        return AV_ERR_VOP_PUSH;
                    }
                    p->frames_smpte_pushed++;
                    if (p->radio_ops.on_frame_pushed) {
                        p->radio_ops.on_frame_pushed(p->radio_ops.user);
                    }
                }
            }
            if (p->cfg.ant_mode == AV_ANT_AUTO && p->g3_verified &&
                !is_rf_mute && ++p->div.probe_ctr >= 4u) {
                p->div.probe_ctr = 0u;
                (void)av_diversity_probe(p, p->tuned_nf, 1);
            }
        }
    }

    p->stage = AV_STAGE_RXDFE_CAPTURE;
    return AV_OK;
}

/* ----------------------------------------------------------------------------
 * Clean teardown: VOP close -> CMD_RESTORE_DIGITAL -> USB close -> IDLE
 * ---------------------------------------------------------------------------- */
static void av_stage_stop(av_pipeline_t *p)
{
    if (!p) return;
    p->stage = AV_STAGE_STOPPING;

    if (p->vop_ready) {
        dji_vop_close(&p->vop);
        p->vop_ready = 0;
    }

    if (p->radio_open) {
        if (p->rf_configured && p->radio_ops.s2_cmd) {
            av_wtfg3_rsp_t rsp;
            memset(&rsp, 0, sizeof(rsp));
            uint32_t dummy = 0u;
            (void)p->radio_ops.s2_cmd(p->radio_ops.user, AV_CMD_RESTORE_DIGITAL,
                                      0u, 0u, 0u, 0u, &rsp, &dummy, sizeof(dummy), 1500u);
            p->restore_digital_calls++;
        }
        if (p->radio_ops.close_bulk10) {
            p->radio_ops.close_bulk10(p->radio_ops.user);
        }
        p->radio_open = 0;
    }

    p->rf_configured  = 0;
    p->demod_ready    = 0;
    p->ever_had_cvbs  = 0;
    p->last_cvbs_us   = 0ULL;
    p->holdover_stage = 0;
    s2_div_reset(&p->div);
    p->stage          = AV_STAGE_IDLE;
}

/* Advance one deterministic step of the 4-stage pipeline state machine. */
static int av_pipeline_step(av_pipeline_t *p)
{
    if (!p) return AV_ERR_INVAL;
    switch (p->stage) {
    case AV_STAGE_IDLE:          return AV_OK;
    case AV_STAGE_BRINGUP:       return av_stage_bringup(p);
    case AV_STAGE_RXDFE_CAPTURE: return av_stage_capture_iq(p);
    case AV_STAGE_DEMOD_CVBS:    return av_stage_demod_cvbs(p);
    case AV_STAGE_VOP_DISPLAY:   return av_stage_push_vop(p);
    case AV_STAGE_STOPPING:      av_stage_stop(p); return AV_OK;
    case AV_STAGE_FAULT:         return p->last_err;
    default:                     av_set_fault(p, p->stage, AV_ERR_STATE); return AV_ERR_STATE;
    }
}

/* ============================================================================
 * Device runtime (Linux aarch64 bionic inside dji_glasses via wtfg3_mod_entry)
 * Excluded under WTFG3_ANALOG_VIDEO_HOST_TEST so host tests run without POSIX.
 * ============================================================================ */

#ifndef WTFG3_ANALOG_VIDEO_HOST_TEST

typedef struct {
    int usb_fd;
} av_dev_radio_t;

static volatile int  g_run = 0;
static volatile int  g_menu_requested = 0;
static pthread_t     g_worker;
static av_dev_radio_t g_dev_radio = { .usb_fd = -1 };
static av_pipeline_t g_pipe;
static uint8_t       g_iq_buf[AV_IQ_DUMP_MAX];

static void av_log(const char *fmt, ...)
{
    FILE *f = fopen(AV_LOG_PATH, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(f, "[analog-video] ");
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);
    fclose(f);
}

static uint64_t av_dev_now_us(void *user)
{
    (void)user;
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static void av_dev_sleep_ms(uint32_t ms, void *user)
{
    (void)user;
    struct timespec ts;
    ts.tv_sec  = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&ts, NULL);
}

static void av_dev_on_frame(void *user)
{
    (void)user;
    wtfg3_health_frame();
}

/* Shared Sparrow2 usbfs transport (framework/sdr/s2_usb_bulk.{h,c}).
 * Note(hw-verify): confirm dji_services SELinux access to /dev/bus/usb/<bus>/<dev>
 * on physical G3 hardware (vs IPC fallback to s2_sdr_daemon if denied). */
static int av_dev_open_bulk10(void *user)
{
    av_dev_radio_t *r = (av_dev_radio_t *)user;
    if (!r) return AV_ERR_INVAL;
    if (r->usb_fd >= 0) return AV_OK;

    int fd = s2_usb_open_bulk10();
    if (fd < 0) return AV_ERR_USB_OPEN;
    r->usb_fd = fd;
    return AV_OK;
}

static void av_dev_close_bulk10(void *user)
{
    av_dev_radio_t *r = (av_dev_radio_t *)user;
    if (!r || r->usb_fd < 0) return;
    s2_usb_close_bulk10(r->usb_fd);
    r->usb_fd = -1;
}

static int av_dev_s2_cmd(void *user, uint32_t cmd,
                         uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                         av_wtfg3_rsp_t *rsp, void *payload, uint32_t max_len,
                         uint32_t timeout_ms)
{
    av_dev_radio_t *r = (av_dev_radio_t *)user;
    if (!r || r->usb_fd < 0 || !rsp) return AV_ERR_INVAL;
    if (s2_usb_cmd(r->usb_fd, cmd, a0, a1, a2, a3, rsp, payload, max_len, timeout_ms) != 0) {
        return AV_ERR_USB_IO;
    }
    return AV_OK;
}

/* ============================================================================
 * Stage 1 On-Device Sparrow2 G3 Volatile Bringup (C port of s2_ap_bringup.py)
 *
 * 1. Fast path: if usb0bulk10 already answers CMD_PING with status==0, return
 *    AV_OK immediately without pulsing gpio0 or stopping dji_sdrs_agent.
 * 2. Optional helper: if AV_BRINGUP_HELPER_PATH is executable, invoke it and
 *    re-verify CMD_PING.
 * 3. Built-in C bringup (G3 e3t_zv902 only):
 *    - Read-only preflight: pigeon_current_type -> 12-image MULTI_BIN plan +
 *      IM*H v2 plain_checksum check (@0x98) + die_probe & s2_ap_hook_g3.bin check.
 *    - Quiesce dji_sdrs_agent (setprop dji.sdrs_agent_service 0, wait stopped).
 *    - Pulse gpio0 reset (0 -> 20 ms -> 1), wait 2ca3:0040, run die_probe brload,
 *      wait 18d1:d00d LK fastboot.
 *    - Open /dev/ttyS1 (921600 8N1 raw), sync ']' prompt, stage 12 images via
 *      die_probe fbflash, fail-closed verify expected_omc (0x0000a625 @ 0x894),
 *      download & copy s2_ap_hook_g3.bin to ITCM 0x00051000, patch slot 0x898,
 *      apply G3 Band 4 ITCM expansion (5470.5..5969.5 MHz), trigger AP boot.
 *    - Always restore setprop dji.sdrs_agent_service 1 (both success & failure)
 *      and confirm hooked 2ca3:1020 responds to CMD_PING.
 * ============================================================================ */

static int av_dev_file_readable(const char *path, void *user)
{
    (void)user;
    return (path && access(path, R_OK) == 0) ? 1 : 0;
}

static int av_dev_strcasestr_ascii(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0u;
        while (i < nlen && p[i] != '\0') {
            char a = p[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static int av_dev_write_sysfs(const char *path, const char *val)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t len = strlen(val);
    ssize_t n = write(fd, val, len);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

static int av_dev_read_imh_ck(const char *path, uint32_t *out_ck)
{
    uint8_t hdr[0xa0];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, hdr, sizeof(hdr));
    close(fd);
    if (n < (ssize_t)(AV_IMH_PLAIN_CK_OFF + 4u)) return 0;
    return av_imh_extract_plain_checksum(hdr, (size_t)n, out_ck);
}

/* Execute a fixed-argv binary without invoking a shell; capture stdout+stderr.
 * Returns process exit code (>= 0) or -1 on fork/exec/timeout failure. */
static int av_dev_exec_capture(const char *prog, char *const argv[],
                               int set_die_probe_env,
                               char *out_buf, size_t out_cap,
                               uint32_t timeout_ms)
{
    if (out_buf && out_cap > 0u) out_buf[0] = '\0';
    int pfd[2];
    if (pipe(pfd) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[0]);
        (void)dup2(pfd[1], STDOUT_FILENO);
        (void)dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        if (set_die_probe_env) {
            (void)setenv("DIE_PROBE_ALLOW_SEND", "1", 1);
        }
        execv(prog, argv);
        _exit(127);
    }

    close(pfd[1]);
    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    size_t used = 0u;
    uint64_t deadline = av_dev_now_us(NULL) + (uint64_t)timeout_ms * 1000ULL;
    int child_done = 0;
    int status = 0;

    while (av_dev_now_us(NULL) < deadline) {
        struct pollfd pf;
        pf.fd      = pfd[0];
        pf.events  = POLLIN;
        pf.revents = 0;
        int pr = poll(&pf, 1, 50);
        if (pr > 0 && (pf.revents & (POLLIN | POLLHUP))) {
            char tmp[256];
            ssize_t r = read(pfd[0], tmp, sizeof(tmp));
            if (r > 0 && out_buf && out_cap > 1u) {
                size_t space = out_cap - 1u - used;
                size_t take = ((size_t)r < space) ? (size_t)r : space;
                if (take > 0u) {
                    memcpy(out_buf + used, tmp, take);
                    used += take;
                    out_buf[used] = '\0';
                }
            }
        }
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            child_done = 1;
            /* Drain any trailing bytes */
            for (;;) {
                char tmp[256];
                ssize_t r = read(pfd[0], tmp, sizeof(tmp));
                if (r <= 0) break;
                if (out_buf && out_cap > 1u && used + 1u < out_cap) {
                    size_t space = out_cap - 1u - used;
                    size_t take = ((size_t)r < space) ? (size_t)r : space;
                    memcpy(out_buf + used, tmp, take);
                    used += take;
                    out_buf[used] = '\0';
                }
            }
            break;
        }
    }

    close(pfd[0]);
    if (!child_done) {
        (void)kill(pid, SIGKILL);
        (void)waitpid(pid, &status, 0);
        return -1;
    }
    if (!WIFEXITED(status)) return -1;
    return WEXITSTATUS(status);
}

static int av_dev_setprop(const char *key, const char *val)
{
    char *argv[4];
    argv[0] = (char *)"/system/bin/setprop";
    argv[1] = (char *)key;
    argv[2] = (char *)val;
    argv[3] = NULL;
    return av_dev_exec_capture("/system/bin/setprop", argv, 0, NULL, 0u, 3000u);
}

static int av_dev_getprop(const char *key, char *buf, size_t cap)
{
    char *argv[3];
    argv[0] = (char *)"/system/bin/getprop";
    argv[1] = (char *)key;
    argv[2] = NULL;
    int rc = av_dev_exec_capture("/system/bin/getprop", argv, 0, buf, cap, 3000u);
    if (rc == 0 && buf && cap > 0u) {
        size_t n = strlen(buf);
        while (n > 0u && (buf[n - 1u] == '\n' || buf[n - 1u] == '\r' || buf[n - 1u] == ' ')) {
            buf[--n] = '\0';
        }
    }
    return rc;
}

static int av_dev_ping_hook_once(void)
{
    int fd = s2_usb_open_bulk10();
    if (fd < 0) return AV_ERR_USB_OPEN;
    s2_wtfg3_rsp_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    uint32_t info[8] = {0};
    int rc = s2_usb_cmd(fd, S2_CMD_PING, 0u, 0u, 0u, 0u, &rsp, info, sizeof(info), 1000u);
    s2_usb_close_bulk10(fd);
    if (rc == 0 && rsp.magic == S2_WTFG3_MAGIC && rsp.cmd == S2_CMD_PING && rsp.status == 0u) {
        return AV_OK;
    }
    return AV_ERR_BRINGUP_REQUIRED;
}

static int av_dev_wait_usb(uint32_t vid, uint32_t pid, char *out_node, size_t cap,
                           uint32_t timeout_ms)
{
    uint64_t deadline = av_dev_now_us(NULL) + (uint64_t)timeout_ms * 1000ULL;
    while (av_dev_now_us(NULL) < deadline) {
        if (s2_usb_find_devnode(vid, pid, out_node, cap) == 0) {
            return 0;
        }
        av_dev_sleep_ms(200u, NULL);
    }
    return -1;
}

static int av_dev_open_lk_uart(void)
{
    int fd = open(AV_LK_UART_DEV, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;

    struct termios tio;
    memset(&tio, 0, sizeof(tio));
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
#ifdef B921600
        (void)cfsetispeed(&tio, B921600);
        (void)cfsetospeed(&tio, B921600);
#endif
        tio.c_cflag |= (CS8 | CREAD | CLOCAL);
        tio.c_cflag &= ~(unsigned int)(PARENB | CSTOPB);
        (void)tcsetattr(fd, TCSANOW, &tio);
    }
    return fd;
}

static size_t av_dev_lk_drain(int ufd, char *buf, size_t cap, uint32_t wait_ms)
{
    size_t used = 0u;
    if (buf && cap > 0u) buf[0] = '\0';
    uint64_t deadline = av_dev_now_us(NULL) + (uint64_t)wait_ms * 1000ULL;
    while (av_dev_now_us(NULL) < deadline) {
        struct pollfd pf;
        pf.fd      = ufd;
        pf.events  = POLLIN;
        pf.revents = 0;
        int pr = poll(&pf, 1, 30);
        if (pr > 0 && (pf.revents & POLLIN)) {
            char tmp[256];
            ssize_t r = read(ufd, tmp, sizeof(tmp));
            if (r > 0 && buf && cap > 1u) {
                size_t space = cap - 1u - used;
                size_t take = ((size_t)r < space) ? (size_t)r : space;
                if (take > 0u) {
                    memcpy(buf + used, tmp, take);
                    used += take;
                    buf[used] = '\0';
                }
            }
        }
    }
    return used;
}

static int av_dev_lk_cmd(int ufd, const char *cmd, char *out, size_t out_cap, uint32_t wait_ms)
{
    if (ufd < 0 || !cmd) return -1;
    size_t len = strlen(cmd);
    if (len > 0u) {
        if (write(ufd, cmd, len) != (ssize_t)len) return -1;
    }
    if (write(ufd, "\r", 1u) != 1) return -1;
    av_dev_sleep_ms(wait_ms, NULL);
    (void)av_dev_lk_drain(ufd, out, out_cap, 200u);
    return 0;
}

static int av_dev_lk_sync_prompt(int ufd)
{
    char rx[512];
    for (int i = 0; i < 5; i++) {
        (void)av_dev_lk_drain(ufd, rx, sizeof(rx), 150u);
        if (av_dev_lk_cmd(ufd, "", rx, sizeof(rx), 150u) == 0 && strchr(rx, ']') != NULL) {
            return 0;
        }
    }
    return -1;
}

static int av_dev_ensure_bringup(void *user)
{
    (void)user;

    /* 1. Fast path: if Sparrow2 AP hook is already live, do NOT reset gpio0. */
    if (av_dev_ping_hook_once() == AV_OK) {
        return AV_OK;
    }

    /* 2. Optional external on-device bringup helper if installed by operator. */
    if (access(AV_BRINGUP_HELPER_PATH, X_OK) == 0) {
        char *hargv[2] = { (char *)AV_BRINGUP_HELPER_PATH, NULL };
        char hlog[512];
        av_log("stage1 bringup: invoking helper %s", AV_BRINGUP_HELPER_PATH);
        int hrc = av_dev_exec_capture(AV_BRINGUP_HELPER_PATH, hargv, 0,
                                      hlog, sizeof(hlog), 45000u);
        if (hrc == 0 && av_dev_ping_hook_once() == AV_OK) {
            av_log("stage1 bringup: helper succeeded and CMD_PING OK");
            return AV_OK;
        }
        av_log("stage1 bringup: helper failed (rc=%d), falling back to built-in C bringup", hrc);
    }

    /* 3. Built-in C G3 bringup preflight (strictly read-only BEFORE touching gpio0). */
    const char *die_probe = NULL;
    if (access(AV_DIE_PROBE_PATH_1, X_OK) == 0)      die_probe = AV_DIE_PROBE_PATH_1;
    else if (access(AV_DIE_PROBE_PATH_2, X_OK) == 0) die_probe = AV_DIE_PROBE_PATH_2;

    const char *hook_bin = NULL;
    struct stat hst;
    memset(&hst, 0, sizeof(hst));
    if (stat(AV_HOOK_BIN_PATH_1, &hst) == 0 && hst.st_size > 0 &&
        (uint64_t)hst.st_size <= AV_HOOK_ITCM_MAX_BYTES) {
        hook_bin = AV_HOOK_BIN_PATH_1;
    } else if (stat(AV_HOOK_BIN_PATH_2, &hst) == 0 && hst.st_size > 0 &&
               (uint64_t)hst.st_size <= AV_HOOK_ITCM_MAX_BYTES) {
        hook_bin = AV_HOOK_BIN_PATH_2;
    }

    if (!die_probe || !hook_bin) {
        av_log("stage1 bringup preflight failed: die_probe=%s hook_bin=%s",
               die_probe ? die_probe : "(missing)", hook_bin ? hook_bin : "(missing)");
        return AV_ERR_BRINGUP_REQUIRED;
    }

    char raw_prof[64] = {0};
    FILE *pf = fopen(AV_PIGEON_TYPE_PATH, "r");
    if (pf) {
        size_t rn = fread(raw_prof, 1u, sizeof(raw_prof) - 1u, pf);
        raw_prof[rn] = '\0';
        fclose(pf);
    }

    av_g3_stage_plan_t plan;
    if (av_build_g3_stage_plan(raw_prof, av_dev_file_readable, NULL, &plan) != AV_OK) {
        av_log("stage1 bringup: failed to build G3 stage plan");
        return AV_ERR_BRINGUP_REQUIRED;
    }

    for (uint32_t i = 0u; i < AV_G3_STAGE_COUNT; i++) {
        if (access(plan.stages[i].path, R_OK) != 0) {
            av_log("stage1 bringup preflight: missing stage file %s", plan.stages[i].path);
            return AV_ERR_BRINGUP_REQUIRED;
        }
    }

    uint32_t ap_ck = 0u, l1c_ck = 0u;
    int lite_warn = 0;
    int have_ap_ck  = av_dev_read_imh_ck(plan.stages[plan.ap_idx].path, &ap_ck);
    int have_l1c_ck = av_dev_read_imh_ck(plan.stages[plan.l1c_idx].path, &l1c_ck);
    int ck_ok = (have_ap_ck && have_l1c_ck)
                    ? av_g3_verify_plain_checksums(plan.effective_profile, ap_ck, l1c_ck, &lite_warn)
                    : 0;
    av_log("stage1 preflight: profile='%s' stage_dir='%s' ap_ck=0x%08x l1c_ck=0x%08x match=%d lite_warn=%d",
           plan.effective_profile[0] ? plan.effective_profile : "root",
           plan.stage_dir, ap_ck, l1c_ck, ck_ok, lite_warn);

    /* 4. Quiesce dji_sdrs_agent cleanly before pulsing gpio0 (5 s timeout). */
    int rc = AV_ERR_BRINGUP_REQUIRED;
    int ufd = -1;
    (void)av_dev_setprop("dji.sdrs_agent_service", "0");
    {
        uint64_t q_end = av_dev_now_us(NULL) + 5000000ULL;
        while (av_dev_now_us(NULL) < q_end) {
            char svc[32] = {0};
            if (av_dev_getprop("init.svc.dji_sdrs_agent", svc, sizeof(svc)) == 0 &&
                (svc[0] == '\0' || av_streq(svc, "stopped"))) {
                break;
            }
            av_dev_sleep_ms(150u, NULL);
        }
    }

    /* 5. Pulse gpio0 reset (0 -> 20 ms -> 1) and load BootROM -> LK fastboot. */
    if (access("/sys/class/gpio/gpio0/value", W_OK) != 0) {
        (void)av_dev_write_sysfs("/sys/class/gpio/export", "0");
        (void)av_dev_write_sysfs("/sys/class/gpio/gpio0/direction", "out");
    }
    if (av_dev_write_sysfs("/sys/class/gpio/gpio0/value", "0") != 0) {
        av_log("stage1 bringup: failed to assert gpio0=0");
        goto cleanup_restore;
    }
    av_dev_sleep_ms(20u, NULL);
    if (av_dev_write_sysfs("/sys/class/gpio/gpio0/value", "1") != 0) {
        av_log("stage1 bringup: failed to deassert gpio0=1");
        goto cleanup_restore;
    }

    char br_node[64] = {0};
    if (av_dev_wait_usb(S2_USB_VID_DJI, S2_USB_PID_BOOTROM, br_node, sizeof(br_node), 8000u) != 0) {
        av_log("stage1 bringup: BootROM 2ca3:0040 timeout");
        goto cleanup_restore;
    }

    char cmd_out[1024];
    {
        char *bargv[5] = {
            (char *)die_probe, br_node, (char *)"brload",
            (char *)AV_SPARROW2_ROOT "/bootarea.img", NULL
        };
        int brc = av_dev_exec_capture(die_probe, bargv, 1, cmd_out, sizeof(cmd_out), 20000u);
        if (brc != 0 || strstr(cmd_out, "brload OK") == NULL) {
            av_log("stage1 bringup: brload failed (rc=%d)", brc);
            goto cleanup_restore;
        }
    }

    char lk_node[64] = {0};
    if (av_dev_wait_usb(S2_USB_VID_FASTBOOT, S2_USB_PID_FASTBOOT, lk_node, sizeof(lk_node), 8000u) != 0) {
        av_log("stage1 bringup: LK fastboot 18d1:d00d timeout");
        goto cleanup_restore;
    }

    /* 6. Open LK UART (/dev/ttyS1), stage 12 images, fail-closed OMC verify & hook inject. */
    ufd = av_dev_open_lk_uart();
    if (ufd < 0 || av_dev_lk_sync_prompt(ufd) != 0) {
        av_log("stage1 bringup: LK UART %s open/sync failed", AV_LK_UART_DEV);
        goto cleanup_restore;
    }

    char lk_rx[1024];
    (void)av_dev_lk_cmd(ufd, "mb 0x6110bcc9 0x57", lk_rx, sizeof(lk_rx), 100u);

    for (uint32_t i = 0u; i < AV_G3_STAGE_COUNT; i++) {
        char *fargv[6] = {
            (char *)die_probe, lk_node, (char *)"fbflash",
            (char *)plan.stages[i].partition, plan.stages[i].path, NULL
        };
        int frc = av_dev_exec_capture(die_probe, fargv, 1, cmd_out, sizeof(cmd_out), 30000u);
        if (frc != 0 || strstr(cmd_out, "OKAY") == NULL) {
            av_log("stage1 bringup: fbflash %s failed (rc=%d)", plan.stages[i].partition, frc);
            goto cleanup_restore;
        }
        (void)av_dev_lk_drain(ufd, lk_rx, sizeof(lk_rx), 150u);
    }
    if (av_dev_lk_sync_prompt(ufd) != 0) {
        av_log("stage1 bringup: LK prompt lost after staging");
        goto cleanup_restore;
    }

    /* Fail-closed G3 OMC symbol check (0x0000a625 @ 0x894..0x898) before any memory write */
    {
        char chk_cmd[48];
        snprintf(chk_cmd, sizeof(chk_cmd), "dw 0x%x 8", AV_G3_OMC_CHECK_ADDR);
        (void)av_dev_lk_cmd(ufd, chk_cmd, lk_rx, sizeof(lk_rx), 200u);
        if (!av_dev_strcasestr_ascii(lk_rx, AV_G3_OMC_EXPECTED)) {
            av_log("stage1 bringup: fail-closed OMC mismatch at 0x%x (expected %s)",
                   AV_G3_OMC_SLOT, AV_G3_OMC_EXPECTED);
            goto cleanup_restore;
        }
    }

    /* Download hook binary to LK scratch (0x61128000), copy to ITCM 0x51000, patch OMC slot */
    {
        char *dargv[5] = {
            (char *)die_probe, lk_node, (char *)"fbdownload", (char *)hook_bin, NULL
        };
        int drc = av_dev_exec_capture(die_probe, dargv, 1, cmd_out, sizeof(cmd_out), 15000u);
        if (drc != 0 || strstr(cmd_out, "OKAY") == NULL) {
            av_log("stage1 bringup: fbdownload %s failed (rc=%d)", hook_bin, drc);
            goto cleanup_restore;
        }
        (void)av_dev_lk_drain(ufd, lk_rx, sizeof(lk_rx), 150u);
        if (av_dev_lk_sync_prompt(ufd) != 0) goto cleanup_restore;

        uint32_t copy_sz = ((uint32_t)hst.st_size + 0xfffu) & ~0xfffu;
        char mc_cmd[64];
        snprintf(mc_cmd, sizeof(mc_cmd), "mc 0x61128000 0x51000 0x%x", copy_sz);
        (void)av_dev_lk_cmd(ufd, mc_cmd, lk_rx, sizeof(lk_rx), 200u);

        char mw_cmd[48];
        snprintf(mw_cmd, sizeof(mw_cmd), "mw 0x%x 0x00051001", AV_G3_OMC_SLOT);
        (void)av_dev_lk_cmd(ufd, mw_cmd, lk_rx, sizeof(lk_rx), 100u);
    }

    /* Apply G3 L1C Band 4 expansion (5470.5..5969.5 MHz, NF 0x08ec..0x0adf) if stock signature matches */
    {
        static const struct { uint32_t addr; uint32_t val; } k_g3_band4[8] = {
            { 0x71047078u, 0x00000000u },
            { 0x71047084u, 0x0adf08ecu },
            { 0x71047088u, 0x00537924u },
            { 0x71047090u, 0x00000000u },
            { 0x710493f4u, 0x00000888u },
            { 0x710493f8u, 0x000008ecu },
            { 0x71049408u, 0x01f40000u },
            { 0x7104940cu, 0x02270000u },
        };
        char b4_chk[48];
        snprintf(b4_chk, sizeof(b4_chk), "dw 0x%x 4", AV_G3_L1C_BAND4_CHECK);
        (void)av_dev_lk_cmd(ufd, b4_chk, lk_rx, sizeof(lk_rx), 200u);
        if (av_dev_strcasestr_ascii(lk_rx, AV_G3_L1C_BAND4_MAGIC)) {
            for (uint32_t i = 0u; i < 8u; i++) {
                char pcmd[48];
                snprintf(pcmd, sizeof(pcmd), "mw 0x%08x 0x%08x", k_g3_band4[i].addr, k_g3_band4[i].val);
                (void)av_dev_lk_cmd(ufd, pcmd, lk_rx, sizeof(lk_rx), 50u);
            }
            av_log("stage1 bringup: G3 L1C Band 4 expanded (5470.5..5969.5 MHz)");
        } else {
            av_log("stage1 bringup: L1C Band 4 signature mismatch at 0x%x (skipping expansion)",
                   AV_G3_L1C_BAND4_CHECK);
        }
    }

    /* Trigger stock AP boot */
    {
        static const uint32_t k_boot_flags[7] = {
            0x6110bccau, 0x6110bccbu, 0x6110bcccu, 0x6110bccdu,
            0x6110bcceu, 0x6110bcd0u, 0x6110bcd1u
        };
        for (uint32_t i = 0u; i < 7u; i++) {
            char fcmd[48];
            snprintf(fcmd, sizeof(fcmd), "mb 0x%08x 0x06", k_boot_flags[i]);
            (void)av_dev_lk_cmd(ufd, fcmd, lk_rx, sizeof(lk_rx), 50u);
        }
        char *targv[6] = {
            (char *)die_probe, lk_node, (char *)"fbflash",
            (char *)"modem-sparrow-dsp", plan.stages[plan.dsp_idx].path, NULL
        };
        (void)av_dev_exec_capture(die_probe, targv, 1, cmd_out, sizeof(cmd_out), 15000u);
    }

    close(ufd);
    ufd = -1;

    char s2_node[64] = {0};
    if (av_dev_wait_usb(S2_USB_VID_DJI, S2_USB_PID_SPARROW2, s2_node, sizeof(s2_node), 8000u) != 0) {
        av_log("stage1 bringup: hooked Sparrow2 2ca3:1020 did not enumerate");
        goto cleanup_restore;
    }

    /* Restart stock dji_sdrs_agent for 5.8 GHz RFIC/RXDFE bringup and verify CMD_PING */
    (void)av_dev_setprop("dji.sdrs_agent_service", "1");
    av_dev_sleep_ms(3500u, NULL);
    for (int attempt = 0; attempt < 5; attempt++) {
        if (av_dev_ping_hook_once() == AV_OK) {
            av_log("stage1 bringup: Sparrow2 hooked AP online at %s (CMD_PING OK)", s2_node);
            return AV_OK;
        }
        av_dev_sleep_ms(600u, NULL);
    }
    av_log("stage1 bringup: post-sdrs_agent CMD_PING failed");
    return AV_ERR_BRINGUP_REQUIRED;

cleanup_restore:
    if (ufd >= 0) close(ufd);
    (void)av_dev_setprop("dji.sdrs_agent_service", "1");
    return rc;
}

static int av_is_dji_glasses_proc(void)
{
    char comm[32] = {0};
    FILE *f = fopen("/proc/self/comm", "r");
    if (!f) return 0;
    if (!fgets(comm, sizeof(comm), f)) comm[0] = '\0';
    fclose(f);
    return strstr(comm, "dji_glasses") != NULL;
}

static int av_verify_device_build(av_build_info_t *out)
{
    static char prop_buf[16384];
    FILE *f = fopen("/system/build.prop", "r");
    if (!f) {
        if (out) memset(out, 0, sizeof(*out));
        return 0;
    }
    size_t n = fread(prop_buf, 1u, sizeof(prop_buf) - 1u, f);
    fclose(f);
    prop_buf[n] = '\0';
    return av_check_g3_buildprop(prop_buf, out);
}

static void av_load_conf_file(av_config_t *cfg)
{
    FILE *f = fopen(AV_CONF_PATH, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        (void)av_parse_config_line(cfg, line);
    }
    fclose(f);
}

static void av_write_status(const av_pipeline_t *p)
{
    FILE *f = fopen(AV_STATUS_TMP_PATH, "w");
    if (!f) return;
    fprintf(f,
            "stage=%s\n"
            "fault_stage=%s\n"
            "last_err=%d\n"
            "freq_mhz=%u\n"
            "bw_code=%u\n"
            "ant_mode=%u\n"
            "active_ant=%s\n"
            "div_probes=%u\n"
            "div_switches=%u\n"
            "holdover_stage=%d\n"
            "signal_db=%d\n"
            "captured=%u\n"
            "demod_locked=%u\n"
            "vop_pushed=%u\n"
            "holdover_pushed=%u\n"
            "smpte_pushed=%u\n",
            av_stage_name(p->stage),
            av_stage_name(p->fault_stage),
            p->last_err,
            p->cfg.freq_mhz,
            p->cfg.bw_code,
            (unsigned int)p->cfg.ant_mode,
            s2_div_chain_name(p->div.active_ant),
            p->div_probes,
            p->div.switch_count,
            p->holdover_stage,
            p->last_iq.est_dbm,
            p->frames_captured,
            p->frames_demod_locked,
            p->frames_vop_pushed,
            p->frames_holdover_pushed,
            p->frames_smpte_pushed);
    fclose(f);
    (void)rename(AV_STATUS_TMP_PATH, AV_STATUS_PATH);
}

static void av_poll_cmd_file(av_pipeline_t *p, size_t *cmd_offset)
{
    /* TODO(ui-menu-ipc): Coordinate AV_CMD_PATH tailing with analog-menu and
     * standalone s2_sdr_daemon so commands are not consumed twice when both
     * exist on device. */
    FILE *f = fopen(AV_CMD_PATH, "r");
    if (!f) return;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return; }
    if ((size_t)sz < *cmd_offset) *cmd_offset = 0u;
    if ((size_t)sz == *cmd_offset) { fclose(f); return; }
    if (fseek(f, (long)*cmd_offset, SEEK_SET) != 0) { fclose(f); return; }

    char line[160];
    while (fgets(line, sizeof(line), f)) {
        av_cmd_action_t act = AV_CMD_ACT_NONE;
        if (av_parse_cmd_line(&p->cfg, line, &act) == AV_OK) {
            if (act == AV_CMD_ACT_START_ANALOG) {
                g_menu_requested = 1;
                p->rf_configured = 0; /* trigger retune on next capture step */
            } else if (act == AV_CMD_ACT_STOP_DIGITAL) {
                g_menu_requested = 0;
            } else if (act == AV_CMD_ACT_RETUNE) {
                p->rf_configured = 0;
            } else if (act == AV_CMD_ACT_STATUS) {
                av_write_status(p);
            }
        }
    }
    long pos = ftell(f);
    if (pos >= 0) *cmd_offset = (size_t)pos;
    fclose(f);
}

static int av_opt_in_enabled(void)
{
    return g_menu_requested ||
           wtfg3_flag_enabled(AV_RT_FLAG_PATH) ||
           wtfg3_flag_enabled(AV_PERSIST_FLAG_PATH);
}

static void *av_worker_main(void *arg)
{
    (void)arg;
    av_dev_sleep_ms(2000u, NULL); /* let dji_glasses + loader settle */

    av_config_t cfg;
    av_config_default(&cfg);
    av_load_conf_file(&cfg);

    av_radio_ops_t rops = {
        .ensure_bringup  = av_dev_ensure_bringup,
        .open_bulk10     = av_dev_open_bulk10,
        .close_bulk10    = av_dev_close_bulk10,
        .s2_cmd          = av_dev_s2_cmd,
        .now_us          = av_dev_now_us,
        .sleep_ms        = av_dev_sleep_ms,
        .on_frame_pushed = av_dev_on_frame,
        .user            = &g_dev_radio,
    };

    av_pipeline_init(&g_pipe, &cfg, &rops, NULL, g_iq_buf, (uint32_t)sizeof(g_iq_buf));
    g_pipe.g3_verified = 1; /* already gated in av_mod_init */

    av_log("worker online (skeleton v%s, default freq=%u MHz bw=%u)",
           AV_MOD_VERSION, g_pipe.cfg.freq_mhz, g_pipe.cfg.bw_code);
    av_write_status(&g_pipe);

    uint64_t last_status_us = av_dev_now_us(NULL);
    size_t cmd_offset = 0u;

    while (g_run) {
        av_poll_cmd_file(&g_pipe, &cmd_offset);
        int enabled = av_opt_in_enabled();

        if (!enabled) {
            if (g_pipe.stage != AV_STAGE_IDLE) {
                av_log("opt-in disabled -> clean teardown");
                av_stage_stop(&g_pipe);
                av_write_status(&g_pipe);
            }
            av_dev_sleep_ms(100u, NULL);
            continue;
        }

        if (g_pipe.stage == AV_STAGE_IDLE) {
            av_load_conf_file(&g_pipe.cfg);
            if (av_pipeline_start(&g_pipe) == AV_OK) {
                av_log("pipeline started (stage=%s)", av_stage_name(g_pipe.stage));
            }
        } else if (g_pipe.stage == AV_STAGE_FAULT) {
            av_log("fault at stage=%s err=%d -> teardown & backoff",
                   av_stage_name(g_pipe.fault_stage), g_pipe.last_err);
            av_stage_stop(&g_pipe);
            av_write_status(&g_pipe);
            av_dev_sleep_ms(1000u, NULL);
            continue;
        } else {
            (void)av_pipeline_step(&g_pipe);
        }

        uint64_t now = av_dev_now_us(NULL);
        if ((now - last_status_us) >= 500000ULL) {
            last_status_us = now;
            av_write_status(&g_pipe);
        }
    }

    av_stage_stop(&g_pipe);
    av_write_status(&g_pipe);
    av_log("worker stopped cleanly");
    return NULL;
}

static void av_menu_cb(void *user_data)
{
    (void)user_data;
    g_menu_requested = !g_menu_requested;
    av_log("menu toggle -> requested=%d", g_menu_requested);
}

static int av_mod_init(void)
{
    if (!av_is_dji_glasses_proc()) return 0;

    (void)mkdir(AV_STATE_DIR, 0775);

    av_build_info_t bi;
    if (!av_verify_device_build(&bi)) {
        av_log("disabled (fail-closed): unsupported target device='%s' inc=%u (need e3t_zv902 32055/38460)",
               bi.device[0] ? bi.device : "?", bi.incremental);
        return 0;
    }

    g_run = 1;
    if (pthread_create(&g_worker, NULL, av_worker_main, NULL) != 0) {
        g_run = 0;
        av_log("pthread_create failed");
        return -1;
    }
    av_log("initialized on %s build %u", bi.device, bi.incremental);
    return 0;
}

static void av_mod_exit(void)
{
    if (g_run) {
        g_run = 0;
        pthread_join(g_worker, NULL);
    }
}

static int av_register_menu(const char *label, wtfg3_menu_cb cb, void *user_data)
{
    /* TODO(ui-menu-ipc): Forward to native menu bridge once menu-inject exposes
     * a runtime registration hook (api.h placeholder). */
    (void)cb;
    (void)user_data;
    av_log("register_menu placeholder: '%s'", label ? label : "(null)");
    return 0;
}

static const wtfg3_mod_t g_analog_video_mod = {
    .name          = AV_MOD_NAME,
    .version       = AV_MOD_VERSION,
    .api_version   = WTFG3_MOD_API_VERSION,
    .init          = av_mod_init,
    .exit          = av_mod_exit,
    .register_menu = av_register_menu,
};

WTFG3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)
{
    (void)av_menu_cb; /* reserved for register_menu bridge */
    return &g_analog_video_mod;
}

#endif /* WTFG3_ANALOG_VIDEO_HOST_TEST */
