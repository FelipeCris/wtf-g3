/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_CONTROL_PANEL_SETTINGS_STORE_H
#define WTFG3_CONTROL_PANEL_SETTINGS_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* control-panel settings store (own format, CONTROL_PANEL_V03.md §4.2).
 *
 * One file of two fixed 64-byte slots, A at offset 0 and B at offset 64.
 * Each save writes the slot that does NOT hold the current value, with the
 * next sequence number, then fsyncs. A torn or partial write can only damage
 * the slot being written; its checksum then fails and the other slot, which
 * still holds the previous value, wins. No rename, no journal.
 *
 * Slot layout (little endian):
 *   +0  8  magic   "wtfg3cpst" (ASCII, no terminator)
 *   +8  2  layout  1
 *   +10 2  length  payload bytes (4 for layout 1)
 *   +12 4  seq     save counter, wraps (compared with serial arithmetic)
 *   +16 4  check   Adler-32 (RFC 1950) of bytes [0, 20 + length) with this
 *                  field read as zero
 *   +20 .. payload; every byte after the payload up to +64 is zero
 * Payload layout 1: [0] panel_sounds (0 or 1), [1..3] reserved, zero.
 *
 * Winner: of the valid slots, the one whose seq is newer, i.e.
 * (int32_t)(a - b) > 0 (RFC 1982 style, so 0 is newer than 0xFFFFFFFF).
 * Equal sequences: slot A. No valid slot: the defaults. */

#define WTFG3_STORE_SLOT 64u
#define WTFG3_STORE_FILE (2u * WTFG3_STORE_SLOT)

struct wtfg3_settings {
    bool panel_sounds; /* our panel click (key_sound); default on */
};

struct wtfg3_store_state {
    struct wtfg3_settings value; /* winner, or the defaults */
    uint32_t seq;               /* winner's sequence, 0 with no valid slot */
    int slot;                   /* 0 (A), 1 (B) or -1 (no valid slot) */
};

void wtfg3_settings_defaults(struct wtfg3_settings *settings);
uint32_t wtfg3_adler32(const unsigned char *data, size_t size);
/* Serializes one slot. */
void wtfg3_store_encode(const struct wtfg3_settings *settings, uint32_t seq,
                       unsigned char slot[WTFG3_STORE_SLOT]);
/* Validates one slot; false for any mismatch (magic, layout, length, check,
 * payload values or a non-zero tail). */
bool wtfg3_store_decode(const unsigned char slot[WTFG3_STORE_SLOT], struct wtfg3_settings *settings,
                       uint32_t *seq);
/* Picks the winner from the file bytes (size may be short: a missing slot is
 * invalid). Returns the winning slot or -1; state->value gets the defaults
 * when no slot is valid. */
int wtfg3_store_pick(const unsigned char *file, size_t size, struct wtfg3_store_state *state);
/* Reads path and picks. Returns false (defaults) when the file is missing,
 * unreadable or has no valid slot; *error gets errno or 0 for "no valid slot". */
bool wtfg3_store_load(const char *path, struct wtfg3_store_state *state, int *error);
/* Writes value into the slot that does not hold the winner, with seq + 1,
 * fsyncs and updates state on success. Blocking: never on the GUI thread.
 * Returns false with *error = errno on failure (state unchanged). */
bool wtfg3_store_save(const char *path, struct wtfg3_store_state *state,
                     const struct wtfg3_settings *value, int *error);

#endif
