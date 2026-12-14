/*
 * test_fm_s8_m7.c — Runs the Cortex-M7 code path of s2_fm_s8.h (the inline-asm DSP
 * primitives QSUB16, SSUB16+SEL, SHADD16, SMUAD, SMUSDX, SSAT and the LDM gather) and
 * checks it bit for bit against the portable reference, executing real Thumb-2
 * instructions under qemu-arm (user mode). The host tests only exercise the portable C
 * fallbacks; this one proves the asm the M7 runs computes the same thing.
 *
 * SPDX-License-Identifier: MIT
 *
 * Build + run (WSL; test_fase2.sh does it when qemu-arm exists):
 *   arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -O2 -ffreestanding -fno-builtin -nostdlib \
 *       -static -Wl,-e,_start -Wl,-Ttext=0x10000 test_fm_s8_m7.c -o t_m7.elf
 *   qemu-arm t_m7.elf
 * Freestanding: Linux EABI syscalls (write, exit) only. No hardware.
 */

#include <stdint.h>
#include "s2_fm_s8.h"

#if !(defined(__ARM_FEATURE_DSP) && defined(__thumb2__))
#error "build for the Cortex-M7 (Thumb-2 + DSP): this test exists to run the asm path"
#endif

/* ------------------------------------------------------------------ tiny runtime */
static long sys3(long nr, long a, long b, long c)
{
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = nr;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
static void out(const char *s) { long n = 0; while (s[n]) n++; sys3(4, 1, (long)s, n); }
static void out_u(uint32_t v)
{
    char b[12]; int i = 11; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10u); v /= 10u; } while (v);
    out(b + i);
}

static uint32_t g_rng = 0x12345678u;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

static uint32_t g_checks, g_fail;
static void check(int ok, const char *what, uint32_t a, uint32_t b)
{
    g_checks++;
    if (ok) return;
    g_fail++;
    out("  FAIL "); out(what); out(" ("); out_u(a); out(", "); out_u(b); out(")\n");
}

/* a packed instant: realistic (|z| <= ~20000 around a DC) or full int16 range */
static uint32_t rand_word(int full)
{
    uint32_t r = rnd();
    if (full) return r;
    int32_t i = (int32_t)(r & 0x7fffu) - 16384 + 300, q = (int32_t)((r >> 16) & 0x7fffu) - 16384 - 200;
    return ((uint32_t)(uint16_t)q << 16) | (uint16_t)i;
}

/* ------------------------------------------------------------------ tests */
#define N 256
static uint32_t gw[N + 8];
static int8_t a[N], b[N];

static void test_primitives(void)
{
    uint32_t bad_dc = 0, bad_mul = 0, bad_avg = 0, bad_sat = 0;
    for (uint32_t t = 0; t < 400000u; t++) {
        uint32_t x = rnd(), d = rnd();
        if ((t & 7u) == 0u) x = (x & 0xffff0000u) | 0x8000u;          /* force -32768 lanes */
        if ((t & 7u) == 1u) d = 0x7fff8000u;                           /* extreme DC */
        uint32_t c = s2_fm_dcsub(x, d);
        int32_t li = s2_fm_sat16((int16_t)(x & 0xffffu) - (int16_t)(d & 0xffffu));
        int32_t lq = s2_fm_sat16((int16_t)(x >> 16) - (int16_t)(d >> 16));
        if ((int16_t)(c & 0xffffu) != li || (int16_t)(c >> 16) != lq) bad_dc++;
        int32_t pi = (int16_t)(c & 0xffffu), pq = (int16_t)(c >> 16);
        uint32_t c2 = s2_fm_dcsub(rnd(), rnd());
        int32_t ci = (int16_t)(c2 & 0xffffu), cq = (int16_t)(c2 >> 16);
        if (s2_fm_smuad(c, c2) != pi * ci + pq * cq || s2_fm_smusdx(c, c2) != pi * cq - pq * ci) bad_mul++;
        uint32_t z = s2_fm_shadd16(x, d);
        if ((int16_t)(z & 0xffffu) != (((int16_t)(x & 0xffffu) + (int16_t)(d & 0xffffu)) >> 1) ||
            (int16_t)(z >> 16) != (((int16_t)(x >> 16) + (int16_t)(d >> 16)) >> 1)) bad_avg++;
        int32_t v = (int32_t)(rnd() % 1001u) - 500;
        int32_t sv = s2_fm_ssat8(v);
        if (sv != (v > 127 ? 127 : (v < -128 ? -128 : v))) bad_sat++;
    }
    check(bad_dc == 0, "QSUB16+SSUB16/SEL == sat16 on both lanes", bad_dc, 0);
    check(bad_mul == 0, "SMUAD/SMUSDX == dot/cross", bad_mul, 0);
    check(bad_avg == 0, "SHADD16 == floor average", bad_avg, 0);
    check(bad_sat == 0, "SSAT #8 == clamp", bad_sat, 0);
}

static void test_disc(void)
{
    uint32_t bad = 0;
    for (uint32_t t = 0; t < 1000000u; t++) {
        uint32_t p = s2_fm_dcsub(rnd(), 0u), c = s2_fm_dcsub(rnd(), 0u);
        if ((t & 3u) == 0u) { p >>= 5; p &= 0x07ff07ffu; c >>= 3; c &= 0x1fff1fffu; }   /* small |z| */
        int8_t f = s2_fm_disc_fast(p, c);
        int8_t r = s2_fm_disc_s8((int16_t)(p & 0xffffu), (int16_t)(p >> 16), (int16_t)(c & 0xffffu), (int16_t)(c >> 16));
        if (f != r) bad++;
    }
    check(bad == 0, "disc_fast == disc_s8 on 1e6 random pairs", bad, 0);
}

static void test_kernels(void)
{
    uint32_t diff = 0, sbad = 0, hdiff = 0, hbad = 0;
    for (uint32_t blk = 0; blk < 3000u; blk++) {
        int full = (int)(blk & 1u);
        for (uint32_t k = 0; k < N + 2; k++) gw[k] = rand_word(full);
        /* full-rate kernel vs reference */
        s2_fm_s8_state_t sr, sf;
        s2_fm_s8_reset(&sr, 1);
        sr.dc_i = full ? 32000 : 300;
        sr.dc_q = full ? -32768 : -200;
        s2_fm_s8_seed(&sr, gw[0]);
        sf = sr;
        uint32_t na = s2_fm_s8_demod(&sr, gw + 1, 1u, N, a);
        int32_t si = 0, sq = 0;
        uint32_t nb = s2_fm_s8_demod_fast(&sf, gw + 1, N, b, &si, &sq);
        s2_fm_s8_dc_update(&sf, si, sq, N);
        for (uint32_t k = 0; k < N; k++) diff += (a[k] != b[k]);
        if (na != nb || sr.pi != sf.pi || sr.pq != sf.pq || sr.dc_i != sf.dc_i || sr.dc_q != sf.dc_q) sbad++;
        /* half-rate kernel vs scalar model (floor average, sat16, disc_s8) */
        s2_fm_s8_reset(&sr, 1);
        sr.dc_i = full ? -32768 : 300; sr.dc_q = full ? 32767 : -200;
        s2_fm_s8_seed(&sr, s2_fm_shadd16(gw[0], gw[1]));
        sf = sr;
        int32_t ri = 0, rq = 0, fi = 0, fq = 0;
        for (uint32_t k = 0; k < N; k += 2) {
            int32_t zi = ((int16_t)(gw[2 + k] & 0xffffu) + (int16_t)(gw[3 + k] & 0xffffu)) >> 1;
            int32_t zq = ((int16_t)(gw[2 + k] >> 16) + (int16_t)(gw[3 + k] >> 16)) >> 1;
            ri += zi; rq += zq;
            int32_t ci = s2_fm_sat16(zi - sr.dc_i), cq = s2_fm_sat16(zq - sr.dc_q);
            a[k / 2] = s2_fm_disc_s8(sr.pi, sr.pq, ci, cq);
            sr.pi = ci; sr.pq = cq;
        }
        uint32_t nh = s2_fm_s8_demod_fast_half(&sf, gw + 2, N, b, &fi, &fq);
        for (uint32_t k = 0; k < N / 2; k++) hdiff += (a[k] != b[k]);
        if (nh != N / 2 || ri != fi || rq != fq || sr.pi != sf.pi || sr.pq != sf.pq) hbad++;
    }
    check(diff == 0 && sbad == 0, "fast kernel (M7 asm) == s2_fm_s8_demod, 768000 samples", diff, sbad);
    check(hdiff == 0 && hbad == 0, "7.68 MS/s kernel (M7 asm) == scalar model", hdiff, hbad);
}

/* hand-written M7 core of the LUT kernel (s2_fm_lut6_core) vs its C body */
static void test_lut6_core(void)
{
    static uint32_t gl[N + 8] __attribute__((aligned(32)));
    static int8_t la[N] __attribute__((aligned(4))), lb[N] __attribute__((aligned(4)));
    uint32_t diff = 0, sbad = 0, ubad = 0;
    for (uint32_t blk = 0; blk < 3000u; blk++) {
        int full = (int)(blk & 1u);
        for (uint32_t k = 0; k < N + 8; k++) gl[k] = rand_word(full);
        s2_fm_s8_state_t sc, sa;
        s2_fm_s8_reset(&sc, 1);
        sc.dc_i = full ? 32767 : 300; sc.dc_q = full ? -32768 : -200;
        s2_fm_s8_seed(&sc, rnd());
        if (blk % 5u == 0u) { sc.pi = 0; sc.pq = 0; }            /* zero prev vector */
        sa = sc;
        int32_t ci = 0, cq = 0, ai = 0, aq = 0;
        uint32_t nc = s2_fm_s8_demod_lut6c(&sc, gl, N, la, &ci, &cq);
        uint32_t na = s2_fm_s8_demod_lut6(&sa, gl, N, lb, &ai, &aq);   /* asm core (aligned) */
        for (uint32_t k = 0; k < N; k++) diff += (la[k] != lb[k]);
        if (nc != na || ci != ai || cq != aq || sc.pi != sa.pi || sc.pq != sa.pq) sbad++;
        /* misaligned input or n % 4 != 0 must take the C body and stay identical */
        s2_fm_s8_state_t su = sc, sv = sc;
        int32_t ui = 0, uq = 0, vi = 0, vq = 0;
        s2_fm_s8_demod_lut6c(&su, gl + 1, N - 4, la, &ui, &uq);
        s2_fm_s8_demod_lut6(&sv, gl + 1, N - 4, lb, &vi, &vq);
        for (uint32_t k = 0; k < N - 4; k++) ubad += (la[k] != lb[k]);
        if (ui != vi || uq != vq || su.pi != sv.pi) ubad++;
    }
    check(diff == 0 && sbad == 0, "LUT kernel: hand-written M7 core == C body, 768000 samples", diff, sbad);
    check(ubad == 0, "LUT kernel: unaligned input falls back to the C body", ubad, 0);
}

static void test_gather(void)
{
    static uint32_t src[2 * N] __attribute__((aligned(32)));
    uint32_t bad = 0;
    for (uint32_t k = 0; k < 2 * N; k++) src[k] = rnd();
    for (uint32_t word = 0; word < 2u; word++) {
        for (uint32_t k = 0; k < N + 8; k++) gw[k] = 0xdeadbeefu;
        s2_fm_gather(gw, src, N, word);
        for (uint32_t k = 0; k < N; k++) bad += (gw[k] != src[2u * k + word]);
        for (uint32_t k = N; k < N + 8; k++) bad += (gw[k] != 0xdeadbeefu);   /* no overrun */
    }
    s2_fm_gather(gw, src, 4u, 1u);                                          /* minimum size */
    for (uint32_t k = 0; k < 4u; k++) bad += (gw[k] != src[2u * k + 1u]);
    check(bad == 0, "LDM gather: word 0/1, exact length", bad, 0);
}

int main(void)
{
    out("test_fm_s8_m7 (Cortex-M7 Thumb-2 DSP path under qemu-arm):\n");
    test_primitives();
    test_disc();
    test_kernels();
    test_lut6_core();
    test_gather();
    out("  "); out_u(g_checks); out(" checks, "); out_u(g_fail); out(" failures -> ");
    out(g_fail ? "FAIL\n" : "ALL PASS\n");
    return g_fail ? 1 : 0;
}

__attribute__((naked, noreturn)) void _start(void)
{
    __asm__ volatile(
        "bl main\n\t"
        "movs r7, #1\n\t"       /* exit(r0) */
        "svc #0\n\t"
        "b .\n\t");
}
