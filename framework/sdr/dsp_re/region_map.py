#!/usr/bin/env python3
"""region_map.py -- mapa estructural del DSP descifrado del Sparrow2 (CEVA-X1622).

Por ventana: entropia, %ceros, %int16 pequenos (indicio IQ/coef), y por
desensamblado (tabla seewa): densidad de MAC (A.M*.mpy/mac/mad), load/store
(LS*), saltos/bucles (SQ.br/bkrep), nop. Clasifica code vs datos/coef y marca
ventanas MAC-densas (candidatas al nucleo de proceso de senal / rutina RX).

Solo lectura, offline. python -I region_map.py --bin <dsp_plano.bin> [--win 0x800]
"""
import argparse
import math
import os
import struct
import sys
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ceva_disasm as D  # noqa: E402
import ceva_asm as A     # noqa: E402


def entropy(b):
    if not b:
        return 0.0
    c = Counter(b); n = len(b)
    return -sum((v / n) * math.log2(v / n) for v in c.values())


def classify_window(rows):
    mac = ls = br = nop = undef = total = 0
    for _, _, m in rows:
        total += 1
        if m is None or m.startswith("undef"):
            undef += 1; continue
        if ".mpy" in m or ".mac" in m or ".mad" in m:
            mac += 1
        if m.startswith("LS"):
            ls += 1
        if "SQ.br" in m or "bkrep" in m or ".br " in m or m.startswith("SQ.bkrep"):
            br += 1
        if m == "SQ.nop":
            nop += 1
    return mac, ls, br, nop, undef, total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--win", type=lambda s: int(s, 0), default=0x800)
    ap.add_argument("--tables", default=A.DEF_TABLES)
    ap.add_argument("--max", type=lambda s: int(s, 0), default=0)
    args = ap.parse_args()

    insn16, lead32 = D.load_insn16(args.tables)
    data = open(args.bin, "rb").read()
    end = args.max or len(data)

    print("off       ent  zero iq    mac  ls  br  nop undef  tipo")
    for off in range(0, end, args.win):
        blk = data[off:off + args.win]
        if len(blk) < 64:
            break
        ent = entropy(blk)
        z = 100 * blk.count(0) // len(blk)
        vals = struct.unpack_from("<%dh" % (len(blk) // 2), blk)
        iq = 100 * sum(1 for v in vals if -2000 <= v <= 2000) // len(vals)
        rows = D.disasm(blk, 0, len(blk), off, insn16, lead32, {})
        mac, ls, br, nop, undef, tot = classify_window(rows)
        und = (100 * undef // tot) if tot else 100
        if und > 55 or (iq > 92 and z < 12):
            tipo = "DATOS/COEF/IQ"
        elif mac >= 3:
            tipo = "CODE *MAC*"
        elif ls + br >= 4:
            tipo = "CODE"
        else:
            tipo = "code?"
        print("0x%06x  %.2f  %3d  %3d   %3d %3d %3d %3d  %3d%%  %s" %
              (off, ent, z, iq, mac, ls, br, nop, und, tipo))


if __name__ == "__main__":
    raise SystemExit(main())
