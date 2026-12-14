/*
 * s2_diversity.h — Sparrow2 automatic antenna diversity controller
 *                  (2-chain N3 preserved upstream; 4-chain "AUTO 4CH" on G3)
 *
 * SPDX-License-Identifier: MIT
 *
 * Freestanding header (zero libc / stdint includes) shared across:
 *   - framework/sdr/s2_sdr_daemon.c (aarch64 -nostdlib)
 *   - framework/sdr/test_s2_diversity.c (host unit tests)
 *
 * Hardware scope & RE evidence:
 *   - DJI Goggles 3 (e3t_zv902, fw 01.00.1400 / 01.00.1600):
 *       All 4 RXDFE0..3 chains (0x520410b8..40b8) tick at 1000 Hz and receive
 *       5.8 GHz analog FPV (ant=0x03 RXDFE0+1 and ant=0x0c RXDFE2+3 verified
 *       live in framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:90).
 *       Device detection is gated strictly via s2_buildprop_is_g3() == 1.
 *   - DJI Goggles N3 (e3t_zv300, fw 01.00.0900):
 *       Only RXDFE2 (0x04) and RXDFE3 (0x08) are active; RXDFE0/1 stay idle
 *       (+0xb8 == 0, rxdfe-and-iq-streaming.md:34). N3 MUST remain strictly
 *       2-chain (ANT2/ANT3), identical to upstream.
 *
 * Conceptual reference (cited, NOT copied):
 *   - 4-chain selection ("AUTO 4CH") with RSSI + H-sync quality concept
 *     referenced from AnalG3N (MIT, author 0x796935,
 *     https://codeberg.org/yi5/AnalG3N; see docs/temas/ANALG3N_ANALISIS_GEMINI.md:124).
 *     Implementation below is clean-room original code.
 *
 * TODO(hw-verify):
 *   - Single-chain masks 0x01 (RXDFE0 / RX0) and 0x02 (RXDFE1 / RX1) are
 *     inferred from the live-verified 4-bit ant_mask field (0x03 = RXDFE0+1,
 *     0x04 = ANT2, 0x08 = ANT3, 0x0c = ANT2+3). Confirm on live G3 hardware:
 *       1) Single-chain capture packing (un-duplicated 15.36 MSPS) for 0x01/0x02.
 *       2) Word0=RXDFE0 / Word1=RXDFE1 ordering in CMD_SCAN_CH(a2=0x03).
 *
 * TODO(mrc):
 *   - This iteration implements 4-chain SELECTION only (picks 1 best chain).
 *   - Coherent MRC (Maximum Ratio Combining, e.g. dual-chain conjugate-product
 *     combining on Cortex-M7 across ANT2+ANT3 and/or RX0+RX1) is deferred to a
 *     subsequent iteration.
 */

#ifndef WTFG3_S2_DIVERSITY_H
#define WTFG3_S2_DIVERSITY_H

/* Chain count limits */
#define S2_DIV_MAX_CHAINS        4u
#define S2_DIV_CHAINS_N3         2u /* N3 (e3t_zv300) & unknown default: ANT2/ANT3 only */
#define S2_DIV_CHAINS_G3         4u /* G3 (e3t_zv902): ANT2, ANT3, RX0, RX1 */

/* Canonical chain indices (0..1 preserve N3/legacy ANT2/ANT3 indices identically) */
#define S2_CHAIN_ANT2            0u /* RXDFE2, ant_mask 0x04 */
#define S2_CHAIN_ANT3            1u /* RXDFE3, ant_mask 0x08 */
#define S2_CHAIN_RX0             2u /* RXDFE0, ant_mask 0x01 (G3-only) */
#define S2_CHAIN_RX1             3u /* RXDFE1, ant_mask 0x02 (G3-only) */

/* RXDFE_DUMP_CTRL 4-bit ant_mask values */
#define S2_ANT_MASK_RX0          0x01u /* TODO(hw-verify): inferred from 0x03 = RXDFE0+1 */
#define S2_ANT_MASK_RX1          0x02u /* TODO(hw-verify): inferred from 0x03 = RXDFE0+1 */
#define S2_ANT_MASK_RX01_PAIR    0x03u /* Live-verified G3 pair RXDFE0+RXDFE1 */
#define S2_ANT_MASK_ANT2         0x04u /* Live-verified single ANT2 (RXDFE2) */
#define S2_ANT_MASK_ANT3         0x08u /* Live-verified single ANT3 (RXDFE3) */
#define S2_ANT_MASK_ANT23_PAIR   0x0cu /* Live-verified pair ANT2+ANT3 (RXDFE2+RXDFE3) */

/* Switching thresholds (preserved identical to legacy 2-chain controller) */
#define S2_DIV_MUTE_RMS_MIN      500u /* Ignore O4 idle-scan 60 ms OFF muted probes */
#define S2_DIV_INSTANT_MULT      2u   /* >= +6 dB (2.00x): immediate switch */
#define S2_DIV_HYST_PCT          141u /* >= +3 dB (1.41x): switch after HYST_PROBES */
#define S2_DIV_FAILOVER_PCT      115u /* >= +1.2 dB (1.15x): immediate switch on failover */
#define S2_DIV_HYST_PROBES       2u   /* Consecutive +3 dB probes required for same candidate */

/* H-sync composite scoring floor (25%..100% weight when has_hsync == 1) */
#define S2_DIV_HSYNC_BASE_PCT    25u
#define S2_DIV_HSYNC_SPAN_PCT    75u

struct s2_div_metrics {
    unsigned int rms_x100[S2_DIV_MAX_CHAINS];    /* On-die RMS * 100 per chain [A2,A3,R0,R1] */
    unsigned int hsync_score[S2_DIV_MAX_CHAINS]; /* Optional H-sync quality 0..100 per chain */
    unsigned int valid_mask;                     /* Bit i set if chain i was measured */
    int          has_hsync;                      /* 0 = pure RSSI, 1 = RSSI + H-sync weighted */
};

struct s2_diversity_ctx {
    unsigned int chain_count;                    /* 2 on N3/default, 4 on G3 (e3t_zv902) */
    unsigned int active_ant;                     /* 0=ANT2, 1=ANT3, 2=RX0 (G3), 3=RX1 (G3) */
    unsigned int pending_ant;                    /* Candidate accumulating +3 dB hysteresis */
    unsigned int probe_ctr;                      /* Frame counter between periodic probes */
    unsigned int better_streak;                  /* Consecutive +3 dB probes for pending_ant */
    unsigned int unlock_streak;                  /* Consecutive unlocked non-mute frames */
    unsigned int switch_count;                   /* Total switches performed since reset */
    unsigned int last_valid_mask;                /* Valid chain bitmask on last non-mute probe */
    unsigned int rx01_probe_supported;           /* G3: 1 if AP hook acked a2=0x03, 0 if legacy */
    unsigned int last_rms[S2_DIV_MAX_CHAINS];    /* Last non-mute RMS x100 per chain */
    unsigned int last_hsync[S2_DIV_MAX_CHAINS];  /* Last H-sync score (0..100) per chain */
};

/* Fail-closed G3-only gate: 4 chains ONLY for confirmed G3 (s2_buildprop_is_g3() == 1). */
static inline unsigned int s2_div_max_chains_for_device(int is_g3)
{
    return (is_g3 == 1) ? S2_DIV_CHAINS_G3 : S2_DIV_CHAINS_N3;
}

static inline unsigned int s2_div_chain_mask(unsigned int chain_idx)
{
    switch (chain_idx) {
    case S2_CHAIN_ANT2: return S2_ANT_MASK_ANT2;
    case S2_CHAIN_ANT3: return S2_ANT_MASK_ANT3;
    case S2_CHAIN_RX0:  return S2_ANT_MASK_RX0;
    case S2_CHAIN_RX1:  return S2_ANT_MASK_RX1;
    default:            return S2_ANT_MASK_ANT2;
    }
}

static inline const char *s2_div_chain_name(unsigned int chain_idx)
{
    switch (chain_idx) {
    case S2_CHAIN_ANT2: return "A2";
    case S2_CHAIN_ANT3: return "A3";
    case S2_CHAIN_RX0:  return "R0";
    case S2_CHAIN_RX1:  return "R1";
    default:            return "A2";
    }
}

/*
 * Resolve hardware ant_mask for manual/AUTO antenna selection:
 *   ant_sel: 0=AUTO, 1=ANT2, 2=ANT3, 3=RX0 (G3-only), 4=RX1 (G3-only).
 * On N3 (is_g3 != 1), RX0/RX1 are never selected (falls back safely to ANT2).
 */
static inline unsigned int s2_div_manual_ant_mask(unsigned int ant_sel,
                                                  unsigned int active_chain,
                                                  int is_g3)
{
    unsigned int max_c = s2_div_max_chains_for_device(is_g3);
    if (ant_sel == 0u) {
        unsigned int idx = (active_chain < max_c) ? active_chain : S2_CHAIN_ANT2;
        return s2_div_chain_mask(idx);
    }
    if (ant_sel == 1u) return S2_ANT_MASK_ANT2;
    if (ant_sel == 2u) return S2_ANT_MASK_ANT3;
    if (is_g3 == 1) {
        if (ant_sel == 3u) return S2_ANT_MASK_RX0;
        if (ant_sel == 4u) return S2_ANT_MASK_RX1;
    }
    return S2_ANT_MASK_ANT2;
}

static inline const char *s2_div_manual_ant_label(unsigned int ant_sel, int is_g3)
{
    if (ant_sel == 2u) return "ANT3";
    if (is_g3 == 1) {
        if (ant_sel == 3u) return "RX0";
        if (ant_sel == 4u) return "RX1";
    }
    return "ANT2";
}

/*
 * Verify whether a G3 CMD_SCAN_CH response honored a requested non-zero a2 mask.
 * Updated G3 AP hooks echo the honored 4-bit ant_mask in res[0] bits [23:16].
 * Legacy hooks (and N3 hooks) leave bits [23:16] == 0, preventing RX0/RX1
 * readings from being silently aliased with ANT2/ANT3 data.
 */
static inline int s2_div_scan_ack_matches(unsigned int res0_word, unsigned int expected_mask)
{
    unsigned int req = expected_mask & 0x0fu;
    if (req == 0u) return 1;
    return (((res0_word >> 16) & 0x0fu) == req) ? 1 : 0;
}

/*
 * Composite chain quality score (integer-only, freestanding):
 *   - has_hsync == 0 (pure CMD_SCAN_CH RSSI): returns rms_x100 verbatim.
 *   - has_hsync != 0 (RSSI + H-sync): scales rms_x100 by 25%..100% linearly
 *     with hsync_score in [0..100]. Equal H-sync chains keep exact dB ratios,
 *     while a locked CVBS chain (hsync=100, 100%) beats an unlocked interferer
 *     (hsync=0, 25%) up to +12 dB (4x RMS) stronger.
 */
static inline unsigned int s2_div_chain_score(unsigned int rms_x100,
                                              unsigned int hsync_score,
                                              int has_hsync)
{
    if (!has_hsync) return rms_x100;
    unsigned int h = (hsync_score > 100u) ? 100u : hsync_score;
    unsigned int weight = S2_DIV_HSYNC_BASE_PCT + (h * S2_DIV_HSYNC_SPAN_PCT) / 100u;
    return (unsigned int)(((unsigned long long)rms_x100 * (unsigned long long)weight) / 100ULL);
}

static inline void s2_div_reset(struct s2_diversity_ctx *div)
{
    unsigned int saved_chains = div->chain_count;
    if (saved_chains != S2_DIV_CHAINS_G3) {
        saved_chains = S2_DIV_CHAINS_N3;
    }
    div->chain_count          = saved_chains;
    div->active_ant           = S2_CHAIN_ANT2;
    div->pending_ant          = S2_CHAIN_ANT2;
    div->probe_ctr            = 0u;
    div->better_streak        = 0u;
    div->unlock_streak        = 0u;
    div->switch_count         = 0u;
    div->last_valid_mask      = 0u;
    div->rx01_probe_supported = 0u;
    for (unsigned int i = 0u; i < S2_DIV_MAX_CHAINS; i++) {
        div->last_rms[i]   = 0u;
        div->last_hsync[i] = 0u;
    }
}

static inline void s2_div_init(struct s2_diversity_ctx *div, int is_g3)
{
    div->chain_count = s2_div_max_chains_for_device(is_g3);
    s2_div_reset(div);
}

/*
 * Pure 2-chain / 4-chain diversity selection step.
 * Returns 1 if active_ant switched, 0 otherwise.
 *
 * Guarantees:
 *   - Only chains in [0 .. chain_count - 1] with valid_mask bit set are eligible.
 *   - On N3 (chain_count == 2, has_hsync == 0), every threshold and transition
 *     is mathematically identical to the legacy 2-chain ANT2/ANT3 controller.
 *   - On G3 (chain_count == 4), selects the highest-scoring alternate among all
 *     eligible chains with per-candidate hysteresis (pending_ant) to prevent
 *     multi-chain ping-pong, plus immediate +6 dB or failover (+1.2 dB) switch.
 *   - TODO(mrc): replace/augment selection with MRC mode in a future iteration.
 */
static inline int s2_div_update(struct s2_diversity_ctx *div,
                                const struct s2_div_metrics *m,
                                int force_failover)
{
    if (!div || !m) return 0;

    unsigned int limit = div->chain_count;
    if (limit < S2_DIV_CHAINS_N3) limit = S2_DIV_CHAINS_N3;
    if (limit > S2_DIV_MAX_CHAINS) limit = S2_DIV_MAX_CHAINS;
    if (div->active_ant >= limit) {
        div->active_ant    = S2_CHAIN_ANT2;
        div->pending_ant   = S2_CHAIN_ANT2;
        div->better_streak = 0u;
    }

    unsigned int allowed_mask = (1u << limit) - 1u;
    unsigned int eff_mask     = m->valid_mask & allowed_mask;
    if (eff_mask == 0u) return 0;

    /* Ignore O4 idle-scan 60 ms OFF muted probes */
    unsigned int rmax = 0u;
    for (unsigned int i = 0u; i < limit; i++) {
        if ((eff_mask & (1u << i)) && m->rms_x100[i] > rmax) {
            rmax = m->rms_x100[i];
        }
    }
    if (rmax < S2_DIV_MUTE_RMS_MIN) return 0;

    /* Record telemetry for valid chains in this non-mute probe */
    div->last_valid_mask = eff_mask;
    unsigned int scores[S2_DIV_MAX_CHAINS];
    for (unsigned int i = 0u; i < limit; i++) {
        if (eff_mask & (1u << i)) {
            div->last_rms[i] = m->rms_x100[i];
            if (m->has_hsync) {
                div->last_hsync[i] = (m->hsync_score[i] > 100u) ? 100u : m->hsync_score[i];
            }
            scores[i] = s2_div_chain_score(m->rms_x100[i], m->hsync_score[i], m->has_hsync);
        } else {
            scores[i] = 0u;
        }
    }

    /* Find highest-scoring valid alternate chain (strict '>' prefers lower idx on ties) */
    int          have_alt       = 0;
    unsigned int best_alt       = div->active_ant;
    unsigned int best_alt_score = 0u;
    unsigned int best_alt_rms   = 0u;
    for (unsigned int i = 0u; i < limit; i++) {
        if (i == div->active_ant) continue;
        if ((eff_mask & (1u << i)) == 0u) continue;
        if (!have_alt || scores[i] > best_alt_score) {
            have_alt       = 1;
            best_alt       = i;
            best_alt_score = scores[i];
            best_alt_rms   = m->rms_x100[i];
        }
    }

    if (!have_alt) {
        div->better_streak = 0u;
        div->pending_ant   = div->active_ant;
        return 0;
    }

    /* If the active chain itself was not measured in this probe (e.g. transient
     * second-pair probe error on G3), hold on normal probes; allow failover if
     * the caller requested force_failover and an alternate has live RF. */
    if ((eff_mask & (1u << div->active_ant)) == 0u) {
        if (force_failover && best_alt_rms >= S2_DIV_MUTE_RMS_MIN) {
            div->active_ant    = best_alt;
            div->pending_ant   = best_alt;
            div->better_streak = 0u;
            div->unlock_streak = 0u;
            div->switch_count++;
            return 1;
        }
        return 0;
    }

    unsigned long long cur_s = (unsigned long long)scores[div->active_ant];
    unsigned long long alt_s = (unsigned long long)best_alt_score;

    if ((alt_s > 0ULL && alt_s >= cur_s * (unsigned long long)S2_DIV_INSTANT_MULT) ||
        (force_failover && alt_s > 0ULL &&
         alt_s * 100ULL >= cur_s * (unsigned long long)S2_DIV_FAILOVER_PCT)) {
        /* Immediate switch on >= +6 dB advantage or failover (>= +1.2 dB) */
        div->active_ant    = best_alt;
        div->pending_ant   = best_alt;
        div->better_streak = 0u;
        div->unlock_streak = 0u;
        div->switch_count++;
        return 1;
    }

    if (alt_s > 0ULL && alt_s * 100ULL >= cur_s * (unsigned long long)S2_DIV_HYST_PCT) {
        /* +3 dB hysteresis: require 2 consecutive probes for the SAME candidate */
        if (div->better_streak > 0u && div->pending_ant == best_alt) {
            if (++div->better_streak >= S2_DIV_HYST_PROBES) {
                div->active_ant    = best_alt;
                div->pending_ant   = best_alt;
                div->better_streak = 0u;
                div->switch_count++;
                return 1;
            }
        } else {
            div->pending_ant   = best_alt;
            div->better_streak = 1u;
        }
        return 0;
    }

    div->better_streak = 0u;
    div->pending_ant   = div->active_ant;
    return 0;
}

#endif /* WTFG3_S2_DIVERSITY_H */
