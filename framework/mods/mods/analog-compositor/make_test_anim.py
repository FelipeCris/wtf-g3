#!/usr/bin/env python3
"""Write an animated sequence of sdr-canvas.bin frames to test the compositor
end to end without RF (Etapa 1: canvas en vivo -> VIDEO0 -> pantalla).

Same layout as framework/sdr/s2_sdr_daemon.c and make_test_canvas.py: 16
little-endian u32 header (magic "OSDR", 640, 360, seq, mode, freq, dBm, ant,
hsync, reserved[7]) + 640x360 ARGB8888. Each frame has a different seq.

Pattern per frame: colour bars scrolling to the left, a white square that
bounces around the screen, a progress bar along the bottom that fills once per
loop, and a white border. With anim_loop.sh at ~10 fps the loop lasts ~4 s.

    python make_test_anim.py OUT_DIR [--frames 40]
"""
import argparse
import os
import struct
import sys
from array import array

MAGIC = 0x5244534F
W, H = 640, 360
WHITE = 0xFFFFFFFF
BARS = [0xFFC0C0C0, 0xFFC0C000, 0xFF00C0C0, 0xFF00C000,
        0xFFC000C0, 0xFFC00000, 0xFF0000C0, 0xFF101010]
SQ = 48


def tri(t, n, span):
    """Triangle wave 0..span over n steps."""
    p = (t * 2 * span // n) % (2 * span)
    return p if p < span else 2 * span - p


def frame(t, n):
    shift = t * W // n
    row = array("I", [BARS[((x + shift) % W) * len(BARS) // W] for x in range(W)])
    px = row * H
    white_row = array("I", [WHITE]) * W
    for y in list(range(4)) + list(range(H - 4, H)):
        px[y * W:(y + 1) * W] = white_row
    edge = array("I", [WHITE]) * 4
    for y in range(H):
        px[y * W:y * W + 4] = edge
        px[(y + 1) * W - 4:(y + 1) * W] = edge
    sx = 8 + tri(t, n, W - SQ - 16)
    sy = 8 + tri(t * 3, n * 2, H - SQ - 40)
    sq = array("I", [WHITE]) * SQ
    for y in range(sy, sy + SQ):
        px[y * W + sx:y * W + sx + SQ] = sq
    pw = max(1, (W - 16) * (t + 1) // n)
    bar = array("I", [WHITE]) * pw
    for y in range(H - 22, H - 12):
        px[y * W + 8:y * W + 8 + pw] = bar
    header = struct.pack("<9I7I", MAGIC, W, H, t + 1, 1, 5800, 0, 0, 100, *([0] * 7))
    return header + px.tobytes()


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out_dir")
    ap.add_argument("--frames", type=int, default=40)
    args = ap.parse_args(argv)
    if sys.byteorder != "little":
        raise SystemExit("little-endian host required")
    if args.frames < 2 or args.frames > 999:
        raise SystemExit("--frames must be 2..999")
    os.makedirs(args.out_dir, exist_ok=True)
    for t in range(args.frames):
        data = frame(t, args.frames)
        assert len(data) == 64 + W * H * 4 == 921664
        with open(os.path.join(args.out_dir, "frame_%03d.bin" % t), "wb") as f:
            f.write(data)
    print(f"{args.out_dir}: {args.frames} frames x {len(data)} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
