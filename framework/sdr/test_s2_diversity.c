/*
 * test_s2_diversity.c — Host unit tests for Sparrow2 2-chain (N3) and 4-chain
 *                       (G3 "AUTO 4CH") antenna diversity selection controller.
 *
 * SPDX-License-Identifier: MIT
 *
 * Proves:
 *   1. G3 (e3t_zv902) gate via s2_buildprop_is_g3() enables 4 chains
 *      (ANT2, ANT3, RX0, RX1), while N3 (e3t_zv300) and unknown devices remain
 *      strictly 2-chain (ANT2/ANT3), bit-for-bit equivalent to upstream.
 *   2. 4-chain metric comparison (pure RSSI and RSSI + H-sync composite).
 *   3. Per-candidate +3 dB hysteresis (2 consecutive probes) & anti-flap.
 *   4. Immediate +6 dB switch and +1.2 dB unlock failover.
 *   5. Mute probe filtering (< 500), legacy AP hook fallback (ack check),
 *      partial probe resilience, reset semantics, and overflow safety.
 *
 * Build & run:
 *   gcc -std=c11 -O2 -Wall -Wextra -Werror test_s2_diversity.c -o test_s2_diversity && ./test_s2_diversity
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "s2_shareram.h"
#include "s2_diversity.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(expr) do {                                                        \
    g_checks++;                                                                 \
    if (!(expr)) {                                                              \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);         \
        g_failures++;                                                           \
    }                                                                           \
} while (0)

/* Verbatim reference of the legacy 2-chain N3 algorithm (s2_sdr_daemon.c pre-4CH) */
struct legacy_div_ref {
    unsigned int active_ant;
    unsigned int better_streak;
    unsigned int unlock_streak;
    unsigned int last_rms2;
    unsigned int last_rms3;
};

static void legacy_div_step(struct legacy_div_ref *ref,
                            unsigned int r2,
                            unsigned int r3,
                            int force_failover)
{
    unsigned int rmax = r2 > r3 ? r2 : r3;
    if (rmax < 500u) return;

    ref->last_rms2 = r2;
    ref->last_rms3 = r3;
    unsigned int cur_r = ref->active_ant ? r3 : r2;
    unsigned int alt_r = ref->active_ant ? r2 : r3;

    if (alt_r >= cur_r * 2u || (force_failover && alt_r * 100u >= cur_r * 115u)) {
        ref->active_ant ^= 1u;
        ref->better_streak = 0u;
        ref->unlock_streak = 0u;
    } else if (alt_r * 100u >= cur_r * 141u) {
        if (++ref->better_streak >= 2u) {
            ref->active_ant ^= 1u;
            ref->better_streak = 0u;
        }
    } else {
        ref->better_streak = 0u;
    }
}

static void test_device_gate_and_masks(void)
{
    const char *g3_prop = "ro.product.brand=DJI\nro.product.device=e3t_zv902\n";
    const char *n3_prop = "ro.product.brand=DJI\nro.product.device=e3t_zv300\n";
    const char *unk_prop = "ro.product.brand=DJI\nro.product.device=e3t_other\n";

    int is_g3  = s2_buildprop_is_g3(g3_prop);
    int is_n3  = s2_buildprop_is_g3(n3_prop);
    int is_unk = s2_buildprop_is_g3(unk_prop);

    CHECK(is_g3 == 1);
    CHECK(is_n3 == 0);
    CHECK(is_unk == -1);

    CHECK(s2_div_max_chains_for_device(is_g3)  == 4u);
    CHECK(s2_div_max_chains_for_device(is_n3)  == 2u);
    CHECK(s2_div_max_chains_for_device(is_unk) == 2u); /* fail-closed */

    /* Chain masks & labels */
    CHECK(s2_div_chain_mask(S2_CHAIN_ANT2) == 0x04u);
    CHECK(s2_div_chain_mask(S2_CHAIN_ANT3) == 0x08u);
    CHECK(s2_div_chain_mask(S2_CHAIN_RX0)  == 0x01u);
    CHECK(s2_div_chain_mask(S2_CHAIN_RX1)  == 0x02u);
    CHECK((S2_ANT_MASK_RX0 | S2_ANT_MASK_RX1)   == S2_ANT_MASK_RX01_PAIR);
    CHECK((S2_ANT_MASK_ANT2 | S2_ANT_MASK_ANT3) == S2_ANT_MASK_ANT23_PAIR);
    CHECK((S2_ANT_MASK_RX01_PAIR | S2_ANT_MASK_ANT23_PAIR) == 0x0fu);

    CHECK(strcmp(s2_div_chain_name(S2_CHAIN_ANT2), "A2") == 0);
    CHECK(strcmp(s2_div_chain_name(S2_CHAIN_ANT3), "A3") == 0);
    CHECK(strcmp(s2_div_chain_name(S2_CHAIN_RX0),  "R0") == 0);
    CHECK(strcmp(s2_div_chain_name(S2_CHAIN_RX1),  "R1") == 0);

    /* Manual/AUTO antenna mask resolution: G3 allows all 4, N3 strictly ANT2/ANT3 */
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_RX0, 1) == 0x01u);
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_RX1, 1) == 0x02u);
    CHECK(s2_div_manual_ant_mask(3u, S2_CHAIN_ANT2, 1) == 0x01u);
    CHECK(s2_div_manual_ant_mask(4u, S2_CHAIN_ANT2, 1) == 0x02u);
    CHECK(strcmp(s2_div_manual_ant_label(3u, 1), "RX0") == 0);
    CHECK(strcmp(s2_div_manual_ant_label(4u, 1), "RX1") == 0);

    /* N3 NEVER emits 0x01 or 0x02 even if passed out-of-range active_chain or manual 3/4 */
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_ANT2, 0) == 0x04u);
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_ANT3, 0) == 0x08u);
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_RX0,  0) == 0x04u);
    CHECK(s2_div_manual_ant_mask(0u, S2_CHAIN_RX1,  0) == 0x04u);
    CHECK(s2_div_manual_ant_mask(1u, S2_CHAIN_ANT2, 0) == 0x04u);
    CHECK(s2_div_manual_ant_mask(2u, S2_CHAIN_ANT2, 0) == 0x08u);
    CHECK(s2_div_manual_ant_mask(3u, S2_CHAIN_ANT2, 0) == 0x04u);
    CHECK(s2_div_manual_ant_mask(4u, S2_CHAIN_ANT2, 0) == 0x04u);
    CHECK(strcmp(s2_div_manual_ant_label(3u, 0), "ANT2") == 0);
    CHECK(strcmp(s2_div_manual_ant_label(4u, 0), "ANT2") == 0);
}

static void test_n3_path_strictly_two_chains_and_legacy_identical(void)
{
    int is_n3 = s2_buildprop_is_g3("ro.product.device=e3t_zv300\n");
    CHECK(is_n3 == 0);

    struct s2_diversity_ctx div;
    s2_div_init(&div, is_n3);
    CHECK(div.chain_count == 2u);
    CHECK(div.active_ant == S2_CHAIN_ANT2);

    /* Even if RX0/RX1 appear in metrics with massive RSSI, N3 MUST ignore them completely */
    struct s2_div_metrics m = {
        .rms_x100    = { 1500u, 1400u, 50000u, 60000u },
        .hsync_score = { 0u, 0u, 100u, 100u },
        .valid_mask  = 0x0fu,
        .has_hsync   = 0
    };
    CHECK(s2_div_update(&div, &m, 0) == 0);
    CHECK(div.active_ant == S2_CHAIN_ANT2);
    CHECK(div.last_rms[S2_CHAIN_RX0] == 0u);
    CHECK(div.last_rms[S2_CHAIN_RX1] == 0u);
    CHECK(div.last_valid_mask == 0x03u);

    /* Failover on N3 with massive RX0/RX1 still cannot select RX0/RX1 */
    CHECK(s2_div_update(&div, &m, 1) == 0);
    CHECK(div.active_ant == S2_CHAIN_ANT2);

    /* If only RX0/RX1 bits are set in valid_mask, N3 ignores the probe */
    struct s2_div_metrics m_rx01_only = {
        .rms_x100    = { 0u, 0u, 9000u, 9000u },
        .hsync_score = { 0u, 0u, 0u, 0u },
        .valid_mask  = 0x0cu,
        .has_hsync   = 0
    };
    CHECK(s2_div_update(&div, &m_rx01_only, 1) == 0);
    CHECK(div.active_ant == S2_CHAIN_ANT2);

    /* Lockstep equivalence proof against verbatim legacy 2-chain N3 algorithm */
    struct legacy_div_ref ref = { 0u, 0u, 3u, 0u, 0u };
    s2_div_init(&div, 0);
    div.unlock_streak = 3u;

    static const struct {
        unsigned int r2;
        unsigned int r3;
        int          failover;
    } seq[] = {
        {  200u,  499u, 0 }, /* muted probe -> ignored */
        { 1000u, 1300u, 0 }, /* +2.3 dB (< +3 dB) -> hold ANT2 */
        { 1000u, 1410u, 0 }, /* +3.0 dB probe 1 -> streak=1, stay ANT2 */
        { 1000u, 1390u, 0 }, /* drops below +3 dB -> streak reset */
        { 1000u, 1450u, 0 }, /* +3.2 dB probe 1 -> streak=1 */
        { 1000u, 1500u, 0 }, /* +3.5 dB probe 2 -> switch to ANT3 */
        { 1400u, 1000u, 0 }, /* +2.9 dB -> stay ANT3 */
        { 2000u, 1000u, 0 }, /* +6.0 dB -> immediate switch to ANT2 */
        { 1000u, 1140u, 1 }, /* failover +1.1 dB (< 1.15x) -> stay ANT2 */
        { 1000u, 1150u, 1 }, /* failover +1.2 dB (== 1.15x) -> immediate switch to ANT3 */
        {  400u,  300u, 1 }, /* muted failover -> ignored */
        { 1000u, 1000u, 0 }, /* tie -> hold ANT3 */
        { 2500u,  900u, 0 }, /* +8.9 dB -> immediate switch to ANT2 */
    };

    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        legacy_div_step(&ref, seq[i].r2, seq[i].r3, seq[i].failover);
        struct s2_div_metrics step_m = {
            .rms_x100    = { seq[i].r2, seq[i].r3, 99999u, 88888u },
            .hsync_score = { 0u, 0u, 0u, 0u },
            .valid_mask  = 0x0fu, /* deliberately set all 4 bits to verify N3 masks to 2CH */
            .has_hsync   = 0
        };
        (void)s2_div_update(&div, &step_m, seq[i].failover);
        CHECK(div.active_ant    == ref.active_ant);
        CHECK(div.better_streak == ref.better_streak);
        CHECK(div.unlock_streak == ref.unlock_streak);
        CHECK(div.last_rms[0]   == ref.last_rms2);
        CHECK(div.last_rms[1]   == ref.last_rms3);
        CHECK(div.active_ant    <  2u);
    }

    /* Reset must keep N3 at 2 chains */
    s2_div_reset(&div);
    CHECK(div.chain_count == 2u);
    CHECK(div.active_ant  == S2_CHAIN_ANT2);
}

static void test_g3_quadversity_4ch_rssi_selection(void)
{
    int is_g3 = s2_buildprop_is_g3("ro.product.device=e3t_zv902\n");
    CHECK(is_g3 == 1);

    struct s2_diversity_ctx div;
    s2_div_init(&div, is_g3);
    CHECK(div.chain_count == 4u);
    CHECK(div.active_ant  == S2_CHAIN_ANT2);

    /* 1. Immediate +6 dB switch picks the STRONGEST of multiple >=2x challengers (RX1 > RX0 > ANT3) */
    struct s2_div_metrics m1 = {
        .rms_x100   = { 1000u, 2100u, 2600u, 3200u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m1, 0) == 1);
    CHECK(div.active_ant   == S2_CHAIN_RX1);
    CHECK(div.switch_count == 1u);
    CHECK(div.last_rms[S2_CHAIN_RX0] == 2600u);
    CHECK(div.last_rms[S2_CHAIN_RX1] == 3200u);

    /* 2. Sub-hysteresis (< +3 dB) challenger does not switch */
    struct s2_div_metrics m2 = {
        .rms_x100   = { 2500u, 2600u, 4200u, 3000u }, /* RX0 is 1.40x (< 1.41x) */
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m2, 0) == 0);
    CHECK(div.active_ant == S2_CHAIN_RX1);
    CHECK(div.better_streak == 0u);

    /* 3. Per-candidate +3 dB hysteresis & anti-flap across different challengers:
     *    Probe A: RX0 leads RX1 by 1.50x -> pending=RX0, streak=1 (no switch)
     *    Probe B: ANT3 leads RX1 by 1.55x -> different challenger! pending=ANT3, streak=1 (no switch!)
     *    Probe C: ANT3 leads RX1 by 1.50x again -> same challenger, streak=2 -> switch to ANT3! */
    struct s2_div_metrics m3a = {
        .rms_x100   = { 2000u, 2100u, 4500u, 3000u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m3a, 0) == 0);
    CHECK(div.active_ant    == S2_CHAIN_RX1);
    CHECK(div.pending_ant   == S2_CHAIN_RX0);
    CHECK(div.better_streak == 1u);

    struct s2_div_metrics m3b = {
        .rms_x100   = { 2000u, 4650u, 3100u, 3000u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m3b, 0) == 0);
    CHECK(div.active_ant    == S2_CHAIN_RX1);
    CHECK(div.pending_ant   == S2_CHAIN_ANT3);
    CHECK(div.better_streak == 1u);

    struct s2_div_metrics m3c = {
        .rms_x100   = { 2000u, 4500u, 3100u, 3000u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m3c, 0) == 1);
    CHECK(div.active_ant    == S2_CHAIN_ANT3);
    CHECK(div.better_streak == 0u);
    CHECK(div.switch_count  == 2u);

    /* 4. Failover (+1.2 dB) picks the strongest among all 3 alternates (RX0) */
    div.unlock_streak = 2u;
    struct s2_div_metrics m4 = {
        .rms_x100   = { 2300u, 2000u, 2400u, 2100u }, /* RX0=1.20x > ANT2=1.15x */
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m4, 1) == 1);
    CHECK(div.active_ant    == S2_CHAIN_RX0);
    CHECK(div.unlock_streak == 0u);
    CHECK(div.switch_count  == 3u);

    /* 5. Mute probe (< 500 across all 4 chains) is ignored without disturbing state */
    struct s2_div_metrics m_mute = {
        .rms_x100   = { 499u, 100u, 50u, 450u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_mute, 1) == 0);
    CHECK(div.active_ant == S2_CHAIN_RX0);
    CHECK(div.last_rms[S2_CHAIN_RX0] == 2400u);

    /* 6. Reset on G3 preserves 4-chain capability */
    s2_div_reset(&div);
    CHECK(div.chain_count == 4u);
    CHECK(div.active_ant  == S2_CHAIN_ANT2);
    CHECK(div.switch_count == 0u);
}

static void test_g3_hsync_composite_scoring(void)
{
    struct s2_diversity_ctx div;
    s2_div_init(&div, 1);

    /* Active ANT2 has strong RF interferer (RMS=2400) but ZERO H-sync (score=600).
     * RX0 has weaker RF (RMS=1500) but clean H-sync=100 (score=1500, 2.5x > +6 dB).
     * Must switch immediately to RX0! */
    struct s2_div_metrics m_intf = {
        .rms_x100    = { 2400u, 2200u, 1500u, 1100u },
        .hsync_score = {    0u,    0u,  100u,   80u },
        .valid_mask  = 0x0fu,
        .has_hsync   = 1
    };
    CHECK(s2_div_chain_score(2400u,   0u, 1) ==  600u);
    CHECK(s2_div_chain_score(1500u, 100u, 1) == 1500u);
    CHECK(s2_div_update(&div, &m_intf, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_RX0);
    CHECK(div.last_hsync[S2_CHAIN_RX0] == 100u);

    /* Equal H-sync (80 on all 4): preserves exact +3 dB hysteresis ratios */
    struct s2_div_metrics m_eq_low = {
        .rms_x100    = { 1000u, 1000u, 1000u, 1390u }, /* 1.39x < 1.41x */
        .hsync_score = {   80u,   80u,   80u,   80u },
        .valid_mask  = 0x0fu,
        .has_hsync   = 1
    };
    CHECK(s2_div_update(&div, &m_eq_low, 0) == 0);
    CHECK(div.active_ant == S2_CHAIN_RX0);

    struct s2_div_metrics m_eq_hi = {
        .rms_x100    = { 1000u, 1000u, 1000u, 1450u }, /* 1.45x >= 1.41x */
        .hsync_score = {   80u,   80u,   80u,   80u },
        .valid_mask  = 0x0fu,
        .has_hsync   = 1
    };
    CHECK(s2_div_update(&div, &m_eq_hi, 0) == 0); /* probe 1 -> streak=1 */
    CHECK(div.active_ant == S2_CHAIN_RX0);
    CHECK(s2_div_update(&div, &m_eq_hi, 0) == 1); /* probe 2 -> switch to RX1 */
    CHECK(div.active_ant == S2_CHAIN_RX1);

    /* All chains unlocked (hsync=0 everywhere): falls back cleanly to strongest RSSI */
    struct s2_div_metrics m_nolock = {
        .rms_x100    = { 3000u, 1000u, 1000u, 1000u },
        .hsync_score = {    0u,    0u,    0u,    0u },
        .valid_mask  = 0x0fu,
        .has_hsync   = 1
    };
    CHECK(s2_div_update(&div, &m_nolock, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_ANT2);
}

static void test_legacy_hook_ack_and_partial_probe_fallback(void)
{
    /* AP hook echo-ack verification */
    CHECK(s2_div_scan_ack_matches(0x00000a3bu, 0u) == 1);      /* default a2=0 always ok */
    CHECK(s2_div_scan_ack_matches(0x00030a3bu, 0x03u) == 1);   /* updated G3 hook acked 0x03 */
    CHECK(s2_div_scan_ack_matches(0x00000a3bu, 0x03u) == 0);   /* legacy hook ignored a2! */
    CHECK(s2_div_scan_ack_matches(0x000c0a3bu, 0x03u) == 0);   /* wrong mask echoed */

    /* G3 daemon running against legacy AP hook (only ANT2/ANT3 valid_mask = 0x03):
     * works seamlessly across ANT2/ANT3 without corrupting RX0/RX1 */
    struct s2_diversity_ctx div;
    s2_div_init(&div, 1);

    struct s2_div_metrics m_23_only = {
        .rms_x100   = { 1000u, 2200u, 9999u, 9999u },
        .valid_mask = 0x03u, /* RX0/RX1 not valid */
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_23_only, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_ANT3);
    CHECK(div.last_rms[S2_CHAIN_RX0] == 0u);

    /* If active is RX0 and a subsequent RX0/RX1 probe transiently fails (valid_mask=0x03):
     * - normal probe holds RX0 (does not panic-switch)
     * - force_failover switches cleanly to best valid chain (ANT3) */
    struct s2_div_metrics m_to_rx0 = {
        .rms_x100   = { 1000u, 1000u, 3000u, 1000u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_to_rx0, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_RX0);

    CHECK(s2_div_update(&div, &m_23_only, 0) == 0); /* normal probe: hold RX0 */
    CHECK(div.active_ant == S2_CHAIN_RX0);
    CHECK(s2_div_update(&div, &m_23_only, 1) == 1); /* failover: move to ANT3 */
    CHECK(div.active_ant == S2_CHAIN_ANT3);
}

static void test_overflow_and_dead_chain_edge_cases(void)
{
    struct s2_diversity_ctx div;
    s2_div_init(&div, 1);

    /* Dead active chain (rms=0) switches immediately to any live chain >= 500 */
    struct s2_div_metrics m_dead = {
        .rms_x100   = { 0u, 0u, 800u, 600u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_dead, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_RX0);

    /* Very large RMS values (would overflow 32-bit * 141 without 64-bit math) */
    struct s2_div_metrics m_big = {
        .rms_x100   = { 40000000u, 40000000u, 50000000u, 75000000u }, /* RX1 = 1.50x RX0 */
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_big, 0) == 0); /* probe 1 */
    CHECK(s2_div_update(&div, &m_big, 0) == 1); /* probe 2 -> RX1 */
    CHECK(div.active_ant == S2_CHAIN_RX1);

    /* Exact tie prefers lower index (ANT2 over ANT3/RX0/RX1) during +6 dB switch */
    struct s2_div_metrics m_tie = {
        .rms_x100   = { 3000u, 3000u, 3000u, 1000u },
        .valid_mask = 0x0fu,
        .has_hsync  = 0
    };
    CHECK(s2_div_update(&div, &m_tie, 0) == 1);
    CHECK(div.active_ant == S2_CHAIN_ANT2);
}

int main(void)
{
    test_device_gate_and_masks();
    test_n3_path_strictly_two_chains_and_legacy_identical();
    test_g3_quadversity_4ch_rssi_selection();
    test_g3_hsync_composite_scoring();
    test_legacy_hook_ack_and_partial_probe_fallback();
    test_overflow_and_dead_chain_edge_cases();

    printf("test_s2_diversity: %d checks, %d failures (%s)\n",
           g_checks, g_failures, g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
