#!/usr/bin/env python3
"""lk_dis.py -- desensamblador puntual (Thumb Cortex-M7) del LK descifrado del Sparrow2.

Imprime bytes + mnemonico de un rango [start,end) en direcciones de ejecucion (base 0x61100000),
para el RE de la rutina de verificacion de firma/checksum y de su caller (copia al destino).
No toca hardware; solo lee el .bin local pasado por ruta.

Uso:
  python -I lk_dis.py <lk_bllk.bin> <start_addr> <end_addr> [--base 0x61100000]
"""
from __future__ import annotations
import argparse
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("start")
    ap.add_argument("end")
    ap.add_argument("--base", default="0x61100000")
    a = ap.parse_args(argv)
    base = int(a.base, 0)
    start = int(a.start, 0)
    end = int(a.end, 0)
    buf = open(a.binary, "rb").read()
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True
    o0 = start - base
    o1 = end - base
    for ins in md.disasm(buf[o0:o1], start):
        b = " ".join("%02x" % x for x in ins.bytes)
        print(f"{ins.address:#010x}: {b:<12} {ins.mnemonic:8s} {ins.op_str}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
