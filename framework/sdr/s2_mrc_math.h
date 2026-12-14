/* s2_mrc_math.h - Self-contained IEEE-754 math helpers for freestanding s2_mrc.
 *
 * SPDX-License-Identifier: MIT
 *
 * Zero <math.h> / libm and zero <string.h> / libc dependencies: compiles cleanly
 * both on host (gcc -std=c11) and in freestanding -ffreestanding -fno-builtin
 * -nostdlib aarch64 builds (s2_sdr_daemon).
 */
#ifndef S2_MRC_MATH_H
#define S2_MRC_MATH_H

#include <stddef.h>
#include <stdint.h>

static inline uint32_t s2_mrc_f32_to_bits(float x)
{
    union {
        float f;
        uint32_t u;
    } v;
    v.f = x;
    return v.u;
}

static inline uint64_t s2_mrc_f64_to_bits(double x)
{
    union {
        double d;
        uint64_t u;
    } v;
    v.d = x;
    return v.u;
}

static inline double s2_mrc_bits_to_f64(uint64_t u)
{
    union {
        double d;
        uint64_t u;
    } v;
    v.u = u;
    return v.d;
}

/* Equivalent to isfinite(float): false for +-Inf and NaN, true otherwise. */
static inline int s2_mrc_isfinite_f(float x)
{
    return (s2_mrc_f32_to_bits(x) & UINT32_C(0x7f800000)) != UINT32_C(0x7f800000);
}

static inline double s2_mrc_fabs(double x)
{
    return s2_mrc_bits_to_f64(s2_mrc_f64_to_bits(x) & UINT64_C(0x7fffffffffffffff));
}

static inline double s2_mrc_fmax(double a, double b)
{
    return (a >= b) ? a : b;
}

static inline double s2_mrc_fmin(double a, double b)
{
    return (a <= b) ? a : b;
}

/* Nearest integer, halfway cases away from zero (matches lround for |x| < 2^52). */
static inline long s2_mrc_lround(double x)
{
    const long tr = (long)x;
    const double t = (double)tr;
    if (x >= 0.0)
        return ((x - t) >= 0.5) ? (tr + 1L) : tr;
    return ((t - x) >= 0.5) ? (tr - 1L) : tr;
}

/* Scale normal/subnormal double by 2^k (exact IEEE-754 ldexp). */
static inline double s2_mrc_ldexp(double x, int k)
{
    if (x == 0.0 || k == 0)
        return x;
    if (k > 1023) {
        if (k > 2098)
            return x * s2_mrc_bits_to_f64(UINT64_C(0x7ff0000000000000));
        x *= s2_mrc_bits_to_f64((uint64_t)(1023 + 512) << 52);
        k -= 512;
        if (k > 1023) {
            x *= s2_mrc_bits_to_f64((uint64_t)(1023 + 512) << 52);
            k -= 512;
        }
    } else if (k < -1022) {
        if (k < -2098)
            return 0.0;
        x *= s2_mrc_bits_to_f64((uint64_t)(1023 - 512) << 52);
        k += 512;
        if (k < -1022) {
            x *= s2_mrc_bits_to_f64((uint64_t)(1023 - 512) << 52);
            k += 512;
        }
    }
    return x * s2_mrc_bits_to_f64((uint64_t)(1023 + k) << 52);
}

/* IEEE-754 double square root via exponent reduction + 6 Newton-Raphson steps. */
static inline double s2_mrc_sqrt(double x)
{
    if (x <= 0.0)
        return 0.0;

    uint64_t bits = s2_mrc_f64_to_bits(x);
    int exp = (int)((bits >> 52) & UINT64_C(0x7ff));
    int e;
    if (exp == 0) {
        /* Normalize subnormal input by scaling by 2^54. */
        x *= 18014398509481984.0;
        bits = s2_mrc_f64_to_bits(x);
        exp = (int)((bits >> 52) & UINT64_C(0x7ff));
        e = exp - 1023 - 54;
    } else {
        e = exp - 1023;
    }

    /* Split e = 2*k + r with r in {0, 1}, so m in [1.0, 4.0). */
    const int k = (e >= 0) ? (e >> 1) : -(((-e) + 1) >> 1);
    const int r = e - 2 * k;
    const uint64_t mbits = (bits & UINT64_C(0x000fffffffffffff)) |
                           ((uint64_t)(1023 + r) << 52);
    const double m = s2_mrc_bits_to_f64(mbits);

    double y = 0.41731 + 0.59016 * m;
    y = 0.5 * (y + m / y);
    y = 0.5 * (y + m / y);
    y = 0.5 * (y + m / y);
    y = 0.5 * (y + m / y);
    y = 0.5 * (y + m / y);
    y = 0.5 * (y + m / y);

    const uint64_t ybits = s2_mrc_f64_to_bits(y);
    const int yexp = (int)((ybits >> 52) & UINT64_C(0x7ff)) + k;
    return s2_mrc_bits_to_f64((ybits & UINT64_C(0x000fffffffffffff)) |
                              ((uint64_t)yexp << 52));
}

/* Overflow/underflow-safe Euclidean norm sqrt(x^2 + y^2). */
static inline double s2_mrc_hypot(double x, double y)
{
    double ax = s2_mrc_fabs(x);
    double ay = s2_mrc_fabs(y);
    if (ax < ay) {
        const double tmp = ax;
        ax = ay;
        ay = tmp;
    }
    if (ax == 0.0)
        return 0.0;
    const double r = ay / ax;
    return ax * s2_mrc_sqrt(1.0 + r * r);
}

/* Base-10 power 10^x via range reduction 10^x = 2^k * exp(t), |t| <= ln(2)/2. */
static inline double s2_mrc_pow10(double x)
{
    if (x == 0.0)
        return 1.0;
    if (x < -324.0)
        return 0.0;
    if (x > 308.2547155599167)
        return s2_mrc_bits_to_f64(UINT64_C(0x7ff0000000000000));

    const double LOG2_10 = 3.32192809488736234787031942948939;
    const double LN10    = 2.30258509299404568401799145468436;
    /* Split ln(2) = LN2_HI + LN2_LO so k * LN2_HI is exact for |k| <= 1076. */
    const double LN2_HI  = 0.69314718036912381649017333984375;   /* 0x1.62e42fefa0000p-1 */
    const double LN2_LO  = 1.90821492927058770002e-10;           /* 0x1.cf79abc9e3b3ap-33 */

    const double z = x * LOG2_10;
    const int k = (z >= 0.0) ? (int)(z + 0.5) : (int)(z - 0.5);
    const double t = (x * LN10 - (double)k * LN2_HI) - (double)k * LN2_LO;

    /* Degree-12 Taylor polynomial for exp(t) on [-0.347, 0.347] (err < 2e-16). */
    double p = 1.0 / 479001600.0;
    p = (1.0 / 39916800.0) + t * p;
    p = (1.0 /  3628800.0) + t * p;
    p = (1.0 /   362880.0) + t * p;
    p = (1.0 /    40320.0) + t * p;
    p = (1.0 /     5040.0) + t * p;
    p = (1.0 /      720.0) + t * p;
    p = (1.0 /      120.0) + t * p;
    p = (1.0 /       24.0) + t * p;
    p = (1.0 /        6.0) + t * p;
    p = (1.0 /        2.0) + t * p;
    p = 1.0                + t * p;
    p = 1.0                + t * p;

    return s2_mrc_ldexp(p, k);
}

/* Base-10 logarithm for x > 0 via IEEE-754 mantissa reduction + atanh series. */
static inline double s2_mrc_log10(double x)
{
    if (x == 1.0)
        return 0.0;
    if (x <= 0.0)
        return s2_mrc_bits_to_f64(UINT64_C(0xfff0000000000000));

    uint64_t bits = s2_mrc_f64_to_bits(x);
    int exp = (int)((bits >> 52) & UINT64_C(0x7ff));
    int e;
    if (exp == 0) {
        x *= 18014398509481984.0; /* 2^54 */
        bits = s2_mrc_f64_to_bits(x);
        exp = (int)((bits >> 52) & UINT64_C(0x7ff));
        e = exp - 1023 - 54;
    } else {
        e = exp - 1023;
    }

    double m = s2_mrc_bits_to_f64((bits & UINT64_C(0x000fffffffffffff)) |
                                  (UINT64_C(1023) << 52));
    if (m > 1.4142135623730951) { /* sqrt(2) */
        m *= 0.5;
        e += 1;
    }

    /* m in [sqrt(0.5), sqrt(2)] => |t| <= 0.171573; odd series through t^19. */
    const double t = (m - 1.0) / (m + 1.0);
    const double t2 = t * t;
    double poly = 1.0 / 19.0;
    poly = (1.0 / 17.0) + t2 * poly;
    poly = (1.0 / 15.0) + t2 * poly;
    poly = (1.0 / 13.0) + t2 * poly;
    poly = (1.0 / 11.0) + t2 * poly;
    poly = (1.0 /  9.0) + t2 * poly;
    poly = (1.0 /  7.0) + t2 * poly;
    poly = (1.0 /  5.0) + t2 * poly;
    poly = (1.0 /  3.0) + t2 * poly;
    poly = 1.0          + t2 * poly;

    const double ln_m = 2.0 * t * poly;
    const double LN2      = 0.69314718055994530941723212145818;
    const double LOG10_E  = 0.43429448190325182765112891891661;
    return (ln_m + (double)e * LN2) * LOG10_E;
}

/* Overlap-safe int16_t block copy (replaces <string.h> memmove). */
static inline void s2_mrc_memmove_i16(int16_t *dst, const int16_t *src, size_t count)
{
    if (dst == src || count == 0)
        return;
    if ((uintptr_t)dst < (uintptr_t)src) {
        for (size_t i = 0; i < count; ++i)
            dst[i] = src[i];
    } else {
        for (size_t i = count; i > 0; --i)
            dst[i - 1] = src[i - 1];
    }
}

#endif /* S2_MRC_MATH_H */
