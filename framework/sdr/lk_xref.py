#!/usr/bin/env python3
"""lk_xref.py -- lista llamadas (bl/b/bne/beq) a direcciones objetivo en el LK descifrado (Thumb).

Barre cada offset par (brute force) y desensambla una sola instruccion; evita el desincronizado
del barrido lineal sobre regiones de datos. Uso:
  python -I lk_xref.py <lk_bllk.bin> <addr1> [addr2 ...] [--base 0x61100000]
No toca hardware; solo lee el .bin local.
"""
from __future__ import annotations
import sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB


def main(argv):
    argv = argv or sys.argv[1:]
    base = 0x61100000
    args = []
    i = 0
    while i < len(argv):
        if argv[i] == "--base":
            base = int(argv[i + 1], 0)
            i += 2
            continue
        args.append(argv[i])
        i += 1
    binary = args[0]
    targets = {int(x, 0) for x in args[1:]}
    buf = open(binary, "rb").read()
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    branch = ("bl", "blx", "b", "b.w", "bne", "beq", "bne.w", "beq.w", "bge", "ble", "bhi", "bhs")
    for off in range(0, len(buf) - 4, 2):
        for ins in md.disasm(buf[off:off + 4], base + off, count=1):
            if ins.mnemonic in branch and ins.op_str.startswith("#"):
                try:
                    t = int(ins.op_str[1:], 0)
                except ValueError:
                    break
                if t in targets:
                    print(f"{ins.address:#010x}: {ins.mnemonic:6s} -> {t:#x}")
            break
    return 0


if __name__ == "__main__":
    raise SystemExit(main(None))
