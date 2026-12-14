/*
 * s2_sdr_daemon_v2.c — Freestanding aarch64 Sparrow2 Internal SDR Engine (v2 draft).
 *
 * Clean-room MIT improvements over OpenDJI sdr/s2_sdr_daemon.c:
 *   1. Fast FPV live loop:
 *      - Zero-copy split circular wrap handling (eliminates 1.96 MiB rot_tmp + 0.98 MiB
 *        g_demod_iq + two 245,760-sample memory passes via fm_cvbs_process_i16_strided).
 *      - Skips 16x 256-pt FFT + waterfall + 2048-pt FM scope whenever CVBS video or
 *        FPV holdover is active.
 *      - Removes unconditional sleep_ms(30) when video is locked (0 ms locked, 5 ms mute retry).
 *      - Uses wire-compatible CMD_IQ_CAPTURE active-window flag (0x8000ffffu) when locked.
 *      - Fixes ANT3 (0x08) slot selection (auto-picks active word0/word1) and lowers demod
 *        gate from rms_x10 >= 800 (-65 dBm) to rms_x10 >= 80 (~-84 dBm, +20 dB range!).
 *      - Resets demodulator & holdover state cleanly on channel switches.
 *   2. Real automatic antenna diversity (cur_ant == 0 AUTO):
 *      - N3 (e3t_zv300): simultaneous ANT2 (0x04) vs ANT3 (0x08) 2 ms on-die RSSI probes via
 *        CMD_SCAN_CH (~6 ms, zero bulk transfer) — preserved identical to upstream.
 *      - G3 (e3t_zv902, gated via s2_buildprop_is_g3() == 1): 4-chain quadversity
 *        ("MRC4") evaluating ANT2/ANT3 (0x0c) and RX0/RX1 (0x03) via dual-pair
 *        CMD_SCAN_CH probes with echo-ack fallback, then combining the active
 *        coherent pair with s2_mrc_combine() (from s2_mrc.h) before FM-CVBS demod.
 *      - Hysteresis switching: +3 dB advantage across 2 probes for the same candidate
 *        (or +6 dB / unlock failover >= +1.2 dB instant).
 *   3. Smooth FPV holdover / animated analog snow on micro-fades & 60 ms O4 mute windows:
 *      - Never jumps abruptly to FFT/waterfall during brief fades (<= 1500 ms configurable).
 *      - Stage 1 (<= 350 ms): skips O4 mute frames silently or blends 25% soft snow + WEAK HUD.
 *      - Stage 2 (350..1500 ms): blends 55% animated analog static + LOW SIGNAL OSD banner.
 *      - Stage 3 (> 1500 ms): transitions cleanly to live RF Spectrum + keeps updating status.
 */

#include <stddef.h>
#include <stdint.h>

typedef uint8_t  u8;
typedef int8_t   s8;
typedef uint16_t u16;
typedef int16_t  s16;
typedef uint32_t u32;
typedef int32_t  s32;
typedef uint64_t u64;
typedef int64_t  s64;

#include "fm_cvbs_demod.h"
#include "s2_shareram.h"
#include "s2_diversity.h"
#include "s2_usb_bulk.h"
#include "s2_mrc.h"
#include "s2_fm_rx.h"
#include "s2_raw_rx.h"

/* ---- Linux aarch64 syscall numbers ---- */
#define SYS_unlinkat      35
#define SYS_openat        56
#define SYS_close         57
#define SYS_read          63
#define SYS_write         64
#define SYS_nanosleep     101
#define SYS_clock_gettime 113
#define SYS_renameat      38
#define SYS_mkdirat       34
#define SYS_exit_group    94
#define SYS_exit          93
#define SYS_clone         220
#define SYS_sched_setaffinity 122
#define SYS_sched_setscheduler 119

#define AT_FDCWD          (-100)
#define O_RDONLY          0
#define O_WRONLY          1
#define O_RDWR            2
#define O_CREAT           0100
#define O_TRUNC           01000
#define CLOCK_MONOTONIC   1

struct timespec {
    s64 tv_sec;
    s64 tv_nsec;
};

/* ---- WTFG3 Sparrow2 USB 3.0 protocol (shared via s2_usb_bulk.h) ---- */
#define WTFG3_MAGIC           S2_WTFG3_MAGIC
#define CMD_PING             S2_CMD_PING
#define CMD_R32              S2_CMD_R32
#define CMD_W32              S2_CMD_W32
#define CMD_READ_MEM         S2_CMD_READ_MEM
#define CMD_IQ_CAPTURE       S2_CMD_IQ_CAPTURE
#define CMD_BENCH_TX         S2_CMD_BENCH_TX
#define CMD_IQ_ARM_ONLY      S2_CMD_IQ_ARM_ONLY
#define CMD_W32_BATCH        S2_CMD_W32_BATCH
#define CMD_TUNE_5G          S2_CMD_TUNE_5G
#define CMD_SET_BW           S2_CMD_SET_BW
#define CMD_SCAN_CH          S2_CMD_SCAN_CH
#define CMD_IQ_STREAM_I8     S2_CMD_IQ_STREAM_I8
#define CMD_IQ_STREAM_RAW    S2_CMD_IQ_STREAM_RAW
#define CMD_RESTORE_DIGITAL  S2_CMD_RESTORE_DIGITAL

#define IQ_FLAG_WAIT_ACTIVE  S2_IQ_FLAG_WAIT_ACTIVE

/* FPV holdover & diversity tuning constants */
#define HOLDOVER_SOFT_US      350000ULL  /* 350 ms micro-fade window */
#define HOLDOVER_TOTAL_US    1500000ULL  /* 1500 ms total holdover before spectrum fallback */
#define DIV_PROBE_FAST_N      6u         /* probe every 6 frames when weak (<-68 dBm) */
#define DIV_PROBE_SLOW_N     18u         /* probe every 18 frames when strong (>=-68 dBm) */

/* ---- IPC file paths ---- */
#define WTFG3_DIR         "/data/local/tmp/wtfg3"
#define PATH_ANALOG_ON   WTFG3_DIR "/analog-on"
#define PATH_ANALOG_CMD  WTFG3_DIR "/analog.cmd"
#define PATH_ANALOG_ST   WTFG3_DIR "/analog.status"
#define PATH_ANALOG_TMP  WTFG3_DIR "/analog.status.tmp"
#define PATH_MENU_CMD    WTFG3_DIR "/menu.cmd"
#define PATH_SCAN_TXT    WTFG3_DIR "/scan-results.txt"
#define PATH_CANVAS_BIN  WTFG3_DIR "/sdr-canvas.bin"
#define PATH_CANVAS_TMP  WTFG3_DIR "/sdr-canvas.bin.tmp"

#define SDR_CANVAS_MAGIC 0x5244534fu
#define CANVAS_W         640u
#define CANVAS_H         360u

struct sdr_canvas_hdr {
    u32 magic;
    u32 w;
    u32 h;
    u32 seq;
    u32 mode;        /* 0=digital, 1=analog, 2=scanning */
    u32 freq_mhz;
    s32 signal_db;
    u32 ant_sel;     /* 0=AUTO (2CH N3 / 4CH G3), 1=ANT2, 2=ANT3, 3=RX0 (G3), 4=RX1 (G3) */
    u32 hsync_score; /* 0..100 analog video sync confidence */
    u32 reserved[7];
};

/* ---- Syscall wrappers ---- */
static inline s64 sc6(u64 nr, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5)
{
    register u64 x8 __asm__("x8") = nr;
    register u64 x0 __asm__("x0") = a0;
    register u64 x1 __asm__("x1") = a1;
    register u64 x2 __asm__("x2") = a2;
    register u64 x3 __asm__("x3") = a3;
    register u64 x4 __asm__("x4") = a4;
    register u64 x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return (s64)x0;
}

static s64 sys_open(const char *p, int f, int m) { return sc6(SYS_openat, (u64)AT_FDCWD, (u64)p, (u64)f, (u64)m, 0, 0); }
static s64 sys_close(int fd) { return sc6(SYS_close, (u64)fd, 0, 0, 0, 0, 0); }
static s64 sys_read(int fd, void *b, size_t n) { return sc6(SYS_read, (u64)fd, (u64)b, (u64)n, 0, 0, 0); }
static s64 sys_write(int fd, const void *b, size_t n) { return sc6(SYS_write, (u64)fd, (u64)b, (u64)n, 0, 0, 0); }
static s64 sys_rename(const char *o, const char *n) { return sc6(SYS_renameat, (u64)AT_FDCWD, (u64)o, (u64)AT_FDCWD, (u64)n, 0, 0); }
static s64 sys_unlink(const char *p) { return sc6(SYS_unlinkat, (u64)AT_FDCWD, (u64)p, 0, 0, 0, 0); }
static s64 sys_mkdir(const char *p, int m) { return sc6(SYS_mkdirat, (u64)AT_FDCWD, (u64)p, (u64)m, 0, 0, 0); }

static void sleep_ms(u32 ms)
{
    struct timespec ts;
    ts.tv_sec  = (s64)(ms / 1000u);
    ts.tv_nsec = (s64)((ms % 1000u) * 1000000u);
    sc6(SYS_nanosleep, (u64)&ts, 0, 0, 0, 0, 0);
}

static u64 now_us(void)
{
    struct timespec ts = {0, 0};
    sc6(SYS_clock_gettime, CLOCK_MONOTONIC, (u64)&ts, 0, 0, 0, 0);
    return (u64)ts.tv_sec * 1000000ULL + (u64)ts.tv_nsec / 1000ULL;
}

/* CPU time of the calling thread (CLOCK_THREAD_CPUTIME_ID), microseconds */
static u64 thread_cpu_us(void)
{
    struct timespec ts = {0, 0};
    sc6(SYS_clock_gettime, 3u, (u64)&ts, 0, 0, 0, 0);
    return (u64)ts.tv_sec * 1000000ULL + (u64)ts.tv_nsec / 1000ULL;
}

/* Calling thread: SCHED_FIFO at prio (> 0) or back to SCHED_OTHER (prio 0). 1 = granted. */
static int thread_set_fifo(int prio)
{
    int param = prio > 0 ? prio : 0;
    return (s64)sc6(SYS_sched_setscheduler, 0, prio > 0 ? 1u : 0u, (u64)&param, 0, 0, 0) == 0;
}
/* Calling thread: pin to one CPU (0..7), or all CPUs (cpu < 0). */
static void thread_set_cpu(int cpu)
{
    u64 mask = (cpu >= 0 && cpu < 64) ? (1ull << (u32)cpu) : 0xffull;
    sc6(SYS_sched_setaffinity, 0, sizeof(mask), (u64)&mask, 0, 0, 0);
}

/* ---- Minimal freestanding string/format helpers ---- */
static size_t slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == 0 && *b == 0; }
static int starts_with(const char *s, const char *p) { while (*p) { if (*s++ != *p++) return 0; } return 1; }
static void mset(void *d, u8 v, size_t n) { u8 *p = (u8 *)d; while (n--) *p++ = v; }

static void out_str(const char *s) { sys_write(1, s, slen(s)); }
static void err_str(const char *s) { sys_write(2, s, slen(s)); }

static char *buf_str(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *buf_u64(char *p, u64 v)
{
    char t[24]; int i = 0;
    if (v == 0) { *p++ = '0'; *p = 0; return p; }
    while (v) { t[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i--) *p++ = t[i];
    *p = 0;
    return p;
}
static char *buf_s64(char *p, s64 v) { if (v < 0) { *p++ = '-'; v = -v; } return buf_u64(p, (u64)v); }
static char *buf_hex16(char *p, u32 v)
{
    static const char H[] = "0123456789abcdef";
    for (int i = 3; i >= 0; i--) *p++ = H[(v >> (i * 4)) & 0xf];
    *p = 0;
    return p;
}

static u32 parse_hex(const char *s)
{
    u32 v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s) {
        char c = *s++; u32 d;
        if (c >= '0' && c <= '9') d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
    }
    return v;
}

static s32 parse_dec(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return (s32)parse_hex(s);
    s32 v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

static u32 isqrt32(u32 x)
{
    u32 r = 0u, bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0u) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static s32 approx_20log10(u32 x)
{
    if (x <= 1u) return 0;
    u32 bit = 0;
    u32 t = x;
    while (t > 1u) { t >>= 1; bit++; }
    u32 base = 1u << bit;
    u32 frac = (bit >= 10u) ? ((x - base) >> (bit - 10u)) : ((x - base) << (10u - bit));
    u32 db_x10 = bit * 60u + (frac * 60u) / 1024u;
    return (s32)(db_x10 / 10u);
}

static const char *const BAND_NAMES[11] = {
    "A", "B", "E", "F", "R", "L", "D", "U", "O", "H", "X"
};

static const u16 BAND_FREQ[11][8] = {
    {5865,5845,5825,5805,5785,5765,5745,5725},
    {5733,5752,5771,5790,5809,5828,5847,5866},
    {5705,5685,5665,5645,5885,5905,5925,5945},
    {5740,5760,5780,5800,5820,5840,5860,5880},
    {5658,5695,5732,5769,5806,5843,5880,5917},
    {5333,5373,5413,5453,5493,5533,5573,5613},
    {5362,5399,5436,5473,5510,5547,5584,5621},
    {5325,5348,5371,5394,5417,5440,5463,5486},
    {5474,5492,5510,5528,5546,5564,5582,5600},
    {5653,5703,5753,5803,5853,5903,5953,6003},
    {4990,5020,5050,5080,5110,5140,5170,5200}
};

static u32 mhz_to_nf(u32 mhz)
{
    if (mhz >= 5130u && mhz <= 5249u) return 2064u + (mhz - 5130u);
    if (mhz >= 5470u && mhz <= 5969u) return 2284u + (mhz - 5470u);
    return 0u;
}

/* ---- USB 3.0 usbfs transport (shared via framework/sdr/s2_usb_bulk.{h,c}) ---- */
static int read_sys_str(const char *path, char *buf, size_t max)
{
    s64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    s64 n = sys_read((int)fd, buf, max - 1);
    sys_close((int)fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    return 0;
}

static inline int open_sparrow2_bulk10(void)
{
    return s2_usb_open_bulk10();
}

static inline void close_sparrow2_bulk10(int fd)
{
    s2_usb_close_bulk10(fd);
}

static inline int s2_cmd(int fd, u32 cmd, u32 a0, u32 a1, u32 a2, u32 a3,
                         s2_wtfg3_rsp_t *rsp, void *payload, u32 max_len, u32 tmo)
{
    return s2_usb_cmd(fd, cmd, a0, a1, a2, a3, rsp, payload, max_len, tmo);
}

static s32 read_soc_temp_c(void)
{
    char tmp[32];
    if (read_sys_str("/sys/class/thermal/thermal_zone0/temp", tmp, sizeof(tmp)) == 0) {
        s32 v = parse_dec(tmp);
        if (v > 1000) v /= 1000;
        if (v >= 0 && v <= 125) return v;
    }
    return 42;
}

static int write_file_atomic(const char *tmp_path, const char *final_path, const void *buf, size_t len)
{
    s64 fd = sys_open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t off = 0;
    const u8 *p = (const u8 *)buf;
    while (off < len) {
        s64 n = sys_write((int)fd, p + off, len - off);
        if (n <= 0) { sys_close((int)fd); return -1; }
        off += (size_t)n;
    }
    sys_close((int)fd);
    sys_rename(tmp_path, final_path);
    return 0;
}

/* ---- Fixed-point 256-point Radix-2 FFT + FM Discriminator (spectrum-only mode) ---- */
static const s16 SIN_Q15[65] = {
        0,   804,  1608,  2410,  3212,  4011,  4808,  5602,
     6393,  7179,  7962,  8739,  9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767
};

static s16 lut_sin(u32 idx256)
{
    idx256 &= 255u;
    if (idx256 <= 64u)  return SIN_Q15[idx256];
    if (idx256 <= 128u) return SIN_Q15[128u - idx256];
    if (idx256 <= 192u) return (s16)(-SIN_Q15[idx256 - 128u]);
    return (s16)(-SIN_Q15[256u - idx256]);
}
static s16 lut_cos(u32 idx256) { return lut_sin(idx256 + 64u); }

static void fft256(s32 *re, s32 *im)
{
    for (u32 i = 1u, j = 0u; i < 256u; i++) {
        u32 bit = 128u;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            s32 tr = re[i]; re[i] = re[j]; re[j] = tr;
            s32 ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (u32 len = 2u; len <= 256u; len <<= 1) {
        u32 half = len >> 1;
        u32 step = 256u / len;
        for (u32 i = 0u; i < 256u; i += len) {
            u32 ang = 0u;
            for (u32 j = 0u; j < half; j++) {
                s32 wr = lut_cos(ang);
                s32 wi = -lut_sin(ang);
                u32 u = i + j, v = u + half;
                s32 tr = (s32)(((s64)re[v] * wr - (s64)im[v] * wi) >> 15);
                s32 ti = (s32)(((s64)re[v] * wi + (s64)im[v] * wr) >> 15);
                re[v] = (re[u] - tr) >> 1;
                im[v] = (im[u] - ti) >> 1;
                re[u] = (re[u] + tr) >> 1;
                im[u] = (im[u] + ti) >> 1;
                ang += step;
            }
        }
    }
}

static inline s32 fast_fm_discrim(s32 i0, s32 q0, s32 i1, s32 q1)
{
    s32 dot   = i1 * i0 + q1 * q0;
    s32 cross = q1 * i0 - i1 * q0;
    s32 ad = dot < 0 ? -dot : dot;
    s32 ac = cross < 0 ? -cross : cross;
    s32 denom = ad + ac + 1;
    if (dot >= 0) return (cross * 64) / denom;
    return ((cross >= 0) ? 1 : -1) * (127 - (ad * 64) / denom);
}

/* ---- Global daemon & DSP state (2.95 MiB lighter BSS than v1: no rot_tmp, no g_demod_iq!) ----
 * SHARERAM I/Q window is selected at runtime from /system/build.prop via s2_shareram.h:
 *   - G3 (e3t_zv902): dst=0x73278000, capture=0x00140000 (10.67 ms @ 15.36 MSPS; avoids
 *                     live L1C RAM 0x731d8000..0x731effff & stock RXDFE 0x73200000..0x73277fff;
 *                     finding adopted from AnalG3N MIT / 0x796935)
 *   - N3 (e3t_zv300): dst=0x731d8000, capture=0x001e0000 (16.00 ms, unchanged upstream) */
#define ANALOG_IQ_BUF_MAX  S2_IQ_CAPTURE_BYTES_N3
static u8  g_iq_buf[ANALOG_IQ_BUF_MAX];
static u32 g_iq_dump_dst     = S2_IQ_DUMP_DST;
static u32 g_analog_iq_bytes = S2_IQ_CAPTURE_BYTES;
static int g_is_g3           = 0; /* 1 only when /system/build.prop confirms e3t_zv902 (G3) */
static fm_cvbs_demod_t g_demod;
static int g_demod_inited;
/* Forced CVBS standard knob (set-std command). CVBS_STD_AUTO keeps auto-detection;
 * reapplied on every demod (re)init so it survives mode/channel changes. */
static cvbs_std_t g_force_std = CVBS_STD_AUTO;
static u32 g_psd_db[256];
static u32 g_psd_peak[256];
static u8  g_waterfall[120][256];
static u32 g_wf_row;
static s8  g_fm_scope[512];
static u32 g_scan_rms[11][8];
static s32 g_scan_db[11][8];
static u8  g_scan_hit[11][8];
static char g_scan_mask_hex[24] = "0000000000000000000000";
static u32 g_snow_rng = 0x9e3779b9u;

/* G3-only MRC chunk buffers & telemetry (never used on N3, g_is_g3 == 0) */
#define S2_MRC_CHUNK_NSAMP 8192u
static s16   g_mrc_ch_iq[2][S2_MRC_CHUNK_NSAMP * 2u];
static s16   g_mrc_out_iq[S2_MRC_CHUNK_NSAMP * 2u];
static float g_mrc_last_gain_db = 0.0f;
static u32   g_mrc_active_mask  = 0u;

static struct {
    struct sdr_canvas_hdr hdr;
    u32 pixels[CANVAS_W * CANVAS_H];
} g_canvas;

/* Tiny 5x7 ASCII bitmap font */
static u8 font5x7_row(char c, int r)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    static const u8 DIG[10][7] = {
        {0x0e,0x11,0x13,0x15,0x19,0x11,0x0e}, {0x04,0x0c,0x04,0x04,0x04,0x04,0x0e},
        {0x0e,0x11,0x01,0x06,0x08,0x10,0x1f}, {0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e},
        {0x02,0x06,0x0a,0x12,0x1f,0x02,0x02}, {0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e},
        {0x06,0x08,0x10,0x1e,0x11,0x11,0x0e}, {0x1f,0x01,0x02,0x04,0x08,0x08,0x08},
        {0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e}, {0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c}
    };
    static const u8 LET[26][7] = {
        {0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}, {0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e},
        {0x0e,0x11,0x10,0x10,0x10,0x11,0x0e}, {0x1c,0x12,0x11,0x11,0x11,0x12,0x1c},
        {0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f}, {0x1f,0x10,0x10,0x1e,0x10,0x10,0x10},
        {0x0e,0x11,0x10,0x17,0x11,0x11,0x0f}, {0x11,0x11,0x11,0x1f,0x11,0x11,0x11},
        {0x0e,0x04,0x04,0x04,0x04,0x04,0x0e}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0c},
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1f},
        {0x11,0x1b,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
        {0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}, {0x1e,0x11,0x11,0x1e,0x10,0x10,0x10},
        {0x0e,0x11,0x11,0x11,0x15,0x12,0x0d}, {0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},
        {0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e}, {0x1f,0x04,0x04,0x04,0x04,0x04,0x04},
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0e}, {0x11,0x11,0x11,0x11,0x11,0x0a,0x04},
        {0x11,0x11,0x11,0x15,0x15,0x1b,0x11}, {0x11,0x11,0x0a,0x04,0x0a,0x11,0x11},
        {0x11,0x11,0x0a,0x04,0x04,0x04,0x04}, {0x1f,0x01,0x02,0x04,0x08,0x10,0x1f}
    };
    if (r < 0 || r >= 7) return 0;
    if (c >= '0' && c <= '9') return DIG[c - '0'][r];
    if (c >= 'A' && c <= 'Z') return LET[c - 'A'][r];
    if (c == '-') return (r == 3) ? 0x1f : 0;
    if (c == '+') return (r == 3) ? 0x1f : (r >= 1 && r <= 5) ? 0x04 : 0;
    if (c == '.') return (r == 6) ? 0x04 : 0;
    if (c == ':') return (r == 2 || r == 5) ? 0x04 : 0;
    if (c == '|') return 0x04;
    if (c == '/') return (r >= 1 && r <= 5) ? (u8)(1u << (r - 1)) : 0;
    return 0;
}

static void px_fill(u32 x, u32 y, u32 w, u32 h, u32 col)
{
    for (u32 j = 0; j < h && (y + j) < CANVAS_H; j++) {
        u32 *row = &g_canvas.pixels[(y + j) * CANVAS_W];
        for (u32 i = 0; i < w && (x + i) < CANVAS_W; i++) row[x + i] = col;
    }
}

static void px_text(u32 x, u32 y, const char *s, u32 col)
{
    while (*s && x + 6 < CANVAS_W) {
        for (int r = 0; r < 7; r++) {
            u8 bits = font5x7_row(*s, r);
            for (int c = 0; c < 5; c++) {
                if (bits & (0x10u >> c)) {
                    if (y + (u32)r < CANVAS_H && x + (u32)c < CANVAS_W)
                        g_canvas.pixels[(y + (u32)r) * CANVAS_W + (x + (u32)c)] = col;
                }
            }
        }
        x += 6;
        s++;
    }
}

/* Fast animated analog snow overlay on last video frame (holdover_stage: 1=25% snow, 2=55% snow) */
static void apply_holdover_snow(int stage)
{
    u32 x = g_snow_rng;
    u32 *px = g_canvas.pixels;
    const u32 total = CANVAS_W * CANVAS_H;
    if (stage == 1) {
        /* 75% video + 25% animated static snow */
        for (u32 i = 24u * CANVAS_W; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            u32 n = (x & 0xffu);
            u32 p = px[i];
            u32 r = (((p >> 16) & 0xffu) * 3u + n) >> 2;
            u32 g = (((p >>  8) & 0xffu) * 3u + n) >> 2;
            u32 b = (((p >>  0) & 0xffu) * 3u + n) >> 2;
            px[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    } else {
        /* ~44% video + ~56% animated static snow (clear visual fade warning without blanking) */
        for (u32 i = 24u * CANVAS_W; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            u32 n = (x & 0xffu);
            u32 p = px[i];
            u32 r = (((p >> 16) & 0xffu) * 3u + n * 5u) >> 3;
            u32 g = (((p >>  8) & 0xffu) * 3u + n * 5u) >> 3;
            u32 b = (((p >>  0) & 0xffu) * 3u + n * 5u) >> 3;
            px[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
    g_snow_rng = x;
}

static u32 thermal_color(u8 v)
{
    u32 r, g, b;
    if (v < 64u)       { r = 4; g = v * 2u; b = 32u + v * 3u; }
    else if (v < 128u) { u32 t = v - 64u; r = 4; g = 128u + t * 2u; b = 224u - t * 3u; }
    else if (v < 192u) { u32 t = v - 128u; r = t * 4u; g = 255u; b = 32u - (t >> 1); }
    else               { u32 t = v - 192u; r = 255u; g = 255u - t * 4u; b = t * 2u; }
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

/* holdover_stage: 0=live CVBS or spectrum, 1=micro-fade (25% snow), 2=holdover (55% snow + OSD warn) */
static void render_canvas(u32 mode, u32 freq_mhz, const char *band_lbl, u32 ch_num,
                          s32 sig_db, u32 ant_sel, u32 div_active_ant, u32 hsync_score,
                          u32 seq, int use_cvbs, int holdover_stage)
{
    g_canvas.hdr.magic       = SDR_CANVAS_MAGIC;
    g_canvas.hdr.w           = CANVAS_W;
    g_canvas.hdr.h           = CANVAS_H;
    g_canvas.hdr.seq         = seq;
    g_canvas.hdr.mode        = mode;
    g_canvas.hdr.freq_mhz    = freq_mhz;
    g_canvas.hdr.signal_db   = sig_db;
    g_canvas.hdr.ant_sel     = ant_sel;
    g_canvas.hdr.hsync_score = hsync_score;

    if (use_cvbs || holdover_stage > 0) {
        fm_cvbs_blit_640x360(&g_demod, g_canvas.pixels, (int)CANVAS_W);
        if (holdover_stage > 0) {
            apply_holdover_snow(holdover_stage);
        }
        u32 bar_bg  = (holdover_stage == 2) ? 0xd04a1610u : (holdover_stage == 1 ? 0xd0382a10u : 0xd0102434u);
        u32 bar_lin = (holdover_stage == 2) ? 0xffff4a3bu : (holdover_stage == 1 ? 0xffffc43bu : 0xff2fd3c8u);
        px_fill(0, 0, CANVAS_W, 24, bar_bg);
        px_fill(0, 23, CANVAS_W, 1, bar_lin);
        char hud[128], *p = hud;
        p = buf_str(p, "WTFG3 ");
        p = buf_str(p, band_lbl); p = buf_u64(p, ch_num);
        p = buf_str(p, " "); p = buf_u64(p, freq_mhz); p = buf_str(p, "M | ");
        p = buf_s64(p, sig_db); p = buf_str(p, "dBm | ");
        if (ant_sel == 0u) {
            if (g_is_g3 && g_mrc_active_mask != 0u) {
                p = buf_str(p, g_mrc_active_mask == S2_ANT_MASK_RX01_PAIR ? "MRC4:R0+R1" : "MRC4:A2+A3");
                if (g_mrc_last_gain_db >= 0.5f) {
                    u32 g_x10 = (u32)(g_mrc_last_gain_db * 10.0f + 0.5f);
                    p = buf_str(p, " +"); p = buf_u64(p, g_x10 / 10u);
                    p = buf_str(p, ".");  p = buf_u64(p, g_x10 % 10u);
                    p = buf_str(p, "dB");
                }
            } else {
                p = buf_str(p, g_is_g3 ? "AUTO4:" : "AUTO:");
                p = buf_str(p, s2_div_chain_name(div_active_ant));
            }
            p = buf_str(p, " | ");
        } else {
            p = buf_str(p, s2_div_manual_ant_label(ant_sel, g_is_g3));
            p = buf_str(p, " | ");
        }
        if (holdover_stage == 2) {
            p = buf_str(p, "LOW SIGNAL HOLDOVER");
        } else if (holdover_stage == 1) {
            p = buf_str(p, "WEAK SIG");
        } else {
            p = buf_str(p, g_demod.detected_std == CVBS_STD_PAL ? "PAL " : "NTSC ");
            p = buf_str(p, g_demod.color_locked ? "CLR | H" : "BW | H");
            p = buf_u64(p, g_demod.hsync_count);
            p = buf_str(p, " V"); p = buf_u64(p, g_demod.vsync_count);
        }
        px_text(8, 8, hud, 0xffe8f7ff);

        if (holdover_stage == 2) {
            px_fill(200, 162, 240, 32, 0xd03a100cu);
            px_fill(200, 162, 240, 2, 0xffff5544u);
            px_fill(200, 192, 240, 2, 0xffff5544u);
            px_text(224, 174, "LOW SIGNAL - HOLDOVER", 0xffffd866u);
        }
        write_file_atomic(PATH_CANVAS_TMP, PATH_CANVAS_BIN, &g_canvas, sizeof(g_canvas));
        return;
    }

    /* RF Spectrum + Waterfall + FM Baseband + Raceband Scanner view */
    px_fill(0, 0, CANVAS_W, CANVAS_H, 0xff08121a);
    px_fill(0, 0, CANVAS_W, 24, 0xff102434);
    px_fill(0, 23, CANVAS_W, 1, 0xff2fd3c8);
    char hud[128], *p = hud;
    p = buf_str(p, "WTFG3 SPARROW2 SDR | ");
    p = buf_str(p, mode == 2 ? "SCANNING " : (mode == 1 ? "ANALOG " : "DIGITAL "));
    p = buf_str(p, band_lbl); p = buf_u64(p, ch_num);
    p = buf_str(p, " "); p = buf_u64(p, freq_mhz); p = buf_str(p, " MHZ | ");
    p = buf_s64(p, sig_db); p = buf_str(p, " DBM | ");
    if (ant_sel == 0u) {
        if (g_is_g3 && g_mrc_active_mask != 0u) {
            p = buf_str(p, g_mrc_active_mask == S2_ANT_MASK_RX01_PAIR ? "MRC4:R0+R1" : "MRC4:A2+A3");
        } else {
            p = buf_str(p, g_is_g3 ? "AUTO4:" : "AUTO:");
            p = buf_str(p, s2_div_chain_name(div_active_ant));
        }
    } else {
        p = buf_str(p, s2_div_manual_ant_label(ant_sel, g_is_g3));
    }
    p = buf_str(p, " | SYNC "); p = buf_u64(p, hsync_score);
    px_text(8, 8, hud, 0xffe8f7ff);

    px_fill(12, 32, 512, 116, 0xff050c12);
    for (u32 gy = 48; gy < 148; gy += 24) px_fill(12, gy, 512, 1, 0xff142636);
    px_fill(12 + 256, 32, 1, 116, 0xff244056);
    for (u32 i = 0; i < 256; i++) {
        u32 v = g_psd_db[i]; if (v > 100u) v = 100u;
        u32 pk = g_psd_peak[i]; if (pk > 100u) pk = 100u;
        u32 h  = (v * 110u) / 100u;
        u32 hp = (pk * 110u) / 100u;
        u32 x  = 12u + i * 2u;
        if (h > 0) px_fill(x, 146u - h, 2, h, 0xff2fd3c8);
        px_fill(x, 146u - hp, 2, 2, 0xffb6ff3b);
    }
    px_text(16, 35, g_is_g3 ? "LIVE 15.36 MSPS RF SPECTRUM (4CH RX0-3)"
                            : "LIVE 15.36 MSPS RF SPECTRUM (ANT2/3)", 0xff7de3ff);

    for (u32 r = 0; r < 120u; r++) {
        u32 src_r = (g_wf_row + 120u - 1u - r) % 120u;
        u32 *dst = &g_canvas.pixels[(156u + r) * CANVAS_W + 12u];
        for (u32 i = 0; i < 256u; i++) {
            u32 col = thermal_color(g_waterfall[src_r][i]);
            dst[i * 2u] = col;
            dst[i * 2u + 1u] = col;
        }
    }
    px_text(16, 159, "WATERFALL", 0xffe8f7ff);

    px_fill(12, 284, 512, 68, 0xff050c12);
    px_fill(12, 318, 512, 1, 0xff142636);
    for (u32 i = 0; i < 512u; i++) {
        s32 y = 318 - ((s32)g_fm_scope[i] * 28) / 128;
        if (y < 286) y = 286;
        if (y > 350) y = 350;
        g_canvas.pixels[(u32)y * CANVAS_W + 12u + i] = 0xffb6ff3b;
    }
    px_text(16, 287, "FM VIDEO DISCRIMINATOR BASEBAND", 0xff7c93a3);

    px_fill(532, 32, 100, 320, 0xff0c1a26);
    px_text(538, 38, "RACEBAND R1-R8", 0xffb6ff3b);
    for (u32 c = 0; c < 8u; c++) {
        u32 y = 56u + c * 36u;
        char lbl[16], *lp = lbl;
        lp = buf_str(lp, "R"); lp = buf_u64(lp, c + 1u);
        lp = buf_str(lp, " "); lp = buf_u64(lp, BAND_FREQ[4][c]);
        u32 col_txt = (BAND_FREQ[4][c] == freq_mhz) ? 0xffb6ff3b : 0xffe8f7ff;
        px_text(538, y, lbl, col_txt);
        s32 db = g_scan_db[4][c];
        if (db == 0) db = -105;
        s32 norm = db + 110;
        if (norm < 2) norm = 2;
        if (norm > 80) norm = 80;
        u32 bw = (u32)((norm * 86) / 80);
        u32 bcol = g_scan_hit[4][c] ? 0xffb6ff3b : 0xff2fd3c8;
        px_fill(538, y + 12u, 86, 10, 0xff142838);
        px_fill(538, y + 12u, bw, 10, bcol);
    }

    write_file_atomic(PATH_CANVAS_TMP, PATH_CANVAS_BIN, &g_canvas, sizeof(g_canvas));
}

static void save_canvas_ppm(const char *path)
{
    s64 fd = sys_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    const char *hdr = "P6\n640 360\n255\n";
    sys_write((int)fd, hdr, slen(hdr));
    static u8 row_rgb[CANVAS_W * 3u];
    for (u32 y = 0; y < CANVAS_H; y++) {
        for (u32 x = 0; x < CANVAS_W; x++) {
            u32 p = g_canvas.pixels[y * CANVAS_W + x];
            row_rgb[x * 3u + 0u] = (u8)((p >> 16) & 0xffu);
            row_rgb[x * 3u + 1u] = (u8)((p >> 8)  & 0xffu);
            row_rgb[x * 3u + 2u] = (u8)(p & 0xffu);
        }
        sys_write((int)fd, row_rgb, sizeof(row_rgb));
    }
    sys_close((int)fd);
}

static void update_scan_mask_hex(void)
{
    static const char H[] = "0123456789abcdef";
    for (int nib = 21; nib >= 0; nib--) {
        u32 v = 0;
        for (int k = 0; k < 4; k++) {
            int bit = nib * 4 + k;
            int b = bit / 8;
            int c = bit % 8;
            if (b < 11 && c < 8 && g_scan_hit[b][c]) v |= (1u << k);
        }
        g_scan_mask_hex[21 - nib] = H[v & 0xfu];
    }
    g_scan_mask_hex[22] = 0;
}

/* ---- G3-only FM-S8 continuous transport (phase 2) -------------------------------------
 * Opt-in (--transport fm or analog.cmd "set-transport fm") and only when g_is_g3 == 1.
 * Fail-closed: any CAPS/START/rate/END/no-data problem stops the session and the daemon
 * keeps the legacy burst capture (transport=legacy, transport_reason=<why>). */
#define FM_NURBS        32u
#define FM_URB_BYTES    65536u
static u8  g_fm_urbs[FM_NURBS * FM_URB_BYTES];
static u8  g_fm_ringbuf[8u << 20];
static s2_fm_rx_t g_fm;
static int g_fm_want      = 0;     /* user asked for FM-S8 */
static int g_fm_tried     = 0;     /* a START was attempted (status shows FM telemetry) */
static int g_fm_thread    = 0;     /* 1 = dedicated reader thread */
static int g_fm_cpu       = -1;    /* reader thread CPU affinity (-1 = none) */
static u32 g_fm_max_fps   = 60u;
static u32 g_fm_rate      = 0u;    /* 0 = 15.36 MS/s; 7680000 = v2 half-rate fallback */
static u32 g_fm_kernel    = 0u;    /* S2_FM_KERNEL_FAST / _REF (A/B) / _LUT6 */
static int g_fm_keep_slow = 0;     /* 1 = keep the session when the M7 overruns (diagnosis) */
static const char *g_fm_reason = "off";

/* ---- G3-only RAW1 transport (docs/temas/ANALOG_RAW_A53.md) ------------------------------
 * Opt-in (--transport raw or "set-transport raw"). The hook streams the DMA ring zero-copy;
 * FM discrimination + CVBS run here. Shares the URB/ring buffers with FM-S8 (never both).
 * Threads: reader (URB reaping) SCHED_FIFO g_raw_rt_reader on g_fm_cpu; decode = the main
 * thread, SCHED_FIFO g_raw_rt_dsp on g_raw_cpu while the session runs. Both below the xHCI
 * IRQ thread (FIFO 50) and below the third party's FIFO 49 decode thread; if RT is refused
 * the session continues under CFS and reports raw_rt_*=0. Fail-closed to legacy capture. */
static s2_raw_rx_t g_raw;
static int g_raw_want       = 0;
static int g_raw_tried      = 0;
static u32 g_raw_batch      = 0u;      /* 0 = hook default (256 KiB) */
static int g_raw_bigwrite   = 0;
static int g_raw_keep_slow  = 0;
static int g_raw_cpu        = 3;       /* decode (main) thread CPU while streaming, -1 = none */
static int g_raw_rt_reader  = 20;      /* reader SCHED_FIFO prio (0 = CFS) */
static int g_raw_rt_dsp     = 10;      /* decode SCHED_FIFO prio (0 = CFS) */
static const char *g_raw_reason = "off";

static void write_analog_status(int link, s32 signal_db, u32 frames, u32 uptime_s)
{
    char buf[8192], *p = buf;
    s32 tc = read_soc_temp_c();
    p = buf_str(p, "link=");      p = buf_u64(p, (u64)(link ? 1 : 0)); p = buf_str(p, "\n");
    p = buf_str(p, "armed=0\n");
    p = buf_str(p, "signal_db="); p = buf_s64(p, signal_db);           p = buf_str(p, "\n");
    p = buf_str(p, "temp_c=");    p = buf_s64(p, tc);                  p = buf_str(p, "\n");
    p = buf_str(p, "frames=");    p = buf_u64(p, frames);              p = buf_str(p, "\n");
    p = buf_str(p, "uptime_s=");  p = buf_u64(p, uptime_s);            p = buf_str(p, "\n");
    /* Video-standard diagnostics for the PC side (previously only on the canvas HUD).
     * Mirrors the HUD semantics: detected_std is the CVBS auto-detect result, and the
     * hsync/vsync counters let the host tell a genuine lock from noise. */
    p = buf_str(p, "detected_std="); p = buf_str(p, g_demod.detected_std == CVBS_STD_PAL ? "PAL" : "NTSC"); p = buf_str(p, "\n");
    p = buf_str(p, "force_std=");  p = buf_str(p, cvbs_std_name(g_force_std)); p = buf_str(p, "\n");
    p = buf_str(p, "hsync=");     p = buf_u64(p, g_demod.hsync_count);  p = buf_str(p, "\n");
    p = buf_str(p, "vsync=");     p = buf_u64(p, g_demod.vsync_count);  p = buf_str(p, "\n");
    p = buf_str(p, "die=Sparrow2-USB3-5G\n");
    p = buf_str(p, "air_model=Sparrow2-Internal-SDR\n");
    p = buf_str(p, "air_sw=s2-ap-hook-v2\n");
    p = buf_str(p, "air_hw=Sparrow2-RXDFE\n");
    p = buf_str(p, "scan_mask="); p = buf_str(p, g_scan_mask_hex);     p = buf_str(p, "\n");
    if (g_is_g3 == 1 && (g_raw_want || (g_raw_tried && !g_fm_want))) {
        p = buf_str(p, "transport="); p = buf_str(p, g_raw.active ? "raw" : "legacy"); p = buf_str(p, "\n");
        p = buf_str(p, "transport_want="); p = buf_str(p, g_raw_want ? "raw" : "legacy"); p = buf_str(p, "\n");
        p = buf_str(p, "transport_why="); p = buf_str(p, g_raw_reason); p = buf_str(p, "\n");
        if (g_raw_tried) p = s2_raw_rx_status(&g_raw, p, buf + sizeof(buf) - 64);
    } else if (g_is_g3 == 1 && (g_fm_want || g_fm_tried)) {
        p = buf_str(p, "transport="); p = buf_str(p, g_fm.active ? "fm-s8" : "legacy"); p = buf_str(p, "\n");
        p = buf_str(p, "transport_want="); p = buf_str(p, g_fm_want ? "fm-s8" : "legacy"); p = buf_str(p, "\n");
        p = buf_str(p, "transport_why="); p = buf_str(p, g_fm_reason); p = buf_str(p, "\n");
        if (g_fm_tried) p = s2_fm_rx_status(&g_fm, p, buf + sizeof(buf) - 64);
    }
    write_file_atomic(PATH_ANALOG_TMP, PATH_ANALOG_ST, buf, (size_t)(p - buf));
}

/* Detect G3 (e3t_zv902) vs N3 (e3t_zv300) at runtime from /system/build.prop. */
static void init_target_iq_window(void)
{
    static char prop_buf[16384];
    s64 fd = sys_open("/system/build.prop", O_RDONLY, 0);
    if (fd < 0) return;
    size_t got = 0u;
    while (got + 1u < sizeof(prop_buf)) {
        s64 n = sys_read((int)fd, prop_buf + got, sizeof(prop_buf) - 1u - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    sys_close((int)fd);
    prop_buf[got] = 0;

    int is_g3 = s2_buildprop_is_g3(prop_buf);
    if (is_g3 == 1) {
        g_is_g3           = 1;
        g_iq_dump_dst     = S2_IQ_DUMP_DST_G3;
        g_analog_iq_bytes = S2_IQ_CAPTURE_BYTES_G3;
    } else if (is_g3 == 0) {
        g_is_g3           = 0;
        g_iq_dump_dst     = S2_IQ_DUMP_DST_N3;
        g_analog_iq_bytes = S2_IQ_CAPTURE_BYTES_N3;
    }
}

/* Compute circular wrap byte offset (zero-copy — no rot_tmp needed!) */
static u32 calc_wrap_off(u32 nbytes, u32 st_reg)
{
    return s2_calc_wrap_off(g_iq_dump_dst, nbytes, st_reg);
}

/* ---- G3-only MRC wiring helpers (strictly gated behind g_is_g3 == 1) ---- */
static inline s16 s2_mrc_clamp_s16(s32 v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (s16)v;
}

static inline float s2_mrc_rms_to_dbm_f(u32 rms_x10)
{
    s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
    if (dbm < -115) dbm = -115;
    if (dbm > -20)  dbm = -20;
    return (float)dbm;
}

/* Select which coherent dual-chain pair to capture on G3 quadversity:
 *   - 0x03 (RX0+RX1) when RX0/RX1 probe is supported and active_ant is RX0 or RX1
 *   - 0x0c (ANT2+ANT3) otherwise.
 * Never invoked on N3 (g_is_g3 == 0). */
static inline u32 s2_mrc_select_g3_pair_mask(const struct s2_diversity_ctx *div)
{
    if (div && div->rx01_probe_supported &&
        (div->active_ant == S2_CHAIN_RX0 || div->active_ant == S2_CHAIN_RX1)) {
        return S2_ANT_MASK_RX01_PAIR;
    }
    return S2_ANT_MASK_ANT23_PAIR;
}

/* Detect 2x ZOH beat duplication in bw=4 (15.36 MSPS) dual-chain RXDFE captures
 * (rxdfe-and-iq-streaming.md:91). Returns 2 if >= 60/64 adjacent 64-bit pairs match. */
static u32 s2_mrc_detect_zoh_step(const s16 *s, u32 npairs)
{
    if (npairs < 128u) return 1u;
    u32 stride = (npairs / 2u) / 64u;
    if (stride == 0u) stride = 1u;
    u32 matches = 0u;
    for (u32 k = 0u; k < 64u; k++) {
        u32 p0 = (k * stride) * 2u;
        if (p0 + 1u >= npairs) break;
        const s16 *a = &s[4u * p0];
        const s16 *b = &s[4u * (p0 + 1u)];
        if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]) {
            matches++;
        }
    }
    return (matches >= 60u) ? 2u : 1u;
}

/* Combine coherent dual-chain I/Q via s2_mrc_combine() (s2_mrc.h) in chunks and
 * feed directly into fm_cvbs_process_i16(). Only executed when g_is_g3 == 1. */
static void s2_mrc_demod_pair(const s16 *s, u32 npairs, u32 wrap_pairs,
                              s32 mi0, s32 mq0, u32 rms0,
                              s32 mi1, s32 mq1, u32 rms1,
                              u32 fallback_chain)
{
    u32 zoh_step = s2_mrc_detect_zoh_step(s, npairs);
    u32 start_pair = (wrap_pairs > 0u && wrap_pairs < npairs) ? wrap_pairs : 0u;
    if (zoh_step == 2u) start_pair &= ~1u;

    float rssi0_db = s2_mrc_rms_to_dbm_f(rms0);
    float rssi1_db = s2_mrc_rms_to_dbm_f(rms1);
    int valid0 = (rms0 >= 50u) ? 1 : 0;
    int valid1 = (rms1 >= 50u) ? 1 : 0;

    u32 total_eff = npairs / zoh_step;
    u32 done = 0u;
    float gain_acc = 0.0f;
    u32 gain_cnt = 0u;

    while (done < total_eff) {
        u32 chunk_n = total_eff - done;
        if (chunk_n > S2_MRC_CHUNK_NSAMP) chunk_n = S2_MRC_CHUNK_NSAMP;

        for (u32 k = 0u; k < chunk_n; k++) {
            u32 phys = start_pair + (done + k) * zoh_step;
            if (phys >= npairs) phys -= npairs;
            const s16 *q = &s[4u * phys];
            g_mrc_ch_iq[0][2u * k + 0u] = s2_mrc_clamp_s16((s32)q[0] - mi0);
            g_mrc_ch_iq[0][2u * k + 1u] = s2_mrc_clamp_s16((s32)q[1] - mq0);
            g_mrc_ch_iq[1][2u * k + 0u] = s2_mrc_clamp_s16((s32)q[2] - mi1);
            g_mrc_ch_iq[1][2u * k + 1u] = s2_mrc_clamp_s16((s32)q[3] - mq1);
        }

        s2_mrc_chain_t chains[S2_MRC_MAX_CHAINS];
        mset(chains, 0, sizeof(chains));
        chains[0].iq      = g_mrc_ch_iq[0];
        chains[0].nsamp   = (size_t)chunk_n;
        chains[0].rssi_db = rssi0_db;
        chains[0].valid   = valid0;
        chains[1].iq      = g_mrc_ch_iq[1];
        chains[1].nsamp   = (size_t)chunk_n;
        chains[1].rssi_db = rssi1_db;
        chains[1].valid   = valid1;

        float chunk_gain = 0.0f;
        s2_mrc_status_t st = s2_mrc_combine(chains, 2u, g_mrc_out_iq, (size_t)chunk_n, &chunk_gain);
        if (st == S2_MRC_OK) {
            fm_cvbs_process_i16(&g_demod, g_mrc_out_iq, chunk_n);
            gain_acc += chunk_gain;
            gain_cnt++;
        } else {
            const s16 *fb = g_mrc_ch_iq[fallback_chain ? 1u : 0u];
            fm_cvbs_process_i16(&g_demod, fb, chunk_n);
        }
        done += chunk_n;
    }

    g_mrc_last_gain_db = gain_cnt ? (gain_acc / (float)gain_cnt) : 0.0f;
}

/* Zero-copy I/Q frame processor:
 * - Auto-selects active word0/word1 slot on single_ant captures (fixes ANT3 0x08!).
 * - On G3 AUTO (use_mrc == 1, gated by g_is_g3 == 1), combines the coherent dual-chain
 *   pair via s2_mrc_combine() before FM-CVBS demodulation.
 * - On N3 (g_is_g3 == 0) and manual single-antenna modes (use_mrc == 0), feeds wrapped
 *   DMA ring in 2 contiguous slices directly into fm_cvbs_process_i16_strided().
 * - Skips 16x 256-pt FFT + waterfall + FM scope whenever CVBS video is locked or skip_fft=1! */
static s32 process_iq_frame(const u8 *raw, u32 nbytes, u32 wrap_off, u32 ant_sel,
                            int single_ant, int use_mrc, int skip_fft_if_cvbs,
                            u32 *out_hsync, int *out_cvbs_ok, u32 *out_rms_x10)
{
    u32 npairs = nbytes / 8u;
    if (npairs < 512u) {
        if (out_hsync)   *out_hsync = 0;
        if (out_cvbs_ok) *out_cvbs_ok = 0;
        if (out_rms_x10) *out_rms_x10 = 0;
        return -110;
    }
    const s16 *s = (const s16 *)raw;

    /* Measure RMS & DC on 4096 strided samples across the entire capture */
    u32 stride = npairs / 4096u;
    if (stride == 0u) stride = 1u;
    u32 n_meas = npairs / stride;
    if (n_meas > 4096u) n_meas = 4096u;

    s64 si2 = 0, sq2 = 0, si3 = 0, sq3 = 0;
    for (u32 k = 0; k < n_meas; k++) {
        u32 idx = k * stride;
        si2 += s[4u * idx + 0u]; sq2 += s[4u * idx + 1u];
        si3 += s[4u * idx + 2u]; sq3 += s[4u * idx + 3u];
    }
    s32 mi2 = (s32)(si2 / (s64)n_meas), mq2 = (s32)(sq2 / (s64)n_meas);
    s32 mi3 = (s32)(si3 / (s64)n_meas), mq3 = (s32)(sq3 / (s64)n_meas);

    u64 e2 = 0, e3 = 0;
    for (u32 k = 0; k < n_meas; k++) {
        u32 idx = k * stride;
        s32 di2 = s[4u * idx + 0u] - mi2, dq2 = s[4u * idx + 1u] - mq2;
        s32 di3 = s[4u * idx + 2u] - mi3, dq3 = s[4u * idx + 3u] - mq3;
        e2 += (u64)(di2 * di2 + dq2 * dq2);
        e3 += (u64)(di3 * di3 + dq3 * dq3);
    }
    u32 rms2 = isqrt32((u32)((e2 * 100ULL) / n_meas)); /* x10 */
    u32 rms3 = isqrt32((u32)((e3 * 100ULL) / n_meas));

    /* Auto-detect populated 32-bit word slot on single-antenna captures (handles both ANT2 & ANT3) */
    u32 use_a3 = (single_ant || use_mrc) ? (rms3 > rms2 ? 1u : 0u)
                                         : ((ant_sel == 2u) || (ant_sel == 0u && rms3 > rms2));
    u32 off = use_a3 ? 2u : 0u;
    s32 mi = use_a3 ? mi3 : mi2, mq = use_a3 ? mq3 : mq2;
    u32 rms_x10 = use_a3 ? rms3 : rms2;
    if (out_rms_x10) *out_rms_x10 = rms_x10;

    /* Demodulate FM-CVBS down to ~-84 dBm (rms_x10 >= 80, +20 dB more range than v1's 800!) */
    int cvbs_ok = 0;
    u32 h_gain = 0;
    int mrc_gate = (g_is_g3 == 1 && use_mrc != 0) ? 1 : 0;
    if ((single_ant || mrc_gate) && npairs <= 249856u && rms_x10 >= 80u) {
        if (!g_demod_inited) {
            fm_cvbs_init(&g_demod, 15360000u, 1);
            fm_cvbs_set_std(&g_demod, g_force_std);   /* honor set-std across demod re-inits */
            g_demod_inited = 1;
        }
        u32 h_before = g_demod.hsync_count;
        u32 wrap_pairs = wrap_off / 8u;
        if (mrc_gate) {
            s2_mrc_demod_pair(s, npairs, wrap_pairs, mi2, mq2, rms2, mi3, mq3, rms3, use_a3);
        } else if (wrap_pairs > 0u && wrap_pairs < npairs) {
            /* Zero-copy circular unroll: oldest tail [wrap_pairs..npairs), then newest head [0..wrap_pairs) */
            u32 tail_pairs = npairs - wrap_pairs;
            fm_cvbs_process_i16_strided(&g_demod, s + 4u * wrap_pairs + off, tail_pairs, 4u, mi, mq);
            fm_cvbs_process_i16_strided(&g_demod, s + off, wrap_pairs, 4u, mi, mq);
        } else {
            fm_cvbs_process_i16_strided(&g_demod, s + off, npairs, 4u, mi, mq);
        }
        h_gain = g_demod.hsync_count - h_before;
        /* Require fresh H-sync pulses in THIS capture (avoids stale hsync_locked carry-over) */
        if (h_gain >= 20u) {
            cvbs_ok = 1;
        }
    } else if (!mrc_gate) {
        g_mrc_last_gain_db = 0.0f;
    }
    if (out_cvbs_ok) *out_cvbs_ok = cvbs_ok;

    /* Fast path: skip 16x 256-pt FFT + waterfall + 2048-pt FM scope when video/holdover is active! */
    if ((cvbs_ok || skip_fft_if_cvbs) && skip_fft_if_cvbs >= 0) {
        if (cvbs_ok || skip_fft_if_cvbs == 2) {
            if (out_hsync) {
                u32 sc = (h_gain * 100u) / 240u;
                *out_hsync = sc > 100u ? 100u : sc;
            }
            s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
            if (dbm < -115) dbm = -115;
            if (dbm > -20)  dbm = -20;
            return dbm;
        }
    }

    /* Spectrum-view path: 256-point averaged FFT + waterfall + FM baseband scope */
    u32 nblks = npairs / 256u;
    if (nblks > 16u) nblks = 16u;
    u64 psd_acc[256];
    mset(psd_acc, 0, sizeof(psd_acc));
    for (u32 b = 0; b < nblks; b++) {
        s32 re[256], im[256];
        for (u32 k = 0; k < 256u; k++) {
            u32 idx = b * 256u + k;
            s32 w = (32768 - (s32)lut_cos(k)) >> 1;
            re[k] = (((s32)s[4u * idx + off]     - mi) * w) >> 11;
            im[k] = (((s32)s[4u * idx + off + 1] - mq) * w) >> 11;
        }
        fft256(re, im);
        for (u32 k = 0; k < 256u; k++) {
            u32 sk = (k + 128u) & 255u;
            psd_acc[sk] += (u64)((s64)re[k] * re[k] + (s64)im[k] * im[k]);
        }
    }
    for (u32 k = 0; k < 256u; k++) {
        u32 pavg = (u32)(psd_acc[k] / (nblks ? nblks : 1u));
        u32 mag  = isqrt32(pavg);
        u32 db   = (u32)approx_20log10(mag + 1u);
        if (db > 100u) db = 100u;
        g_psd_db[k] = db;
        if (db > g_psd_peak[k]) g_psd_peak[k] = db;
        else if (g_psd_peak[k] > 0) g_psd_peak[k]--;
        u32 wf = (db * 255u) / 85u;
        g_waterfall[g_wf_row][k] = (u8)(wf > 255u ? 255u : wf);
    }
    g_wf_row = (g_wf_row + 1u) % 120u;

    u32 n_fm = npairs < 2048u ? npairs : 2048u;
    s32 pi = s[off] - mi, pq = s[off + 1u] - mq;
    u32 sync_dips = 0;
    for (u32 k = 1u; k < n_fm; k++) {
        s32 ci = s[4u * k + off] - mi, cq = s[4u * k + off + 1u] - mq;
        s32 f  = fast_fm_discrim(pi, pq, ci, cq);
        pi = ci; pq = cq;
        if (f < -75) sync_dips++;
        if ((k & 3u) == 0u && (k >> 2) < 512u) g_fm_scope[k >> 2] = (s8)f;
    }
    if (out_hsync) {
        u32 sc = (sync_dips * 100u) / 160u;
        *out_hsync = sc > 100u ? 100u : sc;
    }

    s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
    if (dbm < -115) dbm = -115;
    if (dbm > -20)  dbm = -20;
    return dbm;
}

/* ---- Automatic Antenna Diversity controller (2CH ANT2/3 on N3; 4CH MRC on G3) ----
 * Pure selection logic lives in freestanding s2_diversity.h (host-tested).
 * On G3 (g_is_g3 == 1), selects the best coherent pair (0x0c ANT2+ANT3 vs 0x03 RX0+RX1)
 * and combines its two chains via s2_mrc_combine(); N3 remains strictly in 2-chain selection. */
static void diversity_probe(int fd, u32 nf, int force_failover, struct s2_diversity_ctx *div)
{
    if (!nf || !div) return;
    struct s2_div_metrics m;
    mset(&m, 0, sizeof(m));

    /* Pair 1 (N3 & G3): ANT2 (0x04) + ANT3 (0x08) via default a2=0 (100% N3/legacy wire-compat) */
    s2_wtfg3_rsp_t rsp;
    u32 res23[8] = {0};
    if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0003c000u, 0, 0, &rsp, res23, sizeof(res23), 2000) == 0) {
        m.rms_x100[S2_CHAIN_ANT2] = res23[4];
        m.rms_x100[S2_CHAIN_ANT3] = res23[6];
        m.valid_mask |= (1u << S2_CHAIN_ANT2) | (1u << S2_CHAIN_ANT3);
    }

    /* Pair 2 (G3-only, gated by s2_buildprop_is_g3() == 1 -> chain_count == 4):
     * Probe RXDFE0+RXDFE1 (ant_mask=0x03). Require echo-ack in res01[0] bits [23:16]
     * so legacy AP hooks that ignore a2 cannot alias ANT2/ANT3 RSSI onto RX0/RX1.
     * TODO(hw-verify): confirm word0=RX0 / word1=RX1 ordering and single-chain
     * 0x01/0x02 DMA packing on live G3 hardware. */
    if (div->chain_count > S2_DIV_CHAINS_N3) {
        u32 res01[8] = {0};
        if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0003c000u, S2_ANT_MASK_RX01_PAIR, 0,
                   &rsp, res01, sizeof(res01), 2000) == 0 &&
            s2_div_scan_ack_matches(res01[0], S2_ANT_MASK_RX01_PAIR)) {
            div->rx01_probe_supported = 1u;
            m.rms_x100[S2_CHAIN_RX0] = res01[4];
            m.rms_x100[S2_CHAIN_RX1] = res01[6];
            m.valid_mask |= (1u << S2_CHAIN_RX0) | (1u << S2_CHAIN_RX1);
        } else {
            div->rx01_probe_supported = 0u;
        }
    }

    if (m.valid_mask == 0u) return;
    (void)s2_div_update(div, &m, force_failover);
}

/* ---- Live hardware 5.8 GHz channel scan ---- */
static u32 run_live_scan(int fd, int scan_all, u32 *out_best_b, u32 *out_best_c, s32 *out_best_db)
{
    s2_wtfg3_rsp_t rsp;
    u32 rb = 0;
    s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);

    mset(g_scan_rms, 0, sizeof(g_scan_rms));
    mset(g_scan_db,  0, sizeof(g_scan_db));
    mset(g_scan_hit, 0, sizeof(g_scan_hit));

    static char report[8192];
    char *rp = report;
    rp = buf_str(rp, "# WTFG3 Sparrow2 Live 5 GHz Hardware Channel Scan\n");
    rp = buf_str(rp, "# band ch freq_mhz nf_hex rms2 rms3 pk2 pk3 est_dbm hit\n");

    u32 scanned = 0;
    u32 rms_list[88];
    u32 best_rms = 0, best_b = 4, best_c = 4;
    s32 best_db = -110;

    for (u32 b = 0; b < 11u; b++) {
        if (!scan_all && b >= 5u && b != 9u) continue;
        for (u32 c = 0; c < 8u; c++) {
            u32 mhz = BAND_FREQ[b][c];
            u32 nf  = mhz_to_nf(mhz);
            if (nf == 0u) continue;
            u32 res[8] = {0};
            if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0003c000u, 0, 0, &rsp, res, sizeof(res), 4000) != 0)
                continue;
            u32 rms = res[4] > res[6] ? res[4] : res[6];
            s32 dbm = -112 + approx_20log10((rms / 10u) + 1u) - 10;
            if (dbm < -115) dbm = -115;
            if (dbm > -20)  dbm = -20;
            g_scan_rms[b][c] = rms;
            g_scan_db[b][c]  = dbm;
            if (scanned < 88u) rms_list[scanned] = rms;
            scanned++;
            if (rms > best_rms) { best_rms = rms; best_b = b; best_c = c; best_db = dbm; }
        }
    }

    for (u32 i = 0; i < scanned; i++) {
        for (u32 j = i + 1; j < scanned; j++) {
            if (rms_list[j] < rms_list[i]) {
                u32 t = rms_list[i]; rms_list[i] = rms_list[j]; rms_list[j] = t;
            }
        }
    }
    u32 med_rms = scanned ? rms_list[scanned / 2u] : 350u;
    u32 thresh  = med_rms * 2u + 400u;

    u32 hits = 0;
    for (u32 b = 0; b < 11u; b++) {
        for (u32 c = 0; c < 8u; c++) {
            if (g_scan_rms[b][c] == 0u) continue;
            if (g_scan_rms[b][c] >= thresh) { g_scan_hit[b][c] = 1u; hits++; }
            u32 nf = mhz_to_nf(BAND_FREQ[b][c]);
            rp = buf_str(rp, BAND_NAMES[b]); rp = buf_str(rp, " ");
            rp = buf_u64(rp, c + 1u);        rp = buf_str(rp, " ");
            rp = buf_u64(rp, BAND_FREQ[b][c]); rp = buf_str(rp, " 0x");
            rp = buf_hex16(rp, nf);          rp = buf_str(rp, " ");
            rp = buf_u64(rp, g_scan_rms[b][c] / 100u); rp = buf_str(rp, ".");
            if ((g_scan_rms[b][c] % 100u) < 10u) rp = buf_str(rp, "0");
            rp = buf_u64(rp, g_scan_rms[b][c] % 100u); rp = buf_str(rp, " ");
            rp = buf_s64(rp, g_scan_db[b][c]); rp = buf_str(rp, " ");
            rp = buf_u64(rp, g_scan_hit[b][c]); rp = buf_str(rp, "\n");
        }
    }
    update_scan_mask_hex();
    write_file_atomic(WTFG3_DIR "/scan-results.txt.tmp", PATH_SCAN_TXT, report, (size_t)(rp - report));

    if (out_best_b) *out_best_b = best_b;
    if (out_best_c) *out_best_c = best_c;
    if (out_best_db) *out_best_db = best_db;

    char summary[160], *sp = summary;
    sp = buf_str(sp, "SCAN DONE: ch="); sp = buf_u64(sp, scanned);
    sp = buf_str(sp, " hits="); sp = buf_u64(sp, hits);
    sp = buf_str(sp, " med_rms="); sp = buf_u64(sp, med_rms / 100u);
    sp = buf_str(sp, " best="); sp = buf_str(sp, BAND_NAMES[best_b]); sp = buf_u64(sp, best_c + 1u);
    sp = buf_str(sp, "("); sp = buf_u64(sp, BAND_FREQ[best_b][best_c]); sp = buf_str(sp, "MHz ");
    sp = buf_s64(sp, best_db); sp = buf_str(sp, "dBm) mask="); sp = buf_str(sp, g_scan_mask_hex);
    sp = buf_str(sp, "\n");
    out_str(summary);
    return scanned;
}

static void restore_digital_mode(int fd)
{
    s2_wtfg3_rsp_t rsp;
    u32 rb = 0;
    s2_cmd(fd, CMD_RESTORE_DIGITAL, 0, 0, 0, 0, &rsp, &rb, 4u, 3000);
}

static void load_saved_scan_results(void)
{
    static char buf[8192];
    s64 fd = sys_open(PATH_SCAN_TXT, O_RDONLY, 0);
    if (fd < 0) return;
    s64 n = sys_read((int)fd, buf, sizeof(buf) - 1);
    sys_close((int)fd);
    if (n <= 0) return;
    buf[n] = 0;
    char *line = buf;
    while (*line) {
        char *nl = line;
        while (*nl && *nl != '\n' && *nl != '\r') nl++;
        char saved = *nl; *nl = 0;
        if (line[0] && line[0] != '#') {
            int bi = -1;
            for (int b = 0; b < 11; b++) if (BAND_NAMES[b][0] == line[0]) { bi = b; break; }
            if (bi >= 0 && line[1] == ' ') {
                const char *p = line + 2;
                int ch = parse_dec(p);
                for (int f = 0; f < 4 && *p; f++) {
                    while (*p && *p != ' ') p++;
                    while (*p == ' ') p++;
                }
                s32 dbm = parse_dec(p);
                while (*p && *p != ' ') p++;
                while (*p == ' ') p++;
                int hit = parse_dec(p);
                if (ch >= 1 && ch <= 8) {
                    g_scan_db[bi][ch - 1] = dbm;
                    g_scan_hit[bi][ch - 1] = (u8)(hit ? 1 : 0);
                }
            }
        }
        if (!saved) break;
        line = nl + 1;
        while (*line == '\n' || *line == '\r') line++;
    }
    update_scan_mask_hex();
}

/* ---- FM-S8 glue (G3 only) ------------------------------------------------------------ */
static struct {
    u32 freq_mhz, band, ch, ant, active_ant;
    s32 dbm;
    u32 *frames;
} g_fm_pub;

static void fm_publish(void *user, const fm_cvbs_demod_t *d, int valid)
{
    (void)user; (void)d;
    u32 seq = ++(*g_fm_pub.frames);
    render_canvas(1u, g_fm_pub.freq_mhz, BAND_NAMES[g_fm_pub.band], g_fm_pub.ch, g_fm_pub.dbm,
                  g_fm_pub.ant, g_fm_pub.active_ant, valid ? 100u : 50u, seq, 1, 0);
}
static u64 fm_now_us(void *user) { (void)user; return now_us(); }
static void fm_sleep_us(void *user, u32 us) { (void)user; sleep_ms(us >= 1000u ? us / 1000u : 1u); }

/* Dedicated reader thread via raw clone(2) (no libc): shares VM/files, own 64 KiB stack,
 * optional CPU affinity, exits with SYS_exit (thread only). */
static u8  g_rd_stack[65536] __attribute__((aligned(16)));
static int (*g_rd_fn)(void *);
static void *g_rd_arg;
static volatile int g_rd_busy;
static int g_rd_rt;                    /* SCHED_FIFO prio for the reader (0 = CFS; FM-S8 keeps 0) */
static volatile int g_rd_rt_ok;

static void rd_thread_entry(void)
{
    if (g_fm_cpu >= 0 && g_fm_cpu < 64) {
        u64 mask = 1ull << (u32)g_fm_cpu;
        sc6(SYS_sched_setaffinity, 0, sizeof(mask), (u64)&mask, 0, 0, 0);
    }
    if (g_rd_rt > 0) g_rd_rt_ok = thread_set_fifo(g_rd_rt);
    g_rd_fn(g_rd_arg);
    __atomic_store_n(&g_rd_busy, 0, __ATOMIC_RELEASE);
    for (;;) sc6(SYS_exit, 0, 0, 0, 0, 0, 0);
}

static int fm_spawn_reader(void *user, int (*fn)(void *), void *arg)
{
    (void)user;
    if (__atomic_load_n(&g_rd_busy, __ATOMIC_ACQUIRE)) return -1;  /* previous reader alive */
    g_rd_fn = fn;
    g_rd_arg = arg;
    __atomic_store_n(&g_rd_busy, 1, __ATOMIC_RELEASE);
    register u64 x8 __asm__("x8") = SYS_clone;
    register u64 x0 __asm__("x0") = 0x100u | 0x200u | 0x400u | 0x800u | 0x10000u | 0x40000u;
    register u64 x1 __asm__("x1") = (u64)(g_rd_stack + sizeof(g_rd_stack));
    register u64 x2 __asm__("x2") = 0;
    register u64 x3 __asm__("x3") = 0;
    register u64 x4 __asm__("x4") = 0;
    register u64 x9 __asm__("x9") = (u64)rd_thread_entry;
    __asm__ volatile("svc #0\n\t"
                     "cbnz x0, 1f\n\t"
                     "blr x9\n\t"          /* child: never returns */
                     "1:\n"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x9)
                     : "memory", "x30", "cc");
    if ((s64)x0 < 0) {
        __atomic_store_n(&g_rd_busy, 0, __ATOMIC_RELEASE);
        return -1;
    }
    return 0;
}

static void fm_stop_session(void)
{
    if (!g_fm.active) return;
    int rc = s2_fm_rx_stop(&g_fm, 1000u);
    if (g_fm.failed) g_fm_reason = g_fm.reason;
    else g_fm_reason = (rc == 0) ? "stopped" : "stop-unclean";
}

/* Try FM-S8 after a successful tune. Never fatal: on any refusal the legacy loop runs. */
static void fm_try_start(int fd, u32 ant_mask)
{
    if (!(g_is_g3 == 1 && g_fm_want) || fd < 0) return;
    s2_fm_rx_cfg_t cfg;
    mset(&cfg, 0, sizeof(cfg));
    cfg.ops = NULL;
    cfg.fd = fd;
    cfg.now_us = fm_now_us;
    cfg.sleep_us = fm_sleep_us;
    cfg.publish = fm_publish;
    cfg.spawn_reader = g_fm_thread ? fm_spawn_reader : NULL;
    cfg.max_fps = g_fm_max_fps;
    cfg.rate_hz = g_fm_rate;
    cfg.kernel = g_fm_kernel;
    cfg.allow_slow = g_fm_keep_slow;
    g_fm_tried = 1;
    g_rd_rt = 0;                       /* FM-S8 reader stays CFS (unchanged behaviour) */
    if (s2_fm_rx_start(&g_fm, &cfg, &g_demod, g_fm_urbs, FM_NURBS, FM_URB_BYTES,
                       g_fm_ringbuf, sizeof(g_fm_ringbuf), ant_mask, g_force_std) == 0) {
        g_demod_inited = 1;
        g_fm_reason = "streaming";
        char msg[96], *mp = msg;
        mp = buf_str(mp, "FM-S8 stream up: session=");
        mp = buf_u64(mp, g_fm.session);
        mp = buf_str(mp, g_fm.threaded ? " reader=thread\n" : " reader=poll\n");
        out_str(msg);
    } else {
        g_fm_reason = g_fm.reason;
        g_demod_inited = 0;
        out_str("FM-S8 not started (fail-closed, legacy capture): ");
        out_str(g_fm.reason);
        out_str("\n");
    }
}

/* ---- RAW1 glue (G3 only) ------------------------------------------------------------- */
static u64 raw_cpu_us(void *user) { (void)user; return thread_cpu_us(); }

static void raw_stop_session(void)
{
    if (!g_raw.active) return;
    int rc = s2_raw_rx_stop(&g_raw, 1000u);
    if (g_raw.failed) g_raw_reason = g_raw.reason;
    else g_raw_reason = (rc == 0) ? "stopped" : "stop-unclean";
    if (g_raw.rt_dsp) (void)thread_set_fifo(0);      /* the main loop goes back to CFS */
    if (g_raw_cpu >= 0) thread_set_cpu(-1);
    g_raw.rt_dsp = 0;
}

static int raw_start_cfg(int fd, u32 ant_mask, int bench)
{
    s2_raw_rx_cfg_t cfg;
    mset(&cfg, 0, sizeof(cfg));
    cfg.ops = NULL;
    cfg.fd = fd;
    cfg.now_us = fm_now_us;
    cfg.sleep_us = fm_sleep_us;
    cfg.cpu_us = raw_cpu_us;
    cfg.publish = bench ? NULL : fm_publish;
    cfg.spawn_reader = fm_spawn_reader;            /* RAW1 always reaps on its own thread */
    cfg.max_fps = g_fm_max_fps;
    cfg.batch = g_raw_batch;
    cfg.bigwrite = g_raw_bigwrite;
    cfg.allow_slow = g_raw_keep_slow || bench;
    cfg.bench = bench;
    g_raw_tried = 1;
    g_rd_rt = g_raw_rt_reader;
    g_rd_rt_ok = 0;
    int rc = s2_raw_rx_start(&g_raw, &cfg, &g_demod, g_fm_urbs, FM_NURBS, FM_URB_BYTES,
                             g_fm_ringbuf, sizeof(g_fm_ringbuf), ant_mask, g_force_std);
    /* g_rd_rt stays set: the new reader thread reads it after clone (FM-S8 clears it) */
    if (rc != 0) return -1;
    if (g_raw_cpu >= 0) thread_set_cpu(g_raw_cpu);
    g_raw.rt_dsp = (g_raw_rt_dsp > 0) ? thread_set_fifo(g_raw_rt_dsp) : 0;
    for (u32 w = 0; w < 50u && g_raw.threaded && !g_rd_rt_ok && g_raw_rt_reader > 0; w++) sleep_ms(1);
    g_raw.rt_reader = g_rd_rt_ok;
    return 0;
}

static void raw_try_start(int fd, u32 ant_mask)
{
    if (!(g_is_g3 == 1 && g_raw_want) || fd < 0) return;
    if (raw_start_cfg(fd, ant_mask, 0) == 0) {
        g_demod_inited = 1;
        g_raw_reason = "streaming";
        char msg[160], *mp = msg;
        mp = buf_str(mp, "RAW1 stream up: session=");
        mp = buf_u64(mp, g_raw.session);
        mp = buf_str(mp, g_raw.threaded ? " reader=thread" : " reader=poll");
        mp = buf_str(mp, g_raw.rt_reader ? " rt_reader=fifo" : " rt_reader=cfs");
        mp = buf_str(mp, g_raw.rt_dsp ? " rt_dsp=fifo\n" : " rt_dsp=cfs (RT not granted: CFS fallback)\n");
        out_str(msg);
    } else {
        g_raw_reason = g_raw.reason;
        g_demod_inited = 0;
        out_str("RAW1 not started (fail-closed, legacy capture): ");
        out_str(g_raw.reason);
        out_str("\n");
    }
}

/* Start whichever continuous transport is wanted (FM-S8 or RAW1). */
static void transport_try_start(int fd, u32 ant_mask)
{
    if (g_raw_want) raw_try_start(fd, ant_mask);
    else fm_try_start(fd, ant_mask);
}
static void transport_stop(void)
{
    fm_stop_session();
    raw_stop_session();
}

int c_main(int argc, char **argv)
{
    init_target_iq_window();
    sys_mkdir(WTFG3_DIR, 0777);
    load_saved_scan_results();

    int mode_scan_once = 0;
    int scan_all = 0;
    int mode_analog_test = 0;
    u32 test_freq = 5806u;
    u32 test_frames = 8u;
    const char *ppm_out = NULL;
    int mode_fm_caps = 0;
    int mode_fm_diag = 0;
    u32 fm_diag_flags = 0u, fm_diag_mask = 0x04u;
    int mode_raw_caps = 0;
    u32 raw_bench_s = 0u, raw_freq = 0u, raw_ant = 0x04u;

    for (int i = 1; i < argc; i++) {
        if (streq(argv[i], "--scan-once")) {
            mode_scan_once = 1;
            if (i + 1 < argc && streq(argv[i + 1], "all")) { scan_all = 1; i++; }
            else if (i + 1 < argc && streq(argv[i + 1], "common")) { scan_all = 0; i++; }
        } else if (streq(argv[i], "--analog") && i + 1 < argc) {
            mode_analog_test = 1;
            test_freq = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--frames") && i + 1 < argc) {
            test_frames = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--ppm") && i + 1 < argc) {
            ppm_out = argv[++i];
        } else if (streq(argv[i], "--transport") && i + 1 < argc) {
            /* G3 only; ignored (legacy) on any other device */
            i++;
            g_fm_want = streq(argv[i], "fm") ? 1 : 0;
            g_raw_want = streq(argv[i], "raw") ? 1 : 0;
        } else if (streq(argv[i], "--raw-caps")) {
            mode_raw_caps = 1;
        } else if (streq(argv[i], "--raw-bench") && i + 1 < argc) {
            raw_bench_s = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--raw-freq") && i + 1 < argc) {
            raw_freq = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--raw-ant") && i + 1 < argc) {
            raw_ant = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--raw-batch") && i + 1 < argc) {
            g_raw_batch = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--raw-bigwrite")) {
            g_raw_bigwrite = 1;
        } else if (streq(argv[i], "--raw-keep-slow")) {
            g_raw_keep_slow = 1;
        } else if (streq(argv[i], "--raw-cpu") && i + 1 < argc) {
            i++;
            g_raw_cpu = (argv[i][0] == '-') ? -1 : parse_dec(argv[i]);
        } else if (streq(argv[i], "--raw-rt-reader") && i + 1 < argc) {
            g_raw_rt_reader = parse_dec(argv[++i]);
        } else if (streq(argv[i], "--raw-rt-dsp") && i + 1 < argc) {
            g_raw_rt_dsp = parse_dec(argv[++i]);
        } else if (streq(argv[i], "--fm-thread")) {
            g_fm_thread = 1;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') g_fm_cpu = parse_dec(argv[++i]);
        } else if (streq(argv[i], "--fm-max-fps") && i + 1 < argc) {
            g_fm_max_fps = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--fm-caps")) {
            mode_fm_caps = 1;
        } else if (streq(argv[i], "--fm-diag")) {
            mode_fm_diag = 1;
        } else if (streq(argv[i], "--fm-diag-cached")) {
            mode_fm_diag = 1;
            fm_diag_flags |= S2_FM_DIAG_CACHED;
        } else if (streq(argv[i], "--fm-diag-mask") && i + 1 < argc) {
            fm_diag_mask = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--fm-rate") && i + 1 < argc) {
            g_fm_rate = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--fm-kernel") && i + 1 < argc) {
            i++;
            g_fm_kernel = streq(argv[i], "ref") ? S2_FM_KERNEL_REF :
                          (streq(argv[i], "lut") ? S2_FM_KERNEL_LUT6 : S2_FM_KERNEL_FAST);
        } else if (streq(argv[i], "--fm-keep-slow")) {
            g_fm_keep_slow = 1;
        } else if (streq(argv[i], "--help") || streq(argv[i], "-h")) {
            out_str("Usage: s2_sdr_daemon [--daemon | --scan-once [common|all] | --analog <MHz> [--frames N] [--ppm file]]\n"
                    "       G3 only: [--transport fm|legacy] [--fm-thread [cpu]] [--fm-max-fps N]\n"
                    "                [--fm-rate 15360000|7680000] [--fm-kernel fast|ref|lut] [--fm-keep-slow]\n"
                    "                | --fm-caps | --fm-diag [--fm-diag-cached] [--fm-diag-mask 0x04]\n"
                    "       G3 RAW1: [--transport raw] [--raw-batch B] [--raw-bigwrite] [--raw-keep-slow]\n"
                    "                [--raw-cpu N|-1] [--raw-rt-reader P] [--raw-rt-dsp P] (reader CPU: --fm-thread N)\n"
                    "                | --raw-caps | --raw-bench SECONDS [--raw-freq MHz] [--raw-ant MASK]\n");
            return 0;
        }
    }

    int fd = open_sparrow2_bulk10();
    if (fd < 0) {
        err_str("ERROR: Sparrow2 2ca3:1020 usb0bulk10 not available (run s2_ap_bringup.py first)\n");
        return 1;
    }

    s2_wtfg3_rsp_t rsp;
    u32 pinfo[8] = {0};
    if (s2_cmd(fd, CMD_PING, 0, 0, 0, 0, &rsp, pinfo, sizeof(pinfo), 3000) != 0) {
        err_str("ERROR: Sparrow2 AP hook ping failed\n");
        close_sparrow2_bulk10(fd);
        return 1;
    }

    u64 t_start = now_us();

    /* Mode 0 (G3): read-only FM-S8 capability probe (CMD_IQ_FIELD_FM / CAPS). */
    if (mode_fm_caps) {
        u32 caps[8];
        s2_fm_rx_cfg_t cc;
        mset(&cc, 0, sizeof(cc));
        cc.fd = fd;
        int ok = (g_is_g3 == 1) && s2_fm_rx_caps(&cc, caps) == 0;
        char msg[200], *mp = msg;
        mp = buf_str(mp, ok ? "FM-S8 CAPS OK" : (g_is_g3 == 1 ? "FM-S8 CAPS NO (hook without FM-S8)" : "FM-S8 CAPS NO (not a G3)"));
        if (ok) {
            mp = buf_str(mp, " version="); mp = buf_u64(mp, caps[0]);
            mp = buf_str(mp, " features="); mp = buf_u64(mp, caps[7]);
            mp = buf_str(mp, " rate="); mp = buf_u64(mp, caps[2]);
            mp = buf_str(mp, " payload="); mp = buf_u64(mp, caps[3]);
            mp = buf_str(mp, " slots="); mp = buf_u64(mp, caps[4]);
            mp = buf_str(mp, " lease_ms="); mp = buf_u64(mp, caps[5]);
            mp = buf_str(mp, " ring="); mp = buf_u64(mp, caps[6]);
        }
        mp = buf_str(mp, "\n");
        out_str(msg);
        close_sparrow2_bulk10(fd);
        return ok ? 0 : 3;
    }

    /* Mode 0b (G3): FM-S8 v2 DIAG -- DMA-rate probe + M7 micro-benchmarks. Starts and stops
     * the RXDFE dump DMA by itself; needs the daemon stopped (it owns usb0bulk10). */
    if (mode_fm_diag) {
        u32 d[S2_FM_DIAG_WORDS];
        s2_fm_rx_cfg_t cc;
        mset(&cc, 0, sizeof(cc));
        cc.fd = fd;
        int ok = (g_is_g3 == 1) && s2_fm_rx_diag(&cc, fm_diag_flags, fm_diag_mask, d) == 0;
        static char dbuf[2048];
        char *mp = dbuf;
        mp = buf_str(mp, ok ? "FM-S8 DIAG OK\n" : (g_is_g3 == 1 ? "FM-S8 DIAG NO (hook without CAPS v2/DIAG)\n" : "FM-S8 DIAG NO (not a G3)\n"));
        if (ok) mp = s2_fm_rx_diag_str(d, mp, dbuf + sizeof(dbuf) - 1);
        *mp = 0;
        out_str(dbuf);
        close_sparrow2_bulk10(fd);
        return ok ? 0 : 3;
    }

    /* Mode 0c (G3): read-only RAW1 capability probe (CMD_IQ_RAW_CONT / CAPS). */
    if (mode_raw_caps) {
        u32 caps[8];
        s2_raw_rx_cfg_t cc;
        mset(&cc, 0, sizeof(cc));
        cc.fd = fd;
        int ok = (g_is_g3 == 1) && s2_raw_rx_caps(&cc, caps) == 0;
        char msg[200], *mp = msg;
        mp = buf_str(mp, ok ? "RAW1 CAPS OK" : (g_is_g3 == 1 ? "RAW1 CAPS NO (hook without RAW1)" : "RAW1 CAPS NO (not a G3)"));
        if (ok) {
            mp = buf_str(mp, " version="); mp = buf_u64(mp, caps[0]);
            mp = buf_str(mp, " ring="); mp = buf_u64(mp, caps[1]);
            mp = buf_str(mp, " rate="); mp = buf_u64(mp, caps[2]);
            mp = buf_str(mp, " inst_bytes="); mp = buf_u64(mp, caps[3]);
            mp = buf_str(mp, " batch_max="); mp = buf_u64(mp, caps[4]);
            mp = buf_str(mp, " lease_ms="); mp = buf_u64(mp, caps[5]);
            mp = buf_str(mp, " features="); mp = buf_u64(mp, caps[6]);
        }
        mp = buf_str(mp, "\n");
        out_str(msg);
        close_sparrow2_bulk10(fd);
        return ok ? 0 : 3;
    }

    /* Mode 0d (G3): RAW1 throughput bench -- no decoding. Optional tune first (bw=4). */
    if (raw_bench_s) {
        if (g_is_g3 != 1) { out_str("RAWBENCH NO (not a G3)\n"); close_sparrow2_bulk10(fd); return 3; }
        if (raw_freq) {
            u32 nf = mhz_to_nf(raw_freq), rb = 0, tres[2] = {0};
            if (!nf) { out_str("RAWBENCH NO (bad --raw-freq)\n"); close_sparrow2_bulk10(fd); return 3; }
            s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);
            s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
        }
        if (raw_start_cfg(fd, raw_ant, 1) != 0) {
            out_str("RAWBENCH NO (RAW1 not started: ");
            out_str(g_raw.reason);
            out_str(")\n");
            close_sparrow2_bulk10(fd);
            return 3;
        }
        out_str(g_raw.rt_reader ? "RAWBENCH running (reader fifo)\n" : "RAWBENCH running (reader cfs)\n");
        u64 tb = now_us(), te = tb + (u64)raw_bench_s * 1000000ULL;
        while (now_us() < te) {
            if (s2_raw_rx_service(&g_raw, 64u << 20) != 0 && g_raw.failed &&
                g_raw.reason && !starts_with(g_raw.reason, "raw-")) break;   /* END/no-data: stop */
            if (s2_ring_used(&g_raw.ring) == 0u) sleep_ms(1);
        }
        u64 wall = now_us() - tb;
        raw_stop_session();
        static char bbuf[8192];
        char *bp = bbuf;
        bp = buf_str(bp, "RAWBENCH OK\n");
        bp = s2_raw_rx_bench_str(&g_raw, wall, bp, bbuf + sizeof(bbuf) - 1);
        *bp = 0;
        out_str(bbuf);
        close_sparrow2_bulk10(fd);
        return 0;
    }

    /* Mode 1: One-shot live 5 GHz hardware channel scan + canvas snapshot */
    if (mode_scan_once) {
        u32 bb = 4, bc = 4; s32 bdb = -100;
        run_live_scan(fd, scan_all, &bb, &bc, &bdb);
        u32 nf = mhz_to_nf(BAND_FREQ[bb][bc]);
        u32 tres[2] = {0};
        s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
        u32 hsync = 0, rms_x10 = 0;
        int cvbs_ok = 0;
        if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, 0x0003c000u, 0x0cu, 0xffffu,
                   &rsp, g_iq_buf, sizeof(g_iq_buf), 4000) == 0) {
            u32 woff = calc_wrap_off(rsp.len, rsp.status);
            bdb = process_iq_frame(g_iq_buf, rsp.len, woff, 0u, 0, 0, 0, &hsync, &cvbs_ok, &rms_x10);
        }
        render_canvas(1u, BAND_FREQ[bb][bc], BAND_NAMES[bb], bc + 1u, bdb, 0u, 0u, hsync, 1u, cvbs_ok, 0);
        if (ppm_out) save_canvas_ppm(ppm_out);
        write_analog_status(bdb > -84 ? 1 : 0, bdb, 1u, (u32)((now_us() - t_start) / 1000000ULL));
        close_sparrow2_bulk10(fd);
        return 0;
    }

    /* Mode 2: Live analog RX test on a chosen frequency for N frames + optional PPM */
    if (mode_analog_test) {
        u32 nf = mhz_to_nf(test_freq);
        if (!nf) { err_str("ERROR: freq out of calibrated 5 GHz range\n"); close_sparrow2_bulk10(fd); return 2; }
        u32 rb = 0, tres[2] = {0};
        s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);
        s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
        s32 dbm = -105; u32 hsync = 0, rms_x10 = 0; int cvbs_ok = 0;
        for (u32 f = 1u; f <= test_frames; f++) {
            s32 f_dbm = -110;
            for (int tries = 0; tries < 3; tries++) {
                if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, g_analog_iq_bytes, 0x04u,
                           IQ_FLAG_WAIT_ACTIVE | 0xffffu,
                           &rsp, g_iq_buf, sizeof(g_iq_buf), 4000) == 0) {
                    u32 woff = calc_wrap_off(rsp.len, rsp.status);
                    f_dbm = process_iq_frame(g_iq_buf, rsp.len, woff, 1u, 1, 0, 1, &hsync, &cvbs_ok, &rms_x10);
                    if (cvbs_ok || f_dbm > -80) break;
                }
                sleep_ms(12);
            }
            if (f_dbm > dbm || f == 1u) dbm = f_dbm;
            render_canvas(1u, test_freq, "A", 4u, dbm, 1u, 0u, hsync, f, cvbs_ok, 0);
        }
        if (ppm_out) save_canvas_ppm(ppm_out);
        write_analog_status(cvbs_ok || dbm > -84 ? 1 : 0, dbm, test_frames,
                            (u32)((now_us() - t_start) / 1000000ULL));
        char msg[160], *mp = msg;
        mp = buf_str(mp, "ANALOG RX OK freq="); mp = buf_u64(mp, test_freq);
        mp = buf_str(mp, "MHz nf=0x"); mp = buf_hex16(mp, nf);
        mp = buf_str(mp, " frames="); mp = buf_u64(mp, test_frames);
        mp = buf_str(mp, " sig="); mp = buf_s64(mp, dbm);
        mp = buf_str(mp, "dBm hsync="); mp = buf_u64(mp, g_demod.hsync_count);
        mp = buf_str(mp, " vsync="); mp = buf_u64(mp, g_demod.vsync_count);
        mp = buf_str(mp, " cvbs="); mp = buf_u64(mp, (u64)cvbs_ok);
        mp = buf_str(mp, "\n");
        out_str(msg);
        close_sparrow2_bulk10(fd);
        return 0;
    }

    /* Mode 3: Full continuous background daemon */
    out_str("s2_sdr_daemon v2 online (Sparrow2 USB3 5GHz SDR <-> WTFG3 analog-menu)\n");
    int cur_mode = 0;      /* 0=digital, 1=analog */
    u32 cur_freq = 5806u;
    u32 cur_band = 4u;
    u32 cur_ch   = 5u;
    u32 cur_ant  = 0u;     /* 0=AUTO diversity (2CH N3 / 4CH G3), 1=ANT2, 2=ANT3, 3=RX0(G3), 4=RX1(G3) */
    s32 cur_dbm  = -105;
    u32 frames   = 0u;
    u32 hsync    = 0u;
    size_t cmd_pos = 0u;

    /* Holdover & diversity state */
    int ever_had_cvbs = 0;
    u64 last_cvbs_us  = 0ULL;
    u64 last_st_us    = 0ULL;
    u64 last_cmd_us   = 0ULL;
    struct s2_diversity_ctx div;
    s2_div_init(&div, g_is_g3);

    {
        static char tmpc[8192];
        s64 cfd = sys_open(PATH_ANALOG_CMD, O_RDONLY, 0);
        if (cfd >= 0) {
            s64 n = sys_read((int)cfd, tmpc, sizeof(tmpc));
            if (n > 0) cmd_pos = (size_t)n;
            sys_close((int)cfd);
        }
    }
    write_analog_status(0, cur_dbm, 0u, 0u);

    for (;;) {
        u64 t_now = now_us();

        /* 1-2. Poll menu.cmd + analog.cmd at least every 40 ms (keeps <40 ms UI responsiveness without hot-loop syscall overhead) */
        if (cur_mode == 0 || (t_now - last_cmd_us) >= 40000ULL) {
            last_cmd_us = t_now;

            char mbuf[64];
            s64 mfd = sys_open(PATH_MENU_CMD, O_RDONLY, 0);
            if (mfd >= 0) {
                s64 mn = sys_read((int)mfd, mbuf, sizeof(mbuf) - 1);
                sys_close((int)mfd);
                sys_unlink(PATH_MENU_CMD);
                if (mn > 0) {
                    mbuf[mn] = 0;
                    if (starts_with(mbuf, "analog") || starts_with(mbuf, "open")) {
                        s64 tfd = sys_open(PATH_ANALOG_ON, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (tfd >= 0) sys_close((int)tfd);
                    } else if (starts_with(mbuf, "close")) {
                        sys_unlink(PATH_ANALOG_ON);
                    } else if (starts_with(mbuf, "status")) {
                        write_analog_status(cur_mode && (ever_had_cvbs || cur_dbm > -84), cur_dbm, frames,
                                            (u32)((t_now - t_start) / 1000000ULL));
                    }
                }
            }

            static char cbuf[16384];
            s64 cfd = sys_open(PATH_ANALOG_CMD, O_RDONLY, 0);
            if (cfd >= 0) {
                s64 cn = sys_read((int)cfd, cbuf, sizeof(cbuf) - 1);
                sys_close((int)cfd);
                if (cn > 0) {
                    cbuf[cn] = 0;
                    if ((size_t)cn < cmd_pos) cmd_pos = 0u;
                    char *line = cbuf + cmd_pos;
                    while (*line) {
                        char *nl = line;
                        while (*nl && *nl != '\n' && *nl != '\r') nl++;
                        char saved = *nl;
                        *nl = 0;
                        /* FM-S8 owns IN while streaming: stop it before any synchronous command */
                        if ((g_fm.active || g_raw.active) &&
                            (starts_with(line, "set-mode ") || starts_with(line, "search ") ||
                             starts_with(line, "set-antenna ") || starts_with(line, "capture") ||
                             starts_with(line, "set-transport "))) {
                            transport_stop();
                        }
                        if (starts_with(line, "set-transport ")) {
                            g_fm_want = (g_is_g3 == 1 && starts_with(line + 14, "fm")) ? 1 : 0;
                            g_raw_want = (g_is_g3 == 1 && starts_with(line + 14, "raw")) ? 1 : 0;
                            if (!g_fm_want) g_fm_reason = "legacy-requested";
                            if (!g_raw_want) g_raw_reason = "legacy-requested";
                            if ((g_fm_want || g_raw_want) && cur_mode == 1) {
                                transport_try_start(fd, s2_div_manual_ant_mask(cur_ant, div.active_ant, g_is_g3));
                            }
                        } else if (starts_with(line, "set-mode analog")) {
                            const char *fp = line;
                            while (*fp && !starts_with(fp, "freq ")) fp++;
                            if (starts_with(fp, "freq ")) cur_freq = (u32)parse_dec(fp + 5);
                            const char *bp = line;
                            while (*bp && !starts_with(bp, "band ")) bp++;
                            if (starts_with(bp, "band ")) {
                                for (u32 bi = 0; bi < 11u; bi++)
                                    if (BAND_NAMES[bi][0] == bp[5]) cur_band = bi;
                            }
                            const char *cp = line;
                            while (*cp && !starts_with(cp, "ch ")) cp++;
                            if (starts_with(cp, "ch ")) cur_ch = (u32)parse_dec(cp + 3);

                            u32 nf = mhz_to_nf(cur_freq);
                            if (nf) {
                                u32 rb = 0, tres[2] = {0};
                                s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);
                                s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
                                cur_mode = 1;
                                /* Reset demodulator, holdover, spectrum peak, and probe best antenna immediately */
                                g_demod_inited = 0;
                                ever_had_cvbs  = 0;
                                last_cvbs_us   = 0ULL;
                                mset(g_psd_peak, 0, sizeof(g_psd_peak));
                                s2_div_reset(&div);
                                if (cur_ant == 0u) diversity_probe(fd, nf, 1, &div);
                                transport_try_start(fd, s2_div_manual_ant_mask(cur_ant, div.active_ant, g_is_g3));
                            }
                        } else if (starts_with(line, "set-mode digital")) {
                            cur_mode = 0;
                            g_demod_inited = 0;
                            ever_had_cvbs  = 0;
                            restore_digital_mode(fd);
                            render_canvas(0u, cur_freq, BAND_NAMES[cur_band], cur_ch, -110,
                                          cur_ant, div.active_ant, 0u, ++frames, 0, 0);
                        } else if (starts_with(line, "search ")) {
                            int do_all = starts_with(line + 7, "all");
                            u32 bb = cur_band, bc = cur_ch > 0 ? cur_ch - 1u : 0u;
                            run_live_scan(fd, do_all, &bb, &bc, &cur_dbm);
                            cur_band = bb; cur_ch = bc + 1u; cur_freq = BAND_FREQ[bb][bc];
                            g_demod_inited = 0;
                            ever_had_cvbs  = 0;
                            u32 nf = mhz_to_nf(cur_freq);
                            if (nf) {
                                u32 tres[2] = {0};
                                s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
                                if (cur_ant == 0u) diversity_probe(fd, nf, 1, &div);
                            }
                            render_canvas(cur_mode ? 1u : 2u, cur_freq, BAND_NAMES[cur_band], cur_ch,
                                          cur_dbm, cur_ant, div.active_ant, hsync, ++frames, 0, 0);
                            if (cur_mode == 1 && nf) {
                                transport_try_start(fd, s2_div_manual_ant_mask(cur_ant, div.active_ant, g_is_g3));
                            }
                        } else if (starts_with(line, "set-antenna ")) {
                            cur_ant = (u32)parse_dec(line + 12);
                            if (cur_ant == 0u) {
                                u32 nf = mhz_to_nf(cur_freq);
                                if (cur_mode == 1 && nf) diversity_probe(fd, nf, 1, &div);
                            }
                            if (cur_mode == 1) {
                                transport_try_start(fd, s2_div_manual_ant_mask(cur_ant, div.active_ant, g_is_g3));
                            }
                        } else if (starts_with(line, "set-std ")) {
                            /* Force the CVBS standard (auto|ntsc|pal); auto keeps detection. */
                            g_force_std = cvbs_std_from_name(line + 8);
                            if (g_demod_inited) fm_cvbs_set_std(&g_demod, g_force_std);
                        } else if (starts_with(line, "capture")) {
                            if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, 0x000f0000u, 0x0cu, 0xffffu,
                                       &rsp, g_iq_buf, sizeof(g_iq_buf), 5000) == 0) {
                                char cpath[96], *cp = cpath;
                                cp = buf_str(cp, WTFG3_DIR "/capture_");
                                cp = buf_u64(cp, cur_freq);
                                cp = buf_str(cp, "MHz.iq");
                                write_file_atomic(WTFG3_DIR "/capture.tmp", cpath, g_iq_buf, rsp.len);
                            }
                        }
                        if (!saved) break;
                        line = nl + 1;
                        while (*line == '\n' || *line == '\r') line++;
                    }
                    cmd_pos = (size_t)cn;
                }
            }
        }

        /* 3r. G3 RAW1 transport: I/Q from the hook, FM + CVBS on this (A53) thread */
        if (cur_mode == 1 && g_raw.active) {
            g_fm_pub.freq_mhz   = cur_freq;
            g_fm_pub.band       = cur_band;
            g_fm_pub.ch         = cur_ch;
            g_fm_pub.ant        = cur_ant;
            g_fm_pub.active_ant = div.active_ant;
            g_fm_pub.frames     = &frames;
            {
                u32 ac = g_raw.word_ac[g_raw.word & 1u];
                s32 dbm = -112 + approx_20log10(ac * 10u + 1u) - 10;
                if (dbm < -115) dbm = -115;
                if (dbm > -20)  dbm = -20;
                g_fm_pub.dbm = dbm;
                cur_dbm = dbm;
            }
            if (s2_raw_rx_service(&g_raw, 1u << 22) != 0) {
                raw_stop_session();
                out_str("RAW1 stopped, back to legacy capture: ");
                out_str(g_raw_reason);
                out_str("\n");
            }
            t_now = now_us();
            if ((t_now - last_st_us) >= 250000ULL) {
                last_st_us = t_now;
                write_analog_status(g_raw.fields_per_s > 0u, cur_dbm, frames,
                                    (u32)((t_now - t_start) / 1000000ULL));
            }
            if (s2_ring_used(&g_raw.ring) == 0u) sleep_ms(1);
            continue;
        }

        /* 3a. G3 FM-S8 continuous transport (replaces the burst capture while it is healthy) */
        if (cur_mode == 1 && g_fm.active) {
            g_fm_pub.freq_mhz   = cur_freq;
            g_fm_pub.band       = cur_band;
            g_fm_pub.ch         = cur_ch;
            g_fm_pub.ant        = cur_ant;
            g_fm_pub.active_ant = div.active_ant;
            g_fm_pub.frames     = &frames;
            {
                u32 ac = g_fm.word_ac[g_fm.word_sel & 1u];
                s32 dbm = -112 + approx_20log10(ac * 10u + 1u) - 10;
                if (dbm < -115) dbm = -115;
                if (dbm > -20)  dbm = -20;
                g_fm_pub.dbm = dbm;
                cur_dbm = dbm;
            }
            if (s2_fm_rx_service(&g_fm, 1u << 20) != 0) {
                fm_stop_session();
                out_str("FM-S8 stopped, back to legacy capture: ");
                out_str(g_fm_reason);
                out_str("\n");
            }
            t_now = now_us();
            if ((t_now - last_st_us) >= 250000ULL) {
                last_st_us = t_now;
                write_analog_status(g_fm.fields_per_s > 0u, cur_dbm, frames,
                                    (u32)((t_now - t_start) / 1000000ULL));
            }
            if (s2_ring_used(&g_fm.ring) == 0u) sleep_ms(1);
            continue;
        }

        /* 3. ANALOG live receive loop */
        if (cur_mode == 1) {
            /* G3 quadversity AUTO uses coherent pair MRC (s2_mrc_combine); N3 stays in selection mode */
            int use_mrc = (g_is_g3 == 1 && cur_ant == 0u) ? 1 : 0;
            u32 amask = use_mrc ? s2_mrc_select_g3_pair_mask(&div)
                                : s2_div_manual_ant_mask(cur_ant, div.active_ant, g_is_g3);
            g_mrc_active_mask = use_mrc ? amask : 0u;

            u64 since_cvbs = ever_had_cvbs ? (t_now - last_cvbs_us) : (HOLDOVER_TOTAL_US + 1ULL);
            int in_holdover = ever_had_cvbs && (since_cvbs <= HOLDOVER_TOTAL_US);
            /* Gate capture on active 5.8G window when locked/in-holdover (wire-safe on v1 & v2 hooks) */
            u32 sf_arg = (in_holdover ? (IQ_FLAG_WAIT_ACTIVE | 0xffffu) : 0xffffu) |
                         (use_mrc ? S2_IQ_FLAG_MRC_PAIR : 0u);

            if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, g_analog_iq_bytes, amask, sf_arg,
                       &rsp, g_iq_buf, sizeof(g_iq_buf), 3000) == 0) {
                int cvbs_ok = 0;
                u32 rms_x10 = 0;
                u32 woff = calc_wrap_off(rsp.len, rsp.status);
                /* Skip FFT/waterfall whenever CVBS locks OR we are actively in holdover! */
                int skip_fft = in_holdover ? 2 : 1;
                cur_dbm = process_iq_frame(g_iq_buf, rsp.len, woff, cur_ant, use_mrc ? 0 : 1,
                                           use_mrc, skip_fft, &hsync, &cvbs_ok, &rms_x10);
                t_now = now_us();
                if (cur_ant == 0u && div.active_ant < S2_DIV_MAX_CHAINS) {
                    div.last_hsync[div.active_ant] = hsync;
                }

                if (cvbs_ok) {
                    ever_had_cvbs = 1;
                    last_cvbs_us  = t_now;
                    div.unlock_streak = 0u;
                    frames++;
                    render_canvas(1u, cur_freq, BAND_NAMES[cur_band], cur_ch, cur_dbm,
                                  cur_ant, div.active_ant, hsync, frames, 1, 0);

                    /* Periodic automatic antenna diversity probe (2CH N3 / 4CH G3) */
                    if (cur_ant == 0u) {
                        u32 interval = (cur_dbm < -68) ? DIV_PROBE_FAST_N : DIV_PROBE_SLOW_N;
                        if (++div.probe_ctr >= interval) {
                            div.probe_ctr = 0u;
                            diversity_probe(fd, mhz_to_nf(cur_freq), 0, &div);
                        }
                    }
                    /* Zero artificial sleep when locked! */
                } else {
                    /* Distinguish O4 idle-scan 60 ms RFIC mute (rms_x10 < 50) from true weak fade */
                    int is_rf_mute = (rms_x10 < 50u);
                    since_cvbs = ever_had_cvbs ? (t_now - last_cvbs_us) : (HOLDOVER_TOTAL_US + 1ULL);

                    if (ever_had_cvbs && since_cvbs <= HOLDOVER_TOTAL_US) {
                        if (is_rf_mute && since_cvbs <= HOLDOVER_SOFT_US) {
                            /* Brief O4 60 ms OFF gap: keep crisp frame untouched & quickly re-poll! */
                            sleep_ms(5);
                        } else {
                            int stage = (since_cvbs <= HOLDOVER_SOFT_US) ? 1 : 2;
                            frames++;
                            render_canvas(1u, cur_freq, BAND_NAMES[cur_band], cur_ch, cur_dbm,
                                          cur_ant, div.active_ant, hsync, frames, 0, stage);
                            if (cur_ant == 0u && !is_rf_mute && ++div.unlock_streak >= 2u) {
                                diversity_probe(fd, mhz_to_nf(cur_freq), 1, &div);
                            }
                            sleep_ms(5);
                        }
                    } else {
                        /* No CVBS lock (or holdover expired): render live RF spectrum/waterfall! */
                        if (skip_fft == 2) {
                            /* Re-run spectrum pass on this buffer since holdover just expired */
                            cur_dbm = process_iq_frame(g_iq_buf, rsp.len, woff, cur_ant,
                                                       use_mrc ? 0 : 1, use_mrc, 0,
                                                       &hsync, &cvbs_ok, &rms_x10);
                        }
                        if (!is_rf_mute || (t_now - last_st_us) >= 250000ULL) {
                            frames++;
                            render_canvas(1u, cur_freq, BAND_NAMES[cur_band], cur_ch, cur_dbm,
                                          cur_ant, div.active_ant, hsync, frames, 0, 0);
                        }
                        if (cur_ant == 0u && !is_rf_mute && ++div.probe_ctr >= 4u) {
                            div.probe_ctr = 0u;
                            diversity_probe(fd, mhz_to_nf(cur_freq), 1, &div);
                        }
                        sleep_ms(15);
                    }
                }

                /* Periodic analog.status heartbeat (every 250 ms, even on signal loss!) */
                if ((t_now - last_st_us) >= 250000ULL) {
                    last_st_us = t_now;
                    int link_up = cvbs_ok || (ever_had_cvbs && (t_now - last_cvbs_us) <= HOLDOVER_TOTAL_US);
                    write_analog_status(link_up, cur_dbm, frames,
                                        (u32)((t_now - t_start) / 1000000ULL));
                }
            } else {
                close_sparrow2_bulk10(fd);
                sleep_ms(250);
                fd = open_sparrow2_bulk10();
            }
        } else {
            static u32 idle_ticks;
            if ((++idle_ticks % 20u) == 0u) {
                write_analog_status(0, -110, frames, (u32)((t_now - t_start) / 1000000ULL));
            }
            sleep_ms(50);
        }
    }
}

__attribute__((naked)) void _start(void)
{
    __asm__ volatile(
        "ldr x0, [sp]\n"
        "add x1, sp, #8\n"
        "bl c_main\n"
        "mov x8, #94\n"
        "svc #0\n"
    );
}
