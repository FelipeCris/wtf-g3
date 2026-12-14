#!/usr/bin/env python3
"""
verify_forge_pipeline.py -- verificacion de integracion de la cadena de modificacion
del DSP, END-TO-END y OFFLINE (sin gafas):

    codigo nuestro (ceva_asm)  ->  forja IM*H (forge_dsp_img)  ->
    descifrado con keystream stock (lo que hace el chip)  ->  re-desensamblado (ceva_disasm)

Comprueba que un fragmento de codigo ensamblado por nosotros entra en la imagen forjada
y "sale" identico al descifrar, y que el resto del contenedor queda intacto. NO toca
hardware ni escribe firmware; en modo real solo LEE los insumos locales.

Modos:
  selftest : sintetico, sin firmware ni tablas (CI-safe).
  real     : usa insumos locales reales (--stock-img, --stock-plain, --tables).

Pure stdlib (+ los modulos hermanos del paquete). Ej.: python -I verify_forge_pipeline.py --selftest
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ceva_asm as A          # noqa: E402
import forge_dsp_img as F     # noqa: E402
import ceva_disasm as D       # noqa: E402


def _decrypt_check(stock_img, stock_plain, forged, mod_plain, off, patch):
    """Descifra el payload forjado con el keystream del par stock y verifica."""
    h = F.parse_imh(stock_img)
    po, ps = h["pay_off"], h["pay_size"]
    cover = min(len(stock_plain), ps)
    ks = F.xor(stock_img[po:po + cover], stock_plain[:cover])
    dec = F.xor(forged[po:po + cover], ks)
    assert dec == bytes(mod_plain)[:cover], "descifrado != plaintext parcheado"
    assert dec[off:off + len(patch)] == patch, "nuestro codigo no esta en la imagen descifrada"
    return dec, po


def run_pipeline(stock_img, stock_plain, inv, insn16, lead32, off, src):
    """asm(src) -> overlay@off -> forge -> decrypt -> disasm. Devuelve (info, patch, mnems)."""
    patch, errs = A.assemble(src, inv)
    if errs:
        raise AssertionError("asm con errores: %r" % errs)
    mod = bytearray(stock_plain)
    mod[off:off + len(patch)] = patch
    forged, info = F.forge(stock_img, stock_plain, bytes(mod))
    assert len(forged) == len(stock_img), "tamano cambio en modificacion in-place"
    dec, po = _decrypt_check(stock_img, stock_plain, forged, mod, off, patch)
    rows = D.disasm(dec, off, len(patch), off, insn16, lead32, {})
    mnems = [r[2] for r in rows]
    return info, patch, mnems


def cmd_real(args):
    inv, col = A.load_inverse(args.tables)
    insn16, lead32 = D.load_insn16(args.tables)
    stock_img = open(args.stock_img, "rb").read()
    stock_plain = open(args.stock_plain, "rb").read()
    # payload real: trunca el plaintext al tamano del payload (los volcados vienen
    # redondeados a 4 KiB; el payload llega hasta pay_off+pay_size).
    h = F.parse_imh(stock_img)
    if len(stock_plain) > h["pay_size"]:
        stock_plain = stock_plain[:h["pay_size"]]
    if args.src_file:
        src = open(args.src_file, "r", encoding="utf-8").read()
        label = os.path.basename(args.src_file)
    else:
        src = "\n".join(["SQ.nop"] * args.nops)
        label = "%dx SQ.nop" % args.nops
    # run_pipeline asercio ya dec[off:off+len]==patch (kernel byte-exacto tras descifrar).
    info, patch, mnems = run_pipeline(stock_img, stock_plain, inv, insn16, lead32,
                                      args.off, src)
    print("asm: %s -> %d B (%s)" % (label, len(patch), patch.hex()))
    print("forge: total=%d (stock=%d) bytes_cambiados=%d" %
          (info["total"], len(stock_img), info["changed"]))
    if args.src_file:
        print("decrypt @0x%x: kernel byte-exacto (asercion en pipeline)" % args.off)
        print("E2E REAL OK (offline): autoria -> forja -> descifrado byte-exacto; "
              "mnemotecnia 32b por oraculo TRACE32 (ceva_disasm orientativo)")
    else:
        uniq = sorted(set(mnems))
        print("decrypt+disasm @0x%x: %r" % (args.off, uniq))
        assert uniq == ["SQ.nop"], "la region forjada no re-desensambla a SQ.nop: %r" % uniq
        print("E2E REAL OK (offline): autoria -> forja -> descifrado -> desensamblado coherente")


def cmd_selftest(_args):
    # tabla sintetica: SQ.nop + un par de idioms
    pairs = [(0x3ca0, "SQ.nop"), (0x89e6, "A.M0.add a0,a1"), (0x0000, "SC.cmps a0,a0")]
    inv, _ = A.build_inverse_from_pairs(pairs)
    insn16 = [None] * 0x10000
    lead32 = bytearray(0x10000)
    for v, dis in pairs:
        insn16[v] = dis

    import random
    rnd = random.Random(0x5EED)
    nonce = bytes(rnd.getrandbits(8) for _ in range(16))
    ks = bytes(rnd.getrandbits(8) for _ in range(0x4000))
    payload = bytearray(rnd.getrandbits(8) for _ in range(0x2000))
    stock_img = F._make_synth_stock(nonce, ks, bytes(payload))

    off = 0x400
    src = "\n".join(["SQ.nop"] * 8)
    info, patch, mnems = run_pipeline(stock_img, bytes(payload), inv, insn16, lead32, off, src)
    assert patch == b"\xa0\x3c" * 8, patch.hex()
    assert set(mnems) == {"SQ.nop"}, mnems
    assert info["total"] == len(stock_img), "total intacto"
    print("  [caso1] asm->forge->decrypt->disasm sintetico: SQ.nop coherente, total intacto")

    # el resto del payload (fuera de la zona tocada) queda intacto tras descifrar
    h = F.parse_imh(stock_img)
    po, ps = h["pay_off"], h["pay_size"]
    forged, _ = F.forge(stock_img, bytes(payload),
                        bytes(payload[:off]) + patch + bytes(payload[off + len(patch):]))
    ksf = F.xor(stock_img[po:po + ps], bytes(payload))
    dec = F.xor(forged[po:po + ps], ksf)
    assert dec[:off] == payload[:off] and dec[off + len(patch):] == payload[off + len(patch):], "resto intacto"
    print("  [caso2] bytes fuera de la zona tocada: intactos")
    print("SELFTEST OK")


def build_parser():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd")
    r = sub.add_parser("real", help="verificacion con insumos locales reales")
    r.add_argument("--stock-img", required=True)
    r.add_argument("--stock-plain", required=True)
    r.add_argument("--tables", default=A.DEF_TABLES)
    r.add_argument("--off", type=lambda s: int(s, 0), default=0x1000,
                   help="offset de CODIGO donde injertar (def 0x1000)")
    r.add_argument("--nops", type=int, default=16)
    r.add_argument("--src-file", default=None,
                   help="fichero .cevasm a ensamblar e injertar (p.ej. el kernel MRC); "
                        "si se da, ignora --nops")
    r.set_defaults(func=cmd_real)
    s = sub.add_parser("selftest", help="autotest sintetico (CI-safe)")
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
