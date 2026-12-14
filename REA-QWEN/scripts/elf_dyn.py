#!/usr/bin/env python3
"""Print DT_SONAME and DT_NEEDED for an ELF shared object (uses DT_STRTAB)."""
import struct
import sys
from pathlib import Path

DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_SONAME = 14


def main():
    for path in sys.argv[1:]:
        data = Path(path).read_bytes()
        if data[0:4] != b"\x7fELF":
            print(f"{path}: not ELF")
            continue
        is64 = data[4] == 2
        if is64:
            e_phoff = struct.unpack_from("<Q", data, 32)[0]
            e_phnum = struct.unpack_from("<H", data, 56)[0]
            e_phentsize = struct.unpack_from("<H", data, 54)[0]
        else:
            e_phoff = struct.unpack_from("<I", data, 28)[0]
            e_phnum = struct.unpack_from("<H", data, 48)[0]
            e_phentsize = struct.unpack_from("<H", data, 46)[0]
        dyn_off = dyn_size = None
        for i in range(e_phnum):
            pe = e_phoff + i * e_phentsize
            if struct.unpack_from("<I", data, pe)[0] == 2:  # PT_DYNAMIC
                if is64:
                    dyn_off = struct.unpack_from("<Q", data, pe + 8)[0]
                    dyn_size = struct.unpack_from("<Q", data, pe + 32)[0]
                else:
                    dyn_off = struct.unpack_from("<I", data, pe + 4)[0]
                    dyn_size = struct.unpack_from("<I", data, pe + 16)[0]
                break
        if dyn_off is None:
            print(f"{path}: no PT_DYNAMIC")
            continue
        ent = 24 if is64 else 8
        # Pass 1: find DT_STRTAB
        strtab_off = None
        d = dyn_off
        for _ in range(dyn_size // ent):
            if is64:
                tag = struct.unpack_from("<q", data, d)[0]
                val = struct.unpack_from("<Q", data, d + 8)[0]
            else:
                tag = struct.unpack_from("<i", data, d)[0]
                val = struct.unpack_from("<I", data, d + 4)[0]
            if tag == DT_NULL:
                break
            if tag == DT_STRTAB:
                strtab_off = val
            d += ent
        # Pass 2: collect NEEDED / SONAME
        needed, soname = [], None
        d = dyn_off
        for _ in range(dyn_size // ent):
            if is64:
                tag = struct.unpack_from("<q", data, d)[0]
                val = struct.unpack_from("<Q", data, d + 8)[0]
            else:
                tag = struct.unpack_from("<i", data, d)[0]
                val = struct.unpack_from("<I", data, d + 4)[0]
            if tag == DT_NULL:
                break
            if strtab_off is not None and tag in (DT_NEEDED, DT_SONAME):
                s = data[strtab_off + val:strtab_off + val + 200]
                name = s.split(b"\x00")[0].decode(errors="replace")
                if tag == DT_NEEDED:
                    needed.append(name)
                else:
                    soname = name
            d += ent
        print(f"{Path(path).name}")
        print(f"  SONAME: {soname}")
        print(f"  NEEDED: {needed}")


if __name__ == "__main__":
    main()
