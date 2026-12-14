/* Field-based NTSC/PAL detection. SPDX-License-Identifier: MIT */

#include "s2_vid_mode.h"

#include "fm_cvbs_demod.h"

enum {
    NTSC_ACTIVE_LINES = 240,
    PAL_ACTIVE_LINES = 288,
    LINE_TOLERANCE = 4,
    ACQUIRE_FIELDS = 3,
    SWITCH_FIELDS = 5,
};

static s2_vid_standard_t standard_from_lines(unsigned lines)
{
    if (lines >= NTSC_ACTIVE_LINES - LINE_TOLERANCE &&
        lines <= NTSC_ACTIVE_LINES + LINE_TOLERANCE)
        return S2_VID_NTSC;
    if (lines >= PAL_ACTIVE_LINES - LINE_TOLERANCE &&
        lines <= PAL_ACTIVE_LINES + LINE_TOLERANCE)
        return S2_VID_PAL;
    return S2_VID_UNKNOWN;
}

static s2_vid_standard_t standard_from_rate(double hz)
{
    if (hz >= 58.0 && hz <= 62.0)
        return S2_VID_NTSC;
    if (hz >= 48.0 && hz <= 52.0)
        return S2_VID_PAL;
    return S2_VID_UNKNOWN;
}

static s2_vid_timing_t timing_for(s2_vid_standard_t standard)
{
    s2_vid_timing_t timing = { 0 };
    switch (standard) {
    case S2_VID_NTSC:
        timing = (s2_vid_timing_t){ standard, CVBS_OUT_W, NTSC_ACTIVE_LINES, 525,
                                   60000.0 / 1001.0, 0.0 };
        break;
    case S2_VID_PAL:
        timing = (s2_vid_timing_t){ standard, CVBS_OUT_W, PAL_ACTIVE_LINES, 625,
                                   50.0, 0.0 };
        break;
    case S2_VID_UNKNOWN:
        break;
    }
    timing.line_rate_hz = timing.field_rate_hz * timing.total_lines_per_frame / 2.0;
    return timing;
}

s2_vid_mode_result_t s2_vid_mode_update(s2_vid_mode_t *state,
                                       unsigned active_lines, double field_rate_hz)
{
    const s2_vid_standard_t from_lines = standard_from_lines(active_lines);
    const s2_vid_standard_t from_rate = standard_from_rate(field_rate_hz);
    s2_vid_standard_t observed = from_lines;
    if (from_lines == S2_VID_UNKNOWN)
        observed = from_rate;
    else if (from_rate != S2_VID_UNKNOWN && from_rate != from_lines)
        observed = S2_VID_UNKNOWN;

    bool changed = false;
    if (observed == S2_VID_UNKNOWN || observed == state->active) {
        state->candidate = S2_VID_UNKNOWN;
        state->consecutive = 0;
    } else {
        if (observed != state->candidate) {
            state->candidate = observed;
            state->consecutive = 0;
        }
        const unsigned fields_needed = state->active == S2_VID_UNKNOWN
                                    ? ACQUIRE_FIELDS : SWITCH_FIELDS;
        if (++state->consecutive == fields_needed) {
            state->active = observed;
            state->candidate = S2_VID_UNKNOWN;
            state->consecutive = 0;
            changed = true;
        }
    }
    return (s2_vid_mode_result_t){ observed, timing_for(state->active), changed };
}
