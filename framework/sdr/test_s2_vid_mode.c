/* Host tests for field timing and standard changes. SPDX-License-Identifier: MIT */

#include <limits.h>
#include <math.h>
#include <stdio.h>

#include "s2_vid_mode.h"

static int checks;
static int failures;

#define CHECK(expr) do {                                               \
    const int passed = (expr);                                        \
    ++checks;                                                         \
    failures += !passed;                                              \
    printf("%s %s:%d: %s\n", passed ? "PASS" : "FAIL",                \
           __FILE__, __LINE__, #expr);                                 \
} while (0)

static void test_startup_unknown(void)
{
    s2_vid_mode_t state = { 0 };
    const s2_vid_mode_result_t absent = s2_vid_mode_update(&state, 0, 0.0);
    CHECK(absent.observed == S2_VID_UNKNOWN && absent.timing.standard == S2_VID_UNKNOWN);
    CHECK(!absent.changed && absent.timing.width == 0 && absent.timing.active_lines == 0);
    CHECK(absent.timing.total_lines_per_frame == 0 && absent.timing.field_rate_hz == 0.0 &&
          absent.timing.line_rate_hz == 0.0);

    const s2_vid_mode_result_t garbage = s2_vid_mode_update(&state, UINT_MAX, NAN);
    CHECK(garbage.observed == S2_VID_UNKNOWN && !garbage.changed);
    const s2_vid_mode_result_t conflict = s2_vid_mode_update(&state, 240, 50.0);
    CHECK(conflict.observed == S2_VID_UNKNOWN && conflict.timing.standard == S2_VID_UNKNOWN);
    const s2_vid_mode_result_t between = s2_vid_mode_update(&state, 265, 55.0);
    CHECK(between.observed == S2_VID_UNKNOWN && !between.changed);
}

static void test_ntsc_line_count(void)
{
    s2_vid_mode_t state = { 0 };
    const s2_vid_mode_result_t first = s2_vid_mode_update(&state, 236, 0.0);
    CHECK(first.observed == S2_VID_NTSC && first.timing.standard == S2_VID_UNKNOWN && !first.changed);
    const s2_vid_mode_result_t second = s2_vid_mode_update(&state, 240, NAN);
    CHECK(second.observed == S2_VID_NTSC && second.timing.standard == S2_VID_UNKNOWN && !second.changed);
    const s2_vid_mode_result_t locked = s2_vid_mode_update(&state, 244, 0.0);
    CHECK(locked.observed == S2_VID_NTSC && locked.timing.standard == S2_VID_NTSC && locked.changed);
    CHECK(locked.timing.width == 640 && locked.timing.active_lines == 240 &&
          locked.timing.total_lines_per_frame == 525);
    CHECK(fabs(locked.timing.field_rate_hz - 59.94005994) < 1e-6 &&
          fabs(locked.timing.line_rate_hz - 15734.265734) < 0.001);

    const s2_vid_mode_result_t stable = s2_vid_mode_update(&state, 241, 60.0);
    CHECK(stable.observed == S2_VID_NTSC && stable.timing.standard == S2_VID_NTSC && !stable.changed);
    const s2_vid_mode_result_t missing = s2_vid_mode_update(&state, 0, 0.0);
    CHECK(missing.observed == S2_VID_UNKNOWN && missing.timing.standard == S2_VID_NTSC && !missing.changed);
    CHECK(missing.timing.active_lines == 240);
}

static void test_pal_field_rate(void)
{
    s2_vid_mode_t state = { 0 };
    const s2_vid_mode_result_t first = s2_vid_mode_update(&state, 0, 48.0);
    CHECK(first.observed == S2_VID_PAL && first.timing.standard == S2_VID_UNKNOWN && !first.changed);
    const s2_vid_mode_result_t second = s2_vid_mode_update(&state, 0, 50.0);
    CHECK(second.observed == S2_VID_PAL && second.timing.standard == S2_VID_UNKNOWN && !second.changed);
    const s2_vid_mode_result_t locked = s2_vid_mode_update(&state, 0, 52.0);
    CHECK(locked.observed == S2_VID_PAL && locked.timing.standard == S2_VID_PAL && locked.changed);
    CHECK(locked.timing.width == 640 && locked.timing.active_lines == 288 &&
          locked.timing.total_lines_per_frame == 625);
    CHECK(locked.timing.field_rate_hz == 50.0 && locked.timing.line_rate_hz == 15625.0);

    const s2_vid_mode_result_t stable = s2_vid_mode_update(&state, 288, 50.0);
    CHECK(stable.observed == S2_VID_PAL && stable.timing.standard == S2_VID_PAL && !stable.changed);
    const s2_vid_mode_result_t conflict = s2_vid_mode_update(&state, 288, 59.94);
    CHECK(conflict.observed == S2_VID_UNKNOWN && conflict.timing.standard == S2_VID_PAL && !conflict.changed);
    CHECK(conflict.timing.active_lines == 288);
}

static void test_transitions(void)
{
    s2_vid_mode_t state = { 0 };
    CHECK(!s2_vid_mode_update(&state, 240, 59.94).changed);
    CHECK(!s2_vid_mode_update(&state, 240, 59.94).changed);
    /* Missing evidence breaks the acquisition run even before first lock. */
    CHECK(s2_vid_mode_update(&state, 0, INFINITY).observed == S2_VID_UNKNOWN);
    CHECK(s2_vid_mode_update(&state, 240, 59.94).timing.standard == S2_VID_UNKNOWN);
    CHECK(s2_vid_mode_update(&state, 240, 59.94).timing.standard == S2_VID_UNKNOWN);
    CHECK(s2_vid_mode_update(&state, 240, 59.94).changed);

    for (unsigned i = 0; i < 4; ++i) {
        const s2_vid_mode_result_t pending = s2_vid_mode_update(&state, 288, 50.0);
        CHECK(pending.observed == S2_VID_PAL && pending.timing.standard == S2_VID_NTSC && !pending.changed);
    }
    const s2_vid_mode_result_t pal = s2_vid_mode_update(&state, 288, 50.0);
    CHECK(pal.timing.standard == S2_VID_PAL && pal.timing.active_lines == 288 && pal.changed);

    for (unsigned i = 0; i < 4; ++i) {
        const s2_vid_mode_result_t pending = s2_vid_mode_update(&state, 0, 60.0);
        CHECK(pending.observed == S2_VID_NTSC && pending.timing.standard == S2_VID_PAL && !pending.changed);
    }
    const s2_vid_mode_result_t ntsc = s2_vid_mode_update(&state, 0, 60.0);
    CHECK(ntsc.timing.standard == S2_VID_NTSC && ntsc.timing.active_lines == 240 && ntsc.changed);
}

static void test_noisy_fields(void)
{
    s2_vid_mode_t state = { 0 };
    s2_vid_mode_update(&state, 240, 60.0);
    s2_vid_mode_update(&state, 240, 60.0);
    CHECK(s2_vid_mode_update(&state, 240, 60.0).timing.standard == S2_VID_NTSC);

    /* Repeated bursts of four PAL-looking fields are interrupted by a
     * missing, conflicting or NTSC measurement. None may switch the mode. */
    const struct { unsigned lines; double rate; } interruptions[] = {
        { 0, 0.0 }, { 288, 60.0 }, { 238, 58.0 }, { 245, 57.9 },
    };
    bool held = true;
    for (unsigned repetition = 0; repetition < 32; ++repetition) {
        for (unsigned i = 0; i < 5; ++i) {
            const s2_vid_mode_result_t field = i < 4
                ? s2_vid_mode_update(&state, 285 + i, 49.0 + 0.5 * i)
                : s2_vid_mode_update(&state, interruptions[repetition % 4].lines,
                                     interruptions[repetition % 4].rate);
            held = held && field.timing.standard == S2_VID_NTSC && !field.changed;
        }
    }
    CHECK(held);
}

int main(void)
{
    test_startup_unknown();
    test_ntsc_line_count();
    test_pal_field_rate();
    test_transitions();
    test_noisy_fields();

    printf("test_s2_vid_mode: %d checks, %d failures (%s)\n",
           checks, failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
