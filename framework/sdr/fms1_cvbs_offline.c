/*
 * fms1_cvbs_offline.c — Offline host driver: replay captured FMS1 USB blocks through
 * fm_cvbs_demod and dump every decoded field as PNG. No hardware, no network.
 *
 * Input: a folder with rx-<seq>-32768.bin blocks (seq = 1..N). Block layout
 * (docs/temas/V2_USB_RX_TRANSPORTE.md): u32 counter @0, "FMS1" @4, "APt1" @60,
 * 15360 int16 LE samples in [64, 30784), "MOT1" @30784. The samples are real,
 * already-demodulated CVBS at 15.36 MS/s.
 *
 * Modes (how the samples reach the decoder):
 *   iq  fm_cvbs_process_i16   samples taken as interleaved I/Q pairs (FM discriminator runs)
 *   s8  fm_cvbs_process_fm_s8 samples divided by --s8-div and rounded to int8 (no discriminator)
 *
 * Build:  gcc -std=c11 -O2 -Wall -Wextra -Werror fm_cvbs_demod.c fms1_cvbs_offline.c -o fms1_cvbs_offline
 * Run:    fms1_cvbs_offline <capture-dir> [--mode iq|s8] [--std auto|pal|ntsc] [--chunk N]
 *                           [--out PREFIX] [--color 0|1] [--reps N] [--s8-div F]
 *                           [--skip N] [--stream 0|1] [--trace FILE]
 * --trace writes one text row per decoded active line (burst amplitude, colour decision).
 * Results: docs/temas/V2_CVBS_DECODER_VALIDACION.md
 */

#define _POSIX_C_SOURCE 199309L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fm_cvbs_demod.h"

#define BLK_BYTES    32768
#define BLK_HDR      64
#define BLK_SAMPLES  15360
#define FS_HZ        15360000u

static double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- minimal PNG writer (RGB8, stored deflate: no zlib dependency) ---- */
static uint32_t g_crc_tab[256];
static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        g_crc_tab[n] = c;
    }
}
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) c = g_crc_tab[(c ^ p[i]) & 0xffu] ^ (c >> 8);
    return c;
}
static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void png_chunk(FILE *f, const char *tag, const uint8_t *data, uint32_t len)
{
    uint8_t b[4];
    put_be32(b, len);
    fwrite(b, 1, 4, f);
    fwrite(tag, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    uint32_t c = crc_upd(0xffffffffu, (const uint8_t *)tag, 4);
    c = crc_upd(c, data, len) ^ 0xffffffffu;
    put_be32(b, c);
    fwrite(b, 1, 4, f);
}
static int write_png_argb(const char *path, const uint32_t *argb, int w, int h)
{
    size_t raw_len = (size_t)h * (size_t)(1 + 3 * w);
    size_t n_blk = (raw_len + 65534u) / 65535u;
    size_t z_len = 2 + raw_len + 5 * n_blk + 4;
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    uint8_t *z = (uint8_t *)malloc(z_len);
    if (!raw || !z) { free(raw); free(z); return -1; }
    size_t o = 0;
    for (int y = 0; y < h; y++) {
        raw[o++] = 0; /* filter: none */
        for (int x = 0; x < w; x++) {
            uint32_t c = argb[(size_t)y * (size_t)w + (size_t)x];
            raw[o++] = (uint8_t)(c >> 16);
            raw[o++] = (uint8_t)(c >> 8);
            raw[o++] = (uint8_t)c;
        }
    }
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_len; i++) { a = (a + raw[i]) % 65521u; b = (b + a) % 65521u; }
    size_t zo = 0;
    z[zo++] = 0x78; z[zo++] = 0x01;
    for (size_t pos = 0; pos < raw_len; ) {
        size_t n = raw_len - pos;
        if (n > 65535u) n = 65535u;
        z[zo++] = (pos + n == raw_len) ? 1 : 0;
        z[zo++] = (uint8_t)(n & 0xffu); z[zo++] = (uint8_t)(n >> 8);
        z[zo++] = (uint8_t)(~n & 0xffu); z[zo++] = (uint8_t)((~n >> 8) & 0xffu);
        memcpy(&z[zo], &raw[pos], n);
        zo += n; pos += n;
    }
    put_be32(&z[zo], (b << 16) | a); zo += 4;

    FILE *f = fopen(path, "wb");
    if (!f) { free(raw); free(z); return -1; }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13];
    put_be32(&ihdr[0], (uint32_t)w); put_be32(&ihdr[4], (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    png_chunk(f, "IHDR", ihdr, 13);
    png_chunk(f, "IDAT", z, (uint32_t)zo);
    png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw); free(z);
    return 0;
}

/* ---- capture loader ---- */
static int16_t *load_capture(const char *dir, uint32_t *out_n, uint32_t *out_blocks)
{
    uint32_t cap = 0, n = 0, blocks = 0, prev_ctr = 0;
    int16_t *buf = NULL;
    uint8_t *blk = (uint8_t *)malloc(BLK_BYTES);
    if (!blk) return NULL;
    for (uint32_t seq = 1; ; seq++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/rx-%u-32768.bin", dir, seq);
        FILE *f = fopen(path, "rb");
        if (!f) break;
        size_t got = fread(blk, 1, BLK_BYTES, f);
        fclose(f);
        if (got != BLK_BYTES || memcmp(&blk[4], "FMS1", 4) != 0 || memcmp(&blk[60], "APt1", 4) != 0 ||
            memcmp(&blk[30784], "MOT1", 4) != 0 || rd_u32(&blk[32]) != BLK_SAMPLES || rd_u32(&blk[36]) != FS_HZ) {
            fprintf(stderr, "block %u: not an FMS1 block of %u samples @ %u Hz\n", seq, BLK_SAMPLES, FS_HZ);
            free(blk); free(buf);
            return NULL;
        }
        uint32_t ctr = rd_u32(blk);
        if (blocks && ctr != prev_ctr + 1u) {
            fprintf(stderr, "block %u: counter jump %u -> %u (stream not contiguous)\n", seq, prev_ctr, ctr);
        }
        prev_ctr = ctr;
        if (n + BLK_SAMPLES > cap) {
            cap = cap ? cap * 2u : 128u * BLK_SAMPLES;
            int16_t *nb = (int16_t *)realloc(buf, (size_t)cap * sizeof(int16_t));
            if (!nb) { free(blk); free(buf); return NULL; }
            buf = nb;
        }
        for (uint32_t i = 0; i < BLK_SAMPLES; i++) {
            const uint8_t *p = &blk[BLK_HDR + 2u * i];
            buf[n + i] = (int16_t)(uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
        }
        n += BLK_SAMPLES;
        blocks++;
    }
    free(blk);
    *out_n = n;
    *out_blocks = blocks;
    return buf;
}

typedef enum { MODE_IQ = 0, MODE_S8 = 1 } feed_mode_t;

typedef struct {
    feed_mode_t mode;
    cvbs_std_t  std;
    uint32_t    chunk;
    int         color;
    int         stream;
    float       s8_div;
} run_cfg_t;

static int feed(fm_cvbs_demod_t *d, const run_cfg_t *c, const int16_t *x, const int8_t *x8, uint32_t n)
{
    if (c->mode == MODE_IQ) return fm_cvbs_process_i16(d, x, n / 2u);
    return fm_cvbs_process_fm_s8(d, x8, n);
}

static void setup(fm_cvbs_demod_t *d, const run_cfg_t *c)
{
    fm_cvbs_init(d, FS_HZ, c->color);
    if (c->std != CVBS_STD_AUTO) fm_cvbs_set_std(d, c->std);
    if (c->stream) fm_cvbs_enable_stream_mode(d);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <capture-dir> [--mode iq|s8] [--std auto|pal|ntsc] [--chunk N] [--out PREFIX]\n"
                        "          [--color 0|1] [--reps N] [--s8-div F] [--skip N] [--stream 0|1] [--trace FILE]\n", argv[0]);
        return 2;
    }
    const char *dir = argv[1];
    const char *out = NULL;
    run_cfg_t c = { MODE_S8, CVBS_STD_AUTO, BLK_SAMPLES, 1, 0, 3.0f };
    int reps = 0;
    uint32_t skip = 0;
    const char *trace = NULL;
    for (int i = 2; i + 1 < argc; i += 2) {
        const char *k = argv[i], *v = argv[i + 1];
        if (!strcmp(k, "--mode"))          c.mode = !strcmp(v, "iq") ? MODE_IQ : MODE_S8;
        else if (!strcmp(k, "--std"))      c.std = cvbs_std_from_name(v);
        else if (!strcmp(k, "--chunk"))    c.chunk = (uint32_t)strtoul(v, NULL, 0);
        else if (!strcmp(k, "--out"))      out = v;
        else if (!strcmp(k, "--color"))    c.color = atoi(v);
        else if (!strcmp(k, "--reps"))     reps = atoi(v);
        else if (!strcmp(k, "--s8-div"))   c.s8_div = (float)atof(v);
        else if (!strcmp(k, "--skip"))     skip = (uint32_t)strtoul(v, NULL, 0);
        else if (!strcmp(k, "--stream"))   c.stream = atoi(v);
        else if (!strcmp(k, "--trace"))    trace = v;
        else { fprintf(stderr, "unknown option %s\n", k); return 2; }
    }
    if (c.chunk < 2u) c.chunk = 2u;
    if (c.mode == MODE_IQ) c.chunk &= ~1u;

    uint32_t n_all = 0, blocks = 0;
    int16_t *all = load_capture(dir, &n_all, &blocks);
    if (!all || n_all == 0 || skip >= n_all) { fprintf(stderr, "no samples loaded from %s\n", dir); return 1; }
    const int16_t *x = all + skip;
    uint32_t n = n_all - skip;

    int8_t *x8 = (int8_t *)malloc(n);
    if (!x8) return 1;
    uint32_t clipped = 0;
    for (uint32_t i = 0; i < n; i++) {
        float q = (float)x[i] / c.s8_div;
        int v = (int)(q + (q >= 0.0f ? 0.5f : -0.5f));
        if (v > 127) { v = 127; clipped++; }
        if (v < -127) { v = -127; clipped++; }
        x8[i] = (int8_t)v;
    }

    static const char *mode_name[] = { "iq", "s8" };
    const double line_nom = (double)FS_HZ / 15625.0;
    printf("capture=%s blocks=%u samples=%u (%.1f ms) skip=%u mode=%s std=%s chunk=%u color=%d stream=%d",
           dir, blocks, n, 1000.0 * n / FS_HZ, skip, mode_name[c.mode], cvbs_std_name(c.std), c.chunk, c.color, c.stream);
    if (c.mode == MODE_S8) printf(" s8_div=%.3f clipped=%u", (double)c.s8_div, clipped);
    printf("\nexpected (PAL 625/50): lines=%.1f fields=%.2f\n", n / line_nom, n / (line_nom * 312.5));

    crc_init();
    fm_cvbs_demod_t *d = (fm_cvbs_demod_t *)malloc(sizeof(*d));
    uint32_t *canvas = (uint32_t *)malloc(640u * 360u * sizeof(uint32_t));
    if (!d || !canvas) return 1;

    /* Pass 1: streamed decode with per-field stats and PNG dumps */
    setup(d, &c);
    double t_acc = 0.0, t_total = 0.0;
    uint32_t prev_h = 0, prev_draw = 0, prev_col = 0, prev_pos = 0;
    int field_idx = 0;
    double t_fields = 0.0;
    int n_timed = 0;
    printf("field  at_ms  span_lines  lines_last  hsync  drawn  color  locked  std   burst_amp2  parity  us_cpu\n");
    for (uint32_t pos = 0; pos < n; ) {
        uint32_t m = n - pos;
        if (m > c.chunk) m = c.chunk;
        if (c.mode == MODE_IQ) m &= ~1u;
        if (m == 0) break;
        double t0 = now_ns();
        int fields = feed(d, &c, &x[pos], &x8[pos], m);
        double dt = now_ns() - t0;
        t_acc += dt;
        t_total += dt;
        pos += m;
        if (fields > 0) {
            printf("%5d  %5.1f  %10.2f  %10d  %5u  %5u  %5u  %6d  %-4s  %10.5f  %6d  %6.0f\n",
                   field_idx, 1000.0 * pos / FS_HZ, (pos - prev_pos) / line_nom, d->lines_last_field,
                   d->hsync_count - prev_h, d->drawn_lines - prev_draw, d->color_lines - prev_col,
                   d->color_locked, cvbs_std_name(d->detected_std), (double)d->last_burst_amp,
                   d->pal_parity_score, t_acc / 1e3);
            if (field_idx > 0) { t_fields += t_acc; n_timed++; }
            if (out) {
                char path[1200];
                snprintf(path, sizeof(path), "%s_field%02d_%dx%d.png", out, field_idx, CVBS_OUT_W, d->out_h);
                write_png_argb(path, d->fb, CVBS_OUT_W, d->out_h);
                fm_cvbs_blit_640x360(d, canvas, 640);
                snprintf(path, sizeof(path), "%s_field%02d_blit640x360.png", out, field_idx);
                write_png_argb(path, canvas, 640, 360);
            }
            prev_h = d->hsync_count; prev_draw = d->drawn_lines; prev_col = d->color_lines; prev_pos = pos;
            t_acc = 0.0;
            field_idx++;
        }
    }
    uint32_t n_fed = (c.mode == MODE_IQ) ? (n & ~1u) : n;
    printf("total: fields=%u hsync=%u vsync=%u drawn=%u color_lines=%u hsync_locked=%d missed_hsync=%d\n",
           d->frames_completed, d->hsync_count, d->vsync_count, d->drawn_lines, d->color_lines,
           d->hsync_locked, d->missed_hsync);
    printf("levels: sync=%.4f white=%.4f sync_h_ema=%.4f sync_thr_locked=%.4f (decoder units)\n",
           (double)d->sync_level, (double)d->white_level, (double)d->sync_h_ema, (double)d->sync_thr_locked);
    printf("cpu pass1: %.2f ns/sample, %.3f ms per PAL field (307200 samples)", t_total / n_fed,
           t_total / n_fed * 307200.0 / 1e6);
    if (n_timed) printf(", measured mean %.3f ms over %d fields", t_fields / n_timed / 1e6, n_timed);
    printf("\n");

    /* Trace pass: 16-sample steps so every decoded line is observed once */
    if (trace) {
        FILE *tf = fopen(trace, "w");
        if (!tf) { fprintf(stderr, "cannot write %s\n", trace); return 1; }
        fprintf(tf, "sample field line burst_amp2 color hsync_locked std\n");
        setup(d, &c);
        uint32_t last_draw = 0, last_col = 0;
        for (uint32_t pos = 0; pos + 16u <= n; pos += 16u) {
            (void)feed(d, &c, &x[pos], &x8[pos], 16u);
            if (d->drawn_lines != last_draw) {
                fprintf(tf, "%u %u %d %.6f %u %d %s\n", pos, d->frames_completed, d->cur_line - 1,
                        (double)d->last_burst_amp, d->color_lines - last_col, d->hsync_locked,
                        cvbs_std_name(d->detected_std));
                last_draw = d->drawn_lines;
                last_col = d->color_lines;
            }
        }
        fclose(tf);
    }

    /* Timing passes: whole stream again, fresh state, no I/O */
    if (reps > 0) {
        double best = 1e30, sum = 0.0;
        for (int r = 0; r < reps; r++) {
            setup(d, &c);
            double t0 = now_ns();
            for (uint32_t pos = 0; pos < n; ) {
                uint32_t m = n - pos;
                if (m > c.chunk) m = c.chunk;
                if (c.mode == MODE_IQ) m &= ~1u;
                if (m == 0) break;
                (void)feed(d, &c, &x[pos], &x8[pos], m);
                pos += m;
            }
            double dt = now_ns() - t0;
            if (dt < best) best = dt;
            sum += dt;
        }
        printf("cpu reps=%d: min %.2f ns/sample (%.3f ms/field), mean %.2f ns/sample (%.3f ms/field)\n", reps,
               best / n_fed, best / n_fed * 307200.0 / 1e6, sum / reps / n_fed, sum / reps / n_fed * 307200.0 / 1e6);
    }

    free(canvas); free(d); free(x8); free(all);
    return 0;
}
