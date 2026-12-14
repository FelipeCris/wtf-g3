/*
 * s2_shareram.h — Sparrow2 SHARERAM I/Q DMA window constants (G3 vs N3)
 *
 * SPDX-License-Identifier: MIT
 *
 * Freestanding header (zero libc / stdint includes) shared across:
 *   - framework/sdr/s2_ap_hook.c (Cortex-M7 bare-metal, -DTARGET_G3_1400 vs N3)
 *   - framework/sdr/s2_sdr_daemon.c (aarch64 -nostdlib)
 *   - framework/sdr/s2_usb3_ctl.c (aarch64 -nostdlib -nostdinc)
 *   - framework/mods/mods/analog-video/analog_video.c (aarch64 Bionic, G3-only)
 *
 * Memory layout summary (MPU region R12 maps 4 MiB SHARERAM RW at
 * 0x73000000..0x733fffff; see framework/vendor/opendji/findings/sdr/
 * rxdfe-and-iq-streaming.md and sparrow2-architecture.md):
 *
 *   On DJI Goggles 3 (e3t_zv902, fw 01.00.1400 / 01.00.1600), the N3 default
 *   address 0x731d8000 collides with stock Sparrow2 runtime memory:
 *     - 0x731d8000..0x731effff : live L1C RAM
 *     - 0x73200000..0x73277fff : stock RXDFE buffer
 *     - 0x733c0000+            : DMA Ch0
 *   Free SHARERAM window for Ch1 I/Q DMA on G3:
 *     - 0x73278000..0x733b7fff (max 0x00140000 = 1,310,720 B = 1,280 KiB),
 *       leaving a 32 KiB guard below DMA Ch0 (0x733c0000) and staying well
 *       inside MPU R12 (0x73000000..0x733fffff).
 *
 * Provenance of the G3 SHARERAM collision finding and safe address/size
 * constants: adopted from AnalG3N (MIT, author 0x796935,
 * https://codeberg.org/yi5/AnalG3N, sdr/s2_ap_hook.c:68-71), cross-checked
 * against our Sparrow2 MPU/RXDFE RE in docs/temas/ANALG3N_ANALISIS_GEMINI.md
 * and docs/temas/SHARERAM_FIX_GEMINI.md.
 *
 * N3 (e3t_zv300, fw 01.00.0900) constants remain unchanged from upstream
 * OpenDJI (0x731d8000, max 0x001e8000).
 */

#ifndef WTFG3_S2_SHARERAM_H
#define WTFG3_S2_SHARERAM_H

/* Sparrow2 MPU R12 SHARERAM bounds and DMA Ch0 boundary */
#define S2_SHARERAM_BASE            0x73000000u
#define S2_SHARERAM_END             0x73400000u
#define S2_SHARERAM_DMA_CH0_BASE    0x733c0000u

/* DJI Goggles 3 (e3t_zv902, fw 01.00.1400 / 01.00.1600) — safe free window */
#define S2_IQ_DUMP_DST_G3           0x73278000u
#define S2_IQ_DUMP_MAX_G3           0x00140000u /* 1,310,720 B = 1,280 KiB (10.67 ms @ 15.36 MSPS) */
#define S2_IQ_CAPTURE_BYTES_G3      0x00140000u
#define S2_IQ_RING_I8_LEN_G3        0x00140000u /* <= S2_IQ_DUMP_MAX_G3 (must stay < 0x733c0000) */
#define S2_IQ_RING_RAW_LEN_G3       0x00140000u /* 20 x 64 KiB, <= S2_IQ_DUMP_MAX_G3 */

/* DJI Goggles N3 (e3t_zv300, fw 01.00.0900) — preserved identical to upstream */
#define S2_IQ_DUMP_DST_N3           0x731d8000u
#define S2_IQ_DUMP_MAX_N3           0x001e8000u /* 1,998,848 B (0x731d8000..0x733bffff) */
#define S2_IQ_CAPTURE_BYTES_N3      0x001e0000u /* 1,966,080 B = 16.00 ms @ 15.36 MSPS */
#define S2_IQ_RING_I8_LEN_N3        0x001e0000u
#define S2_IQ_RING_RAW_LEN_N3       0x00180000u

/* Compile-time target selection (Cortex-M7 hook & target-pinned builds) */
#ifdef TARGET_G3_1400
#define S2_IQ_DUMP_DST              S2_IQ_DUMP_DST_G3
#define S2_IQ_DUMP_MAX              S2_IQ_DUMP_MAX_G3
#define S2_IQ_CAPTURE_BYTES         S2_IQ_CAPTURE_BYTES_G3
#define S2_IQ_RING_I8_LEN           S2_IQ_RING_I8_LEN_G3
#define S2_IQ_RING_RAW_LEN          S2_IQ_RING_RAW_LEN_G3
#else
#define S2_IQ_DUMP_DST              S2_IQ_DUMP_DST_N3
#define S2_IQ_DUMP_MAX              S2_IQ_DUMP_MAX_N3
#define S2_IQ_CAPTURE_BYTES         S2_IQ_CAPTURE_BYTES_N3
#define S2_IQ_RING_I8_LEN           S2_IQ_RING_I8_LEN_N3
#define S2_IQ_RING_RAW_LEN          S2_IQ_RING_RAW_LEN_N3
#endif

/* Compile-time bounds guards: never overlap DMA Ch0 (0x733c0000) or exceed MPU R12 */
#if S2_IQ_DUMP_DST_G3 < S2_SHARERAM_BASE || \
    (S2_IQ_DUMP_DST_G3 + S2_IQ_DUMP_MAX_G3) > S2_SHARERAM_DMA_CH0_BASE || \
    (S2_IQ_DUMP_DST_G3 + S2_IQ_RING_I8_LEN_G3) > S2_SHARERAM_DMA_CH0_BASE || \
    (S2_IQ_DUMP_DST_G3 + S2_IQ_RING_RAW_LEN_G3) > S2_SHARERAM_DMA_CH0_BASE
#error "G3 SHARERAM I/Q window overlaps DMA Ch0 (0x733c0000) or exceeds MPU R12"
#endif

#if S2_IQ_DUMP_DST_N3 < S2_SHARERAM_BASE || \
    (S2_IQ_DUMP_DST_N3 + S2_IQ_DUMP_MAX_N3) > S2_SHARERAM_DMA_CH0_BASE || \
    (S2_IQ_DUMP_DST_N3 + S2_IQ_RING_I8_LEN_N3) > S2_SHARERAM_DMA_CH0_BASE || \
    (S2_IQ_DUMP_DST_N3 + S2_IQ_RING_RAW_LEN_N3) > S2_SHARERAM_DMA_CH0_BASE
#error "N3 SHARERAM I/Q window overlaps DMA Ch0 (0x733c0000) or exceeds MPU R12"
#endif

/*
 * Parse /system/build.prop text for ro.product.device:
 *   returns  1 for DJI Goggles 3 (e3t_zv902)
 *   returns  0 for DJI Goggles N3 (e3t_zv300)
 *   returns -1 if absent or unrecognized
 */
static inline int s2_buildprop_is_g3(const char *prop_text)
{
    static const char k_key[] = "ro.product.device=";
    if (!prop_text) return -1;

    const char *p = prop_text;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;

        unsigned int klen = 0u;
        while (k_key[klen] && (p + klen) < eol && p[klen] == k_key[klen]) klen++;

        if (k_key[klen] == '\0') {
            const char *val = p + klen;
            const char *end = eol;
            while (end > val && (end[-1] == ' ' || end[-1] == '\t')) end--;
            unsigned int vlen = (unsigned int)(end - val);

            if (vlen == 9u &&
                val[0] == 'e' && val[1] == '3' && val[2] == 't' && val[3] == '_' &&
                val[4] == 'z' && val[5] == 'v') {
                if (val[6] == '9' && val[7] == '0' && val[8] == '2') return 1;
                if (val[6] == '3' && val[7] == '0' && val[8] == '0') return 0;
            }
            return -1;
        }

        p = eol;
        while (*p == '\n' || *p == '\r') p++;
    }
    return -1;
}

/*
 * Compute 8-byte aligned circular DMA wrap byte offset relative to `base_dst`.
 * Bit 0 of `st_reg` is set by s2_ap_hook when the ring wrapped during capture.
 */
static inline unsigned int s2_calc_wrap_off(unsigned int base_dst,
                                            unsigned int nbytes,
                                            unsigned int st_reg)
{
    if ((st_reg & 1u) == 0u || nbytes < 16u) return 0u;
    if (st_reg <= base_dst) return 0u;
    unsigned int off = (st_reg - base_dst) & ~7u;
    if (off == 0u || off >= nbytes) return 0u;
    return off;
}

#endif /* WTFG3_S2_SHARERAM_H */
