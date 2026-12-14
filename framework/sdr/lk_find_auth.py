#!/usr/bin/env python3
"""lk_find_auth.py -- localizar la rutina de autenticacion de firma en el codigo LK descifrado
del Sparrow2 (ARM/Thumb Cortex-M7), para derivar el parche 'mb <addr> <val>' que la neutraliza.

Entrada: el volcado lk_bllk.bin (region 0x61100000) de
  Invoke-AltModemBringup.ps1 -Phase dump-plain -ImgSet stock -DumpLk
No toca hardware. Solo lee el .bin local.

Que hace:
  1. Busca las cadenas ASCII clave de la verificacion (failed to auth / Secure image verify
     failure / Verify success. / Begin verify image).
  2. Calcula su direccion de ejecucion (base + offset) y busca en TODO el binario las
     ocurrencias LE de 4 bytes de esa direccion = entradas de literal pool que las referencian.
  3. Desensambla (Thumb) una ventana ANTES de cada literal (donde esta el codigo que la usa) y
     marca los saltos condicionales (b.w/cbz/cbnz/bne/beq/it...) candidatos al branch auth OK/FAIL.

Uso:
  python -I lk_find_auth.py <lk_bllk.bin> [--base 0x61100000] [--window 240]
"""
from __future__ import annotations
import argparse
import struct
import sys

STRINGS = [
    b"failed to auth the image",
    b"Secure image verify failure",
    b"Verify success.",
    b"Begin verify image",
    b"verify secure image",
]


def find_ascii(buf: bytes, needle: bytes):
    out = []
    i = buf.find(needle)
    while i != -1:
        out.append(i)
        i = buf.find(needle, i + 1)
    return out


def le32_occurrences(buf: bytes, value: int):
    pat = struct.pack("<I", value)
    out = []
    i = buf.find(pat)
    while i != -1:
        if i % 2 == 0:  # literal pools alineados a 2/4
            out.append(i)
        i = buf.find(pat, i + 1)
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Localiza la auth de firma en el LK descifrado")
    ap.add_argument("binary")
    ap.add_argument("--base", default="0x61100000")
    ap.add_argument("--window", type=int, default=240, help="bytes a desensamblar antes del literal")
    a = ap.parse_args(argv)
    base = int(a.base, 0)
    buf = open(a.binary, "rb").read()
    print(f"# {a.binary}  {len(buf)} B  base={base:#x}")

    try:
        from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    except Exception as e:
        print(f"!! capstone no disponible: {e}", file=sys.stderr)
        return 2
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    for needle in STRINGS:
        offs = find_ascii(buf, needle)
        if not offs:
            continue
        for off in offs:
            run_addr = base + off
            print(f"\n=== cadena {needle!r} @ file {off:#x} (run {run_addr:#x}) ===")
            lits = le32_occurrences(buf, run_addr)
            if not lits:
                print("  (sin literal pool directo; puede referenciarse por tabla/offset)")
                continue
            for lit in lits:
                start = (max(0, lit - a.window)) & ~1
                print(f"  -- literal @ {base+lit:#x} ; codigo previo {base+start:#x}..{base+lit:#x}")
                for ins in md.disasm(buf[start:lit], base + start):
                    mark = ""
                    if ins.mnemonic.startswith(("b", "cb", "it")) and ins.mnemonic not in ("bl", "blx", "bic"):
                        mark = "   <-- SALTO (candidato auth OK/FAIL)"
                    print(f"     {ins.address:#010x}: {ins.mnemonic:8s} {ins.op_str}{mark}")
    print("\n# El parche de bypass suele forzar el branch auth-FAIL a no tomarse (NOP/invertir cond).")
    print("# Derivar 'mb <addr> <val>' del salto marcado y validarlo en gafas con -VerifyBypass.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
