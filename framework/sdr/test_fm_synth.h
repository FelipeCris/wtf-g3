/*
 * test_fm_synth.h — Synthetic analog VTX source for host tests (NTSC / PAL composite,
 * FM-modulated at 15.36 MS/s, packed as the 8-byte RXDFE DMA instants: word0 = I/Q of
 * the antenna, word1 = low-level noise). Shared by test_fm_s8.c and test_s2_ap_hook_fm.c.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef WTFG3_TEST_FM_SYNTH_H
#define WTFG3_TEST_FM_SYNTH_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#define FS 15360000.0
#define TWO_PI 6.28318530717958647692
static uint32_t g_rng = 0x2468ace1u;
static double urand(void)
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (double)(g_rng & 0x00ffffffu) / 16777216.0;
}
static double grand(void)
{
    double u1 = urand(), u2 = urand();
    if (u1 < 1e-9) u1 = 1e-9;
    return sqrt(-2.0 * log(u1)) * cos(TWO_PI * u2);
}


static uint32_t pack_iq(double i, double q)
{
    long li = lround(i), lq = lround(q);
    if (li > 32767) li = 32767;
    if (li < -32768) li = -32768;
    if (lq > 32767) lq = 32767;
    if (lq < -32768) lq = -32768;
    return (uint32_t)(uint16_t)(int16_t)li | ((uint32_t)(uint16_t)(int16_t)lq << 16);
}

/* ------------------------------------------------------------------ E */
static void make_ref(uint32_t *img)
{
    static const uint32_t bars[8] = { 0xffebebeb, 0xffebeb10, 0xff10ebeb, 0xff10eb10,
                                      0xffeb10eb, 0xffeb1010, 0xff1010eb, 0xff101010 };
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 640; x++) {
            uint32_t c;
            if (y < 150) c = bars[(x * 8) / 640];
            else if (y < 195) { int g = (x * 255) / 639; c = 0xff000000u | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g; }
            else c = (((x / 16) ^ (y / 8)) & 1) ? 0xffd0d0d0u : 0xff202020u;
            img[y * 640 + x] = c;
        }
}

typedef struct {
    int pal;
    double line_hz, fsc, act_start_us, act_dur_us;
    int lines, first_active, active_h;
} vstd_t;

/* FM-modulated composite (one field after another) as 8-byte DMA instants. */
static uint32_t *synth_words(const uint32_t *ref, const vstd_t *v, int fields, double snr_db,
                             double lo_off, double dev, double amp, double dci, double dcq,
                             uint32_t *out_n)
{
    double line_dur = 1.0 / v->line_hz;
    uint32_t total = (uint32_t)((double)fields * v->lines * line_dur * FS) + 16;
    uint32_t *w = (uint32_t *)calloc((size_t)total * 2, sizeof(uint32_t));
    double nsig = amp / pow(10.0, snr_db / 20.0) * 0.70710678;
    double ph = 0.0;
    uint32_t n = 0;
    for (int f = 0; f < fields; f++) {
        for (int line = 0; line < v->lines; line++) {
            int gl = f * v->lines + line;
            uint32_t s0 = (uint32_t)(gl * line_dur * FS), s1 = (uint32_t)((gl + 1) * line_dur * FS);
            if (s1 > total) s1 = total;
            int ay = line - v->first_active;
            int vsign = (gl & 1) ? -1 : 1;          /* PAL V switch */
            for (uint32_t s = s0; s < s1; s++) {
                double tus = ((double)s / FS - gl * line_dur) * 1e6;
                double half_us = 0.5e6 * line_dur;
                double cv = 0.286;
                double phc = TWO_PI * v->fsc * ((double)s / FS);
                if (line < 3) {
                    double h = tus < half_us ? tus : tus - half_us;
                    cv = (h < half_us - 4.7) ? 0.0 : 0.286;
                } else if (line < 6) {
                    double h = tus < half_us ? tus : tus - half_us;
                    cv = (h < 2.35) ? 0.0 : 0.286;
                } else if (tus < 4.7) {
                    cv = 0.0;
                } else if (tus >= 5.4 && tus < 7.8) {
                    if (!v->pal) cv = 0.286 - 0.143 * cos(phc);
                    else cv = 0.286 + 0.143 * (-cos(phc) - vsign * sin(phc)) * 0.70710678;
                } else if (tus >= v->act_start_us && tus < v->act_start_us + v->act_dur_us &&
                           ay >= 0 && ay < v->active_h) {
                    int px = (int)((tus - v->act_start_us) / v->act_dur_us * 640.0);
                    if (px > 639) px = 639;
                    int ry = ay * 240 / v->active_h;
                    uint32_t c = ref[ry * 640 + px];
                    double r = ((c >> 16) & 0xff) / 255.0, g = ((c >> 8) & 0xff) / 255.0, b = (c & 0xff) / 255.0;
                    double Y = 0.299 * r + 0.587 * g + 0.114 * b;
                    double U = -0.14713 * r - 0.28886 * g + 0.436 * b;
                    double V = 0.615 * r - 0.51499 * g - 0.10001 * b;
                    double ch = v->pal ? (U * cos(phc) - vsign * V * sin(phc)) : (U * cos(phc) - V * sin(phc));
                    cv = 0.286 + 0.714 * (Y + ch);
                }
                double fi = lo_off + (cv - 0.5) * 2.0 * dev;
                ph += TWO_PI * fi / FS;
                if (ph > M_PI) ph -= TWO_PI;
                if (ph < -M_PI) ph += TWO_PI;
                w[2 * s] = pack_iq(amp * cos(ph) + dci + nsig * grand(), amp * sin(ph) + dcq + nsig * grand());
                w[2 * s + 1] = pack_iq(4 * grand(), 4 * grand());
                n = s + 1;
            }
        }
    }
    *out_n = n;
    return w;
}


#endif /* WTFG3_TEST_FM_SYNTH_H */
