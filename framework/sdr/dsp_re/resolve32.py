#!/usr/bin/env python3
"""
resolve32.py -- Encode operando-preciso de instrucciones CEVA-X1622 de 32 bits.

Por que hace falta:
  La tabla seewa-eks de 32 bits (insn_32_0x100.txt.xz) solo muestrea cada 0x100:
  indexa por (word & 0x3FFFFFFF) >> 8, asi que los bits [31:30] y [7:0] (10 bits)
  NO estan en la tabla. Comprobado (2026-12-13) que esos bits SI codifican
  operandos reales -- p.ej. para 0xB3EC49E6 el byte bajo 0xE6 cambia el disasm de
  "LS1.pop{b} modu2h" (base, low8=0) a "LS1.pop{dw} modu2" (real). Por tanto el
  encode operando-preciso de 32 bits REQUIERE resolver esos bits, y la unica fuente
  de verdad para nuestra ruta de carga es el DESENSAMBLADOR del ISS (asm_oracle.py).

Motor (verificado):
  sweep_family(idx) baraja los 512 candidatos de una familia -- bit30 in {0,1} x
  low8 in 0..255, con bit31=1 y bits[29:8]=idx -- en UNA sola corrida del oraculo
  (binario de slots de 8 bytes que re-sincroniza la alineacion) y devuelve el mapa
  exacto texto<->word tal y como los decodifica TRACE32. Con ese mapa, para autorar
  una instruccion de una familia conocida se lee el word del operando deseado.

Pendiente (front-end de ensamblador, NO en este modulo): mapear un mnemonico
  objetivo -> idx de familia sin pista. Requiere la tabla completa (no muestreada) o
  un modelo de que bits son operandos; se deja como paso siguiente. De momento la
  familia se da por --idx, o se localiza con find_families_regex() / exact_idx().

Depende de: asm_oracle.py (ISS TRACE32) y de las tablas seewa-eks locales
  (captures/..., ignoradas). Ver docs/temas/DSP_CEVA_AUTHORING.md secs 4 y 7.

CLI:
    python -I resolve32.py --idx 0x33EC49         # baraja e imprime la familia
    python -I resolve32.py --find "LS0.ld\\{b\\}"  # lista familias (regex sobre base)
    python -I resolve32.py --exact "SQ.ret"        # idx con base disasm == texto
    python -I resolve32.py --selftest              # round-trip sobre firmware real
"""
import argparse
import lzma
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# python -I implica -P (no antepone el dir del script a sys.path); lo reponemos
# para poder importar el modulo hermano asm_oracle.
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from asm_oracle import OracleT32, _norm  # noqa: E402
DEF_TABLES = os.path.join(
    HERE, "..", "..", "..", "captures", "sparrow2-ceva-tools-20261212",
    "Sparrow2_CEVA", "03_Codigo", "seewa-eks", "info", "insn_decoding",
)
TAB32_XZ = "insn_32_0x100.txt.xz"

T32_32BIT_MARK = 0x80000000   # bit31 = marca de 32 bits
IDX_SHIFT = 8                 # low8 = bits[7:0]
BIT30 = 0x40000000


def idx_to_base_word(idx):
    """Word con bit31=1, bit30=0, low8=0 para un indice de tabla."""
    return (T32_32BIT_MARK | (idx << IDX_SHIFT)) & 0xFFFFFFFF


def word_to_idx(word):
    return (word & 0x3FFFFFFF) >> IDX_SHIFT


def family_candidates(idx):
    """Los 512 words de una familia: bit30 in {0,1} x low8 in 0..255."""
    base = T32_32BIT_MARK | (idx << IDX_SHIFT)
    out = []
    for b30 in (0, BIT30):
        for low8 in range(256):
            out.append((base | b30 | low8) & 0xFFFFFFFF)
    return out


class Resolver32:
    def __init__(self, orc=None, tables_dir=None):
        self.orc = orc or OracleT32()
        self.tables_dir = tables_dir or DEF_TABLES

    # -- barrido de una familia via oraculo ---------------------------------
    def sweep_family(self, idx):
        """Devuelve (word2text, text2word) para los 512 candidatos de la familia."""
        words = family_candidates(idx)
        # binario de slots de 8 bytes: [p0, p1, nop, nop] (big-endian).
        # Un insn de 32 bits ocupa 4 B; los 2 nops rellenan hasta 8, de modo que
        # cada slot re-sincroniza la alineacion pase lo que pase (robusto si algun
        # candidato decodifica distinto). La fila del candidato es la de su addr.
        NOP = 0x3CA0
        parcels = []
        for w in words:
            parcels += [(w >> 16) & 0xFFFF, w & 0xFFFF, NOP, NOP]
        rows = self.orc.disasm_parcels(parcels)
        by_addr = {addr: (code, text) for (addr, code, text) in rows}
        base_addr = self.orc.loadaddr
        word2text, text2word = {}, {}
        for s, w in enumerate(words):
            addr = base_addr + s * 8
            hit = by_addr.get(addr)
            if hit is None:
                continue
            code, text = hit
            if code != "%08X" % w:          # no quedo alineado: ignora
                continue
            word2text[w] = text
            text2word.setdefault(_norm(text), w)
        return word2text, text2word

    # -- ayudas sobre la tabla (para localizar la familia) ------------------
    def _tab_path(self):
        return os.path.join(self.tables_dir, TAB32_XZ)

    def exact_idx(self, target_text):
        """Primer idx cuyo disasm base (low8=0) == target_text. O None."""
        want = _norm(target_text)
        with lzma.open(self._tab_path(), "rt", encoding="utf-8", errors="replace") as f:
            for i, line in enumerate(f):
                dis = line.rstrip("\n").partition(" ")[2]
                if _norm(dis) == want:
                    return i
        return None

    def find_families_regex(self, pattern, limit=50):
        """Lista (idx, base_text) cuyo disasm base casa el regex. Para guia humana."""
        rx = re.compile(pattern)
        out = []
        with lzma.open(self._tab_path(), "rt", encoding="utf-8", errors="replace") as f:
            for i, line in enumerate(f):
                dis = line.rstrip("\n").partition(" ")[2]
                if rx.search(dis):
                    out.append((i, dis))
                    if len(out) >= limit:
                        break
        return out

    def encode(self, idx, target_text):
        """Word exacto de la familia 'idx' cuyo disasm (TRACE32) == target_text."""
        _, text2word = self.sweep_family(idx)
        return text2word.get(_norm(target_text))


# --------------------------------------------------------------------------
def cmd_idx(args):
    r = Resolver32()
    idx = int(args.idx, 0)
    w2t, _ = r.sweep_family(idx)
    print("familia idx=0x%X  (%d candidatos decodificados)" % (idx, len(w2t)))
    seen = set()
    for w in sorted(w2t):
        t = w2t[w]
        key = _norm(t)
        tag = "" if key not in seen else "  (dup)"
        seen.add(key)
        print("  %08X  low8=0x%02X bit30=%d  %s%s"
              % (w, w & 0xFF, (w >> 30) & 1, t, tag))
    return 0


def cmd_find(args):
    r = Resolver32()
    for idx, base in r.find_families_regex(args.find, limit=args.limit):
        print("idx=0x%-8X  base(low8=0)=%08X  %s" % (idx, idx_to_base_word(idx), base))
    return 0


def cmd_exact(args):
    r = Resolver32()
    idx = r.exact_idx(args.exact)
    if idx is None:
        print("(sin match exacto de base; el objetivo requiere low8/bit30 -> usa --idx)")
        return 1
    w = idx_to_base_word(idx)
    print("idx=0x%X  word=%08X  (verificando con el oraculo...)" % (idx, w))
    row = r.orc.disasm_word32(w)
    print("  oraculo: %s" % (row[2] if row else "(sin salida)"))
    return 0


def cmd_selftest(_args):
    """Round-trip sobre FIRMWARE REAL: para cada word real W, barrer su familia y
    confirmar que W aparece con exactamente el disasm que da el oraculo para W."""
    r = Resolver32()
    reales = {
        0xB3EC49E6: "LS1.pop{dw} modu2,?prs3",
        0x873A0E20: "LS0.ld{b} (r2)+#0xFFFFFFEC,r3h",
    }
    ok = True
    for w, expect in reales.items():
        idx = word_to_idx(w)
        w2t, t2w = r.sweep_family(idx)
        got = w2t.get(w)
        passed = got is not None and _norm(got) == _norm(expect)
        # y que encode(idx, expect) recupera un word equivalente
        enc = t2w.get(_norm(expect))
        passed &= enc is not None
        ok &= passed
        print("[%s] W=%08X idx=0x%X  barrido->%r  encode->%s"
              % ("PASS" if passed else "FAIL", w, idx, got,
                 ("%08X" % enc) if enc is not None else None))
    print("\n%s" % ("TODO OK" if ok else "FALLOS"))
    return 0 if ok else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--idx", metavar="HEX", help="baraja e imprime una familia")
    ap.add_argument("--find", metavar="REGEX", help="lista familias por regex sobre la base")
    ap.add_argument("--exact", metavar="TEXT", help="idx con base disasm == texto")
    ap.add_argument("--limit", type=int, default=50, help="tope de familias en --find")
    ap.add_argument("--selftest", action="store_true", help="round-trip sobre firmware real")
    args = ap.parse_args(argv)
    if args.selftest:
        return cmd_selftest(args)
    if args.idx:
        return cmd_idx(args)
    if args.find:
        return cmd_find(args)
    if args.exact:
        return cmd_exact(args)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
