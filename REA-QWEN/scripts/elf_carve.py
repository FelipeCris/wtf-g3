#!/usr/bin/env python3
"""Carve ELF files out of a raw ext4 image by locating target strings
and walking back to the nearest ELF header, then extracting the full file
using program-header segment extents."""

import re
import struct
import sys
from pathlib import Path


def elf_header(data, off):
    if data[off:off + 4] != b"\x7fELF":
        return None
    ei_class = data[off + 4]  # 1=32, 2=64
    if ei_class == 2:
        e_type = struct.unpack_from("<H", data, off + 16)[0]
        e_machine = struct.unpack_from("<H", data, off + 18)[0]
        e_entry = struct.unpack_from("<Q", data, off + 24)[0]
        e_phoff = struct.unpack_from("<Q", data, off + 32)[0]
        e_shoff = struct.unpack_from("<Q", data, off + 40)[0]
        e_phentsize = struct.unpack_from("<H", data, off + 54)[0]
        e_phnum = struct.unpack_from("<H", data, off + 56)[0]
        e_shentsize = struct.unpack_from("<H", data, off + 58)[0]
        e_shnum = struct.unpack_from("<H", data, off + 60)[0]
        e_shstrndx = struct.unpack_from("<H", data, off + 62)[0]
    else:
        e_type = struct.unpack_from("<H", data, off + 16)[0]
        e_machine = struct.unpack_from("<H", data, off + 18)[0]
        e_entry = struct.unpack_from("<I", data, off + 24)[0]
        e_phoff = struct.unpack_from("<I", data, off + 28)[0]
        e_shoff = struct.unpack_from("<I", data, off + 32)[0]
        e_phentsize = struct.unpack_from("<H", data, off + 46)[0]
        e_phnum = struct.unpack_from("<H", data, off + 48)[0]
        e_shentsize = struct.unpack_from("<H", data, off + 50)[0]
        e_shnum = struct.unpack_from("<H", data, off + 52)[0]
        e_shstrndx = struct.unpack_from("<H", data, off + 54)[0]
    return {
        "off": off, "class": ei_class, "type": e_type, "machine": e_machine,
        "phoff": e_phoff, "shoff": e_shoff, "phnum": e_phnum, "shnum": e_shnum,
    }


def file_extent(data, off):
    """Estimate the on-disk byte range of the ELF file starting at off.
    Uses the max file offset covered by program headers (p_offset+p_filesz)."""
    h = elf_header(data, off)
    if not h:
        return off, off + 4096
    is64 = h["class"] == 2
    max_end = off + 64
    for i in range(h["phnum"]):
        pe = h["phoff"] + i * h["phnum"] * 0 + (h["phoff"] + i * (56 if is64 else 32))
        if is64:
            p_offset = struct.unpack_from("<Q", data, pe + 8)[0]
            p_filesz = struct.unpack_from("<Q", data, pe + 32)[0]
        else:
            p_offset = struct.unpack_from("<I", data, pe + 4)[0]
            p_filesz = struct.unpack_from("<I", data, pe + 16)[0]
        end = off + p_offset + p_filesz
        if end > max_end:
            max_end = end
    return off, max_end


def find_elf_before(data, target, window=2_000_000):
    """Find the closest ELF header at or before target within window."""
    best = None
    for m in re.finditer(b"\x7fELF", data[: target + 1]):
        o = m.start()
        if target - o <= window:
            best = o
    return best


def extract(data, elf_off, out_path, max_size=200 * 1024 * 1024):
    start, end = file_extent(data, elf_off)
    if end - start > max_size:
        end = start + max_size
    blob = data[start:end]
    out_path.write_bytes(blob)
    return blob


def main():
    if len(sys.argv) < 3:
        print("usage: elf_carve.py IMAGE OUTDIR [needle]")
        sys.exit(1)
    image = Path(sys.argv[1])
    outdir = Path(sys.argv[2])
    outdir.mkdir(parents=True, exist_ok=True)
    needle = sys.argv[3].encode() if len(sys.argv) > 3 else b"libeagle_md_up"

    data = image.read_bytes()
    print(f"Image: {image} ({len(data)} bytes)")

    hits = [m.start() for m in re.finditer(re.escape(needle), data)]
    print(f"'{needle.decode()}': {len(hits)} hits at {hits[:10]}")

    # For each hit, find the ELF that contains it
    seen = set()
    results = []
    for hit in hits:
        elf_off = find_elf_before(data, hit, window=4_000_000)
        if elf_off is None or elf_off in seen:
            continue
        seen.add(elf_off)
        h = elf_header(data, elf_off)
        if h is None:
            continue
        start, end = file_extent(data, elf_off)
        length = end - start
        # Check that the needle is actually inside [start, end)
        if not (start <= hit < end):
            continue
        # Read SONAME if present (search within the file range for a plausible .so name)
        blob_sample = data[start:start + min(length, 4_000_000)]
        name_m = re.search(rb"([A-Za-z0-9_./-]+\.so[A-Za-z0-9_.]*)", blob_sample)
        suggested = name_m.group(1).decode() if name_m else f"elf_{elf_off:x}"
        suggested = suggested.replace("/", "_")
        results.append({
            "hit": hit, "elf_off": elf_off, "start": start, "end": end,
            "length": length, "suggested_name": suggested,
            "class": h["class"], "type": h["type"], "machine": h["machine"],
        })

    print(f"\nCandidate ELF files: {len(results)}")
    for i, r in enumerate(results):
        print(f"  [{i}] elf@0x{r['elf_off']:x} range=[0x{r['start']:x},0x{r['end']:x}) "
              f"len={r['length']} ({r['length']/1048576:.2f} MB) "
              f"name?={r['suggested_name']} class={r['class']}")

    # Extract the first few unique candidates
    for i, r in enumerate(results[:6]):
        out_name = f"{i:02d}_{r['suggested_name'] or 'blob'}"
        out_path = outdir / out_name
        blob = extract(data, r["elf_off"], out_path)
        print(f"  extracted [{i}] -> {out_path} ({len(blob)} bytes)")


if __name__ == "__main__":
    main()
