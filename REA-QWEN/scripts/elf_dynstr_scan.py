#!/usr/bin/env python3
"""Scan all ELF shared objects in an image; report those whose .dynstr
contains a target needle. Extract the ones that are likely the library itself
(large size) vs dependents (small). Uses proper section headers."""
import bisect
import re
import struct
import sys
from pathlib import Path

ET_DYN = 3
SHT_STRTAB = 3


def read_u(data, off, fmt):
    return struct.unpack_from(fmt, data, off)[0]


def parse_sections(data, off):
    """Return list of (name, sh_offset, sh_size) and shstrtab content."""
    is64 = data[off + 4] == 2
    if is64:
        e_shoff = read_u(data, off + 40, "<Q")
        e_shnum = read_u(data, off + 60, "<H")
        e_shstrndx = read_u(data, off + 62, "<H")
        e_shentsize = read_u(data, off + 58, "<H")
    else:
        e_shoff = read_u(data, off + 32, "<I")
        e_shnum = read_u(data, off + 52, "<H")
        e_shstrndx = read_u(data, off + 54, "<H")
        e_shentsize = read_u(data, off + 50, "<H")
    if e_shoff == 0 or e_shnum == 0:
        return [], None
    sections = []
    for i in range(e_shnum):
        se = off + e_shoff + i * e_shentsize
        if is64:
            sh_name = read_u(data, se, "<I")
            sh_offset = read_u(data, se + 24, "<Q")
            sh_size = read_u(data, se + 32, "<Q")
        else:
            sh_name = read_u(data, se, "<I")
            sh_offset = read_u(data, se + 16, "<I")
            sh_size = read_u(data, se + 20, "<I")
        sections.append({"idx": i, "name_off": sh_name, "offset": sh_offset, "size": sh_size})
    # Read shstrtab
    if e_shstrndx < e_shnum:
        st = sections[e_shstrndx]
        shstr = data[off + st["offset"]:off + st["offset"] + st["size"]]
    else:
        shstr = b""
    # Resolve names
    for s in sections:
        end = shstr.find(b"\x00", s["name_off"])
        s["name"] = shstr[s["name_off"]:end if end >= 0 else len(shstr)].decode(errors="replace")
    return sections, shstr


def find_dynstr(data, off):
    sections, _ = parse_sections(data, off)
    for s in sections:
        if s["name"] == ".dynstr":
            return s["offset"], s["size"]
    return None, None


def main():
    image = Path(sys.argv[1])
    needle = sys.argv[2].encode()
    outdir = Path(sys.argv[3]) if len(sys.argv) > 3 else None
    outdir.mkdir(parents=True, exist_ok=True) if outdir else None

    data = image.read_bytes()
    n = len(data)
    elfs = sorted(m.start() for m in re.finditer(b"\x7fELF", data))
    print(f"Scanning {len(elfs)} ELF headers for needle '{needle.decode()}' in .dynstr")

    results = []
    for off in elfs:
        if data[off + 4] not in (1, 2):
            continue
        if read_u(data, off + 16, "<H") != ET_DYN:
            continue
        ds_off, ds_size = find_dynstr(data, off)
        if ds_off is None or ds_size is None:
            continue
        # .dynstr offset is relative to file start (off)
        ds_abs = off + ds_off
        if ds_abs >= n:
            continue
        ds_bytes = data[ds_abs:ds_abs + ds_size]
        if needle not in ds_bytes:
            continue
        # Estimate file size: use max section end
        sections, _ = parse_sections(data, off)
        max_end = off + 64
        for s in sections:
            end = off + s["offset"] + s["size"]
            if end > max_end:
                max_end = end
        results.append({"off": off, "dynstr_off": ds_off, "size_est": max_end - off, "sections": len(sections)})

    results.sort(key=lambda r: r["off"])
    print(f"\nFound {len(results)} shared objects with needle in .dynstr:")
    for i, r in enumerate(results):
        print(f"  [{i}] elf@0x{r['off']:x} est_size={r['size_est']} ({r['size_est']/1048576:.2f} MB) sections={r['sections']}")

    if outdir:
        for i, r in enumerate(results):
            blob = data[r["off"]:r["off"] + min(r["size_est"], 64 * 1024 * 1024)]
            out = outdir / f"{i:02d}_dynstr_hit_0x{r['off']:x}.so"
            out.write_bytes(blob)
            print(f"  -> {out.name} ({len(blob)} bytes)")


if __name__ == "__main__":
    main()
