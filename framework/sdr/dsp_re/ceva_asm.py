#!/usr/bin/env python3
"""
ceva_asm.py -- ensamblador por tabla para el DSP CEVA del Sparrow2 (inverso de
ceva_disasm.py). Permite escribir NUESTRO propio codigo de DSP y emitir los bytes.

Metodo (honesto y reproducible):
  - La tabla insn_16.txt de seewa-eks es una enumeracion COMPLETA 0x0000..0xFFFF ->
    desensamblado. Invirtiendola obtenemos, para cada instruccion de 16 bits (las que
    NO son 'undef 0xVVVV0000'), un mapa EXACTO  texto-desensamblado -> valor de 16 bits.
    => ensamblador de 16 bits exacto, por coincidencia de cadena.
  - Las instrucciones de 32 bits: la tabla de 32 bits esta muestreada a granularidad
    0x100 (8 bits bajos = 0), asi que NO permite fijar el byte bajo. Para 32 bits se
    usa la directiva cruda  .word 0xWWWWWWWW  (encoding exacto; p0=alto, p1=bajo en
    memoria), hasta que TRACE32 de precision de operandos. Tambien  .half 0xHHHH  cruda.
  - Es "ensamblar por ejemplo": se compone mirando el desensamblado de fragmentos
    reales (round-trip con ceva_disasm.py).

Sintaxis de entrada (texto):
  - una instruccion por linea; el texto debe coincidir EXACTO con el desensamblado
    (incluida la combinacion VLIW "a || b" tal como sale de la tabla).
  - directivas:  .word 0xWWWWWWWW  |  .half 0xHHHH  |  .byte 0xNN[,0xNN...]
  - comentarios con ';'; lineas en blanco ignoradas. (OJO: '#' NO es comentario:
    es el prefijo de inmediato en CEVA, p.ej. "(r0)+#1".)

Las tablas son de terceros (licenciadas): NO se incluyen; se pasan por --tables.
Pure stdlib. Autotest offline sin tablas:  python -I ceva_asm.py --selftest
"""
import argparse
import os
import struct
import sys

DEF_TABLES = os.path.join(
    "captures", "sparrow2-ceva-tools-20261212", "Sparrow2_CEVA",
    "03_Codigo", "seewa-eks", "info", "insn_decoding",
)


def _is_32bit_lead(v, dis):
    if dis is None or not dis.startswith("undef 0x"):
        return False
    hexpart = dis[len("undef 0x"):].strip()
    if len(hexpart) != 8:
        return False
    try:
        val = int(hexpart, 16)
    except ValueError:
        return False
    return (val & 0xFFFF) == 0 and (val >> 16) == v


def build_inverse_from_pairs(pairs):
    """pairs: iterable de (v, disasm). Devuelve (inv, collisions).
    inv: {disasm_normalizado: v} solo para instrucciones de 16 bits reales."""
    inv = {}
    collisions = 0
    for v, dis in pairs:
        if dis is None:
            continue
        dis = dis.strip()
        if not dis or dis.startswith("undef") or _is_32bit_lead(v, dis):
            continue
        key = " ".join(dis.split())          # normaliza espacios
        if key in inv:
            collisions += 1
            continue                           # conserva el primer v
        inv[key] = v
    return inv, collisions


def load_inverse(tables_dir):
    path = os.path.join(tables_dir, "insn_16.txt")

    def gen():
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.rstrip("\n")
                if not line:
                    continue
                k, _, dis = line.partition(" ")
                try:
                    v = int(k, 16)
                except ValueError:
                    continue
                if 0 <= v < 0x10000:
                    yield v, dis
    return build_inverse_from_pairs(gen())


def _strip_comment(line):
    # Solo ';' inicia comentario. '#' es prefijo de inmediato en CEVA (no comentario).
    return line.split(";", 1)[0].strip()


def assemble(text, inv):
    """Devuelve (bytes, errores). errores: lista de (num_linea, texto, motivo)."""
    out = bytearray()
    errors = []
    for n, raw in enumerate(text.splitlines(), 1):
        line = _strip_comment(raw)
        if not line:
            continue
        low = line.lower()
        try:
            if low.startswith(".word"):
                w = int(line.split()[1], 0) & 0xFFFFFFFF
                out += struct.pack("<HH", (w >> 16) & 0xFFFF, w & 0xFFFF)  # p0 alto primero
                continue
            if low.startswith(".half"):
                out += struct.pack("<H", int(line.split()[1], 0) & 0xFFFF)
                continue
            if low.startswith(".byte"):
                for tok in line[len(".byte"):].replace(",", " ").split():
                    out.append(int(tok, 0) & 0xFF)
                continue
        except (IndexError, ValueError):
            errors.append((n, raw, "directiva mal formada"))
            continue
        key = " ".join(line.split())
        v = inv.get(key)
        if v is None:
            errors.append((n, raw, "mnemonico no encontrado en la tabla"))
            continue
        out += struct.pack("<H", v)
    return bytes(out), errors


def cmd_asm(args):
    inv, col = load_inverse(args.tables)
    with open(args.src, "r", encoding="utf-8", errors="replace") as f:
        text = f.read()
    data, errors = assemble(text, inv)
    if errors:
        for n, raw, why in errors:
            sys.stderr.write("L%d: %s   <- %s\n" % (n, raw.strip(), why))
        sys.exit("ensamblado con %d error(es); no se escribe salida" % len(errors))
    with open(args.out, "wb") as f:
        f.write(data)
    print("OK ensamblado: %s  (%d bytes, tabla con %d colisiones ignoradas)"
          % (args.out, len(data), col))


def cmd_selftest(_args):
    # tabla sintetica minima que imita la forma de insn_16 (16b reales + un 32-lead)
    pairs = [
        (0x3ca0, "SQ.nop"),
        (0x89e6, "A.M0.add a0,a1"),
        (0xb391, "LS1.ld (r0)+#1,a0"),
        (0xdc80, "SQ.dint || SC.cmps"),
        (0x8000, "undef 0x80000000"),   # mitad alta de 32b -> se ignora en el inverso
        (0x0000, "SC.cmps a0,a0"),
    ]
    inv, col = build_inverse_from_pairs(pairs)
    assert "SQ.nop" in inv and inv["SQ.nop"] == 0x3ca0
    assert "undef 0x80000000" not in inv, "los 32-lead no entran al inverso"

    src = """
; ejemplo: unos idioms + una instruccion de 32 bits cruda
SQ.nop
A.M0.add a0,a1          ; comentario al vuelo
LS1.ld (r0)+#1,a0
.word 0x89e600a0        ; 32b exacta (byte bajo preciso via .word)
.half 0x3ca0
SQ.dint || SC.cmps
""".strip()
    data, errors = assemble(src, inv)
    assert not errors, "errores inesperados: %r" % errors
    # verificacion: 16b -> 2B LE; .word -> 4B (p0 alto primero)
    exp = (struct.pack("<H", 0x3ca0) + struct.pack("<H", 0x89e6)
           + struct.pack("<H", 0xb391)
           + struct.pack("<HH", 0x89e6, 0x00a0)
           + struct.pack("<H", 0x3ca0)
           + struct.pack("<H", 0xdc80))
    assert data == exp, "bytes inesperados: %s" % data.hex()
    print("  [caso1] ensambla 16b exactos + .word/.half/comentarios: OK")

    # round-trip conceptual: decodificar los 16b por la tabla directa coincide
    direct = {v: d for v, d in pairs}
    p0 = struct.unpack_from("<H", data, 0)[0]
    assert direct[p0] == "SQ.nop", "round-trip 16b"
    print("  [caso2] round-trip 16b (asm->valor->disasm) coincide")

    # error: mnemonico inexistente no escribe salida
    _, errs = assemble("ESTO.no.existe x,y", inv)
    assert errs and errs[0][2].startswith("mnemonico"), "deberia marcar error"
    print("  [caso3] mnemonico inexistente: marcado como error")

    print("SELFTEST OK")


def build_parser():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd")
    a = sub.add_parser("asm", help="ensambla un .cevasm a bytes")
    a.add_argument("--src", required=True, help="fuente (texto, una instruccion por linea)")
    a.add_argument("--out", required=True, help="salida binaria")
    a.add_argument("--tables", default=DEF_TABLES)
    a.set_defaults(func=cmd_asm)
    s = sub.add_parser("selftest", help="autotest offline sin tablas")
    s.set_defaults(func=cmd_selftest)
    return p


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    if "--selftest" in argv:
        return cmd_selftest(None)
    p = build_parser()
    args = p.parse_args(argv)
    if not getattr(args, "func", None):
        p.print_help()
        return 2
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
