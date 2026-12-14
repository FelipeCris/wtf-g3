/* In-memory performance test source for the G3 compositor. Original MIT code. */
#ifndef WTFG3_ANALOG_COMPOSITOR_TEST_SOURCE_H
#define WTFG3_ANALOG_COMPOSITOR_TEST_SOURCE_H

#include "analog_compositor_core.h"

struct ac_test_source {
    uint64_t epoch_us;
    uint64_t next_frame;
};

static inline bool ac_test_take_frame(struct ac_test_source *source, uint32_t fps,
                                      uint64_t now_us, uint32_t *seq, uint64_t *skipped)
{
    uint64_t frame = source->next_frame;
    if (fps) {
        frame = (now_us - source->epoch_us) * fps / 1000000u;
        if (frame < source->next_frame)
            return false;
    }
    *skipped += frame - source->next_frame;
    source->next_frame = frame + 1u;
    *seq = (uint32_t)source->next_frame;
    return true;
}

/* Round up so a deadline can never wake before ac_test_take_frame is due. */
static inline uint64_t ac_test_deadline(const struct ac_test_source *source, uint32_t fps)
{
    return source->epoch_us + (source->next_frame * 1000000u + fps - 1u) / fps;
}

static inline void ac_fill_test_canvas(struct ac_canvas *canvas, uint32_t seq)
{
    static const uint32_t bars[] = {0xffc0c0c0u, 0xffc0c000u, 0xff00c0c0u, 0xff00c000u,
                                    0xffc000c0u, 0xffc00000u, 0xff0000c0u, 0xff101010u};
    enum { BORDER = 4, SQUARE = 48, MARGIN = 8 };
    const uint32_t white = 0xffffffffu;
    canvas->hdr = (struct ac_canvas_hdr){
        .magic = AC_CANVAS_MAGIC, .w = AC_CANVAS_W, .h = AC_CANVAS_H, .seq = seq, .mode = 1u,
    };
    uint32_t row[AC_CANVAS_W];
    uint32_t shift = (seq % AC_CANVAS_W) * 4u;
    for (size_t x = 0; x < AC_CANVAS_W; ++x)
        row[x] = x < BORDER || x >= AC_CANVAS_W - BORDER ? white :
                 bars[((x + shift) % AC_CANVAS_W) / (AC_CANVAS_W / 8u)];
    for (size_t y = 0; y < AC_CANVAS_H; ++y)
        memcpy(canvas->pixels + y * AC_CANVAS_W, row, sizeof(row));
    for (size_t x = 0; x < AC_CANVAS_W; ++x)
        row[x] = white;
    for (size_t y = 0; y < BORDER; ++y) {
        memcpy(canvas->pixels + y * AC_CANVAS_W, row, sizeof(row));
        memcpy(canvas->pixels + (AC_CANVAS_H - 1u - y) * AC_CANVAS_W, row, sizeof(row));
    }
    size_t sx = MARGIN + (seq % ((AC_CANVAS_W - SQUARE - 2u * MARGIN) / 6u)) * 6u;
    size_t sy = MARGIN + (seq % ((AC_CANVAS_H - SQUARE - 2u * MARGIN) / 3u)) * 3u;
    for (size_t y = sy; y < sy + SQUARE; ++y)
        memcpy(canvas->pixels + y * AC_CANVAS_W + sx, row, SQUARE * sizeof(row[0]));
}

#endif
