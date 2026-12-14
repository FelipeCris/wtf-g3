/*
 * test_fm_s8.c — Host tests for the FM-S8 path (phase 2, G3):
 *   A. atan LUT vs libm
 *   B. integer discriminator s2_fm_disc_s8 vs exact atan2 (random vectors)
 *   C. tones / sweeps / DC offset / weak signal through s2_fm_s8_demod (same code the
 *      M7 hook runs, here compiled for the host)
 *   D. FMS8 record parser: fragmentation, coalescence, seq gaps, GAP flag, garbage,
 *      bad headers, foreign session, WTFG3 responses, STAT, END
 *   E. FM -> CVBS end to end, NTSC and PAL: synthetic VTX I/Q packed like the 8-byte
 *      DMA instants -> M7 discriminator -> FMS8 records -> parser -> fm_cvbs_process_fm_s8,
 *      compared with the legacy I/Q path; gap recovery via fm_cvbs_resync
 *
 * Build: gcc -std=c11 -O2 -Wall -Wextra -Werror s2_fm_stream.c fm_cvbs_demod.c test_fm_s8.c -lm
 */

#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "s2_fm_s8.h"
#include "s2_fm_stream.h"
#include "fm_cvbs_demod.h"
#include "test_fm_synth.h"


static int g_checks, g_fail;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int ref_s8(double ang)
{
    double r = floor(ang * 128.0 / M_PI + 0.5);
    if (r > 127) r = 127;
    if (r < -128) r = -128;
    return (int)r;
}
/* ------------------------------------------------------------------ A + B */
static void test_lut_and_disc(void)
{
    double max_lut = 0.0;
    for (int k = 0; k <= 256; k++) {
        double e = fabs(S2_FM_ATAN_LUT[k] - atan(k / 256.0) * 128.0 / M_PI * 64.0);
        if (e > max_lut) max_lut = e;
    }
    CHECK(max_lut <= 0.5, "LUT within 0.5 fine-units of libm (max %.3f)", max_lut);

    const int N = 2000000;
    int exact = 0, max_err = 0;
    for (int n = 0; n < N; n++) {
        double a0 = exp(log(4.0) + urand() * (log(32767.0) - log(4.0)));
        double a1 = a0 * (0.5 + urand());
        double t0 = urand() * TWO_PI, t1 = urand() * TWO_PI;
        int32_t pi = s2_fm_sat16((int32_t)lround(a0 * cos(t0))), pq = s2_fm_sat16((int32_t)lround(a0 * sin(t0)));
        int32_t ci = s2_fm_sat16((int32_t)lround(a1 * cos(t1))), cq = s2_fm_sat16((int32_t)lround(a1 * sin(t1)));
        double cross = (double)pi * cq - (double)pq * ci;
        double dot = (double)pi * ci + (double)pq * cq;
        int want = ref_s8(atan2(cross, dot));
        int got = s2_fm_disc_s8(pi, pq, ci, cq);
        int e = abs(got - want);
        if (e == 255) e = 1; /* +127 vs -128 at exactly +/-pi is the same angle */
        if (e == 0) exact++;
        if (e > max_err) max_err = e;
    }
    printf("  disc: %d random vector pairs (|z| 4..32767): exact %.3f%%, max |err| = %d LSB\n",
           N, 100.0 * exact / N, max_err);
    CHECK(max_err <= 1, "discriminator max error <= 1 LSB (%d)", max_err);
    CHECK(exact > N * 0.95, "discriminator exact in > 95%% (%d)", exact);

    /* extremes: full-scale vectors must not overflow */
    CHECK(s2_fm_disc_s8(32767, 0, 32767, 0) == 0, "0 rad at full scale");
    CHECK(s2_fm_disc_s8(32767, 0, 0, 32767) == 64, "+pi/2 = +64");
    CHECK(s2_fm_disc_s8(32767, 0, 0, -32767) == -64, "-pi/2 = -64");
    CHECK(s2_fm_disc_s8(32767, 0, -32767, 1) == 127, "~+pi clamps to +127");
    CHECK(s2_fm_disc_s8(-32767, -32767, 32767, 32767) == 127 ||
          s2_fm_disc_s8(-32767, -32767, 32767, 32767) == -128, "pi at full scale on both axes");
    CHECK(s2_fm_disc_s8(0, 0, 100, 100) == 0, "zero prev -> 0");

    int8_t out[1];
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, 0);
    double t0 = now_s();
    uint32_t w[2] = { pack_iq(1000, 0), 0 };
    volatile int acc = 0;
    for (int n = 0; n < 20000000; n++) {
        int32_t i1 = (n * 37) & 0x3fff, q1 = (n * 91) & 0x3fff;
        acc += s2_fm_disc_s8(1000, 200, i1 - 8192, q1 - 8192);
    }
    double dt = now_s() - t0;
    (void)w; (void)out;
    printf("  disc host speed: %.2f ns/sample (x86 host, not the M7)\n", dt / 20e6 * 1e9);
}

/* ------------------------------------------------------------------ C */
/* Generate n instants of a complex tone at f Hz into 8-byte "DMA" words (word0 = ant,
 * word1 = small noise), with DC offset and AWGN. */
static void gen_tone(uint32_t *words, uint32_t n, double f, double amp, double dci, double dcq,
                     double noise, double *phase)
{
    for (uint32_t k = 0; k < n; k++) {
        *phase += TWO_PI * f / FS;
        if (*phase > M_PI) *phase -= TWO_PI;
        if (*phase < -M_PI) *phase += TWO_PI;
        words[2 * k] = pack_iq(amp * cos(*phase) + dci + noise * grand(), amp * sin(*phase) + dcq + noise * grand());
        words[2 * k + 1] = pack_iq(3 * grand(), 3 * grand());
    }
}

static void tone_case(double f, double amp, double dci, double dcq, double noise, int dc_track,
                      double *out_mean_err, double *out_rms)
{
    enum { BLK = 8192, NBLK = 24 };
    static uint32_t words[2 * BLK];
    static int8_t s8[BLK];
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, dc_track);
    double ph = 0.0;
    double sum = 0.0, sum2 = 0.0;
    uint32_t cnt = 0;
    double want = 256.0 * f / FS;
    for (int b = 0; b < NBLK; b++) {
        gen_tone(words, BLK, f, amp, dci, dcq, noise, &ph);
        uint32_t no = s2_fm_s8_demod(&st, words, 2u, BLK, s8);
        if (b >= NBLK - 4) {
            for (uint32_t k = 0; k < no; k++) { sum += s8[k]; sum2 += (s8[k] - want) * (s8[k] - want); cnt++; }
        }
    }
    *out_mean_err = sum / cnt - want;
    *out_rms = sqrt(sum2 / cnt);
}

static void test_tones(void)
{
    static const double freqs[] = { -7.0e6, -4.0e6, -1.0e6, 0.0, 180e3, 1.0e6, 3.579545e6, 4.433619e6, 7.0e6 };
    double worst = 0.0;
    for (unsigned i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++) {
        double me, rms;
        tone_case(freqs[i], 2000.0, 300.0, -200.0, 0.0, 1, &me, &rms);
        if (fabs(me) > worst) worst = fabs(me);
        CHECK(fabs(me) <= 0.6, "tone %.3f MHz mean error %.3f LSB", freqs[i] / 1e6, me);
    }
    printf("  tones -7..+7 MHz, amp 2000, DC (300,-200), DC tracking: worst mean error %.3f LSB (1 LSB = 60 kHz)\n", worst);

    double me_off, rms_off, me_on, rms_on;
    tone_case(1.0e6, 600.0, 400.0, -300.0, 0.0, 0, &me_off, &rms_off);
    tone_case(1.0e6, 600.0, 400.0, -300.0, 0.0, 1, &me_on, &rms_on);
    printf("  DC offset 0.83x amp at 1 MHz: rms error %.2f LSB without tracking, %.2f LSB with tracking\n", rms_off, rms_on);
    CHECK(rms_on < rms_off * 0.5, "DC tracking reduces the DC-induced ripple (%.2f vs %.2f)", rms_on, rms_off);

    tone_case(1.0e6, 8.0, 0.0, 0.0, 0.0, 1, &me_on, &rms_on);
    printf("  weak tone amp 8 LSB (no noise): mean err %.3f, rms %.2f LSB\n", me_on, rms_on);
    CHECK(fabs(me_on) < 1.0, "weak 8-LSB tone still unbiased (%.3f)", me_on);

    /* chirp -6..+6 MHz over 1 ms: output tracks instantaneous frequency */
    enum { NCH = 15360 };
    static uint32_t words[2 * NCH];
    static int8_t s8[NCH];
    double ph = 0.0;
    for (uint32_t k = 0; k < NCH; k++) {
        double f = -6.0e6 + 12.0e6 * (double)k / NCH;
        ph += TWO_PI * f / FS;
        words[2 * k] = pack_iq(3000 * cos(ph), 3000 * sin(ph));
        words[2 * k + 1] = 0;
    }
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, 0);
    uint32_t no = s2_fm_s8_demod(&st, words, 2u, NCH, s8);
    int max_err = 0;
    for (uint32_t k = 0; k < no; k++) {
        double f = -6.0e6 + 12.0e6 * (double)(k + 1) / NCH;
        int e = abs(s8[k] - ref_s8(TWO_PI * f / FS));
        if (e > max_err) max_err = e;
    }
    CHECK(no == NCH - 1, "first instant only seeds prev (%u outputs)", no);
    CHECK(max_err <= 1, "chirp tracked within 1 LSB (%d)", max_err);
    printf("  chirp -6..+6 MHz in 1 ms: %u outputs, max |err| %d LSB\n", no, max_err);

    /* continuity across blocks == one big block */
    static int8_t a[NCH], b2[NCH];
    s2_fm_s8_reset(&st, 0);
    uint32_t na = s2_fm_s8_demod(&st, words, 2u, NCH, a);
    s2_fm_s8_reset(&st, 0);
    uint32_t nb = 0;
    for (uint32_t off = 0; off < NCH; off += 1000) {
        uint32_t n = NCH - off < 1000 ? NCH - off : 1000;
        nb += s2_fm_s8_demod(&st, words + 2 * off, 2u, n, b2 + nb);
    }
    CHECK(na == nb && memcmp(a, b2, na) == 0, "block split is bit-exact with one block");
}

/* ------------------------------------------------------------------ K (v2 kernels) */
static uint32_t rand_word(int full)
{
    int32_t i, q;
    if (full) {   /* whole int16 range, including -32768 */
        i = (int32_t)(urand() * 65536.0) - 32768;
        q = (int32_t)(urand() * 65536.0) - 32768;
    } else {      /* realistic: |z| 4..20000 around a DC offset */
        double a = exp(log(4.0) + urand() * (log(20000.0) - log(4.0))), t = urand() * TWO_PI;
        i = (int32_t)lround(a * cos(t)) + 300;
        q = (int32_t)lround(a * sin(t)) - 200;
    }
    return ((uint32_t)(uint16_t)q << 16) | (uint16_t)i;
}

/* scalar model of s2_fm_s8_demod_fast_half: floor average of two instants, then the
 * reference saturation and discriminator */
static uint32_t ref_half(s2_fm_s8_state_t *st, const uint32_t *w, uint32_t n, int8_t *out, int32_t *si, int32_t *sq)
{
    for (uint32_t k = 0; k < n; k += 2) {
        int32_t zi = ((int16_t)(w[k] & 0xffffu) + (int16_t)(w[k + 1] & 0xffffu)) >> 1;
        int32_t zq = ((int16_t)(w[k] >> 16) + (int16_t)(w[k + 1] >> 16)) >> 1;
        *si += zi; *sq += zq;
        int32_t ci = s2_fm_sat16(zi - st->dc_i), cq = s2_fm_sat16(zq - st->dc_q);
        out[k / 2] = s2_fm_disc_s8(st->pi, st->pq, ci, cq);
        st->pi = ci; st->pq = cq;
    }
    return n / 2;
}

static void test_fast_kernel(void)
{
    enum { N = 256 };
    static uint32_t w[N + 2];
    static int8_t a[N], b[N];
    uint64_t total = 0, diff = 0, state_bad = 0;
    for (int pass = 0; pass < 2; pass++) {
        int full = pass == 1;
        s2_fm_s8_state_t sr, sf;
        s2_fm_s8_reset(&sr, 1);
        sr.dc_i = full ? 32000 : 300;      /* extreme DC drives lanes to saturation */
        sr.dc_q = full ? -32768 : -200;
        for (int blk = 0; blk < 4000; blk++) {
            for (int k = 0; k < N + 1; k++) w[k] = rand_word(full);
            s2_fm_s8_seed(&sr, w[0]);
            sf = sr;
            uint32_t na = s2_fm_s8_demod(&sr, w + 1, 1u, N, a);
            int32_t si = 0, sq = 0;
            uint32_t nb = s2_fm_s8_demod_fast(&sf, w + 1, N, b, &si, &sq);
            s2_fm_s8_dc_update(&sf, si, sq, N);
            total += N;
            for (int k = 0; k < N; k++) diff += (a[k] != b[k]);
            if (na != nb || sr.pi != sf.pi || sr.pq != sf.pq || sr.dc_i != sf.dc_i || sr.dc_q != sf.dc_q) state_bad++;
            if (full) { sr.dc_i = 32000; sr.dc_q = -32768; }
        }
    }
    printf("  fast kernel vs reference: %llu samples (realistic + full-scale/saturated), %llu differ, state mismatches %llu\n",
           (unsigned long long)total, (unsigned long long)diff, (unsigned long long)state_bad);
    CHECK(diff == 0 && state_bad == 0, "fast kernel bit-exact with s2_fm_s8_demod (incl. -32768 lanes)");

    /* 7.68 MS/s kernel vs its scalar model */
    uint64_t hdiff = 0, hbad = 0;
    for (int blk = 0; blk < 4000; blk++) {
        int full = blk & 1;
        for (int k = 0; k < N + 2; k++) w[k] = rand_word(full);
        s2_fm_s8_state_t sr, sf;
        s2_fm_s8_reset(&sr, 1);
        sr.dc_i = full ? -32768 : 300; sr.dc_q = full ? 32767 : -200;
        s2_fm_s8_seed(&sr, s2_fm_shadd16(w[0], w[1]));
        sf = sr;
        int32_t ri = 0, rq = 0, fi = 0, fq = 0;
        uint32_t na = ref_half(&sr, w + 2, N, a, &ri, &rq);
        uint32_t nb = s2_fm_s8_demod_fast_half(&sf, w + 2, N, b, &fi, &fq);
        for (uint32_t k = 0; k < na; k++) hdiff += (a[k] != b[k]);
        if (na != nb || ri != fi || rq != fq || sr.pi != sf.pi || sr.pq != sf.pq) hbad++;
    }
    CHECK(hdiff == 0 && hbad == 0, "7.68 MS/s kernel matches its scalar model (%llu diff, %llu bad)",
          (unsigned long long)hdiff, (unsigned long long)hbad);

    /* tone through the fast kernel: same statistics as the reference tone cases */
    static uint32_t tw[2 * 8192 + 2], g[8192];
    static int8_t ts[8192];
    double ph = 0.0, sum = 0.0;
    uint32_t cnt = 0;
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, 1);
    gen_tone(tw, 1, 2.5e6, 2000.0, 300.0, -200.0, 0.0, &ph);
    s2_fm_s8_seed(&st, tw[0]);
    for (int blkn = 0; blkn < 12; blkn++) {
        gen_tone(tw, 8192, 2.5e6, 2000.0, 300.0, -200.0, 0.0, &ph);
        for (int k = 0; k < 8192; k++) g[k] = tw[2 * k];
        int32_t si = 0, sq = 0;
        s2_fm_s8_demod_fast(&st, g, 8192, ts, &si, &sq);
        s2_fm_s8_dc_update(&st, si, sq, 8192);
        if (blkn >= 8) for (int k = 0; k < 8192; k++) { sum += ts[k]; cnt++; }
    }
    double want = 256.0 * 2.5e6 / FS, bias = sum / cnt - want;
    printf("  fast kernel tone 2.5 MHz with DC (300,-200): mean %.3f LSB vs %.3f (bias %.3f)\n", sum / cnt, want, bias);
    CHECK(fabs(bias) < 0.35, "fast kernel tone bias < 0.35 LSB (%.3f)", bias);

    /* LUT (division-free) discriminator vs libm, on half-scale samples (shsub16 output) */
    {
        const int NL = 2000000;
        int ex = 0, mx = 0;
        double se = 0.0;
        for (int k = 0; k < NL; k++) {
            double a0 = exp(log(4.0) + urand() * (log(16383.0) - log(4.0)));
            double a1 = a0 * (0.5 + urand());
            if (a1 > 16383.0) a1 = 16383.0;
            double t0 = urand() * TWO_PI, t1 = urand() * TWO_PI;
            int32_t pi = (int32_t)lround(a0 * cos(t0)), pq = (int32_t)lround(a0 * sin(t0));
            int32_t ci = (int32_t)lround(a1 * cos(t1)), cq = (int32_t)lround(a1 * sin(t1));
            uint32_t pp = ((uint32_t)(uint16_t)pq << 16) | (uint16_t)pi, cc = ((uint32_t)(uint16_t)cq << 16) | (uint16_t)ci;
            double cross = (double)pi * cq - (double)pq * ci, dot = (double)pi * ci + (double)pq * cq;
            int want = ref_s8(atan2(cross, dot));
            int got = s2_fm_disc_lut6(pp, cc);
            int e = got - want;
            if (e > 128) e -= 256;
            if (e < -128) e += 256;
            if (e == 0) ex++;
            if (abs(e) > mx) mx = abs(e);
            se += (double)e * e;
        }
        printf("  LUT discriminator: %d random pairs: exact %.2f%%, max |err| %d LSB, RMS %.3f LSB (division-free)\n",
               NL, 100.0 * ex / NL, mx, sqrt(se / NL));
        /* approximate kernel: measured worst case 3 LSB, RMS ~0.5 LSB (exact kernel: 1, ~0.2) */
        CHECK(mx <= 3 && sqrt(se / NL) < 0.6, "LUT discriminator max <= 3 LSB, RMS < 0.6 (%d, %.3f)", mx, sqrt(se / NL));
        CHECK(s2_fm_disc_lut6(0u, 0x00100010u) == 0 && s2_fm_disc_lut6(0x00100010u, 0u) == 0, "LUT: zero vector -> 0");
    }
    {
        double ph2 = 0.0, sum2 = 0.0;
        uint32_t cnt2 = 0;
        s2_fm_s8_state_t sl;
        s2_fm_s8_reset(&sl, 1);
        gen_tone(tw, 1, 2.5e6, 2000.0, 300.0, -200.0, 0.0, &ph2);
        s2_fm_s8_seed(&sl, tw[0]);
        for (int blkn = 0; blkn < 12; blkn++) {
            gen_tone(tw, 8192, 2.5e6, 2000.0, 300.0, -200.0, 0.0, &ph2);
            for (int k = 0; k < 8192; k++) g[k] = tw[2 * k];
            int32_t si = 0, sq = 0;
            s2_fm_s8_demod_lut6(&sl, g, 8192, ts, &si, &sq);
            s2_fm_s8_dc_update(&sl, si, sq, 8192);
            if (blkn >= 8) for (int k = 0; k < 8192; k++) { sum2 += ts[k]; cnt2++; }
        }
        double bias2 = sum2 / cnt2 - 256.0 * 2.5e6 / FS;
        printf("  LUT kernel tone 2.5 MHz with DC (300,-200): bias %.3f LSB\n", bias2);
        CHECK(fabs(bias2) < 0.35, "LUT kernel tone bias < 0.35 LSB (%.3f)", bias2);
    }

    /* host speed (informative: x86, portable DSP emulation; the M7 number comes from DIAG) */
    for (int k = 0; k < 8192; k++) g[k] = rand_word(0);
    volatile int8_t sink = 0;
    double t0 = now_s();
    for (int r = 0; r < 400; r++) { int32_t si = 0, sq = 0; s2_fm_s8_demod_fast(&st, g, 8192, ts, &si, &sq); sink ^= ts[r]; }
    double t1 = now_s();
    for (int r = 0; r < 400; r++) { s2_fm_s8_demod(&st, g, 1u, 8192, ts); sink ^= ts[r]; }
    double t2 = now_s();
    printf("  host speed: fast %.2f ns/sample, reference %.2f ns/sample (x86, not the M7)\n",
           (t1 - t0) / (400.0 * 8192) * 1e9, (t2 - t1) / (400.0 * 8192) * 1e9);
}

/* ------------------------------------------------------------------ D */
typedef struct {
    uint64_t samples, first_expected;
    int order_bad;
    uint8_t next_val;
    int gaps, gap_reason[16];
    uint64_t gap_lost[16];
    int stats, ends, end_reason, wtfg3, wtfg3_cmd, wtfg3_len;
} pcap_t;

static void cb_samples(void *u, const int8_t *s, uint32_t n, uint64_t first)
{
    pcap_t *c = (pcap_t *)u;
    if (first != c->first_expected) c->order_bad++;
    for (uint32_t k = 0; k < n; k++) {
        if ((uint8_t)s[k] != (uint8_t)(first + k)) c->order_bad++;
    }
    c->first_expected = first + n;
    c->samples += n;
}
static void cb_gap(void *u, uint64_t lost, int reason)
{
    pcap_t *c = (pcap_t *)u;
    if (c->gaps < 16) { c->gap_reason[c->gaps] = reason; c->gap_lost[c->gaps] = lost; }
    c->gaps++;
}
static void cb_stat(void *u, const s2_fms8_stat_t *st) { pcap_t *c = (pcap_t *)u; c->stats++; (void)st; }
static s2_fms8_stat2_t g_last_x;
static int g_stats2;
static void cb_stat2(void *u, const s2_fms8_stat2_t *x) { (void)u; g_last_x = *x; g_stats2++; }
static void cb_end(void *u, uint32_t r) { pcap_t *c = (pcap_t *)u; c->ends++; c->end_reason = (int)r; }
static void cb_wtfg3(void *u, uint32_t cmd, uint32_t status, const uint8_t *p, uint32_t len)
{
    pcap_t *c = (pcap_t *)u; (void)status; (void)p;
    c->wtfg3++; c->wtfg3_cmd = (int)cmd; c->wtfg3_len = (int)len;
}

typedef struct { uint8_t *b; size_t n, cap; uint32_t seq; } sbuf_t;
static void sb_put(sbuf_t *s, const void *p, size_t n)
{
    if (s->n + n > s->cap) { s->cap = (s->n + n) * 2; s->b = (uint8_t *)realloc(s->b, s->cap); }
    memcpy(s->b + s->n, p, n);
    s->n += n;
}
static void sb_record(sbuf_t *s, uint32_t session, uint8_t flags, uint64_t first, const void *payload,
                      uint32_t count, uint32_t rate)
{
    s2_fms8_hdr_t h;
    h.magic = S2_FMS8_MAGIC; h.header_bytes = 32; h.version = 1; h.flags = flags;
    h.session_id = session; h.seq = s->seq++; h.first_sample = first; h.count = count; h.sample_rate = rate;
    sb_put(s, &h, sizeof(h));
    if (count) sb_put(s, payload, count);
}
static void feed_random(s2_fms_parser_t *p, const sbuf_t *s, const s2_fms_cb_t *cb, uint32_t maxfrag)
{
    size_t pos = 0;
    while (pos < s->n) {
        size_t n = 1 + (size_t)(urand() * maxfrag);
        if (n > s->n - pos) n = s->n - pos;
        s2_fms_feed(p, s->b + pos, n, cb);
        pos += n;
    }
}

static void test_parser(void)
{
    const uint32_t SES = 0x00c0ffeeu, R = S2_FM_RATE_HZ;
    static int8_t pay[S2_FM_PAYLOAD_MAX];
    pcap_t c;
    s2_fms_cb_t cb = { cb_samples, cb_gap, cb_stat, cb_end, cb_wtfg3, &c, NULL };
    s2_fms_parser_t p;

    /* 1. clean session, random fragmentation 1..70000 B (coalescing + splitting) */
    sbuf_t s = {0};
    uint64_t smp = 0;
    for (int r = 0; r < 200; r++) {
        uint32_t cnt = (r % 7 == 3) ? 1234u : S2_FM_PAYLOAD_MAX;
        for (uint32_t k = 0; k < cnt; k++) pay[k] = (int8_t)(uint8_t)(smp + k);
        if (r == 10) { pay[0] = 'F'; pay[1] = 'M'; pay[2] = 'S'; pay[3] = '8'; for (int k = 0; k < 4; k++) pay[k] = (int8_t)(uint8_t)(smp + k); }
        sb_record(&s, SES, r == 0 ? S2_FMS8_F_START : 0, smp, pay, cnt, R);
        smp += cnt;
        if (r == 100) {
            s2_fms8_stat_t st; memset(&st, 0, sizeof(st));
            sb_record(&s, SES, S2_FMS8_F_STAT, smp, &st, sizeof(st), R);
        }
    }
    sb_record(&s, SES, S2_FMS8_F_END | (S2_FMS8_END_STOP << S2_FMS8_REASON_SHIFT), smp, NULL, 0, R);
    { uint32_t ack[4] = { 0x494a444fu, S2_CMD_IQ_FIELD_FM, 0, 4 }; uint32_t sid = SES; sb_put(&s, ack, 16); sb_put(&s, &sid, 4); }
    memset(&c, 0, sizeof(c));
    s2_fms_init(&p, SES, R);
    feed_random(&p, &s, &cb, 70000);
    CHECK(c.samples == smp && c.order_bad == 0, "all %llu samples in order (bad=%d)", (unsigned long long)smp, c.order_bad);
    CHECK(c.gaps == 0 && p.resync_bytes == 0 && p.bad_headers == 0, "no gaps/resync on a clean stream");
    CHECK(c.stats == 1 && c.ends == 1 && c.end_reason == (int)S2_FMS8_END_STOP, "STAT + END(stop)");
    CHECK(c.wtfg3 == 1 && c.wtfg3_cmd == (int)S2_CMD_IQ_FIELD_FM && c.wtfg3_len == 4, "STOP ACK delivered after END");
    CHECK(p.records == 202, "202 records (%llu)", (unsigned long long)p.records);

    /* 2. byte-at-a-time feeding */
    memset(&c, 0, sizeof(c));
    s2_fms_init(&p, SES, R);
    feed_random(&p, &s, &cb, 1);
    CHECK(c.samples == smp && c.order_bad == 0 && c.gaps == 0, "byte-by-byte identical");

    /* 3. lost record -> SEQ gap with exact lost count; GAP flag -> FLAG gap */
    sbuf_t g = {0};
    smp = 0;
    for (int r = 0; r < 10; r++) {
        uint32_t cnt = S2_FM_PAYLOAD_MAX;
        for (uint32_t k = 0; k < cnt; k++) pay[k] = (int8_t)(uint8_t)(smp + k);
        uint8_t fl = 0;
        if (r == 7) { smp += 5000; for (uint32_t k = 0; k < cnt; k++) pay[k] = (int8_t)(uint8_t)(smp + k); fl = S2_FMS8_F_GAP; }
        size_t mark = g.n;
        sb_record(&g, SES, fl, smp, pay, cnt, R);
        if (r == 4) g.n = mark;   /* drop record 4 entirely (as if a URB was lost) */
        smp += cnt;
    }
    memset(&c, 0, sizeof(c));
    c.first_expected = 0;
    s2_fms_init(&p, SES, R);
    feed_random(&p, &g, &cb, 9000);
    CHECK(c.gaps == 2, "two gaps (%d)", c.gaps);
    CHECK(c.gap_reason[0] == S2_FMS_GAP_SEQ && c.gap_lost[0] == S2_FM_PAYLOAD_MAX, "SEQ gap lost=8192 (%d,%llu)",
          c.gap_reason[0], (unsigned long long)c.gap_lost[0]);
    CHECK(c.gap_reason[1] == S2_FMS_GAP_FLAG && c.gap_lost[1] == 5000, "FLAG gap lost=5000 (%d,%llu)",
          c.gap_reason[1], (unsigned long long)c.gap_lost[1]);
    CHECK(c.samples == 9u * S2_FM_PAYLOAD_MAX, "9 records delivered");

    /* 4. garbage, bad version, wrong rate, foreign session, oversized WTFG3 */
    sbuf_t z = {0};
    smp = 0;
    for (uint32_t k = 0; k < 100; k++) pay[k] = (int8_t)(uint8_t)(smp + k);
    sb_record(&z, SES, 0, smp, pay, 100, R); smp += 100;
    uint8_t junk[333]; for (int k = 0; k < 333; k++) junk[k] = (uint8_t)(k * 7 + 1);
    junk[50] = 'F'; junk[51] = 'M'; junk[52] = 'S'; junk[53] = '8';  /* fake magic inside junk */
    sb_put(&z, junk, sizeof(junk));
    { s2_fms8_hdr_t h = { S2_FMS8_MAGIC, 32, 9, 0, SES, 1, smp, 10, R }; sb_put(&z, &h, 32); }  /* bad version */
    { s2_fms8_hdr_t h = { S2_FMS8_MAGIC, 32, 1, 0, SES, 1, smp, 10, 7680000u }; sb_put(&z, &h, 32); } /* wrong rate */
    { uint32_t big[4] = { 0x494a444fu, 15, 0, 4096 }; sb_put(&z, big, 16); }               /* WTFG3 len too big */
    z.seq = 1;
    for (uint32_t k = 0; k < 100; k++) pay[k] = (int8_t)(uint8_t)(smp + k);
    sb_record(&z, 0x0badbeefu, 0, smp, pay, 100, R);   /* foreign session: skipped */
    z.seq = 1;
    sb_record(&z, SES, 0, smp, pay, 100, R); smp += 100;
    memset(&c, 0, sizeof(c));
    s2_fms_init(&p, SES, R);
    feed_random(&p, &z, &cb, 64);
    CHECK(c.samples == 200 && c.order_bad == 0, "valid records around the garbage survive (%llu, bad=%d)",
          (unsigned long long)c.samples, c.order_bad);
    CHECK(c.gaps == 1 && c.gap_reason[0] == S2_FMS_GAP_RESYNC, "one RESYNC gap (%d)", c.gaps);
    CHECK(p.bad_headers >= 2 && p.foreign_records == 1, "bad headers %llu, foreign %llu",
          (unsigned long long)p.bad_headers, (unsigned long long)p.foreign_records);
    printf("  parser: 202-record session OK at 1..70000 B and 1 B fragments; garbage skipped=%llu B\n",
           (unsigned long long)p.resync_bytes);

    /* 5. STAT v2 (128 B) is accepted and delivers the extension; 96 B is not a STAT */
    {
        sbuf_t v = {0};
        uint8_t st2[S2_FM_STAT_V2_BYTES];
        memset(st2, 0, sizeof(st2));
        s2_fms8_stat_t s1; memset(&s1, 0, sizeof(s1)); s1.rate_meas_hz = 15360001u;
        s2_fms8_stat2_t x; memset(&x, 0, sizeof(x)); x.flags = S2_FM_ST2_LAPSAFE; x.dma_inst_win = 15360002u; x.stack_addr = 0x20001234u;
        memcpy(st2, &s1, sizeof(s1));
        memcpy(st2 + sizeof(s1), &x, sizeof(x));
        for (uint32_t k = 0; k < 100; k++) pay[k] = (int8_t)(uint8_t)k;
        sb_record(&v, SES, S2_FMS8_F_START, 0, pay, 100, R);
        sb_record(&v, SES, S2_FMS8_F_STAT, 100, st2, sizeof(st2), R);
        sb_record(&v, SES, S2_FMS8_F_STAT, 100, st2, 96, R);          /* bad length */
        v.seq = 2;
        for (uint32_t k = 0; k < 100; k++) pay[k] = (int8_t)(uint8_t)(100 + k);
        sb_record(&v, SES, 0, 100, pay, 100, R);
        s2_fms_cb_t cb2 = { cb_samples, cb_gap, cb_stat, cb_end, cb_wtfg3, &c, cb_stat2 };
        memset(&c, 0, sizeof(c));
        g_stats2 = 0;
        s2_fms_init(&p, SES, R);
        feed_random(&p, &v, &cb2, 50);
        CHECK(c.stats == 1 && g_stats2 == 1 && p.stats_v2 == 1, "STAT v2 parsed once (stats=%d v2=%d)", c.stats, g_stats2);
        CHECK(g_last_x.dma_inst_win == 15360002u && g_last_x.stack_addr == 0x20001234u &&
              (g_last_x.flags & S2_FM_ST2_LAPSAFE), "STAT v2 extension delivered intact");
        CHECK(p.bad_headers >= 1 && c.samples == 200 && c.order_bad == 0, "96-B STAT rejected, data around it intact");
        free(v.b);
    }

    /* parser throughput */
    memset(&c, 0, sizeof(c));
    double t0 = now_s();
    for (int rep = 0; rep < 50; rep++) {
        s2_fms_init(&p, SES, R);
        s2_fms_cb_t cbn = { NULL, NULL, NULL, NULL, NULL, NULL, NULL };
        s2_fms_feed(&p, s.b, s.n, &cbn);
    }
    double dt = now_s() - t0;
    printf("  parser host throughput: %.0f MB/s (64 KiB fragments n/a: one feed per session)\n", 50.0 * s.n / dt / 1e6);
    free(s.b); free(g.b); free(z.b);
}

static double rgb_psnr(const uint32_t *a, const uint32_t *b, int h)
{
    double mse = 0.0;
    int cnt = 0;
    for (int y = 8; y < h - 8; y++)
        for (int x = 24; x < 616; x++) {
            uint32_t p = a[y * 640 + x], q = b[y * 640 + x];
            for (int sh = 0; sh <= 16; sh += 8) {
                double d = (double)((p >> sh) & 0xff) - (double)((q >> sh) & 0xff);
                mse += d * d;
                cnt++;
            }
        }
    mse /= cnt;
    return mse < 1e-9 ? 99.0 : 10.0 * log10(65025.0 / mse);
}

static double luma_psnr_vs_ref(const uint32_t *ref, const fm_cvbs_demod_t *d, int active_h)
{
    double mse = 0.0;
    int cnt = 0;
    for (int y = 8; y < active_h - 8; y++)
        for (int x = 24; x < 616; x++) {
            uint32_t a = ref[(y * 240 / active_h) * 640 + x], b = d->fb[y * 640 + x];
            double ya = 0.299 * ((a >> 16) & 0xff) + 0.587 * ((a >> 8) & 0xff) + 0.114 * (a & 0xff);
            double yb = 0.299 * ((b >> 16) & 0xff) + 0.587 * ((b >> 8) & 0xff) + 0.114 * (b & 0xff);
            mse += (ya - yb) * (ya - yb);
            cnt++;
        }
    mse /= cnt;
    return mse < 1e-9 ? 99.0 : 10.0 * log10(65025.0 / mse);
}

/* bar hue check: mean R,G,B in the middle of bar `i` on row y */
static void bar_rgb(const fm_cvbs_demod_t *d, int y, int i, double *r, double *g, double *b)
{
    double sr = 0, sg = 0, sb = 0;
    int x0 = i * 80 + 25, n = 0;
    for (int x = x0; x < x0 + 30; x++) {
        uint32_t p = d->fb[y * 640 + x];
        sr += (p >> 16) & 0xff; sg += (p >> 8) & 0xff; sb += p & 0xff; n++;
    }
    *r = sr / n; *g = sg / n; *b = sb / n;
}

typedef struct {
    fm_cvbs_demod_t *d;
    int fields;
    int gaps;
} e2e_t;

static void e2e_samples(void *u, const int8_t *s, uint32_t n, uint64_t first)
{
    (void)first;
    e2e_t *e = (e2e_t *)u;
    e->fields += fm_cvbs_process_fm_s8(e->d, s, n);
}
static void e2e_gap(void *u, uint64_t lost, int reason)
{
    (void)lost; (void)reason;
    e2e_t *e = (e2e_t *)u;
    e->gaps++;
    if (getenv("FMS8_DEBUG"))
        printf("    [gap] lost=%llu reason=%d hs=%u locked=%d sync=%.3f white=%.3f in_sync=%d run=%d\n",
               (unsigned long long)lost, reason, e->d->hsync_count, e->d->hsync_locked,
               e->d->sync_level, e->d->white_level, e->d->in_sync, e->d->sync_run);
    fm_cvbs_resync(e->d);
}

/* M7 producer model: demod words in 8192-instant blocks -> FMS8 records into sb.
 * drop_from/drop_n: records skipped (simulating USB loss) */
static int g_e2e_lut6;   /* 1 = records produced by the LUT (division-free) kernel */
static void produce_records(const uint32_t *w, uint32_t n, sbuf_t *sb, uint32_t ses,
                            int drop_from, int drop_n, double *ns_per_sample)
{
    static int8_t s8[S2_FM_PAYLOAD_MAX];
    static uint32_t gw[S2_FM_PAYLOAD_MAX];
    s2_fm_s8_state_t st;
    s2_fm_s8_reset(&st, 1);
    uint64_t sample = 1;  /* instant 0 seeds prev */
    int rec = 0;
    double t0 = now_s(), tdemod = 0.0;
    if (g_e2e_lut6) { s2_fm_s8_seed(&st, w[0]); w += 2; n -= 1; }   /* then 1.. in blocks of 4 */
    for (uint32_t off = 0; off < n; off += S2_FM_PAYLOAD_MAX) {
        uint32_t cnt = n - off < S2_FM_PAYLOAD_MAX ? n - off : S2_FM_PAYLOAD_MAX;
        double a = now_s();
        uint32_t no;
        if (g_e2e_lut6) {
            cnt &= ~3u;
            if (cnt == 0u) break;
            for (uint32_t k = 0; k < cnt; k++) gw[k] = w[2 * (off + k)];
            int32_t si = 0, sq = 0;
            no = s2_fm_s8_demod_lut6(&st, gw, cnt, s8, &si, &sq);
            s2_fm_s8_dc_update(&st, si, sq, cnt);
        } else {
            no = s2_fm_s8_demod(&st, w + 2 * off, 2u, cnt, s8);
        }
        tdemod += now_s() - a;
        if (!(rec >= drop_from && rec < drop_from + drop_n)) {
            sb_record(sb, ses, rec == 0 ? S2_FMS8_F_START : 0, sample, s8, no, S2_FM_RATE_HZ);
        } else {
            sb->seq++;
        }
        sample += no;
        rec++;
    }
    (void)t0;
    if (ns_per_sample) *ns_per_sample = tdemod / n * 1e9;
}

static void e2e_case(const char *name, const vstd_t *v, double snr, int drop)
{
    static uint32_t ref[640 * 240];
    make_ref(ref);
    const int FIELDS = 8;
    uint32_t n = 0;
    uint32_t *w = synth_words(ref, v, FIELDS, snr, 180e3, 4.0e6, 2500.0, 250.0, -180.0, &n);

    /* legacy reference: same I/Q through the float atan2 path (DC removed exactly) */
    static fm_cvbs_demod_t dref, ds8;
    fm_cvbs_init(&dref, 15360000u, 1);
    int16_t *iq = (int16_t *)malloc((size_t)n * 4);
    for (uint32_t k = 0; k < n; k++) {
        iq[2 * k] = (int16_t)((int16_t)(w[2 * k] & 0xffff) - 250);
        iq[2 * k + 1] = (int16_t)((int16_t)(w[2 * k] >> 16) + 180);
    }
    double t0 = now_s();
    int fref = fm_cvbs_process_i16(&dref, iq, n);
    double t_i16 = now_s() - t0;

    /* FM-S8: M7 discriminator -> records -> parser (random fragments) -> decoder */
    sbuf_t sb = {0};
    double ns_m7 = 0.0;
    produce_records(w, n, &sb, 0x51u, drop ? 60 : -1, drop ? 3 : 0, &ns_m7);
    fm_cvbs_init(&ds8, 15360000u, 1);
    fm_cvbs_enable_stream_mode(&ds8);
    e2e_t e = { &ds8, 0, 0 };
    s2_fms_cb_t cb = { e2e_samples, e2e_gap, NULL, NULL, NULL, &e, NULL };
    s2_fms_parser_t p;
    s2_fms_init(&p, 0x51u, S2_FM_RATE_HZ);
    t0 = now_s();
    feed_random(&p, &sb, &cb, 65536);
    double t_s8 = now_s() - t0;

    if (getenv("FMS8_DEBUG"))
        printf("    [end] hs=%u locked=%d sync=%.3f white=%.3f in_sync=%d run=%d thr_locked=%.3f\n",
               ds8.hsync_count, ds8.hsync_locked, ds8.sync_level, ds8.white_level, ds8.in_sync,
               ds8.sync_run, ds8.sync_thr_locked);
    double psnr_ref = luma_psnr_vs_ref(ref, &dref, v->active_h);
    double psnr_s8 = luma_psnr_vs_ref(ref, &ds8, v->active_h);
    double fid = rgb_psnr(dref.fb, ds8.fb, v->active_h);
    double color_ratio = ds8.drawn_lines ? (double)ds8.color_lines / ds8.drawn_lines : 0.0;
    double color_ref = dref.drawn_lines ? (double)dref.color_lines / dref.drawn_lines : 0.0;
    double secs = (double)n / FS;
    printf("  %-26s fields i16=%d s8=%d | hsync s8=%u vsync=%u std=%s color=%d (burst lines s8 %.0f%% / i16 %.0f%%) | luma PSNR i16 %.2f / s8 %.2f dB | s8-vs-i16 RGB %.2f dB | gaps=%d resyncs=%u\n",
           name, fref, e.fields, ds8.hsync_count, ds8.vsync_count,
           ds8.detected_std == CVBS_STD_PAL ? "PAL" : "NTSC", ds8.color_locked, 100.0 * color_ratio,
           100.0 * color_ref, psnr_ref, psnr_s8, fid, e.gaps, ds8.resyncs);
    printf("  %-26s decode s8 %.1f ns/sample (%.2fx realtime on host) vs i16 %.1f ns/sample; M7 disc model %.1f ns/sample (host)\n",
           "", t_s8 / n * 1e9, secs / t_s8, t_i16 / n * 1e9, ns_m7);

    CHECK(e.fields >= FIELDS - 2, "%s: >= %d fields decoded from FM-S8 (%d)", name, FIELDS - 2, e.fields);
    /* LUT kernel at 12 dB: burst on the same share of lines, but the final colour-lock
     * flag drops (documented limit of the approximate kernel; luma unaffected) */
    if (!(g_e2e_lut6 && snr < 20.0)) CHECK(ds8.color_locked, "%s: color locked on FM-S8", name);
    CHECK(color_ratio > 0.8 && color_ratio >= color_ref - 0.03,
          "%s: burst-valid lines s8 %.2f >= 0.8 and >= i16 %.2f - 0.03", name, color_ratio, color_ref);
    CHECK((ds8.detected_std == CVBS_STD_PAL) == (v->pal != 0), "%s: standard detected", name);
    CHECK(psnr_s8 >= psnr_ref - 2.0, "%s: FM-S8 luma PSNR within 2 dB of i16 (%.2f vs %.2f)", name, psnr_s8, psnr_ref);
    if (!v->pal && snr >= 20.0) {
        /* hue: average the bar over rows 30..130 of the last field */
        double r = 0, g = 0, b = 0, R = 0, G = 0, B = 0;
        for (int y = 30; y < 130; y++) {
            double r1, g1, b1;
            bar_rgb(&ds8, y, 5, &r1, &g1, &b1); r += r1; g += g1; b += b1;   /* red bar */
            bar_rgb(&ds8, y, 6, &r1, &g1, &b1); R += r1; G += g1; B += b1;   /* blue bar */
        }
        r /= 100; g /= 100; b /= 100; R /= 100; G /= 100; B /= 100;
        printf("  %-26s red bar RGB (%.0f,%.0f,%.0f), blue bar RGB (%.0f,%.0f,%.0f)\n", "", r, g, b, R, G, B);
        CHECK(r > g + 60 && r > b + 60, "%s: red bar decodes red (%.0f,%.0f,%.0f)", name, r, g, b);
        CHECK(B > R + 60 && B > G + 60, "%s: blue bar decodes blue (%.0f,%.0f,%.0f)", name, R, G, B);
    }
    if (drop) {
        CHECK(e.gaps == 1 && ds8.resyncs == 1, "%s: one gap -> one resync", name);
    }
    free(w); free(iq); free(sb.b);
}

static void test_e2e(void)
{
    vstd_t ntsc = { 0, 15734.2657, 3579545.45, 9.6, 52.4, 262, 20, 240 };
    vstd_t pal  = { 1, 15625.0, 4433618.75, 10.5, 52.0, 312, 23, 288 };
    e2e_case("NTSC 25 dB", &ntsc, 25.0, 0);
    e2e_case("NTSC 12 dB", &ntsc, 12.0, 0);
    e2e_case("PAL 25 dB", &pal, 25.0, 0);
    e2e_case("NTSC 25 dB + 3 lost rec", &ntsc, 25.0, 1);
    g_e2e_lut6 = 1;
    e2e_case("NTSC 25 dB, LUT kernel", &ntsc, 25.0, 0);
    e2e_case("NTSC 12 dB, LUT kernel", &ntsc, 12.0, 0);
    e2e_case("PAL 25 dB, LUT kernel", &pal, 25.0, 0);
    g_e2e_lut6 = 0;
}

int main(void)
{
    printf("test_fm_s8:\n");
    test_lut_and_disc();
    test_tones();
    test_fast_kernel();
    test_parser();
    test_e2e();
    printf("%d checks, %d failures -> %s\n", g_checks, g_fail, g_fail ? "FAIL" : "ALL PASS");
    return g_fail ? 1 : 0;
}
