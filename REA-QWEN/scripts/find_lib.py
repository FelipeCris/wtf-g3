#!/usr/bin/env python3
"""Find which ELF files contain a needle string, using a wide window
independent of program-header parsing."""
import bisect
import re
import struct
import sys
from pathlib import Path


def main():
    image = Path(sys.argv[1])
    needle = sys.argv[2].encode()
    window = int(sys.argv[3]) if len(sys.argv) > 3 else 30 * 1024 * 1024

    data = image.read_bytes()
    hits = sorted(m.start() for m in re.finditer(re.escape(needle), data))
    print(f"Needle '{needle.decode()}': {len(hits)} hits")

    elfs = sorted(m.start() for m in re.finditer(b"\x7fELF", data))
    print(f"ELF headers: {len(elfs)}")

    for h in hits:
        lo = bisect.bisect_left(elfs, h - window)
        hi = bisect.bisect_right(elfs, h)
        cands = elfs[lo:hi]
        before = [e for e in cands if e <= h]
        nearest = before[-1] if before else None
        # For the nearest, parse type and estimate size via section/program heuristics
        info = ""
        if nearest is not None:
            is64 = data[nearest + 4] == 2
            e_type = struct.unpack_from("<H", data, nearest + 16)[0]
            info = f"type={e_type} is64={is64}"
        print(f"  hit {h} (0x{h:x}): nearest ELF before = 0x{nearest:x} ({info}) dist={h - nearest if nearest else 'NA'}")


if __name__ == "__main__":
    main()
