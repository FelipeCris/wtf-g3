#!/usr/bin/env python3
"""Descifrador LOGH (.enc) — AES-256-CBC + PKCS#7, header LOGH de 160 B.

Uso típico con clave/IV capturadas por frida (logh_capture_key.py):
  python logh_decrypt.py -k <hex32> -i <hex16> index.enc -o index.dec
  python logh_decrypt.py -k @key.bin -i @iv.bin S2Whole-0363-01.log.enc -o flight0363.log

Opciones:
  -k/--key   Hex (64 chars) o @ruta (binario 32 B)
  -i/--iv    Hex (32 chars) o @ruta (binario 16 B)
  -o/--out   Salida (default: <input>.dec)
  --header   Tamaño header a saltar (default 160; 0 = raw)
  --raw      Alias de --header 0 (payload puro, sin header LOGH)
  --show     Mostrar resumen + primeros bytes en texto

Valida PKCS#7; si falla, avisa (posible clave/IV incorrecta o modo distinto).
"""
import argparse
import sys
from pathlib import Path

try:
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
except ImportError:
    sys.exit("Falta 'cryptography': pip install cryptography")

LOGH_MAGIC = b"LOGH"


def load_material(spec: str, expect_len: int, name: str) -> bytes:
    if spec.startswith("@"):
        raw = Path(spec[1:]).read_bytes()
    else:
        raw = bytes.fromhex(spec.strip())
    if len(raw) != expect_len:
        raise ValueError(f"{name}: esperado {expect_len} B, recibido {len(raw)}")
    return raw


def unpad_pkcs7(data: bytes) -> bytes:
    if not data:
        raise ValueError("payload vacío")
    pad = data[-1]
    if pad < 1 or pad > 16 or pad > len(data):
        raise ValueError(f"PKCS#7 inválido (pad={pad})")
    if data[-pad:] != bytes([pad]) * pad:
        raise ValueError("PKCS#7 inválido (patrónc")
    return data[:-pad]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("-k", "--key", required=True)
    ap.add_argument("-i", "--iv", required=True)
    ap.add_argument("-o", "--out")
    ap.add_argument("--header", type=int, default=160)
    ap.add_argument("--raw", action="store_true")
    ap.add_argument("--show", action="store_true")
    args = ap.parse_args()

    if args.raw:
        args.header = 0

    key = load_material(args.key, 32, "clave")
    iv = load_material(args.iv, 16, "iv")

    data = Path(args.input).read_bytes()
    if args.header > 0:
        if len(data) < args.header:
            sys.exit(f"Archivo ({len(data)} B) más pequeño que header ({args.header} B)")
        hdr = data[:args.header]
        payload = data[args.header:]
        if hdr[:4] == LOGH_MAGIC:
            ver = int.from_bytes(hdr[4:8], "little")
            print(f"[i] LOGH header: ver={ver} magic=LOGH payload={len(payload)} B")
        else:
            print(f"[!] Header no LOGH (magic={hdr[:4]!r}); descifrando igualmente tras {args.header} B")
    else:
        payload = data
        print(f"[i] raw payload: {len(payload)} B")

    if len(payload) % 16 != 0:
        sys.exit(f"Payload ({len(payload)} B) no es múltiplo de bloque AES (16)")

    dec = Cipher(algorithms.AES(key), modes.CBC(iv)).decryptor()
    pt = dec.update(payload) + dec.finalize()

    try:
        pt_unpadded = unpad_pkcs7(pt)
        print(f"[+] PKCS#7 OK -> {len(pt_unpadded)} B (padding={len(pt)-len(pt_unpadded)})")
        out_data = pt_unpadded
    except ValueError as e:
        print(f"[!] {e}. Escribiendo sin unpadded (clave/IV probablemente incorrectas).")
        out_data = pt

    out_path = args.out or str(Path(args.input).with_suffix(".dec"))
    Path(out_path).write_bytes(out_data)
    print(f"[+] Salida: {out_path}")

    if args.show:
        sample = out_data[:96]
        printable = "".join(chr(b) if 32 <= b < 127 else "." for b in sample)
        print(f"  hex : {sample[:48].hex()}")
        print(f"  txt : {printable}")


if __name__ == "__main__":
    main()
