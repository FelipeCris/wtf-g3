/* Host tests for blockwise IQ combining. SPDX-License-Identifier: MIT */

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "s2_mrc.h"

static int checks;
static int failures;

#define CHECK(expr) do {                                               \
    const int passed = (expr);                                        \
    ++checks;                                                         \
    failures += !passed;                                              \
    printf("%s %s:%d: %s\n", passed ? "PASS" : "FAIL",                \
           __FILE__, __LINE__, #expr);                                 \
} while (0)

enum { NOISY_NSAMP = 16384 };
static int16_t clean_iq[2 * NOISY_NSAMP];
static int16_t noisy_iq[S2_MRC_MAX_CHAINS][2 * NOISY_NSAMP];
static int16_t combined_iq[2 * NOISY_NSAMP];

static int noise_sample(uint32_t *seed)
{
    *seed = *seed * UINT32_C(1664525) + UINT32_C(1013904223);
    return (int)(*seed >> 20) - 2048;
}

static double snr_db(const int16_t *measured, const int16_t *signal)
{
    double signal_power = 0.0;
    double noise_power = 0.0;
    for (size_t i = 0; i < 2 * NOISY_NSAMP; ++i) {
        const double error = (double)measured[i] - signal[i];
        noise_power += error * error;
        signal_power += (double)signal[i] * signal[i];
    }
    return 10.0 * log10(signal_power / noise_power);
}

static void test_combining_gain(size_t nchain)
{
    const int16_t tone[] = { 1200, 600, -600, 1200, -1200, -600, 600, -1200 };
    s2_mrc_chain_t chains[S2_MRC_MAX_CHAINS];
    uint32_t seed = UINT32_C(0x12345678);
    double best_snr = -DBL_MAX;
    for (size_t i = 0; i < 2 * NOISY_NSAMP; ++i)
        clean_iq[i] = tone[i % (sizeof(tone) / sizeof(tone[0]))];

    for (size_t ch = 0; ch < nchain; ++ch) {
        for (size_t i = 0; i < 2 * NOISY_NSAMP; ++i)
            noisy_iq[ch][i] = (int16_t)(clean_iq[i] + noise_sample(&seed));
        chains[ch] = (s2_mrc_chain_t){ noisy_iq[ch], NOISY_NSAMP, -62.0f, 1 };
        const double chain_snr = snr_db(noisy_iq[ch], clean_iq);
        if (chain_snr > best_snr)
            best_snr = chain_snr;
    }

    float predicted = 0.0f;
    CHECK(s2_mrc_combine(chains, nchain, combined_iq, NOISY_NSAMP, &predicted) == S2_MRC_OK);
    const double expected = 10.0 * log10((double)nchain);
    const double measured = snr_db(combined_iq, clean_iq) - best_snr;
    printf("%zu chains: measured %.3f dB, theoretical %.3f dB (best chain %.3f dB SNR)\n",
           nchain, measured, predicted, best_snr);
    CHECK(fabs(measured - expected) < 0.30);
    CHECK(fabs(predicted - expected) < 0.001);
}

static void test_phase_and_reference(void)
{
    /* Lower-RSSI chain is first, rotated by +atan2(4,3) from the reference. */
    const int16_t rotated[] = { 600, 800, -800, 600, -600, -800, 800, -600 };
    const int16_t reference[] = { 1000, 0, 0, 1000, -1000, 0, 0, -1000 };
    const int16_t inverted[] = { -1000, 0, 0, -1000, 1000, 0, 0, 1000 };
    const s2_mrc_chain_t chains[] = {
        { rotated, 4, -55.0f, 1 }, { reference, 4, -52.0f, 1 },
        { inverted, 4, -61.0f, 1 },
    };
    int16_t out[8] = { 0 };
    CHECK(s2_mrc_combine(chains, 3, out, 4, NULL) == S2_MRC_OK);
    CHECK(memcmp(out, reference, sizeof(out)) == 0);
}

static void test_weights_and_in_place(void)
{
    int16_t strong[] = { 1000, 0, 1000, 0 };
    const int16_t weak[] = { 1000, 0, 3200, 0 };
    const s2_mrc_chain_t chains[] = { { strong, 2, 0.0f, 1 }, { weak, 2, -10.0f, 1 } };
    float gain = 0.0f;
    CHECK(s2_mrc_combine(chains, 2, strong, 2, &gain) == S2_MRC_OK);
    CHECK(strong[0] == 1000 && strong[1] == 0 && strong[2] == 1200 && strong[3] == 0);
    CHECK(fabs(gain - 10.0 * log10(1.1)) < 0.001);
}

static void test_block_renormalization(void)
{
    /* The strongest chain has only one pilot. The peer's later peaks can
     * exceed full scale after a 45-degree rotation even with unit total weight. */
    const int16_t reference[] = { 1000, 0, 0, 0, 0, 0, 0, 0 };
    const int16_t rotated[] = { 1000, 1000, -32768, -32768, 16384, 16384, 32767, 32767 };
    const s2_mrc_chain_t chains[] = { { reference, 4, 0.0f, 1 }, { rotated, 4, 0.0f, 1 } };
    int16_t out[8] = { 0 };

    /* With two equal weights this block stays within full scale. Two peers
     * make the rotated contribution 2/3, still within range. Three reach 3/4. */
    const s2_mrc_chain_t four[] = { chains[0], chains[1], chains[1], chains[1] };
    CHECK(s2_mrc_combine(four, 4, out, 4, NULL) == S2_MRC_OK);
    CHECK(out[2] == INT16_MIN && out[4] == 16384 && out[6] == INT16_MAX);
    CHECK(out[1] == 0 && out[3] == 0 && out[5] == 0 && out[7] == 0);
    CHECK(out[0] >= 1235 && out[0] <= 1237);

    const int16_t positive[] = { 1000, 1000, 32767, 32767, 16384, 16384, 0, 0 };
    const s2_mrc_chain_t positive_four[] = {
        chains[0], { positive, 4, 0.0f, 1 }, { positive, 4, 0.0f, 1 }, { positive, 4, 0.0f, 1 },
    };
    CHECK(s2_mrc_combine(positive_four, 4, out, 4, NULL) == S2_MRC_OK);
    CHECK(out[2] == INT16_MAX && out[4] == 16384);
}

static void test_degenerate_blocks(void)
{
    const int16_t input[] = { INT16_MIN, INT16_MAX, -76, 82 };
    const int16_t zero[4] = { 0 };
    int16_t out[5] = { 0, 0, 0, 0, 9 };
    float gain = -1.0f;
    s2_mrc_chain_t chains[] = { { NULL, 1, NAN, 0 }, { input, 2, NAN, 1 } };

    CHECK(s2_mrc_combine(chains, 2, out, 2, &gain) == S2_MRC_OK);
    CHECK(memcmp(out, input, sizeof(input)) == 0 && out[4] == 9 && gain == 0.0f);

    gain = 9.0f;
    CHECK(s2_mrc_combine(chains, 2, out, 1, &gain) == S2_MRC_EINVAL);
    CHECK(s2_mrc_combine(chains, 2, NULL, 2, NULL) == S2_MRC_EINVAL);
    CHECK(s2_mrc_combine(NULL, 1, out, 2, NULL) == S2_MRC_EINVAL);
    CHECK(s2_mrc_combine(chains, S2_MRC_MAX_CHAINS + 1, out, 2, NULL) == S2_MRC_EINVAL);
    CHECK(s2_mrc_combine(NULL, 0, out, 2, NULL) == S2_MRC_ENOCHAIN);
    chains[1].valid = 0;
    CHECK(s2_mrc_combine(chains, 2, out, 2, NULL) == S2_MRC_ENOCHAIN);

    chains[1] = (s2_mrc_chain_t){ input, 0, 0.0f, 1 };
    CHECK(s2_mrc_combine(chains, 2, out, 2, NULL) == S2_MRC_EINVAL);
    chains[1].nsamp = SIZE_MAX;
    CHECK(s2_mrc_combine(chains, 2, out, SIZE_MAX, NULL) == S2_MRC_EINVAL);
    chains[1].nsamp = 2;
    chains[0].valid = 1;
    CHECK(s2_mrc_combine(chains, 2, out, 2, NULL) == S2_MRC_EINVAL);
    chains[0].iq = input;
    CHECK(s2_mrc_combine(chains, 2, out, 2, NULL) == S2_MRC_EINVAL);
    chains[0].nsamp = 2;
    CHECK(s2_mrc_combine(chains, 2, out, 2, &gain) == S2_MRC_EINVAL);
    CHECK(memcmp(out, input, sizeof(input)) == 0 && out[4] == 9 && gain == 9.0f);

    chains[1].rssi_db = 0.0f;
    chains[0] = (s2_mrc_chain_t){ zero, 2, -10.0f, 1 };
    CHECK(s2_mrc_combine(chains, 2, out, 2, &gain) == S2_MRC_OK);
    CHECK(memcmp(out, input, sizeof(input)) == 0 && gain == 0.0f);

    chains[0] = (s2_mrc_chain_t){ input, 2, -FLT_MAX, 1 };
    CHECK(s2_mrc_combine(chains, 2, out, 2, &gain) == S2_MRC_OK);
    CHECK(memcmp(out, input, sizeof(input)) == 0 && gain == 0.0f);
}

int main(void)
{
    test_combining_gain(4);
    test_combining_gain(2);
    test_phase_and_reference();
    test_weights_and_in_place();
    test_block_renormalization();
    test_degenerate_blocks();

    printf("test_s2_mrc: %d checks, %d failures (%s)\n",
           checks, failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
