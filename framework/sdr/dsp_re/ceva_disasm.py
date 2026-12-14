#!/usr/bin/env python3
"""
ceva_disasm.py — Desensamblador por tabla para el DSP CEVA del Sparrow2.

Usa las tablas de lookup máquina->desensamblado TRACE32 del proyecto seewa-eks
(fxsheep), entregadas por un investigador en Sparrow2_CEVA.zip. NO contiene las
tablas (son de terceros, licenciadas): se pasan por --tables (por defecto la
carpeta ignorada donde se extrajo el paquete).

Codificación (README seewa-eks + validacion contra nuestro firmware):
  - Flujo de "parcels" de 16 bits little-endian.
  - Para cada parcel v: se consulta insn_16[v]. Si la entrada es de la forma
    "undef 0xVVVV0000" (es decir, el propio v desplazado 16 bits, con los 16 bits
    bajos a cero) => NO es una instruccion de 16 bits valida: es la mitad ALTA de
    una instruccion de 32 bits -> word32 = (v<<16)|p1 (parcel alto primero en
    memoria), lookup en insn_32.
  - En cualquier otro caso insn_16[v] ya da la instruccion de 16 bits (la
    combinacion VLIW "|| ..." viene horneada en la propia entrada de la tabla).
  - NOP de 16 bits = 0x3ca0 (SQ.nop).
  - NOTA: bit15 NO indica por si solo 32 bits (p.ej. 0x89E6, 0x9AA0, 0xDC80 son
    instrucciones de 16 bits validas). El unico criterio es la entrada "undef ...0000".

Tablas:
  - insn_16.txt           : 65536 lineas "0xHHHH <disasm>" (indice = valor de 16 bits).
  - insn_32_0x100.txt.xz  : 4194304 lineas "0xWWWWWWWW <disasm>", indice n = palabra
                            (0x80000000 | (n<<8)); es decir, 8 bits bajos = 0.
                            Para una palabra arbitraria: idx = (word & 0x3FFFFFFF) >> 8.

Solo lectura. No modifica el binario.
"""
import argparse
import lzma
import os
import sys

DEF_TABLES = os.path.join(
    "captures", "sparrow2-ceva-tools-20261212", "Sparrow2_CEVA",
    "03_Codigo", "seewa-eks", "info", "insn_decoding",
)


def _is_32bit_lead(v, dis):
    """True si la entrada de 16 bits es 'undef 0xVVVV0000' => mitad alta de un insn de 32 bits."""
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


def load_insn16(tables_dir):
    path = os.path.join(tables_dir, "insn_16.txt")
    tab = [None] * 0x10000
    lead32 = bytearray(0x10000)  # 1 si v es mitad alta de un insn de 32 bits
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line:
                continue
            k, _, dis = line.partition(" ")
            try:
                idx = int(k, 16)
            except ValueError:
                continue
            if 0 <= idx < 0x10000:
                tab[idx] = dis
                if _is_32bit_lead(idx, dis):
                    lead32[idx] = 1
    return tab, lead32


def collect_needed_32(data, start, end, lead32):
    """Primera pasada: recoge los indices de 32 bits que aparecen en la region."""
    need = set()
    pos = start
    while pos + 1 < end:
        p0 = data[pos] | (data[pos + 1] << 8)
        if lead32[p0]:
            if pos + 3 >= end:
                break
            p1 = data[pos + 2] | (data[pos + 3] << 8)
            word = ((p0 << 16) | p1) & 0xFFFFFFFF
            need.add((word & 0x3FFFFFFF) >> 8)
            pos += 4
        else:
            pos += 2
    return need


def load_insn32_subset(tables_dir, needed):
    """Segunda pasada: una sola lectura del .xz, rellena solo los indices pedidos."""
    path = os.path.join(tables_dir, "insn_32_0x100.txt.xz")
    out = {}
    if not needed:
        return out
    remaining = set(needed)
    with lzma.open(path, "rt", encoding="utf-8", errors="replace") as f:
        for i, line in enumerate(f):
            if i in remaining:
                _, _, dis = line.rstrip("\n").partition(" ")
                out[i] = dis
                remaining.discard(i)
                if not remaining:
                    break
    return out


def disasm(data, start, length, base, insn16, lead32, insn32):
    end = min(len(data), start + length)
    pos = start
    out = []
    while pos + 1 < end:
        addr = base + (pos - start)
        p0 = data[pos] | (data[pos + 1] << 8)
        if lead32[p0]:
            if pos + 3 >= end:
                out.append((addr, "%04x" % p0, "<trunc32>"))
                break
            p1 = data[pos + 2] | (data[pos + 3] << 8)
            word = ((p0 << 16) | p1) & 0xFFFFFFFF
            idx = (word & 0x3FFFFFFF) >> 8
            low8 = word & 0xFF
            dis = insn32.get(idx, "<no32:%08x>" % word)
            if low8:
                dis = "%s   ; +low8=0x%02x" % (dis, low8)
            out.append((addr, "%08x" % word, dis))
            pos += 4
        else:
            dis = insn16[p0] if insn16[p0] is not None else "<no16:%04x>" % p0
            out.append((addr, "%04x" % p0, dis))
            pos += 2
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--start", default="0", help="offset hex/dec en el fichero")
    ap.add_argument("--len", default="0x400", help="longitud en bytes")
    ap.add_argument("--base", default=None, help="direccion base para mostrar (def=start)")
    ap.add_argument("--tables", default=DEF_TABLES)
    ap.add_argument("--stats", action="store_true", help="solo estadisticas de cobertura")
    args = ap.parse_args()

    start = int(args.start, 0)
    length = int(args.len, 0)
    base = int(args.base, 0) if args.base is not None else start

    with open(args.bin, "rb") as f:
        data = f.read()
    end = min(len(data), start + length)

    insn16, lead32 = load_insn16(args.tables)
    needed = collect_needed_32(data, start, end, lead32)
    insn32 = load_insn32_subset(args.tables, needed)

    rows = disasm(data, start, length, base, insn16, lead32, insn32)

    if args.stats:
        n16 = n32 = bad16 = bad32 = nop = 0
        for _, mc, dis in rows:
            if len(mc) == 4:
                n16 += 1
                if dis.startswith("<no16") or dis.startswith("undef"):
                    bad16 += 1
                if "nop" in dis:
                    nop += 1
            else:
                n32 += 1
                if dis.startswith("<no32") or "undef" in dis:
                    bad32 += 1
                if "nop" in dis:
                    nop += 1
        tot = n16 + n32
        print("region 0x%x..0x%x (%d bytes)" % (start, end, end - start))
        print("instrucciones: %d  (16b=%d, 32b=%d)" % (tot, n16, n32))
        print("no-decodificables: 16b=%d  32b/undef=%d" % (bad16, bad32))
        if tot:
            print("cobertura decodificable: %.1f%%" % (100.0 * (tot - bad16 - bad32) / tot))
            print("densidad nop: %.1f%%" % (100.0 * nop / tot))
        return

    for addr, mc, dis in rows:
        print("%08x  %-8s  %s" % (addr, mc, dis))


if __name__ == "__main__":
    main()
