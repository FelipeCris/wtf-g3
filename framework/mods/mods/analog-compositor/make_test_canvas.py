#!/usr/bin/env python3
"""Write a synthetic sdr-canvas.bin to test mod_analog_compositor without RF.

Same layout as framework/sdr/s2_sdr_daemon.c: 16 little-endian u32 header
(magic "OSDR" 0x5244534f, 640, 360, seq, mode, freq, dBm, ant, hsync,
reserved[7]) followed by 640x360 ARGB8888 pixels (0xAARRGGBB, little-endian).

Pattern: 8 vertical colour bars, a white 4 px border and a black/white
checker in the top-left 40x40 corner to check orientation and scaling.

    python make_test_canvas.py out.bin [--seq N]
"""
import argparse
import struct
import sys

MAGIC = 0x5244534F
W, H = 640, 360
BARS = [0xFFC0C0C0, 0xFFC0C000, 0xFF00C0C0, 0xFF00C000,
        0xFFC000C0, 0xFFC00000, 0xFF0000C0, 0xFF101010]


def pixel(x, y):
    if x < 4 or y < 4 or x >= W - 4 or y >= H - 4:
        return 0xFFFFFFFF
    if x < 40 and y < 40:
        return 0xFFFFFFFF if ((x // 8) + (y // 8)) % 2 else 0xFF000000
    return BARS[x * len(BARS) // W]


def build(seq):
    header = struct.pack("<9I7I", MAGIC, W, H, seq, 1, 5800, 0, 0, 100, *([0] * 7))
    # signal_db is signed in the daemon; 0 fits both readings.
    pixels = bytearray(W * H * 4)
    view = memoryview(pixels).cast("I")
    for y in range(H):
        for x in range(W):
            view[y * W + x] = pixel(x, y)
    return header + bytes(pixels)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out")
    ap.add_argument("--seq", type=int, default=1)
    args = ap.parse_args(argv)
    data = build(args.seq)
    assert len(data) == 64 + W * H * 4 == 921664
    if sys.byteorder != "little":
        raise SystemExit("little-endian host required")
    with open(args.out, "wb") as f:
        f.write(data)
    print(f"{args.out}: {len(data)} bytes, seq={args.seq}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
