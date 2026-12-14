#!/usr/bin/env python3
"""Generate a clean, identifier-free AVSTATE1 durable-state seed for the
analog-video plugin.

The analog-video loader (libanalog_loader.so) refuses to start an analog session
if its durable-state file is missing: its preflight reads
  /blackbox/system/thirdparty/etc/plugins/analog-video.state
with open() WITHOUT O_CREAT and treats ENOENT as fatal ("S2 durable state read
failed rc=-2"). The sealed vendor installer seeds this file; a plain file-copy
install of the plugin does not, which blocks the receiver.

File format (reverse-engineered):
  * 8192 bytes = two 4096-byte slots (log-structured double buffer).
  * Each slot: magic "AVSTATE1" @0x00, version (uint32 LE) @0x08 in {1,2,3},
    settings freq_mhz (uint32 LE) @0x18, scale_percent (uint32 LE) @0x1C,
    and a CRC32 (zlib/IEEE, poly 0xEDB88320) over the first 0xFFC bytes stored
    LE @0xFFC. Fields @0x0C and @0x10 are 0 for a settings-only record.
  * The loader accepts "both slots byte-identical with @0x0C and @0x10 == 0" as a
    clean, no-pending-session state and proceeds. The reader also re-serializes
    the parsed record and requires it to match byte-for-byte, so only the exact
    canonical layout below is valid.

This seed is a version-1 settings-only record duplicated into both slots. It
contains NO boot_id/UUID or any per-unit identifier -- only the two numeric
settings below -- so it is safe to install on any zv902/38460 unit.

Usage:
  python3 make-analog-state-seed.py [--freq-mhz 5658] [--scale-percent 225] OUT
Then on the goggles (as root), with the plugin already installed:
  adb push <OUT> /data/local/tmp/avstate.seed
  adb shell 'cp /data/local/tmp/avstate.seed \
      /blackbox/system/thirdparty/etc/plugins/analog-video.state && \
    chmod 600 /blackbox/system/thirdparty/etc/plugins/analog-video.state && \
    chown root:root /blackbox/system/thirdparty/etc/plugins/analog-video.state && \
    : > /blackbox/system/thirdparty/etc/plugins/analog-video.s2.lock && \
    chmod 600 /blackbox/system/thirdparty/etc/plugins/analog-video.s2.lock && \
    rm -f /data/local/tmp/avstate.seed'
  # then reboot (physical on Goggles 3) and select the Analog source.
"""
import argparse
import struct
import zlib

SLOT_SIZE = 0x1000
CRC_OFF = 0xFFC
MAGIC = b"AVSTATE1"


def build_slot(freq_mhz: int, scale_percent: int) -> bytes:
    buf = bytearray(SLOT_SIZE)
    buf[0x00:0x08] = MAGIC
    struct.pack_into("<I", buf, 0x08, 1)             # version 1
    # 0x0C and 0x10 stay 0 (no pending/session record)
    struct.pack_into("<I", buf, 0x18, freq_mhz)      # settings: frequency MHz
    struct.pack_into("<I", buf, 0x1C, scale_percent)  # settings: scale percent
    crc = zlib.crc32(bytes(buf[:CRC_OFF])) & 0xFFFFFFFF
    struct.pack_into("<I", buf, CRC_OFF, crc)
    return bytes(buf)


def build_state(freq_mhz: int, scale_percent: int) -> bytes:
    slot = build_slot(freq_mhz, scale_percent)
    return slot + slot  # both slots identical -> clean, no-pending state


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", help="output path for the 8192-byte seed")
    ap.add_argument("--freq-mhz", type=int, default=5658,
                    help="analog frequency in MHz (5470-5945; default 5658)")
    ap.add_argument("--scale-percent", type=int, default=225,
                    help="display scale percent (100-225, step 5; default 225)")
    args = ap.parse_args()
    data = build_state(args.freq_mhz, args.scale_percent)
    assert len(data) == 2 * SLOT_SIZE
    with open(args.out, "wb") as fh:
        fh.write(data)
    print(f"wrote {args.out} ({len(data)} bytes); "
          f"freq_mhz={args.freq_mhz} scale_percent={args.scale_percent}")


if __name__ == "__main__":
    main()
