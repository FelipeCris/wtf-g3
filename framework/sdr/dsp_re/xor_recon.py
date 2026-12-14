#!/usr/bin/env python3
"""
xor_recon.py -- offline analysis of the Sparrow2 dsp.img set, WITHOUT the TBIE key.

Premise: TBIE is either a position-keystream stream cipher or a position-tweaked
block cipher (XTS-like). In BOTH cases, two encrypted images encrypted with the
same key/position-schedule satisfy:
    cipher_A[i] == cipher_B[i]   wherever   plain_A[i] == plain_B[i]
So XOR-ing two ciphertexts (aligned at the same payload offset) and looking for
long zero runs reveals regions of IDENTICAL plaintext -- i.e. verbatim reuse of
DJI code -- with no key required.

Also parses the IM*H copy-command table from the decrypted (plaintext) dumps to
show the segment boundaries (answers "how did they know where to cut/paste").

Pure stdlib. Usage: python -I xor_recon.py
"""
import os, struct, math

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))

def rd(p):
    with open(p, "rb") as f:
        return f.read()

def parse_imh(b):
    assert b[:4] == b"IM*H", "not IM*H: %r" % b[:4]
    (ver, total, f0c, f10, f14, f18, f1c) = struct.unpack_from("<7I", b, 0x04)
    tags = b[0x28:0x30]
    iv   = b[0x30:0x40]
    name = b[0x40:0x48].split(b"\x00")[0].decode("latin1")
    return dict(ver=ver, total=total, f0c=hex(f0c), f10=hex(f10), f14=hex(f14),
                f18=f18, f1c=f1c, tags=tags, iv=iv.hex(), name=name, filelen=len(b))

def zero_runs(x, minlen=256):
    runs = []; i = 0; n = len(x)
    while i < n:
        if x[i] == 0:
            j = i
            while j < n and x[j] == 0:
                j += 1
            if j - i >= minlen:
                runs.append((i, j - i))
            i = j
        else:
            i += 1
    return runs

def xor_bytes(a, b):
    n = min(len(a), len(b))
    return bytes(a[i] ^ b[i] for i in range(n)), n

def cmp_cipher(a, b, po_a, po_b, label):
    pa = a[po_a:]; pb = b[po_b:]
    x, n = xor_bytes(pa, pb)
    eq = x.count(0)
    runs = zero_runs(x, 256)
    big = sum(l for _, l in runs)
    print(f"  [{label}] overlap={n} identical={eq} ({100*eq/n:.2f}%)  "
          f"runs>=256:{len(runs)} cover {big} ({100*big/n:.2f}%)")
    for s, l in runs[:10]:
        print(f"      same @payload+0x{s:06x} len 0x{l:05x} ({l})")
    if len(runs) > 10:
        print(f"      ... +{len(runs)-10} more")
    return eq / n if n else 0.0

def cmp_plain(a, b, label):
    x, n = xor_bytes(a, b)
    eq = x.count(0)
    runs = zero_runs(x, 256)
    big = sum(l for _, l in runs)
    print(f"  [{label}] overlap={n} identical={eq} ({100*eq/n:.2f}%)  "
          f"runs>=256:{len(runs)} cover {big} ({100*big/n:.2f}%)")
    for s, l in runs[:16]:
        print(f"      same @0x{s:06x} len 0x{l:05x} ({l})")
    if len(runs) > 16:
        print(f"      ... +{len(runs)-16} more")

def parse_copytable(plain, label):
    print(f"  [{label}] plaintext header / copy table:")
    hdr = struct.unpack_from("<8I", plain, 0)
    print("      first 8 u32:", " ".join(f"0x{v:08x}" for v in hdr))
    for e in range(10):
        off = 0x20 + e*0x20
        if off + 0x20 > len(plain):
            break
        vals = struct.unpack_from("<8I", plain, off)
        if any(vals):
            print(f"      entry[{e}] @0x{off:03x}:", " ".join(f"0x{v:08x}" for v in vals))

def main():
    P = lambda *a: os.path.join(ROOT, *a)
    cipher_stock = P("captures","full-dump-20261204-160932","system","vendor",
                     "modem_firmware","sparrow2","za530_pro","dsp.img")
    cipher_terc  = P("captures","thirdparty-modem-imgs-20241211","dsp.img")
    plain_stock  = P("captures","dsp-plain-stock-predsp","dsp_plain.bin")
    plain_terc   = P("captures","dsp-plain-alt-predsp","dsp_plain.bin")

    bcs = rd(cipher_stock); bct = rd(cipher_terc)
    bps = rd(plain_stock);  bpt = rd(plain_terc)

    print("=== IM*H headers ===")
    hs = parse_imh(bcs); ht = parse_imh(bct)
    for k in ("ver","total","f0c","f10","f14","f18","f1c","tags","iv","name","filelen"):
        print(f"  stock.{k:6}={hs[k]!r:>22}   terc.{k:6}={ht[k]!r}")

    n = min(len(bcs), len(bct)); ep = 0
    while ep < n and bcs[ep] == bct[ep]:
        ep += 1
    print(f"\n  equal cipher prefix: 0x{ep:x} ({ep} B)")

    print("\n=== copy tables (from plaintext dumps) ===")
    parse_copytable(bps, "stock")
    parse_copytable(bpt, "terc ")

    print("\n=== PLAINTEXT compare (stock vs tercero, direct) ===")
    cmp_plain(bps, bpt, "plain stock^terc")

    print("\n=== CIPHERTEXT XOR (tercero vs za530_pro) ===")
    for po in (0x200, 0x180, 0x260, ep & ~0xf):
        cmp_cipher(bct, bcs, po, po, f"terc^stock @0x{po:x}")

    print("\n=== CIPHERTEXT XOR (tercero vs each stock profile, payoff=0x200) ===")
    base = P("captures","full-dump-20261204-160932","system","vendor",
             "modem_firmware","sparrow2")
    for prof in ("wa140","wa233","wa520","wa521","wm1695","za530_lite",
                 "wa020","wa030","wa530","universal"):
        p = os.path.join(base, prof, "dsp.img")
        if os.path.exists(p):
            cmp_cipher(bct, rd(p), 0x200, 0x200, f"terc^{prof}")

if __name__ == "__main__":
    main()
