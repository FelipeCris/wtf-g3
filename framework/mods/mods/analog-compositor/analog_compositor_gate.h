/*
 * analog_compositor_gate.h — stock-library identity the G3 analog compositor
 * requires before it touches /dev/dji_display (original MIT code).
 *
 * The compositor does not call into libduml_hal.so; it speaks the same kernel
 * ABI through framework/sdr/dji_vop_display.c. That ABI was verified against
 * libduml_hal.so from G3 fw 01.00.1600 (build 38460), so the gate requires
 * that exact library in the process and checks, in its mapped text, that each
 * ioctl wrapper still builds the request number the backend uses.
 * Evidence: docs/temas/ANALOG_COMPOSITOR_G3.md, step 1.
 */
#ifndef WTFG3_ANALOG_COMPOSITOR_GATE_H
#define WTFG3_ANALOG_COMPOSITOR_GATE_H

#include "analog_compositor_core.h"
#include "../../../sdr/dji_vop_display.h"

#define AC_HAL_NAME      "libduml_hal.so"
#define AC_DEVICE        "e3t_zv902"
#define AC_INCREMENTAL   "38460"

/* GNU build ID of dump/system/lib64/libduml_hal.so (SHA-256 a0eae435...3dfa1f). */
static const unsigned char AC_HAL_BUILD_ID[AC_BUILD_ID_SIZE] = {
    0x44, 0x4e, 0xb1, 0x31, 0xdc, 0x95, 0xf2, 0xd6,
    0x6d, 0xa2, 0x09, 0x2f, 0xb5, 0xb4, 0x9c, 0x3b
};

/* VA of "mov w1,#lo16" in each ioctl_disp_* wrapper; the next word is
 * "movk w1,#0xc420,lsl #16". */
struct ac_hal_probe {
    uintptr_t va;
    uint32_t  req;
};

static const struct ac_hal_probe AC_HAL_PROBES[] = {
    {0x77b7c, DJI_DISP_IOC_INIT},
    {0x77ccc, DJI_DISP_IOC_CLOSE},
    {0x77e10, DJI_DISP_IOC_GET_FEATURE},
    {0x784e8, DJI_DISP_IOC_VOP_INIT},
    {0x78880, DJI_DISP_IOC_VOP_CLOSE},
    {0x79858, DJI_DISP_IOC_VOP_GET_VSYNC},
    {0x79f58, DJI_DISP_IOC_OVL_PUSH_FRAME},
    {0x7a070, DJI_DISP_IOC_OVL_POP_FRAME},
    {0x7a420, DJI_DISP_IOC_OVL_ACQUIRE},
    {0x7a68c, DJI_DISP_IOC_OVL_RELEASE},
    {0x7adf0, DJI_DISP_IOC_OVL_SET_CROP},
    {0x7af10, DJI_DISP_IOC_OVL_SET_BLENDING},
    {0x7b0c8, DJI_DISP_IOC_OVL_SET_SCALE},
};

#define AC_HAL_PROBE_COUNT (sizeof(AC_HAL_PROBES) / sizeof(AC_HAL_PROBES[0]))

/* gui mode (Paso 7): exported HAL functions, checked at their 1600 VAs. */
#define AC_HAL_PUSH_FRAME_VA 0x1fd3cu  /* duss_hal_display_push_frame */
#define AC_HAL_MEM_MAP_VA    0x21c78u  /* duss_hal_mem_map(buf, void **out) */
#define AC_HAL_MEM_SYNC_VA   0x21de0u  /* duss_hal_mem_sync(buf, u32 flags) */

/* libdisp_eng.so (EwAddons::DisplayEngine) pushes the composed GUI frame;
 * its JUMP_SLOT for duss_hal_display_push_frame lives in GNU_RELRO
 * (0x1fc20..0x20000, BIND_NOW). */
#define AC_DISP_ENG_NAME     "libdisp_eng.so"
#define AC_DISP_ENG_PUSH_GOT 0x1ffc0u

static const unsigned char AC_DISP_ENG_BUILD_ID[AC_BUILD_ID_SIZE] = {
    0x3b, 0xcb, 0xbf, 0x26, 0xb0, 0x1a, 0x84, 0xd0,
    0x20, 0x2b, 0x0c, 0x88, 0x71, 0xb0, 0x02, 0xf7
};

/* plane-punch mode (Pasos 8–9): EW symbols in libew_gls.so (gated by its build
 * id 54323da7...) used to punch a hole in the GRAPH0 disconnect background.
 * VAs verified against fw 1600. */
#define AC_GLS_NAME            "libew_gls.so"
#define AC_GLS_SET_COLOR_VA    0x789fd4u  /* ViewsImage_OnSetColor(img, argb) */
#define AC_GLS_SET_ALPHA_VA    0x788ec8u  /* ViewsImage_OnSetAlphaBlended(img, on) */
#define AC_GLS_VMT_ZV902_VA    0x6c90d10u /* __vmt_ZV902Application */
#define AC_GLS_VMT_DUFPV_VA    0x6c6e438u /* __vmt_DuFPVApplication */
#define AC_GLS_VMT_BG_VA       0x6c1e0c8u /* __vmt_DuBackgroundBackgroundImage */
#define AC_GLS_KEY_VA          0x968300u  /* EwBspKeyEventProcess */
#define AC_GLS_TOUCH_VA        0x968410u  /* EwBspTouchEventProcess */
#define AC_GLS_KEY_GOT         0x6cdff38u /* JUMP_SLOT used by EwGuiRun */
#define AC_GLS_TOUCH_GOT       0x6cdff40u /* same context, immediately after key */

static const unsigned char AC_GLS_BUILD_ID[AC_BUILD_ID_SIZE] = {
    0x54, 0x32, 0x3d, 0xa7, 0x52, 0x60, 0x04, 0xb9,
    0xe5, 0xc3, 0xd7, 0x5d, 0x17, 0x25, 0x39, 0xe5
};

#endif /* WTFG3_ANALOG_COMPOSITOR_GATE_H */
