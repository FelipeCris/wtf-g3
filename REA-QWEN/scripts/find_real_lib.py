#!/usr/bin/env python3
"""Locate the actual libeagle_md_up.so by finding large ET_DYN ELFs that
contain eagle_md symbols/strings, and report their ranges."""
import re
import struct
import sys
from pathlib import Path


def main():
    image = Path(sys.argv[1])
    data = image.read_bytes()
    n = len(data)
    print(f"Image: {n} bytes")

    # Find all occurrences of the core identifier
    for needle in [b"eagle_md_up", b"eagle_md", b"libeagle"]:
        hits = [m.start() for m in re.finditer(re.escape(needle), data)]
        print(f"'{needle.decode()}': {len(hits)} hits")

    # Find large ET_DYN ELFs and check for eagle content
    elfs = sorted(m.start() for m in re.finditer(b"\x7fELF", data))
    print(f"\nScanning {len(elfs)} ELFs for eagle_md content...")
    found = []
    for off in elfs:
        if data[off + 4] not in (1, 2):
            continue
        e_type = struct.unpack_from("<H", data, off + 16)[0]
        if e_type != 3:
            continue
        # Look in a window after this ELF for eagle strings
        window = data[off:off + min(4 * 1024 * 1024, n - off)]
        if b"eagle_md" in window or b"libeagle_md_up" in window:
            # Estimate size via program headers (best effort)
            is64 = data[off + 4] == 2
            try:
                if is64:
                    phoff = struct.unpack_from("<Q", data, off + 32)[0]
                    phnum = struct.unpack_from("<H", data, off + 56)[0]
                    phentsize = struct.unpack_from("<H", data, off + 54)[0]
                else:
                    phoff = struct.unpack_from("<I", data, off + 28)[0]
                    phnum = struct.unpack_from("<H", data, off + 48)[0]
                    phentsize = struct.unpack_from("<H", data, off + 46)[0]
                max_end = off + 64
                for i in range(phnum):
                    pe = off + phoff + i * phentsize
                    if is64:
                        po = struct.unpack_from("<Q", data, pe + 8)[0]
                        ps = struct.unpack_from("<Q", data, pe + 32)[0]
                    else:
                        po = struct.unpack_from("<I", data, pe + 4)[0]
                        ps = struct.unpack_from("<I", data, pe + 16)[0]
                    if ps < 512 * 1024 * 1024 and po < 2 * 1024 * 1024 * 1024:
                        max_end = max(max_end, off + po + ps)
            except Exception:
                max_end = off + 4096
            found.append({"off": off, "est_end": max_end, "est_size": max_end - off})

    found.sort(key=lambda x: x["off"])
    print(f"\nELFs with eagle_md in first 4MB: {len(found)}")
    for f in found:
        print(f"  elf@0x{f['off']:x} est_size={f['est_size']} ({f['est_size']/1048576:.2f} MB)")


if __name__ == "__main__":
    main()
