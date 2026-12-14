/* Field-based NTSC/PAL detection. SPDX-License-Identifier: MIT */
#ifndef S2_VID_MODE_H
#define S2_VID_MODE_H

#include <stdbool.h>

typedef enum {
    S2_VID_UNKNOWN = 0,
    S2_VID_NTSC,
    S2_VID_PAL,
} s2_vid_standard_t;

typedef struct {
    s2_vid_standard_t standard;
    unsigned width;                 /* Output pixels per line. */
    unsigned active_lines;          /* Output rows per field. */
    unsigned total_lines_per_frame; /* Both fields, including blanking. */
    double field_rate_hz;
    double line_rate_hz;
} s2_vid_timing_t;

typedef struct {
    s2_vid_standard_t active;
    s2_vid_standard_t candidate;
    unsigned consecutive;
} s2_vid_mode_t;

typedef struct {
    s2_vid_standard_t observed; /* UNKNOWN when evidence is absent or conflicting. */
    s2_vid_timing_t timing;     /* Confirmed output timing, all zero before lock. */
    bool changed;               /* First lock or a confirmed switch on this call. */
} s2_vid_mode_result_t;

/* Start or reset with a zero-initialized state. Call once per observed field.
 * Evidence windows are 240/288 +/-4 active lines and 60/50 +/-2 Hz. Zero or an
 * out-of-window value supplies no vote. One recognized metric suffices and
 * conflicting recognized metrics produce UNKNOWN. Three consecutive votes
 * acquire lock. Five consecutive votes for the other standard switch it.
 * UNKNOWN or a vote for the active standard clears any pending switch and
 * leaves the active timing available to the caller. */
s2_vid_mode_result_t s2_vid_mode_update(s2_vid_mode_t *state,
                                       unsigned active_lines, double field_rate_hz);

#endif /* S2_VID_MODE_H */
