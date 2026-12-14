/* SPDX-License-Identifier: MIT */
#include "key_sound.h"

#include "ew_panel_ew.h"

#include <inttypes.h>
#include <string.h>

/* XObject__Init stores the embedding owner at +16 (libewrte_gfx_soft 11.00). */
enum { WTFG3_XOBJECT_LINK = 16, WTFG3_SOUND_SCAN_INSNS = 64 };

/* Stock click sequence, besides its two calls (libew_gls.so 38460,
 * DuFPVApplication_DriveKeyboardHitting+0x88..+0x90). */
#define WTFG3_A64_TST_W0_FF  0x72001C1Fu /* tst w0, #0xff */
#define WTFG3_A64_BEQ_12     0x54000060u /* b.eq .+12 (skips add and bl) */
#define WTFG3_A64_ADD_X0_IMM 0x91000000u /* add x0, xN, #imm (shift 0) */

uintptr_t wtfg3_a64_bl_target(uintptr_t pc, uint32_t insn)
{
    if ((insn & 0xFC000000u) != 0x94000000u)
        return 0;
    /* imm26 sign-extended, times 4 */
    int64_t offset = (int64_t)((uint64_t)(insn & 0x03FFFFFFu) << 38) >> 36;
    return pc + (uintptr_t)offset;
}

static uintptr_t wtfg3_a64_adrp_page(uintptr_t pc, uint32_t insn)
{
    uint64_t imm = ((uint64_t)((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3u);
    int64_t offset = (int64_t)(imm << 43) >> 31; /* imm21 sign-extended, times 4096 */
    return (pc & ~(uintptr_t)0xFFF) + (uintptr_t)offset;
}

bool wtfg3_a64_plt_got(uintptr_t stub, const uint32_t insn[4], uintptr_t *got)
{
    if ((insn[0] & 0x9F00001Fu) != 0x90000010u || /* adrp x16, page */
        (insn[1] & 0xFFC003FFu) != 0xF9400211u || /* ldr x17, [x16, #o] */
        (insn[2] & 0xFFC003FFu) != 0x91000210u || /* add x16, x16, #o */
        insn[3] != 0xD61F0220u)                   /* br x17 */
        return false;
    uintptr_t offset = (uintptr_t)((insn[1] >> 10) & 0xFFFu) * 8;
    if (((insn[2] >> 10) & 0xFFFu) != offset)
        return false;
    *got = wtfg3_a64_adrp_page(stub, insn[0]) + offset;
    return true;
}

/* bl at pc goes through a PLT stub whose GOT slot holds expected. */
static bool wtfg3_bl_resolves(uintptr_t pc, uint32_t insn, wtfg3_code_read read,
                             uintptr_t expected)
{
    uintptr_t stub = wtfg3_a64_bl_target(pc, insn), got, value;
    uint32_t plt[4];
    return stub && read(stub, plt, sizeof(plt), true) && wtfg3_a64_plt_got(stub, plt, &got) &&
           read(got, &value, sizeof(value), false) && value == expected;
}

uint32_t wtfg3_key_sound_scan(uintptr_t fn, wtfg3_code_read read, uintptr_t has_sound,
                             uintptr_t play, uint32_t *at)
{
    uint32_t code[WTFG3_SOUND_SCAN_INSNS];
    if (!fn || !read(fn, code, sizeof(code), true))
        return 0;
    for (size_t i = 0; i + 5 <= WTFG3_SOUND_SCAN_INSNS; ++i) {
        const uint32_t *w = &code[i];
        if (w[1] != WTFG3_A64_TST_W0_FF || w[2] != WTFG3_A64_BEQ_12 ||
            (w[3] & 0xFFC0001Fu) != WTFG3_A64_ADD_X0_IMM)
            continue;
        uintptr_t pc = fn + 4 * i;
        uint32_t offset = (w[3] >> 10) & 0xFFFu;
        if (!offset || offset % 8 || !wtfg3_bl_resolves(pc, w[0], read, has_sound) ||
            !wtfg3_bl_resolves(pc + 16, w[4], read, play))
            continue;
        if (at)
            *at = (uint32_t)(4 * i);
        return offset;
    }
    return 0;
}

/* Written on the init thread before the slots change, read by the GUI thread
 * afterwards (published by wtfg3_ew_panel_start's ready flag). */
static struct {
    bool ready;
    uint32_t offset;
    const void *app_class, *effect_class;
    const void *keyboard, *keyboard_class, *audio, *audio_class;
    void *(*cast)(void *, const void *);
    void *(*auto_object)(const void *, const void *);
    unsigned char (*is_virtual)(void *, int32_t, uint16_t);
    unsigned char (*has_sound)(void *, int32_t);
    void (*play)(void *);
} wtfg3_sound;

static bool wtfg3_read_gls(uintptr_t address, void *out, size_t size, bool code)
{
    if (!wtfg3_ew_panel_mapped(WTFG3_EW_GLS, (const void *)address, size, code))
        return false;
    memcpy(out, (const void *)address, size);
    return true;
}

/* Returns the first stock symbol that does not resolve, NULL when all do. */
static const char *wtfg3_sound_resolve(void)
{
#define WTFG3_SOUND_BIND(field, library, name, function)                          \
    if (!(wtfg3_sound.field = wtfg3_ew_panel_symbol(library, name, function))) \
        return name
    WTFG3_SOUND_BIND(cast, WTFG3_EW_RUNTIME, "EwCastObject", true);
    WTFG3_SOUND_BIND(auto_object, WTFG3_EW_RUNTIME, "EwGetAutoObject", true);
    WTFG3_SOUND_BIND(is_virtual, WTFG3_EW_GLS, "MxVirtualKeyboardG_IsVirtualKey", true);
    WTFG3_SOUND_BIND(has_sound, WTFG3_EW_GLS, "DuAudioG_HasButtonPressSoundEffect", true);
    WTFG3_SOUND_BIND(play, WTFG3_EW_GLS, "MxAudioSoundEffect_Play", true);
    WTFG3_SOUND_BIND(app_class, WTFG3_EW_GLS, "__vmt_DuFPVApplication", false);
    WTFG3_SOUND_BIND(effect_class, WTFG3_EW_GLS, "__vmt_MxAudioSoundEffect", false);
    WTFG3_SOUND_BIND(keyboard, WTFG3_EW_GLS, "MxVirtualKeyboardg", false);
    WTFG3_SOUND_BIND(keyboard_class, WTFG3_EW_GLS, "__vmt_MxVirtualKeyboardG", false);
    WTFG3_SOUND_BIND(audio, WTFG3_EW_GLS, "DuAudiog", false);
    WTFG3_SOUND_BIND(audio_class, WTFG3_EW_GLS, "__vmt_DuAudioG", false);
#undef WTFG3_SOUND_BIND
    return NULL;
}

void wtfg3_key_sound_bind(void)
{
    memset(&wtfg3_sound, 0, sizeof(wtfg3_sound));
    const char *missing = wtfg3_sound_resolve();
    if (missing) {
        memset(&wtfg3_sound, 0, sizeof(wtfg3_sound));
        wtfg3_log(WTFG3_LOG_WARN, "key sound: unavailable (%s unresolved), panel stays silent",
                 missing);
        return;
    }
    void *driver = wtfg3_ew_panel_symbol(WTFG3_EW_GLS, "DuFPVApplication_DriveKeyboardHitting",
                                        true);
    uint32_t at = 0;
    uint32_t offset = wtfg3_key_sound_scan((uintptr_t)driver, wtfg3_read_gls,
                                          (uintptr_t)wtfg3_sound.has_sound,
                                          (uintptr_t)wtfg3_sound.play, &at);
    if (!offset) {
        memset(&wtfg3_sound, 0, sizeof(wtfg3_sound));
        wtfg3_log(WTFG3_LOG_WARN, "key sound: unavailable (stock click sequence not found in"
                 " DuFPVApplication_DriveKeyboardHitting), panel stays silent");
        return;
    }
    wtfg3_sound.offset = offset;
    wtfg3_sound.ready = true;
    wtfg3_log(WTFG3_LOG_INFO, "key sound: ready (stock MxAudioSoundEffect_Play root+0x%" PRIx32
             " from DuFPVApplication_DriveKeyboardHitting+0x%" PRIx32 ")", offset, at);
}

bool wtfg3_key_sound_ready(void)
{
    return wtfg3_sound.ready;
}

static const void *wtfg3_word(const void *object, size_t offset)
{
    const void *value;
    memcpy(&value, (const unsigned char *)object + offset, sizeof(value));
    return value;
}

static const char *wtfg3_sound_try(void *root, int32_t key)
{
    if (!wtfg3_sound.ready)
        return "skipped (unavailable)";
    /* The root and its embedded effect are checked by value, as
     * DuFPVApplication__Init lays them out: exact vmt and owner link. */
    if (!root || wtfg3_sound.cast(root, wtfg3_sound.app_class) != root)
        return "skipped (root is not DuFPVApplication)";
    void *effect = (unsigned char *)root + wtfg3_sound.offset;
    if (wtfg3_word(effect, 0) != wtfg3_sound.effect_class ||
        wtfg3_word(effect, WTFG3_XOBJECT_LINK) != root)
        return "skipped (root layout mismatch)";
    void *keyboard = wtfg3_sound.auto_object(wtfg3_sound.keyboard, wtfg3_sound.keyboard_class);
    if (!keyboard || wtfg3_sound.is_virtual(keyboard, key, 0))
        return "skipped (stock gate: virtual key)";
    void *audio = wtfg3_sound.auto_object(wtfg3_sound.audio, wtfg3_sound.audio_class);
    if (!audio || !wtfg3_sound.has_sound(audio, key))
        return "skipped (stock gate: no button sound)";
    wtfg3_sound.play(effect);
    return NULL;
}

void wtfg3_key_sound_play(void *root, int32_t key, uint8_t edge)
{
    if (!edge)
        return; /* stock never clicks on a release */
    const char *skipped = wtfg3_sound_try(root, key);
    if (skipped)
        wtfg3_log(WTFG3_LOG_INFO, "key sound: ew=%" PRId32 " edge=%u %s", key, (unsigned)edge,
                 skipped);
    else
        wtfg3_log(WTFG3_LOG_INFO, "key sound: ew=%" PRId32 " edge=%u played (stock"
                 " MxAudioSoundEffect_Play root+0x%" PRIx32 ")", key, (unsigned)edge,
                 wtfg3_sound.offset);
}
