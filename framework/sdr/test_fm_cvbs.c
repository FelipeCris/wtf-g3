/*
 * test_fm_cvbs.c — Host testbench & synthetic 5.8 GHz FPV VTX I/Q generator
 * for fm_cvbs_demod.{c,h}.
 *
 * Synthesizes realistic NTSC composite baseband (H-sync, V-sync broad pulses,
 * 3.579545 MHz color burst, SMPTE color bars, grayscale ramp, FPV OSD reticle),
 * FM-modulates it to 15.36 MSPS / 7.68 MSPS signed int16 I/Q with intentional
 * +180 kHz LO frequency offset, +/-35% multipath fading, and AWGN noise, then
 * benchmarks our real-time C demodulator and writes a 4-panel visual proof PPM.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fm_cvbs_demod.h"

#define TWO_PI 6.28318530717958647692

/* Deterministic xorshift32 PRNG + Box-Muller Gaussian noise */
static uint32_t g_rng = 0x13572468u;
static inline float rand_uniform(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return (float)(x & 0x00ffffffu) / (float)0x01000000u;
}

static float rand_gauss(void)
{
    float u1 = rand_uniform();
    float u2 = rand_uniform();
    if (u1 < 1e-6f) u1 = 1e-6f;
    return sqrtf(-2.0f * logf(u1)) * cosf((float)TWO_PI * u2);
}

/* Simple 5x7 uppercase glyphs for synthetic FPV OSD overlay */
static uint8_t glyph_row(char c, int r)
{
    if (r < 0 || r >= 7) return 0;
    switch (c) {
    case 'O': { static const uint8_t g[7]={0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}; return g[r]; }
    case 'D': { static const uint8_t g[7]={0x1e,0x11,0x11,0x11,0x11,0x11,0x1e}; return g[r]; }
    case 'J': { static const uint8_t g[7]={0x07,0x02,0x02,0x02,0x12,0x12,0x0c}; return g[r]; }
    case 'I': { static const uint8_t g[7]={0x0e,0x04,0x04,0x04,0x04,0x04,0x0e}; return g[r]; }
    case 'A': { static const uint8_t g[7]={0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}; return g[r]; }
    case 'N': { static const uint8_t g[7]={0x11,0x19,0x15,0x13,0x11,0x11,0x11}; return g[r]; }
    case 'L': { static const uint8_t g[7]={0x10,0x10,0x10,0x10,0x10,0x10,0x1f}; return g[r]; }
    case 'G': { static const uint8_t g[7]={0x0e,0x11,0x10,0x17,0x11,0x11,0x0e}; return g[r]; }
    case 'R': { static const uint8_t g[7]={0x1e,0x11,0x11,0x1e,0x14,0x12,0x11}; return g[r]; }
    case 'V': { static const uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x0a,0x04}; return g[r]; }
    case '1': { static const uint8_t g[7]={0x04,0x0c,0x04,0x04,0x04,0x04,0x0e}; return g[r]; }
    case '5': { static const uint8_t g[7]={0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e}; return g[r]; }
    case '6': { static const uint8_t g[7]={0x0e,0x10,0x1e,0x11,0x11,0x11,0x0e}; return g[r]; }
    case '8': { static const uint8_t g[7]={0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e}; return g[r]; }
    case '.': { static const uint8_t g[7]={0x00,0x00,0x00,0x00,0x00,0x0c,0x0c}; return g[r]; }
    default: return 0;
    }
}

static void draw_osd_text(uint32_t *img, int w, int h, int x0, int y0, const char *s, int scale)
{
    for (int ci = 0; s[ci]; ci++) {
        for (int r = 0; r < 7; r++) {
            uint8_t bits = glyph_row(s[ci], r);
            for (int c = 0; c < 5; c++) {
                if ((bits >> (4 - c)) & 1) {
                    for (int sy = 0; sy < scale; sy++) {
                        for (int sx = 0; sx < scale; sx++) {
                            int px = x0 + ci * 6 * scale + c * scale + sx;
                            int py = y0 + r * scale + sy;
                            if (px >= 1 && px < w - 1 && py >= 1 && py < h - 1) {
                                /* Black drop shadow + crisp white FPV OSD foreground */
                                img[(py + 1) * w + (px + 1)] = 0xff000000u;
                                img[py * w + px] = 0xffffffffu;
                            }
                        }
                    }
                }
            }
        }
    }
}

/* Build 640x240 SMPTE color bars + grayscale ramp + FPV OSD reference image */
static void make_ref_image(uint32_t *img)
{
    static const uint32_t bars[8] = {
        0xffebebeb, /* 92% White */
        0xffebeb10, /* Yellow */
        0xff10ebeb, /* Cyan */
        0xff10eb10, /* Green */
        0xffeb10eb, /* Magenta */
        0xffeb1010, /* Red */
        0xff1010eb, /* Blue */
        0xff101010  /* Black */
    };

    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < 640; x++) {
            uint32_t c;
            if (y < 148) {
                c = bars[(x * 8) / 640];
            } else if (y < 192) {
                int g = (x * 255) / 639;
                c = 0xff000000u | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
            } else {
                /* Dark HUD band with checkerboard patch */
                int blk = ((x / 16) ^ (y / 8)) & 1;
                c = (x > 460 && x < 620 && y > 198 && y < 232)
                        ? (blk ? 0xffe0e0e0u : 0xff202020u)
                        : 0xff182028u;
            }
            img[y * 640 + x] = c;
        }
    }

    /* Center FPV artificial horizon & crosshair */
    for (int x = 240; x <= 400; x++) {
        if (x < 306 || x > 334) {
            img[120 * 640 + x] = 0xffffffffu;
            img[121 * 640 + x] = 0xff000000u;
        }
    }
    for (int y = 104; y <= 136; y++) {
        if (y < 115 || y > 125) {
            img[y * 640 + 320] = 0xffffffffu;
            img[y * 640 + 321] = 0xff000000u;
        }
    }
    draw_osd_text(img, 640, 240, 24, 206, "WTF-G3 ANALOG R1 5658", 2);
    draw_osd_text(img, 640, 240, 320, 206, "15.8V", 2);
}

/* Synthesize `n_fields` of FM-modulated NTSC I/Q (int16 interleaved) */
static int16_t *synthesize_ntsc_fm_iq(const uint32_t *ref_img, uint32_t fs,
                                      int n_fields, float snr_db, float lo_off_hz,
                                      float dev_hz, int fading, uint32_t *out_count)
{
    const double line_dur = 1.0 / 15734.2657;
    const double fsc      = 3579545.45;
    const int lines_per_field = 262;
    const uint32_t total_samples = (uint32_t)((double)n_fields * lines_per_field * line_dur * fs) + 2048u;

    int16_t *iq = (int16_t *)malloc((size_t)total_samples * 2u * sizeof(int16_t));
    if (!iq) return NULL;

    /* Signal amplitude ~ 9000 (comfortable headroom in int16), noise sigma from SNR */
    const double sig_amp = 9000.0;
    const double noise_sigma = sig_amp / pow(10.0, (double)snr_db / 20.0) * 0.70710678;

    double phase = 0.0;
    uint32_t n = 0;

    for (int fld = 0; fld < n_fields; fld++) {
        for (int line = 0; line < lines_per_field; line++) {
            double t0 = ((double)(fld * lines_per_field + line)) * line_dur;
            double t1 = ((double)(fld * lines_per_field + line + 1)) * line_dur;
            uint32_t s0 = (uint32_t)(t0 * fs);
            uint32_t s1 = (uint32_t)(t1 * fs);
            if (s1 > total_samples) s1 = total_samples;

            int active_y = line - 20;

            for (uint32_t s = s0; s < s1; s++) {
                double t_abs = (double)s / (double)fs;
                double t_us  = (t_abs - t0) * 1e6;
                double cvbs  = 0.286; /* blanking = 0.286 (40 IRE above sync tip) */

                if (line < 3) {
                    /* Vertical sync broad pulses (27.3 us low, 4.5 us high, twice per line) */
                    double half = t_us < 31.778 ? t_us : (t_us - 31.778);
                    cvbs = (half < 27.1) ? 0.0 : 0.286;
                } else if (line < 6) {
                    /* Equalizing pulses */
                    double half = t_us < 31.778 ? t_us : (t_us - 31.778);
                    cvbs = (half < 2.3) ? 0.0 : 0.286;
                } else {
                    if (t_us < 4.7) {
                        cvbs = 0.0; /* H-sync tip */
                    } else if (t_us >= 5.3 && t_us < 7.8) {
                        /* NTSC color burst: 9 cycles at 180 deg (-cos) */
                        double ph_b = TWO_PI * fsc * (t_us * 1e-6);
                        cvbs = 0.286 - 0.143 * cos(ph_b);
                    } else if (t_us >= 9.6 && t_us < 62.0 && active_y >= 0 && active_y < 240) {
                        int px = (int)(((t_us - 9.6) / 52.4) * 640.0);
                        if (px < 0) px = 0;
                        if (px >= 640) px = 639;
                        uint32_t argb = ref_img[active_y * 640 + px];
                        double r = ((argb >> 16) & 0xff) / 255.0;
                        double g = ((argb >>  8) & 0xff) / 255.0;
                        double b = ((argb >>  0) & 0xff) / 255.0;
                        double Y =  0.299 * r + 0.587 * g + 0.114 * b;
                        double U = -0.14713 * r - 0.28886 * g + 0.436 * b;
                        double V =  0.615 * r - 0.51499 * g - 0.10001 * b;
                        double ph_c = TWO_PI * fsc * (t_us * 1e-6);
                        double chroma = U * cos(ph_c) - V * sin(ph_c);
                        cvbs = 0.286 + 0.714 * (Y + chroma);
                    }
                }

                /* Map composite [0.0 .. 1.0] -> FM deviation [-dev_hz .. +dev_hz] + LO offset */
                double inst_freq = (double)lo_off_hz + (cvbs - 0.5) * 2.0 * (double)dev_hz;
                phase += TWO_PI * inst_freq / (double)fs;
                if (phase > TWO_PI)  phase -= TWO_PI;
                if (phase < -TWO_PI) phase += TWO_PI;

                /* Optional multipath envelope fading (+/-35% @ 190 Hz) */
                double amp = sig_amp;
                if (fading) {
                    amp *= (1.0 + 0.35 * sin(TWO_PI * 190.0 * t_abs));
                }

                double si = amp * cos(phase) + noise_sigma * (double)rand_gauss();
                double sq = amp * sin(phase) + noise_sigma * (double)rand_gauss();
                if (si >  32767.0) si =  32767.0;
                if (si < -32768.0) si = -32768.0;
                if (sq >  32767.0) sq =  32767.0;
                if (sq < -32768.0) sq = -32768.0;
                iq[2u * s]     = (int16_t)si;
                iq[2u * s + 1] = (int16_t)sq;
                n = s + 1;
            }
        }
    }

    *out_count = n;
    return iq;
}

static double compute_luma_psnr(const uint32_t *ref, const uint32_t *got)
{
    double mse = 0.0;
    int cnt = 0;
    /* Evaluate inner crop [10..230] x [20..620] to exclude 1-2 px edge blanking */
    for (int y = 10; y < 230; y++) {
        for (int x = 20; x < 620; x++) {
            uint32_t a = ref[y * 640 + x];
            uint32_t b = got[y * 640 + x];
            double ya = 0.299 * ((a >> 16) & 0xff) + 0.587 * ((a >> 8) & 0xff) + 0.114 * (a & 0xff);
            double yb = 0.299 * ((b >> 16) & 0xff) + 0.587 * ((b >> 8) & 0xff) + 0.114 * (b & 0xff);
            double d = ya - yb;
            mse += d * d;
            cnt++;
        }
    }
    mse /= (double)cnt;
    if (mse < 1e-6) return 99.0;
    return 10.0 * log10((255.0 * 255.0) / mse);
}

static void save_quad_ppm(const char *path,
                          const uint32_t *p00, const uint32_t *p01,
                          const uint32_t *p10, const uint32_t *p11)
{
    const int W = 1280, H = 480;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    uint8_t row[1280 * 3];
    for (int y = 0; y < H; y++) {
        const uint32_t *left  = (y < 240) ? &p00[y * 640] : &p10[(y - 240) * 640];
        const uint32_t *right = (y < 240) ? &p01[y * 640] : &p11[(y - 240) * 640];
        for (int x = 0; x < 640; x++) {
            uint32_t c0 = left[x];
            uint32_t c1 = right[x];
            row[x * 3 + 0] = (c0 >> 16) & 0xff;
            row[x * 3 + 1] = (c0 >>  8) & 0xff;
            row[x * 3 + 2] = (c0 >>  0) & 0xff;
            row[(x + 640) * 3 + 0] = (c1 >> 16) & 0xff;
            row[(x + 640) * 3 + 1] = (c1 >>  8) & 0xff;
            row[(x + 640) * 3 + 2] = (c1 >>  0) & 0xff;
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
}

/* PAL 625/50 interlaced composite baseband as FM-S8 samples (no FM stage), modelled on the
 * G3 analog video captured over USB (docs/temas/V2_CVBS_DECODER_VALIDACION.md):
 *   - 312.5-line fields with broad/equalizing pulses; the V switch runs on across fields
 *   - subcarrier continuous in absolute time (283.7516 cycles per line)
 *   - burst and chroma at `hf` times nominal (HF loss of a real FM link)
 *   - every line start displaced by up to +/-`jit` samples (sync-edge jitter)
 * Levels in S8 units: sync tip -69, blanking -27 (sync 42), white = blanking + 98. */
static int8_t *synth_pal_bb_s8(const uint32_t *ref_img, int frames, double hf, double jit,
                               double noise, uint32_t *out_count)
{
    const double fs = 15360000.0, H = 1.0 / 15625.0, fsc = 4433618.75;
    const double SYNC = -69.0, BLANK = -27.0, SPAN = 98.0, BURST = 21.0;
    const uint32_t total = (uint32_t)((double)frames * 625.0 * H * fs);
    int8_t *out = (int8_t *)malloc(total);
    if (!out) return NULL;

    uint32_t g = 0;                       /* global line index */
    double t_line = 0.0;                  /* start of line g */
    double t_next = H + (2.0 * rand_uniform() - 1.0) * jit / fs;
    for (uint32_t n = 0; n < total; n++) {
        double t = (double)n / fs;
        while (t >= t_next) {
            g++;
            t_line = t_next;
            t_next = (double)(g + 1) * H + (2.0 * rand_uniform() - 1.0) * jit / fs;
        }
        int L = (int)(g % 625u);          /* 0-based line in frame; line number = L + 1 */
        double tus = (t - t_line) * 1e6;
        int hi = tus >= 32.0;
        double th = hi ? tus - 32.0 : tus;
        int h = 2 * L + hi;               /* half-line index in frame, 0..1249 */
        int broad = (h < 5) || (h >= 625 && h < 630);
        int eq = (h >= 5 && h < 10) || (h >= 620 && h < 625) || (h >= 630 && h < 635) || (h >= 1245);
        int s = (g & 1u) ? -1 : 1;        /* PAL V switch */
        double phc = TWO_PI * fsc * t;
        double v = BLANK;
        if (broad) {
            v = (th < 27.3) ? SYNC : BLANK;
        } else if (eq) {
            v = (th < 2.35) ? SYNC : BLANK;
        } else if (tus < 4.7) {
            v = SYNC;
        } else {
            int line = L + 1;
            int y = (line >= 23 && line <= 310) ? line - 23 : (line >= 336 && line <= 623) ? line - 336 : -1;
            int has_burst = (line >= 7 && line <= 310) || (line >= 320 && line <= 622);
            if (has_burst && tus >= 5.6 && tus < 7.85) {
                v = BLANK + hf * BURST * (-cos(phc) - s * sin(phc)) * 0.70710678;
            } else if (y >= 0 && tus >= 10.5 && tus < 62.5) {
                int px = (int)((tus - 10.5) / 52.0 * 640.0);
                if (px > 639) px = 639;
                uint32_t argb = ref_img[(y * 240 / 288) * 640 + px];
                double r = ((argb >> 16) & 0xff) / 255.0;
                double gg = ((argb >> 8) & 0xff) / 255.0;
                double b = (argb & 0xff) / 255.0;
                double Y = 0.299 * r + 0.587 * gg + 0.114 * b;
                double U = -0.14713 * r - 0.28886 * gg + 0.436 * b;
                double V = 0.615 * r - 0.51499 * gg - 0.10001 * b;
                v = BLANK + SPAN * (Y + hf * (U * cos(phc) - s * V * sin(phc)));
            }
        }
        v += noise * (double)rand_gauss();
        if (v > 127.0) v = 127.0;
        if (v < -127.0) v = -127.0;
        out[n] = (int8_t)(v < 0.0 ? v - 0.5 : v + 0.5);
    }
    *out_count = total;
    return out;
}

/* Mean RGB of colour bar `bar` (0..7) over field rows [y0, y1) */
static void pal_bar_rgb(const fm_cvbs_demod_t *d, int bar, int y0, int y1, double *r, double *g, double *b)
{
    double sr = 0, sg = 0, sb = 0;
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = bar * 80 + 24; x < bar * 80 + 56; x++) {
            uint32_t c = d->fb[y * 640 + x];
            sr += (c >> 16) & 0xff; sg += (c >> 8) & 0xff; sb += c & 0xff;
            n++;
        }
    }
    *r = sr / n; *g = sg / n; *b = sb / n;
}

/* PAL colour under real-signal conditions: decode the FM-S8 baseband as a continuous
 * stream and check on every field after acquisition that the red and blue bars keep
 * their hue, at the top of the field (first lines after the vertical) and in the body. */
static int test_pal_real_conditions(const uint32_t *ref_img, const char *name, double hf, double jit)
{
    uint32_t n = 0;
    int8_t *s8 = synth_pal_bb_s8(ref_img, 4, hf, jit, 1.0, &n);
    if (!s8) return 1;
    fm_cvbs_demod_t *d = (fm_cvbs_demod_t *)malloc(sizeof(*d));
    fm_cvbs_init(d, 15360000u, 1);
    fm_cvbs_enable_stream_mode(d);
    fm_cvbs_set_std(d, CVBS_STD_PAL);

    int fields = 0, checked = 0, bad_hue = 0, bad_top = 0, bad_lines = 0, bad_parity = 0;
    uint32_t prev_col = 0;
    double rr = 0, rg = 0, rb = 0, br = 0, bg = 0, bb = 0;
    for (uint32_t pos = 0; pos < n; pos += 15360u) {
        uint32_t m = n - pos < 15360u ? n - pos : 15360u;
        if (fm_cvbs_process_fm_s8(d, &s8[pos], m) > 0) {
            uint32_t col = d->color_lines - prev_col;
            prev_col = d->color_lines;
            if (++fields <= 2) continue;          /* acquisition */
            checked++;
            if (col < 270u) bad_lines++;
            if (d->pal_parity_score != 16 && d->pal_parity_score != -16) bad_parity++;
            for (int win = 0; win < 2; win++) {
                int y0 = win ? 30 : 2, y1 = win ? 150 : 14;
                double r, g, b, R, G, B;
                pal_bar_rgb(d, 5, y0, y1, &r, &g, &b);    /* red bar */
                pal_bar_rgb(d, 6, y0, y1, &R, &G, &B);    /* blue bar */
                int ok = (r > g + 60 && r > b + 60 && B > R + 60 && B > G + 60);
                if (!ok) { if (win) bad_hue++; else bad_top++; }
                if (win) { rr += r; rg += g; rb += b; br += R; bg += G; bb += B; }
            }
        }
    }
    int fail = (checked < 5) || bad_hue || bad_top || bad_lines || bad_parity;
    if (checked) { rr /= checked; rg /= checked; rb /= checked; br /= checked; bg /= checked; bb /= checked; }
    printf("TEST19 PAL real-signal %-22s fields=%d checked=%d red(%.0f,%.0f,%.0f) blue(%.0f,%.0f,%.0f) "
           "bad: hue=%d top=%d color_lines=%d parity=%d: %s\n",
           name, fields, checked, rr, rg, rb, br, bg, bb, bad_hue, bad_top, bad_lines, bad_parity,
           fail ? "FAIL" : "PASS");
    free(d);
    free(s8);
    return fail;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec * 1e-6;
}

int main(int argc, char **argv)
{
    const char *ppm_out = (argc > 1) ? argv[1] : NULL;

    static uint32_t ref_img[640 * 240];
    static uint32_t out_25db[640 * 240];
    static uint32_t out_10db[640 * 240];
    static uint32_t out_768m[640 * 240];
    make_ref_image(ref_img);

    int failures = 0;

    /* Test 1: 15.36 MSPS, 25 dB SNR, color ON, +180 kHz LO offset, +/-35% fading */
    {
        uint32_t nsamp = 0;
        int16_t *iq = synthesize_ntsc_fm_iq(ref_img, 15360000u, 3, 25.0f, 180000.0f, 4000000.0f, 1, &nsamp);
        fm_cvbs_demod_t d;
        fm_cvbs_init(&d, 15360000u, 1);

        double t0 = now_ms();
        int fields = fm_cvbs_process_i16(&d, iq, nsamp);
        double dt = now_ms() - t0;
        memcpy(out_25db, d.fb, sizeof(out_25db));
        double psnr = compute_luma_psnr(ref_img, out_25db);
        double ms_per_field = dt / 3.0;

        printf("TEST1 15.36M 25dB COLOR+FADE+180kHz: fields=%d hsync=%u vsync=%u color=%d psnr=%.2fdB time=%.2fms/field (%.1f fps)\n",
               fields, d.hsync_count, d.vsync_count, d.color_locked, psnr, ms_per_field, 1000.0 / ms_per_field);
        if (fields < 2 || d.hsync_count < 600 || d.vsync_count < 2 || !d.color_locked || psnr < 22.0) {
            fprintf(stderr, "FAIL TEST1\n");
            failures++;
        }
        free(iq);
    }

    /* Test 2: 15.36 MSPS, 10 dB SNR (snowy long-range FPV) */
    {
        uint32_t nsamp = 0;
        int16_t *iq = synthesize_ntsc_fm_iq(ref_img, 15360000u, 3, 10.0f, -120000.0f, 4000000.0f, 1, &nsamp);
        fm_cvbs_demod_t d;
        fm_cvbs_init(&d, 15360000u, 1);

        int fields = fm_cvbs_process_i16(&d, iq, nsamp);
        memcpy(out_10db, d.fb, sizeof(out_10db));
        double psnr = compute_luma_psnr(ref_img, out_10db);

        printf("TEST2 15.36M 10dB SNOWY FPV:         fields=%d hsync=%u vsync=%u color=%d psnr=%.2fdB\n",
               fields, d.hsync_count, d.vsync_count, d.color_locked, psnr);
        if (fields < 2 || d.hsync_count < 550 || psnr < 14.0) {
            fprintf(stderr, "FAIL TEST2\n");
            failures++;
        }
        free(iq);
    }

    /* Test 3: 7.68 MSPS (bw_code=3, 30.72 MB/s raw 1-ant), 22 dB SNR, luma */
    {
        uint32_t nsamp = 0;
        int16_t *iq = synthesize_ntsc_fm_iq(ref_img, 7680000u, 3, 22.0f, 90000.0f, 2500000.0f, 1, &nsamp);
        fm_cvbs_demod_t d;
        fm_cvbs_init(&d, 7680000u, 0);

        double t0 = now_ms();
        int fields = fm_cvbs_process_i16(&d, iq, nsamp);
        double dt = now_ms() - t0;
        memcpy(out_768m, d.fb, sizeof(out_768m));
        double psnr = compute_luma_psnr(ref_img, out_768m);
        double ms_per_field = dt / 3.0;

        printf("TEST3  7.68M 22dB BW3 LUMA:          fields=%d hsync=%u vsync=%u psnr=%.2fdB time=%.2fms/field (%.1f fps)\n",
               fields, d.hsync_count, d.vsync_count, psnr, ms_per_field, 1000.0 / ms_per_field);
        if (fields < 2 || d.hsync_count < 600 || psnr < 20.0) {
            fprintf(stderr, "FAIL TEST3\n");
            failures++;
        }
        free(iq);
    }

    if (ppm_out) {
        save_quad_ppm(ppm_out, ref_img, out_25db, out_10db, out_768m);
        printf("Wrote 4-panel visual verification PPM: %s\n", ppm_out);
    }

    /* TEST18: video-standard knob (cvbs_std_from_name / cvbs_std_name / fm_cvbs_set_std) */
    {
        int tf = 0;
        /* parser: case-insensitive, unknown/NULL -> AUTO */
        if (cvbs_std_from_name("ntsc") != CVBS_STD_NTSC) tf++;
        if (cvbs_std_from_name("NTSC") != CVBS_STD_NTSC) tf++;
        if (cvbs_std_from_name("pal")  != CVBS_STD_PAL)  tf++;
        if (cvbs_std_from_name("PaL")  != CVBS_STD_PAL)  tf++;
        if (cvbs_std_from_name("auto") != CVBS_STD_AUTO) tf++;
        if (cvbs_std_from_name("xyz")  != CVBS_STD_AUTO) tf++;
        if (cvbs_std_from_name("")     != CVBS_STD_AUTO) tf++;
        if (cvbs_std_from_name(NULL)   != CVBS_STD_AUTO) tf++;
        if (cvbs_std_from_name("ntscx")!= CVBS_STD_AUTO) tf++;  /* must be exact, not prefix */
        /* names */
        if (strcmp(cvbs_std_name(CVBS_STD_NTSC), "ntsc") != 0) tf++;
        if (strcmp(cvbs_std_name(CVBS_STD_PAL),  "pal")  != 0) tf++;
        if (strcmp(cvbs_std_name(CVBS_STD_AUTO), "auto") != 0) tf++;
        /* fm_cvbs_set_std actually applies the forced standard's timing */
        fm_cvbs_demod_t ds;
        fm_cvbs_init(&ds, 15360000u, 1);
        float auto_nls = ds.nom_line_samples;
        fm_cvbs_set_std(&ds, CVBS_STD_PAL);
        if (ds.force_std != CVBS_STD_PAL)   tf++;
        if (ds.detected_std != CVBS_STD_PAL) tf++;   /* forced PAL really decodes as PAL */
        if (ds.out_h != 288)                tf++;
        if (!(ds.nom_line_samples > auto_nls)) tf++; /* PAL line is longer than NTSC */
        fm_cvbs_set_std(&ds, CVBS_STD_NTSC);
        if (ds.detected_std != CVBS_STD_NTSC || ds.out_h != 240) tf++;
        fm_cvbs_set_std(&ds, CVBS_STD_AUTO);
        if (ds.force_std != CVBS_STD_AUTO)  tf++;     /* AUTO re-enables detection */
        printf("TEST18 std knob (parse/name/force): %s\n", tf == 0 ? "PASS" : "FAIL");
        if (tf) { fprintf(stderr, "FAIL TEST18 (%d sub-checks)\n", tf); failures++; }
    }

    /* TEST19: PAL colour with the three conditions of real captured video that the
     * FM test source lacks: interlaced 312.5-line fields, sync-edge jitter, low burst */
    {
        int tf = 0;
        tf += test_pal_real_conditions(ref_img, "nominal burst, jitter", 1.0, 1.0);
        tf += test_pal_real_conditions(ref_img, "burst -4.4 dB, jitter", 0.6, 1.0);
        tf += test_pal_real_conditions(ref_img, "burst -6 dB, no jitter", 0.5, 0.0);
        if (tf) { fprintf(stderr, "FAIL TEST19 (%d cases)\n", tf); failures++; }
    }

    if (failures == 0) {
        printf("fm_cvbs_demod host test: ALL PASS\n");
        return 0;
    }
    return 1;
}
