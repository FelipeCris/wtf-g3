/* Fixed-size G3 plane-punch pixel conversion. Original MIT code. */
#ifndef WTFG3_ANALOG_COMPOSITOR_PIXELS_H
#define WTFG3_ANALOG_COMPOSITOR_PIXELS_H

#include "analog_compositor_core.h"

/* Expand once per source row, then copy from cache to all three ION rows. */
static inline void ac_argb_upscale3x_cached_rows(const uint32_t *src, uint8_t *dst, size_t stride)
{
    uint32_t row[AC_PANEL_W];
    for (size_t y = 0; y < AC_CANVAS_H; ++y) {
        ac_expand_argb_row3x(src + y * AC_CANVAS_W, row);
        for (size_t r = 0; r < 3u; ++r)
            memcpy(dst + (y * 3u + r) * stride, row, sizeof(row));
    }
}

/* Leave two carry bits per channel so up to four RGB samples can be added
 * without mixing channels. Alpha is ignored by the VOP conversion. */
static inline uint32_t ac_pack_rgb(uint32_t argb)
{
    return ((argb & 0x00ff0000u) << 4) | ((argb & 0x0000ff00u) << 2) | (argb & 0xffu);
}

#define AC_RGB_ONE ((1u << 20) | (1u << 10) | 1u)

static inline uint8_t ac_nv12_y(uint32_t rgb)
{
    uint32_t r = (rgb >> 20) & 0xffu, g = (rgb >> 10) & 0xffu, b = rgb & 0xffu;
    return (uint8_t)(((66u * r + 129u * g + 25u * b + 128u) >> 8) + 16u);
}

static inline void ac_nv12_uv(uint8_t *dst, uint32_t rgb, bool swap_uv)
{
    int r = (int)((rgb >> 20) & 0xffu), g = (int)((rgb >> 10) & 0xffu), b = (int)(rgb & 0xffu);
    /* Same rounded BT.601 limited-range transform as dji_vop_argb_to_nv12.
     * For 8-bit RGB, U and V already fit [16, 240]. */
    uint8_t u = (uint8_t)(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    uint8_t v = (uint8_t)(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
    dst[swap_uv] = u;
    dst[!swap_uv] = v;
}

/* Exactly equivalent to nearest-neighbor ARGB 3x followed by NV12 conversion.
 * Each 2x2 source tile becomes 6x6 luma and 3x3 chroma. The corners of the
 * chroma tile cover single source pixels, edges average two, and the center
 * averages all four. Build rows in cache, then write active bytes to ION
 * with memcpy, without reading ION back or touching stride padding. */
static inline void ac_argb_to_nv12_3x(const uint32_t *src,
                                    uint8_t *y, size_t y_stride,
                                    uint8_t *uv, size_t uv_stride, bool swap_uv)
{
    uint8_t y_rows[2][AC_PANEL_W];
    uint8_t uv_rows[3][AC_PANEL_W];
    for (size_t sy = 0; sy < AC_CANVAS_H; sy += 2u) {
        const uint32_t *top = src + sy * AC_CANVAS_W;
        const uint32_t *bottom = top + AC_CANVAS_W;
        for (size_t sx = 0; sx < AC_CANVAS_W; sx += 2u) {
            uint32_t a = ac_pack_rgb(top[sx]), b = ac_pack_rgb(top[sx + 1u]);
            uint32_t c = ac_pack_rgb(bottom[sx]), d = ac_pack_rgb(bottom[sx + 1u]);
            size_t x = sx * 3u;
            memset(y_rows[0] + x, ac_nv12_y(a), 3);
            memset(y_rows[0] + x + 3, ac_nv12_y(b), 3);
            memset(y_rows[1] + x, ac_nv12_y(c), 3);
            memset(y_rows[1] + x + 3, ac_nv12_y(d), 3);
            ac_nv12_uv(uv_rows[0] + x, a, swap_uv);
            ac_nv12_uv(uv_rows[0] + x + 2, (a + b + AC_RGB_ONE) >> 1, swap_uv);
            ac_nv12_uv(uv_rows[0] + x + 4, b, swap_uv);
            ac_nv12_uv(uv_rows[1] + x, (a + c + AC_RGB_ONE) >> 1, swap_uv);
            ac_nv12_uv(uv_rows[1] + x + 2, (a + b + c + d + 2u * AC_RGB_ONE) >> 2, swap_uv);
            ac_nv12_uv(uv_rows[1] + x + 4, (b + d + AC_RGB_ONE) >> 1, swap_uv);
            ac_nv12_uv(uv_rows[2] + x, c, swap_uv);
            ac_nv12_uv(uv_rows[2] + x + 2, (c + d + AC_RGB_ONE) >> 1, swap_uv);
            ac_nv12_uv(uv_rows[2] + x + 4, d, swap_uv);
        }
        for (size_t row = 0; row < 3u; ++row) {
            memcpy(y + (sy * 3u + row) * y_stride, y_rows[0], AC_PANEL_W);
            memcpy(y + (sy * 3u + row + 3u) * y_stride, y_rows[1], AC_PANEL_W);
            memcpy(uv + (sy / 2u * 3u + row) * uv_stride, uv_rows[row], AC_PANEL_W);
        }
    }
}

#endif
