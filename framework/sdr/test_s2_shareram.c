/*
 * test_s2_shareram.c — Host unit tests for Sparrow2 SHARERAM I/Q window
 * constants and helpers (G3 collision fix + N3 upstream-preservation proof).
 *
 * SPDX-License-Identifier: MIT
 *
 * Build & run for BOTH targets:
 *   gcc -std=c11 -O2 -Wall -Wextra -Werror -DTARGET_G3_1400 test_s2_shareram.c -o test_g3 && ./test_g3
 *   gcc -std=c11 -O2 -Wall -Wextra -Werror                  test_s2_shareram.c -o test_n3 && ./test_n3
 */

#include <stdio.h>
#include <stdint.h>

#include "s2_shareram.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(expr) do {                                                        \
    g_checks++;                                                                 \
    if (!(expr)) {                                                              \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);         \
        g_failures++;                                                           \
    }                                                                           \
} while (0)

static void test_compile_time_target_invariants(void)
{
    /* Explicit G3 constants must avoid L1C RAM (0x731d8000..0x731effff),
     * stock RXDFE buffer (0x73200000..0x73277fff), and DMA Ch0 (0x733c0000+). */
    CHECK(S2_IQ_DUMP_DST_G3 == 0x73278000u);
    CHECK(S2_IQ_DUMP_MAX_G3 == 0x00140000u);
    CHECK(S2_IQ_CAPTURE_BYTES_G3 == 0x00140000u);
    CHECK(S2_IQ_RING_I8_LEN_G3 == 0x00140000u);
    CHECK(S2_IQ_RING_RAW_LEN_G3 == 0x00140000u);

    CHECK(S2_IQ_DUMP_DST_G3 >= 0x73278000u);
    CHECK((S2_IQ_DUMP_DST_G3 & 0x7fffu) == 0u); /* 32 KiB aligned */
    CHECK((S2_IQ_DUMP_MAX_G3 & 0xffffu) == 0u); /* 64 KiB aligned */
    CHECK(S2_IQ_DUMP_DST_G3 + S2_IQ_DUMP_MAX_G3 == 0x733b8000u);
    CHECK(S2_IQ_DUMP_DST_G3 + S2_IQ_DUMP_MAX_G3 <= S2_SHARERAM_DMA_CH0_BASE);
    CHECK(S2_IQ_DUMP_DST_G3 + S2_IQ_RING_I8_LEN_G3 <= S2_SHARERAM_DMA_CH0_BASE);
    CHECK(S2_IQ_DUMP_DST_G3 + S2_IQ_RING_RAW_LEN_G3 <= S2_SHARERAM_DMA_CH0_BASE);
    CHECK(S2_IQ_DUMP_DST_G3 + S2_IQ_DUMP_MAX_G3 <= S2_SHARERAM_END);

    /* Explicit N3 constants MUST remain 100% identical to upstream OpenDJI */
    CHECK(S2_IQ_DUMP_DST_N3 == 0x731d8000u);
    CHECK(S2_IQ_DUMP_MAX_N3 == 0x001e8000u);
    CHECK(S2_IQ_CAPTURE_BYTES_N3 == 0x001e0000u);
    CHECK(S2_IQ_RING_I8_LEN_N3 == 0x001e0000u);
    CHECK(S2_IQ_RING_RAW_LEN_N3 == 0x00180000u);
    CHECK(S2_IQ_DUMP_DST_N3 + S2_IQ_DUMP_MAX_N3 == S2_SHARERAM_DMA_CH0_BASE);

    /* Active target macro selection */
#ifdef TARGET_G3_1400
    CHECK(S2_IQ_DUMP_DST == 0x73278000u);
    CHECK(S2_IQ_DUMP_MAX == 0x00140000u);
    CHECK(S2_IQ_CAPTURE_BYTES == 0x00140000u);
    CHECK(S2_IQ_RING_I8_LEN == 0x00140000u);
    CHECK(S2_IQ_RING_RAW_LEN == 0x00140000u);
#else
    CHECK(S2_IQ_DUMP_DST == 0x731d8000u);
    CHECK(S2_IQ_DUMP_MAX == 0x001e8000u);
    CHECK(S2_IQ_CAPTURE_BYTES == 0x001e0000u);
    CHECK(S2_IQ_RING_I8_LEN == 0x001e0000u);
    CHECK(S2_IQ_RING_RAW_LEN == 0x00180000u);
#endif
}

static void test_buildprop_detection(void)
{
    const char *g3_lf =
        "# DJI Goggles 3\n"
        "ro.product.brand=DJI\n"
        "ro.product.device=e3t_zv902\n"
        "ro.build.version.incremental=38460\n";
    CHECK(s2_buildprop_is_g3(g3_lf) == 1);

    const char *g3_crlf =
        "# ro.product.device=e3t_zv300\r\n"
        "ro.product.device=e3t_zv902  \r\n";
    CHECK(s2_buildprop_is_g3(g3_crlf) == 1);

    const char *n3_lf =
        "ro.product.device=e3t_zv300\n"
        "ro.build.version.incremental=29024\n";
    CHECK(s2_buildprop_is_g3(n3_lf) == 0);

    const char *n3_eof = "ro.product.device=e3t_zv300";
    CHECK(s2_buildprop_is_g3(n3_eof) == 0);

    CHECK(s2_buildprop_is_g3("ro.product.device=e3t_zv999\n") == -1);
    CHECK(s2_buildprop_is_g3("ro.product.device=e3t_zv902_extra\n") == -1);
    CHECK(s2_buildprop_is_g3("") == -1);
    CHECK(s2_buildprop_is_g3(NULL) == -1);
}

static void test_wrap_offset_g3_and_n3(void)
{
    /* G3 (base 0x73278000, len 0x00140000) */
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3, 0u) == 0u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3,
                           S2_IQ_DUMP_DST_G3 + 0x00020000u) == 0u); /* bit0=0: not wrapped */
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3,
                           (S2_IQ_DUMP_DST_G3 + 0x00020005u) | 1u) == 0x00020000u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3,
                           (S2_IQ_DUMP_DST_G3 + 0x0013fff8u) | 1u) == 0x0013fff8u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3,
                           (S2_IQ_DUMP_DST_G3 + S2_IQ_CAPTURE_BYTES_G3) | 1u) == 0u);
    /* Colliding N3/L1C/RXDFE addresses must never produce a wrap offset on G3 */
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3, 0x731d8001u) == 0u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3, 0x73200001u) == 0u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_G3, S2_IQ_CAPTURE_BYTES_G3, 0x73277ff9u) == 0u);

    /* N3 (base 0x731d8000, len 0x001e0000) — preserved identical */
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_N3, S2_IQ_CAPTURE_BYTES_N3,
                           (S2_IQ_DUMP_DST_N3 + 0x00040005u) | 1u) == 0x00040000u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_N3, S2_IQ_CAPTURE_BYTES_N3,
                           (S2_IQ_DUMP_DST_N3 + 0x001dfff8u) | 1u) == 0x001dfff8u);
    CHECK(s2_calc_wrap_off(S2_IQ_DUMP_DST_N3, S2_IQ_CAPTURE_BYTES_N3,
                           (S2_IQ_DUMP_DST_N3 + S2_IQ_CAPTURE_BYTES_N3) | 1u) == 0u);
}

int main(void)
{
    test_compile_time_target_invariants();
    test_buildprop_detection();
    test_wrap_offset_g3_and_n3();

#ifdef TARGET_G3_1400
    const char *tag = "G3 (TARGET_G3_1400)";
#else
    const char *tag = "N3 (default)";
#endif
    printf("test_s2_shareram [%s]: %d checks, %d failures (%s)\n",
           tag, g_checks, g_failures, g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
