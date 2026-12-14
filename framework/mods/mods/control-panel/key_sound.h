/* SPDX-License-Identifier: MIT */
#ifndef WTFG3_CONTROL_PANEL_KEY_SOUND_H
#define WTFG3_CONTROL_PANEL_KEY_SOUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Stock 5D click (CONTROL_PANEL_KEY_SOUND.md). On every key event with
 * edge != 0, DuFPVApplication_DriveKeyboardHitting plays
 * MxAudioSoundEffect_Play(root + 3552) when
 * !MxVirtualKeyboardG_IsVirtualKey(key, 0) && DuAudioG_HasButtonPressSoundEffect(key),
 * before it dispatches the key. A key the panel consumes never gets there, so
 * the panel repeats exactly those steps with the same stock objects. Volume,
 * output routing and any buzzer_play filter apply as for stock. */

/* Reads size bytes at address after a bounds check; code selects PF_X. */
typedef bool (*wtfg3_code_read)(uintptr_t address, void *out, size_t size, bool code);

/* AArch64 decoders, pure. 0 or false when insn is not the expected form. */
uintptr_t wtfg3_a64_bl_target(uintptr_t pc, uint32_t insn);
/* PLT stub "adrp x16; ldr x17,[x16,#o]; add x16,x16,#o; br x17" -> GOT slot. */
bool wtfg3_a64_plt_got(uintptr_t stub, const uint32_t insn[4], uintptr_t *got);
/* Finds, in the first 64 instructions of fn, the stock sequence
 *   bl <has_sound>; tst w0,#0xff; b.eq +12; add x0,xN,#imm; bl <play>
 * where each bl goes through a PLT stub whose GOT slot holds the given
 * address. Returns imm (the effect's offset in the root), 0 when absent. */
uint32_t wtfg3_key_sound_scan(uintptr_t fn, wtfg3_code_read read, uintptr_t has_sound,
                             uintptr_t play, uint32_t *at);

/* Init thread, after the image gate: resolves and fingerprints the stock
 * click. Logs "key sound: ready (...)" or "key sound: unavailable (...)";
 * never fails the mod. */
void wtfg3_key_sound_bind(void);
bool wtfg3_key_sound_ready(void);
/* GUI thread, for a key event the panel consumed. Releases (edge 0) never
 * click, as in stock. Every attempt logs one line. */
void wtfg3_key_sound_play(void *root, int32_t key, uint8_t edge);

#endif
