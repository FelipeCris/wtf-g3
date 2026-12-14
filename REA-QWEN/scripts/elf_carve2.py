#!/usr/bin/env python3
"""Robust ELF carver: scan all ELF headers, estimate each file's byte range
from its program headers, and keep candidates whose range contains a target
needle (e.g., a SONAME). Extract the best matches."""

import re
import struct
import sys
from pathlib import Path


def parse_elf(data, off):
    if data[off:off + 4] != b"\x7fELF":
        return None
    ei_class = data[off + 4]
    is64 = ei_class == 2
    if is64:
        e_type = struct.unpack_from("<H", data, off + 16)[0]
        e_machine = struct.unpack_from("<H", data, off + 18)[0]
        e_phoff = struct.unpack_from("<Q", data, off + 32)[0]
        e_shoff = struct.unpack_from("<Q", data, off + 40)[0]
        e_phentsize = struct.unpack_from("<H", data, off + 54)[0]
        e_phnum = struct.unpack_from("<H", data, off + 56)[0]
    else:
        e_type = struct.unpack_from("<H", data, off + 16)[0]
        e_machine = struct.unpack_from("<H", data, off + 18)[0]
        e_phoff = struct.unpack_from("<I", data, off + 28)[0]
        e_shoff = struct.unpack_from("<I", data, off + 32)[0]
        e_phentsize = struct.unpack_from("<H", data, off + 46)[0]
        e_phnum = struct.unpack_from("<H", data, off + 48)[0]
    if e_phnum > 64 or e_phentsize < 32:
        return None
    return {
        "off": off, "class": ei_class, "is64": is64, "type": e_type,
        "machine": e_machine, "phoff": e_phoff, "phnum": e_phnum,
        "phentsize": e_phentsize,
    }


def file_range(data, h):
    """Return (start, end) byte range estimated from program headers."""
    start = h["off"]
    max_end = start + 64
    is64 = h["is64"]
    ph_step = h["phentsize"]
    for i in range(h["phnum"]):
        pe = h["phoff"] + i * ph_step
        if pe + (56 if is64 else 32) > len(data):
            break
        base = h["off"] + pe
        if is64:
            p_offset = struct.unpack_from("<Q", data, base + 8)[0]
            p_filesz = struct.unpack_from("<Q", data, base + 32)[0]
        else:
            p_offset = struct.unpack_from("<I", data, base + 4)[0]
            p_filesz = struct.unpack_from("<I", data, base + 16)[0]
        if p_filesz > 512 * 1024 * 1024 or p_offset > 2 * 1024 * 1024 * 1024:
            continue
        end = start + p_offset + p_filesz
        if end > max_end:
            max_end = end
    return start, max_end


def soname_or_name(data, start, end, limit=8 * 1024 * 1024):
    chunk = data[start:start + min(end - start, limit)]
    m = re.search(rb"([A-Za-z0-9_./+-]+\.so[A-Za-z0-9_.+-]*)", chunk)
    return m.group(1).decode() if m else None


def main():
    image = Path(sys.argv[1])
    outdir = Path(sys.argv[2])
    needle = sys.argv[3].encode() if len(sys.argv) > 3 else b"libeagle_md_up.so"
    outdir.mkdir(parents=True, exist_ok=True)

    data = image.read_bytes()
    n = len(data)
    print(f"Image: {n} bytes")

    needle_hits = [m.start() for m in re.finditer(re.escape(needle), data)]
    print(f"Needle hits: {len(needle_hits)}")

    elf_offsets = [m.start() for m in re.finditer(b"\x7fELF", data)]
    print(f"ELF headers: {len(elf_offsets)}")

    candidates = []
    for off in elf_offsets:
        h = parse_elf(data, off)
        if not h:
            continue
        if h["type"] != 3:  # only ET_DYN (shared objects / PIE)
            continue
        start, end = file_range(data, h)
        if end <= start or end > n:
            continue
        length = end - start
        if length < 4096 or length > 300 * 1024 * 1024:
            continue
        # Check if any needle hit falls inside this ELF's range
        if any(start <= hh < end for hh in needle_hits):
            name = soname_or_name(data, start, end)
            candidates.append({
                "off": off, "start": start, "end": end, "length": length,
                "name": name, "machine": h["machine"],
            })

    # Deduplicate by (start) and sort
    seen = set()
    uniq = []
    for c in sorted(candidates, key=lambda x: x["start"]):
        if c["start"] in seen:
            continue
        seen.add(c["start"])
        uniq.append(c)

    print(f"\nCandidate shared objects containing '{needle.decode()}': {len(uniq)}")
    for i, c in enumerate(uniq):
        print(f"  [{i}] start=0x{c['start']:x} len={c['length']} "
              f"({c['length']/1048576:.2f} MB) name?={c['name']}")

    # Extract up to 8
    for i, c in enumerate(uniq[:8]):
        blob = data[c["start"]:c["end"]]
        fname = (c["name"] or f"blob_{c['start']:x}").replace("/", "_")
        out = outdir / f"{i:02d}_{fname}"
        out.write_bytes(blob)
        print(f"  -> {out.name} ({len(blob)} bytes)")


if __name__ == "__main__":
    main()
