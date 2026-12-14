#!/usr/bin/env python3
"""
forge_dsp_img.py -- re-empaqueta un dsp.img (contenedor IM*H v2) del modem Sparrow2
con un payload de DSP MODIFICADO, sin la clave TBIE.

Principio (ver docs/temas/DSP_FIRMWARE_FORGE.md y ALT_MODEM_BRINGUP.md):
  - TBIE se comporta como cifrado de flujo por posicion => cipher = plain XOR keystream.
  - El keystream base se obtiene offline de un par stock del MISMO nonce:
        ks_base = stock_cipher_payload XOR stock_plain
  - Para offsets mas alla del plaintext stock disponible (cola nueva) el keystream se
    recupera por ORACULO (el modem, con la firma bypasseada, descifra cualquier
    ciphertext) y se pasa aqui con --keystream-tail.

MODELO FIEL AL CONTENEDOR (corregido 2026-12-13 con la cabecera real za530_pro):
  - Se parte del .img stock INTEGRO y solo se reescriben los bytes de cipher cuyo
    plaintext cambia; TODO lo demas (cabecera, copy-table, y los bytes del payload
    cuyo plaintext no tenemos) se preserva byte a byte.
  - Layout IM*H real: hdr_size@0x10, sig_size@0x14 => pay_off = hdr+sig;
    payload_size@0x18; total@0x08 y un ESPEJO de total@0x1c; nonce@0x30; name@0x40;
    payload_sha(cipher)@0xA0. La direccion de carga NO esta en 0x1c: vive en la
    entrada 'BLLK' de la copy-table (tag + size@+0x08 + load_addr@+0x10).
  - Al CRECER el payload hay que pasar el plaintext COMPLETO (len == payload_size) y
    el keystream de cola; se actualizan total@0x08, espejo@0x1c, payload_size@0x18,
    el tamano de la entrada BLLK y payload_sha@0xA0.

IMPORTANTE (politica del repo): la imagen de firmware (stock o modificada) NO se sube
al repo. Esta herramienta y su metodo si son publicables; los .img no.

Pure stdlib. Ejecutar aislado:  python -I forge_dsp_img.py --selftest
"""
import argparse
import hashlib
import struct
import sys

MAGIC = b"IM*H"
OFF_VER = 0x04
OFF_TOTAL = 0x08
OFF_HDR = 0x10
OFF_SIG = 0x14
OFF_PAYSZ = 0x18
OFF_TOTAL2 = 0x1c          # ESPEJO de total (no es load addr)
OFF_NONCE = 0x30           # 16 B wrapped_key/nonce TBIE (se conserva del stock)
OFF_NAME = 0x40
OFF_PAYSHA = 0xA0          # SHA-256 (32 B) del payload CIFRADO
BLLK_TAG = b"BLLK"         # entrada de copy-table con size@+0x08 y load_addr@+0x10


def xor(a, b):
    n = min(len(a), len(b))
    return bytes(a[i] ^ b[i] for i in range(n))


def parse_imh(b):
    if b[:4] != MAGIC:
        raise ValueError("no es IM*H: %r" % b[:4])
    g = lambda o: struct.unpack_from("<I", b, o)[0]
    hdr_size = g(OFF_HDR)
    sig_size = g(OFF_SIG)
    pay_off = hdr_size + sig_size
    return dict(ver=g(OFF_VER), total=g(OFF_TOTAL), total2=g(OFF_TOTAL2),
                hdr_size=hdr_size, sig_size=sig_size, pay_size=g(OFF_PAYSZ),
                pay_off=pay_off, nonce=b[OFF_NONCE:OFF_NONCE + 16],
                name=b[OFF_NAME:OFF_NAME + 8].split(b"\x00")[0].decode("latin1", "replace"),
                filelen=len(b))


def find_bllk(b, hdr_size):
    """Devuelve el offset del tag BLLK en la cabecera (o None)."""
    i = b.find(BLLK_TAG, 0, max(hdr_size, 0x200))
    return i if i >= 0 else None


def apply_overlays(base, overlays, append_bytes):
    buf = bytearray(base)
    for off, blob in overlays:
        end = off + len(blob)
        if end > len(buf):
            buf.extend(b"\x00" * (end - len(buf)))
        buf[off:end] = blob
    if append_bytes:
        buf.extend(append_bytes)
    return bytes(buf)


def forge(stock_img, stock_plain, mod_plain, ks_tail=None):
    """Devuelve (out_bytes, info). No escribe a disco. Fiel al contenedor."""
    h = parse_imh(stock_img)
    pay_off, pay_size = h["pay_off"], h["pay_size"]
    if pay_off + pay_size > len(stock_img):
        raise ValueError("cabecera incoherente: pay_off+pay_size (%d) > filelen (%d)"
                         % (pay_off + pay_size, len(stock_img)))

    cover = min(len(stock_plain), pay_size)         # region con keystream conocido
    if cover == 0:
        raise ValueError("stock_plain vacio o sin solape con el payload")
    ks = xor(stock_img[pay_off:pay_off + cover], stock_plain[:cover])

    L = len(mod_plain)
    out = bytearray(stock_img)                      # base INTEGRA
    grew = False

    if L <= cover:
        # modificacion in-place (misma longitud o menor dentro de la region cubierta):
        # reescribe solo esos bytes de cipher; el resto del payload y la cola quedan stock.
        out[pay_off:pay_off + L] = xor(mod_plain, ks[:L])
        if xor(out[pay_off:pay_off + L], ks[:L]) != mod_plain:
            raise AssertionError("round-trip in-place fallido")
        new_pay_size = pay_size
    else:
        # crecer el payload: exige plaintext COMPLETO (sin bytes stock ocultos) + cola.
        if cover != pay_size:
            sys.exit("ERROR: para crecer el payload pasa el plaintext descifrado COMPLETO "
                     "como --stock-plain (payload_size=%d); el dump actual cubre %d B. "
                     "Re-vuelca con la region completa (ver ALT_MODEM_BRINGUP.md)."
                     % (pay_size, cover))
        extra = L - cover
        if ks_tail is None:
            sys.exit("ERROR: el payload crece %d B mas alla del stock; faltan %d B de "
                     "keystream de cola. Recuperalos por oraculo y pasalos con "
                     "--keystream-tail." % (extra, extra))
        if len(ks_tail) < extra:
            sys.exit("ERROR: --keystream-tail aporta %d B pero se necesitan %d B."
                     % (len(ks_tail), extra))
        ks_full = ks + ks_tail[:extra]
        new_cipher = xor(mod_plain, ks_full)
        if xor(new_cipher, ks_full) != mod_plain:
            raise AssertionError("round-trip de crecimiento fallido")
        trailer = stock_img[pay_off + pay_size:]    # bytes tras el payload (normalmente 0)
        out = bytearray(stock_img[:pay_off]) + new_cipher + trailer
        new_pay_size = L
        grew = True
        total = len(out)
        struct.pack_into("<I", out, OFF_PAYSZ, new_pay_size)
        struct.pack_into("<I", out, OFF_TOTAL, total)
        struct.pack_into("<I", out, OFF_TOTAL2, total)   # espejo
        bllk = find_bllk(out, h["hdr_size"])
        if bllk is not None:
            struct.pack_into("<I", out, bllk + 0x08, new_pay_size)  # size de carga

    # payload_sha(cipher) siempre recomputado (reflejamos los bytes reales del payload)
    cipher_payload = bytes(out[pay_off:pay_off + new_pay_size])
    out[OFF_PAYSHA:OFF_PAYSHA + 32] = hashlib.sha256(cipher_payload).digest()

    changed = max(0, len(out) - len(stock_img))
    for i in range(min(len(out), len(stock_img))):
        if out[i] != stock_img[i]:
            changed += 1
    info = dict(name=h["name"], pay_off=pay_off, pay_size=new_pay_size,
                total=len(out), cover=cover, grew=grew,
                ks_tail_used=max(0, L - cover), changed=changed,
                pay_sha=out[OFF_PAYSHA:OFF_PAYSHA + 32].hex(), nonce=h["nonce"].hex())
    return bytes(out), info


def _read(p):
    with open(p, "rb") as f:
        return f.read()


def cmd_forge(args):
    stock_img = _read(args.stock_img)
    stock_plain = _read(args.stock_plain)
    ks_tail = _read(args.keystream_tail) if args.keystream_tail else None

    if args.mod_plain:
        mod_plain = _read(args.mod_plain)
    else:
        overlays = []
        for spec in (args.overlay or []):
            if ":" not in spec:
                sys.exit("--overlay espera OFF:FILE (p.ej. 0x3bc0c:marker.bin)")
            off_s, fp = spec.split(":", 1)
            overlays.append((int(off_s, 0), _read(fp)))
        append_bytes = _read(args.append) if args.append else b""
        if not overlays and not append_bytes:
            sys.exit("sin --mod-plain hay que dar al menos un --overlay o --append")
        mod_plain = apply_overlays(stock_plain, overlays, append_bytes)

    out, info = forge(stock_img, stock_plain, mod_plain, ks_tail=ks_tail)
    with open(args.out, "wb") as f:
        f.write(out)
    print("OK forjado: %s" % args.out)
    print("  name=%s payload=%d total=%d  crecio=%s" %
          (info["name"], info["pay_size"], info["total"], info["grew"]))
    print("  bytes cambiados vs stock=%d  cover=%d  ks_tail_usado=%d" %
          (info["changed"], info["cover"], info["ks_tail_used"]))
    print("  payload_sha=%s" % info["pay_sha"])
    print("  nonce(conservado)=%s" % info["nonce"])
    print("  (imagen NO se sube al repo; cargar por bypass #2 -- ver ALT_MODEM_BRINGUP.md)")


def _make_synth_stock(nonce, ks, payload_plain, pay_off=0x200, name=b"dsp",
                      load_addr=0x73200000):
    """Fabrica un IM*H sintetico coherente (payload llega hasta EOF)."""
    pay_size = len(payload_plain)
    cipher = xor(payload_plain, ks[:pay_size])
    hdr = bytearray(pay_off)
    hdr[0:4] = MAGIC
    struct.pack_into("<I", hdr, OFF_VER, 2)
    struct.pack_into("<I", hdr, OFF_HDR, 0xE0)
    struct.pack_into("<I", hdr, OFF_SIG, pay_off - 0xE0)
    struct.pack_into("<I", hdr, OFF_PAYSZ, pay_size)
    hdr[OFF_NONCE:OFF_NONCE + 16] = nonce
    hdr[OFF_NAME:OFF_NAME + len(name)] = name
    # entrada BLLK (tag, _, size@+8, _, load_addr@+0x10)
    bo = 0xC0
    hdr[bo:bo + 4] = BLLK_TAG
    struct.pack_into("<I", hdr, bo + 0x08, pay_size)
    struct.pack_into("<I", hdr, bo + 0x10, load_addr)
    img = bytearray(bytes(hdr) + cipher)
    struct.pack_into("<I", img, OFF_TOTAL, len(img))
    struct.pack_into("<I", img, OFF_TOTAL2, len(img))
    img[OFF_PAYSHA:OFF_PAYSHA + 32] = hashlib.sha256(bytes(cipher)).digest()
    return bytes(img)


def cmd_selftest(_args):
    import random
    rnd = random.Random(0xC5EA)
    nonce = bytes(rnd.getrandbits(8) for _ in range(16))
    ks = bytes(rnd.getrandbits(8) for _ in range(0x6000))
    payload_plain = bytes(rnd.getrandbits(8) for _ in range(0x3000))   # payload real
    stock_img = _make_synth_stock(nonce, ks, payload_plain)
    h = parse_imh(stock_img)
    pay_off, pay_size = h["pay_off"], h["pay_size"]

    # dump PARCIAL (como el real: mas corto que el payload)
    partial = payload_plain[:0x2800]
    ks_cover = xor(stock_img[pay_off:pay_off + len(partial)], partial)

    # --- caso 1: modificacion in-place dentro de la region cubierta ---
    mod = bytearray(partial)
    mod[0x100:0x108] = b"G3-MODv1"
    out, info = forge(stock_img, partial, bytes(mod))
    assert info["total"] == len(stock_img), "caso1 total preservado"
    assert info["pay_size"] == pay_size, "caso1 payload_size intacto"
    # bytes fuera de la zona tocada == stock (incl. el payload no cubierto 0x2800..0x3000)
    assert out[pay_off + len(partial):] == stock_img[pay_off + len(partial):], "caso1 cola stock preservada"
    assert xor(out[pay_off:pay_off + len(mod)], ks_cover[:len(mod)]) == bytes(mod), "caso1 round-trip"
    assert out[OFF_PAYSHA:OFF_PAYSHA + 32] == hashlib.sha256(out[pay_off:pay_off + pay_size]).digest(), "caso1 sha"
    assert parse_imh(out)["nonce"] == nonce, "caso1 nonce"
    print("  [caso1] in-place (dump parcial): total/payload/cola intactos, round-trip OK")

    # --- caso 2: crecer con plaintext COMPLETO + keystream de cola ---
    tail_plain = b"\xAB" * 0x800
    mod2 = bytes(payload_plain) + tail_plain
    ks_tail = ks[pay_size:pay_size + 0x800]
    out2, info2 = forge(stock_img, payload_plain, mod2, ks_tail=ks_tail)
    h2 = parse_imh(out2)
    assert h2["pay_size"] == pay_size + 0x800, "caso2 payload_size crecido"
    assert h2["total"] == len(out2) == h2["total2"], "caso2 total y espejo"
    bllk = find_bllk(out2, h2["hdr_size"])
    assert struct.unpack_from("<I", out2, bllk + 0x08)[0] == pay_size + 0x800, "caso2 BLLK size"
    ks_full = xor(stock_img[pay_off:pay_off + pay_size], payload_plain) + ks_tail
    assert xor(out2[pay_off:pay_off + len(mod2)], ks_full) == mod2, "caso2 round-trip"
    print("  [caso2] crecer con plaintext completo + cola: size fields y BLLK OK, round-trip OK")

    # --- caso 3: crecer con dump PARCIAL => debe abortar (plaintext incompleto) ---
    try:
        forge(stock_img, partial, bytes(partial) + b"\x00" * 0x10, ks_tail=b"\x00" * 0x10)
    except SystemExit as e:
        assert "COMPLETO" in str(e), "caso3 mensaje"
        print("  [caso3] crecer con dump parcial: aborta como se espera")
    else:
        raise AssertionError("caso3 deberia abortar")

    # --- caso 4: crecer sin keystream de cola => debe abortar ---
    try:
        forge(stock_img, payload_plain, bytes(payload_plain) + b"\x00" * 0x10, ks_tail=None)
    except SystemExit as e:
        assert "oraculo" in str(e), "caso4 mensaje"
        print("  [caso4] crecer sin keystream: aborta como se espera")
    else:
        raise AssertionError("caso4 deberia abortar")

    # --- caso 5: overlays/append desde la base ---
    ov = apply_overlays(partial, [(0x100, b"XY")], b"\x01\x02\x03")
    assert ov[0x100:0x102] == b"XY" and ov[-3:] == b"\x01\x02\x03", "caso5 overlay"
    print("  [caso5] overlays/append: OK")

    print("SELFTEST OK")


def build_parser():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd")
    f = sub.add_parser("forge", help="forja un dsp.img modificado")
    f.add_argument("--stock-img", required=True, help="IM*H stock (contenedor integro)")
    f.add_argument("--stock-plain", required=True, help="payload stock descifrado (volcado)")
    f.add_argument("--mod-plain", help="plaintext modificado completo a cifrar")
    f.add_argument("--overlay", action="append", metavar="OFF:FILE",
                   help="injerta FILE en la base a partir de OFF (repetible)")
    f.add_argument("--append", metavar="FILE", help="anade FILE al final de la base")
    f.add_argument("--keystream-tail", help="keystream del oraculo para la cola nueva")
    f.add_argument("--out", required=True, help="dsp.img de salida (NO subir al repo)")
    f.set_defaults(func=cmd_forge)
    s = sub.add_parser("selftest", help="autotest offline sin firmware")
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
