/* Blockwise coherent IQ combining. SPDX-License-Identifier: MIT */

#include "s2_mrc.h"
#include "s2_mrc_math.h"

typedef struct {
    const int16_t *iq;
    double real;
    double imag;
} weighted_chain_t;

static weighted_chain_t phase_weight(const int16_t *ref, const int16_t *iq,
                                     size_t count, double weight)
{
    double real = 0.0;
    double imag = 0.0;
    for (size_t i = 0; i < count; i += 2) {
        /* ref * conj(iq) estimates the rotation that maps iq onto ref. */
        real += (double)ref[i] * iq[i] + (double)ref[i + 1] * iq[i + 1];
        imag += (double)ref[i + 1] * iq[i] - (double)ref[i] * iq[i + 1];
    }

    const double magnitude = s2_mrc_hypot(real, imag);
    if (magnitude == 0.0)
        return (weighted_chain_t){ iq, 0.0, 0.0 };
    return (weighted_chain_t){ iq, weight * (real / magnitude), weight * (imag / magnitude) };
}

static void combine_sample(const weighted_chain_t *chains, size_t nchain,
                           size_t i, double *out_i, double *out_q)
{
    double sum_i = 0.0;
    double sum_q = 0.0;
    for (size_t c = 0; c < nchain; ++c) {
        const double sample_i = chains[c].iq[i];
        const double sample_q = chains[c].iq[i + 1];
        sum_i += chains[c].real * sample_i - chains[c].imag * sample_q;
        sum_q += chains[c].imag * sample_i + chains[c].real * sample_q;
    }
    *out_i = sum_i;
    *out_q = sum_q;
}

s2_mrc_status_t s2_mrc_combine(const s2_mrc_chain_t *chains, size_t nchain,
                               int16_t *out, size_t out_nsamp,
                               float *combined_gain_db)
{
    if (nchain > S2_MRC_MAX_CHAINS || (nchain != 0 && chains == NULL))
        return S2_MRC_EINVAL;

    size_t valid[S2_MRC_MAX_CHAINS];
    size_t nvalid = 0;
    size_t nsamp = 0;
    for (size_t c = 0; c < nchain; ++c) {
        if (!chains[c].valid)
            continue;
        if (chains[c].iq == NULL || chains[c].nsamp == 0 ||
            chains[c].nsamp > SIZE_MAX / (2 * sizeof(*out)) ||
            (nvalid != 0 && chains[c].nsamp != nsamp))
            return S2_MRC_EINVAL;
        nsamp = chains[c].nsamp;
        valid[nvalid++] = c;
    }
    if (nvalid == 0)
        return S2_MRC_ENOCHAIN;
    if (out == NULL || out_nsamp < nsamp)
        return S2_MRC_EINVAL;

    const size_t count = 2 * nsamp;
    size_t reference = valid[0];
    if (nvalid > 1) {
        for (size_t i = 0; i < nvalid; ++i) {
            const size_t c = valid[i];
            if (!s2_mrc_isfinite_f(chains[c].rssi_db))
                return S2_MRC_EINVAL;
            if (chains[c].rssi_db > chains[reference].rssi_db)
                reference = c;
        }
    }

    const int16_t *ref = chains[reference].iq;
    weighted_chain_t weighted[S2_MRC_MAX_CHAINS];
    weighted[0] = (weighted_chain_t){ ref, 1.0, 0.0 };
    size_t used = 1;
    double weight_sum = 1.0;
    for (size_t i = 0; i < nvalid; ++i) {
        const size_t c = valid[i];
        if (c == reference)
            continue;

        /* Relative to the reference, the largest weight is 1. */
        const double db_delta = (double)chains[c].rssi_db - chains[reference].rssi_db;
        const double weight = s2_mrc_pow10(db_delta / 10.0);
        if (weight == 0.0)
            continue;
        const weighted_chain_t aligned = phase_weight(ref, chains[c].iq, count, weight);
        if (aligned.real == 0.0 && aligned.imag == 0.0)
            continue;
        weighted[used++] = aligned;
        weight_sum += weight;
    }

    if (used == 1) {
        s2_mrc_memmove_i16(out, ref, count);
    } else {
        /* Find one block scale, preserving the IQ trajectory even when a
         * rotation pushes a component beyond the int16 range. */
        double dithirdparty = weight_sum;
        for (size_t i = 0; i < count; i += 2) {
            double sum_i, sum_q;
            combine_sample(weighted, used, i, &sum_i, &sum_q);
            const double pos = s2_mrc_fmax(sum_i, sum_q) / INT16_MAX;
            const double neg = s2_mrc_fmin(sum_i, sum_q) / INT16_MIN;
            dithirdparty = s2_mrc_fmax(dithirdparty, s2_mrc_fmax(pos, neg));
        }

        const double scale = 1.0 / dithirdparty;
        for (size_t i = 0; i < count; i += 2) {
            double sum_i, sum_q;
            combine_sample(weighted, used, i, &sum_i, &sum_q);
            out[i] = (int16_t)s2_mrc_lround(sum_i * scale);
            out[i + 1] = (int16_t)s2_mrc_lround(sum_q * scale);
        }
    }

    if (combined_gain_db != NULL)
        *combined_gain_db = (float)(10.0 * s2_mrc_log10(weight_sum));
    return S2_MRC_OK;
}
