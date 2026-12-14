#!/usr/bin/env python3
"""Sparrow2 stock modem firmware inspector (IM*H v2 / SDRH / bootarea).

Decodes the DJI ``IM*H`` v2 container header used by the Sparrow2 modem
firmware images (``ap/cp/dsp/l1c/scp.img``), the ``SDRH`` register/NVRAM tables
(``*.bin``) and the ``bootarea.img`` wrapper, and reports a per-region Shannon
entropy profile so that encrypted vs. plaintext payloads can be told apart
WITHOUT relying on the header's crypto markers (which can be misleading).

No firmware bytes, tables or constants are embedded in this file: it only reads
files passed on the command line (read-only) and prints offsets, sizes, decoded
header fields and entropy. Intended for the local read-only dump under
``captures/`` (never modify that tree).

Usage:
    python sparrow2_imh_inspect.py <file> [<file> ...]
    python sparrow2_imh_inspect.py --json <file> [<file> ...]
    python sparrow2_imh_inspect.py --compare <fileA> <fileB> [...]   # header diff
    python sparrow2_imh_inspect.py --selftest

The tool is pure-Python stdlib (struct, math, json, argparse) and freestanding
of the dump: ``--selftest`` builds a synthetic IM*H header in memory and checks
the parser, so it can be verified in CI without any firmware present.
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from dataclasses import dataclass, field, asdict
from typing import Optional

IMH_MAGIC = b"IM*H"
SDRH_MAGIC = b"SDRH"

# IM*H v2 header field offsets (verified against the stock Sparrow2 images;
# see docs/temas/STOCK_MODEM_FW_RE.md for the byte-level evidence).
OFF_MAGIC = 0x00
OFF_HDR_VER = 0x04
OFF_TOTAL_SIZE = 0x08
OFF_RESERVED = 0x0C
OFF_HDR_SIZE = 0x10
OFF_SIG_SIZE = 0x14
OFF_PAYLOAD_SIZE = 0x18
OFF_TARGET_SIZE = 0x1C
OFF_FLAGS = 0x20
OFF_AUTH_ALG = 0x24
OFF_AUTH_ID = 0x28  # "PRAK"
OFF_ENC_ID = 0x2C   # "TBIE"/"UFIE"/0
OFF_WRAPPED_KEY = 0x30  # 16 bytes
OFF_MODULE_ID = 0x40    # 32 bytes, NUL-padded ascii
OFF_MODULE_TYPE = 0x60  # 4 bytes ("TBLD"/"TSCP"/...)
OFF_MODULE_VER = 0x64
OFF_DATE_BCD = 0x68
OFF_CKSUM_STORED = 0x6C
OFF_LOAD_ADDR = 0x90      # u32: load addr of chunk[0] (mirror of chunk table)
OFF_CKSUM_PLAIN = 0x98    # u32: checksum of the *plaintext* chunk (build-invariant)
OFF_CHUNK_COUNT = 0x9C
OFF_PAYLOAD_SHA = 0xA0    # 32 bytes: SHA-256 of ciphertext payload [hdr+sig, EOF)
OFF_CHUNK_TABLE = 0xC0    # chunk_count entries of 0x20 bytes
CHUNK_ENTRY_SIZE = 0x20


def _u32(b: bytes, off: int) -> int:
    return struct.unpack_from("<I", b, off)[0]


def _u64(b: bytes, off: int) -> int:
    return struct.unpack_from("<Q", b, off)[0]


def _ascii(b: bytes, off: int, n: int) -> str:
    raw = b[off:off + n]
    return raw.split(b"\x00", 1)[0].decode("latin-1", "replace")


def _tag(b: bytes, off: int) -> str:
    raw = b[off:off + 4]
    if all(32 <= c < 127 for c in raw):
        return raw.decode("latin-1")
    return "0x%08x" % _u32(b, off)


def shannon_entropy(data: bytes) -> float:
    if not data:
        return 0.0
    counts = [0] * 256
    for c in data:
        counts[c] += 1
    n = len(data)
    ent = 0.0
    for cnt in counts:
        if cnt:
            p = cnt / n
            ent -= p * math.log2(p)
    return ent


def entropy_profile(data: bytes, window: int = 4096):
    """Return (mean, min_window, max_window, n_windows) over fixed windows."""
    if not data:
        return (0.0, 0.0, 0.0, 0)
    mins = 8.0
    maxs = 0.0
    total = 0.0
    nwin = 0
    for i in range(0, len(data), window):
        chunk = data[i:i + window]
        if len(chunk) < window // 4:  # ignore tiny tail
            continue
        e = shannon_entropy(chunk)
        total += e
        mins = min(mins, e)
        maxs = max(maxs, e)
        nwin += 1
    if nwin == 0:  # whole thing smaller than a window
        e = shannon_entropy(data)
        return (e, e, e, 1)
    return (total / nwin, mins, maxs, nwin)


@dataclass
class Chunk:
    idx: int
    tag: str
    rel_off: int
    logical_len: int
    flags: int
    addr: int


@dataclass
class ImhHeader:
    offset: int
    hdr_ver: int
    total_size: int
    reserved: int
    hdr_size: int
    sig_size: int
    payload_size: int
    target_size: int
    flags: int
    auth_alg: int
    auth_id: str
    enc_id: str
    wrapped_key_nonzero: bool
    module_id: str
    module_type: str
    module_ver: int
    date_bcd: int
    cksum_stored: int
    load_addr: int
    cksum_plain: int
    chunk_count: int
    payload_start: int
    chunks: list = field(default_factory=list)
    payload_entropy_mean: float = 0.0
    payload_entropy_min: float = 0.0
    payload_entropy_max: float = 0.0
    payload_windows: int = 0
    encrypted: Optional[bool] = None


def parse_imh(buf: bytes, base: int = 0) -> ImhHeader:
    b = buf[base:]
    if b[OFF_MAGIC:OFF_MAGIC + 4] != IMH_MAGIC:
        raise ValueError("no IM*H magic at offset 0x%x" % base)
    sig_size = _u32(b, OFF_SIG_SIZE)
    hdr_size = _u32(b, OFF_HDR_SIZE)
    payload_size = _u32(b, OFF_PAYLOAD_SIZE)
    chunk_count = _u32(b, OFF_CHUNK_COUNT)
    # The stock images place the payload at hdr_size + sig_size.
    payload_start = hdr_size + sig_size
    chunks = []
    for i in range(chunk_count):
        off = OFF_CHUNK_TABLE + i * CHUNK_ENTRY_SIZE
        chunks.append(Chunk(
            idx=i,
            tag=_tag(b, off),
            rel_off=_u32(b, off + 4),
            logical_len=_u32(b, off + 8),
            flags=_u32(b, off + 12),
            addr=_u64(b, off + 16),
        ))
    wk = b[OFF_WRAPPED_KEY:OFF_WRAPPED_KEY + 16]
    hdr = ImhHeader(
        offset=base,
        hdr_ver=_u32(b, OFF_HDR_VER),
        total_size=_u32(b, OFF_TOTAL_SIZE),
        reserved=_u32(b, OFF_RESERVED),
        hdr_size=hdr_size,
        sig_size=sig_size,
        payload_size=payload_size,
        target_size=_u32(b, OFF_TARGET_SIZE),
        flags=_u32(b, OFF_FLAGS),
        auth_alg=_u32(b, OFF_AUTH_ALG),
        auth_id=_tag(b, OFF_AUTH_ID),
        enc_id=_tag(b, OFF_ENC_ID),
        wrapped_key_nonzero=any(wk),
        module_id=_ascii(b, OFF_MODULE_ID, 32),
        module_type=_tag(b, OFF_MODULE_TYPE),
        module_ver=_u32(b, OFF_MODULE_VER),
        date_bcd=_u32(b, OFF_DATE_BCD),
        cksum_stored=_u32(b, OFF_CKSUM_STORED),
        load_addr=_u32(b, OFF_LOAD_ADDR),
        cksum_plain=_u32(b, OFF_CKSUM_PLAIN),
        chunk_count=chunk_count,
        payload_start=payload_start,
        chunks=chunks,
    )
    payload = b[payload_start:payload_start + payload_size] if payload_size else b[payload_start:]
    mean, mn, mx, nwin = entropy_profile(payload)
    hdr.payload_entropy_mean = round(mean, 4)
    hdr.payload_entropy_min = round(mn, 4)
    hdr.payload_entropy_max = round(mx, 4)
    hdr.payload_windows = nwin
    # Decide encryption by entropy, not by markers: TBIE/UFIE ciphertext shows
    # a flat ~8.0 bits/byte across the whole payload; plaintext ARM/DSP code and
    # data never sustains that (typ. 5-7, with low-entropy zero/pad windows).
    hdr.encrypted = ((mean >= 7.5) and (mn >= 7.5)) if nwin else None
    return hdr


def find_imh(buf: bytes) -> int:
    """Return the offset of the first IM*H magic (0 or 0x400 for bootarea)."""
    for cand in (0, 0x400):
        if buf[cand:cand + 4] == IMH_MAGIC:
            return cand
    return buf.find(IMH_MAGIC)


def inspect_file(path: str) -> dict:
    with open(path, "rb") as fh:
        buf = fh.read()
    out = {"path": path, "size": len(buf)}
    if buf[:4] == SDRH_MAGIC:
        out["kind"] = "SDRH"
        out["sdrh_len_field"] = _u32(buf, 0x08) if len(buf) >= 12 else None
        mean, mn, mx, nwin = entropy_profile(buf)
        out["entropy_mean"] = round(mean, 4)
        out["entropy_min"] = round(mn, 4)
        out["entropy_max"] = round(mx, 4)
        out["encrypted"] = ((mean >= 7.5) and (mn >= 7.5)) if nwin else None
        return out
    base = find_imh(buf)
    if base < 0:
        out["kind"] = "unknown"
        mean, mn, mx, nwin = entropy_profile(buf)
        out["entropy_mean"] = round(mean, 4)
        out["entropy_min"] = round(mn, 4)
        out["entropy_max"] = round(mx, 4)
        return out
    hdr = parse_imh(buf, base)
    out["kind"] = "IM*H@0x%x" % base
    out["header"] = asdict(hdr)
    return out


def human(out: dict) -> str:
    lines = []
    lines.append("# %s  (%d B)" % (out["path"], out["size"]))
    if out["kind"].startswith("SDRH"):
        lines.append("  kind=SDRH  len_field=0x%x" % (out.get("sdrh_len_field") or 0))
        lines.append("  entropy mean=%.3f min=%.3f max=%.3f  encrypted=%s"
                     % (out["entropy_mean"], out["entropy_min"], out["entropy_max"], out["encrypted"]))
        return "\n".join(lines)
    if "header" not in out:
        lines.append("  kind=%s  entropy mean=%.3f min=%.3f max=%.3f"
                     % (out["kind"], out.get("entropy_mean", 0), out.get("entropy_min", 0), out.get("entropy_max", 0)))
        return "\n".join(lines)
    h = out["header"]
    lines.append("  kind=%s  module_id=%r type=%s ver=0x%08x date=0x%08x"
                 % (out["kind"], h["module_id"], h["module_type"], h["module_ver"], h["date_bcd"]))
    lines.append("  total=%d payload=%d (start=0x%x) target=%d hdr=0x%x sig=0x%x"
                 % (h["total_size"], h["payload_size"], h["payload_start"],
                    h["target_size"], h["hdr_size"], h["sig_size"]))
    lines.append("  auth_alg=0x%08x auth=%s enc=%s wrapped_key_nonzero=%s"
                 % (h["auth_alg"], h["auth_id"], h["enc_id"], h["wrapped_key_nonzero"]))
    lines.append("  load_addr=0x%08x  cksum_plain=0x%08x  cksum_stored=0x%08x  chunks=%d"
                 % (h["load_addr"], h["cksum_plain"], h["cksum_stored"], h["chunk_count"]))
    for c in h["chunks"]:
        lines.append("    chunk[%d] tag=%s rel=0x%x len=0x%x(%d) flags=0x%x addr=0x%x"
                     % (c["idx"], c["tag"], c["rel_off"], c["logical_len"],
                        c["logical_len"], c["flags"], c["addr"]))
    lines.append("  payload entropy mean=%.3f min=%.3f max=%.3f windows=%d  => ENCRYPTED=%s"
                 % (h["payload_entropy_mean"], h["payload_entropy_min"],
                    h["payload_entropy_max"], h["payload_windows"], h["encrypted"]))
    return "\n".join(lines)


def compare(outs: list) -> str:
    """Header-level diff across images (fields that matter per-profile)."""
    keys = ["module_id", "module_type", "module_ver", "date_bcd", "load_addr",
            "cksum_plain", "payload_size", "total_size", "chunk_count",
            "enc_id", "payload_entropy_min"]
    rows = []
    for o in outs:
        h = o.get("header")
        if not h:
            continue
        rows.append((o["path"], h))
    lines = ["# header compare (%d files)" % len(rows)]
    names = [r[0].split("/")[-2] + "/" + r[0].split("/")[-1] for r in rows]
    lines.append("%-24s " % "field" + "  ".join("%-20s" % n[-20:] for n in names))
    for k in keys:
        vals = []
        for _, h in rows:
            v = h[k]
            if isinstance(v, int) and k in ("load_addr", "cksum_plain", "date_bcd", "module_ver"):
                vals.append("0x%08x" % v)
            else:
                vals.append(str(v))
        allsame = len(set(vals)) == 1
        mark = " " if allsame else "*"
        lines.append("%s%-23s " % (mark, k) + "  ".join("%-20s" % v[-20:] for v in vals))
    lines.append("(* = differs across the compared files)")
    return "\n".join(lines)


def _selftest() -> int:
    import os

    def build(enc_id: bytes, payload: bytes, load=0x71000000, plain_ck=0xdeadbeef):
        hdr = bytearray(0xE0)
        hdr[0:4] = IMH_MAGIC
        struct.pack_into("<I", hdr, OFF_HDR_VER, 2)
        sig = b"\x00" * 0x180
        total = len(hdr) + len(sig) + len(payload)
        struct.pack_into("<I", hdr, OFF_TOTAL_SIZE, total)
        struct.pack_into("<I", hdr, OFF_HDR_SIZE, 0xE0)
        struct.pack_into("<I", hdr, OFF_SIG_SIZE, 0x180)
        struct.pack_into("<I", hdr, OFF_PAYLOAD_SIZE, len(payload))
        struct.pack_into("<I", hdr, OFF_TARGET_SIZE, total)
        struct.pack_into("<I", hdr, OFF_AUTH_ALG, 0x00000003)
        hdr[OFF_AUTH_ID:OFF_AUTH_ID + 4] = b"PRAK"
        hdr[OFF_ENC_ID:OFF_ENC_ID + 4] = enc_id
        if enc_id != b"\x00\x00\x00\x00":
            hdr[OFF_WRAPPED_KEY:OFF_WRAPPED_KEY + 16] = b"\x11" * 16
        hdr[OFF_MODULE_ID:OFF_MODULE_ID + 3] = b"l1c"
        hdr[OFF_MODULE_TYPE:OFF_MODULE_TYPE + 4] = b"TBLD"
        struct.pack_into("<I", hdr, OFF_LOAD_ADDR, load)
        struct.pack_into("<I", hdr, OFF_CKSUM_PLAIN, plain_ck)
        struct.pack_into("<I", hdr, OFF_CHUNK_COUNT, 1)
        off = OFF_CHUNK_TABLE
        hdr[off:off + 4] = b"BLLK"
        struct.pack_into("<I", hdr, off + 8, len(payload))
        struct.pack_into("<Q", hdr, off + 16, load)
        return bytes(hdr) + sig + payload

    plain = (b"ABCD" * 4096)
    enc = os.urandom(16384)
    hp = parse_imh(build(b"\x00\x00\x00\x00", plain))
    he = parse_imh(build(b"TBIE", enc))
    ok = True
    checks = [
        ("hdr_ver", hp.hdr_ver == 2),
        ("load_addr", hp.load_addr == 0x71000000),
        ("cksum_plain", hp.cksum_plain == 0xdeadbeef),
        ("chunk tag", hp.chunks[0].tag == "BLLK"),
        ("chunk addr", hp.chunks[0].addr == 0x71000000),
        ("plain not encrypted", hp.encrypted is False),
        ("tbie wrapped_key", he.wrapped_key_nonzero is True),
        ("enc payload encrypted", he.encrypted is True),
        ("entropy low<high", hp.payload_entropy_min < he.payload_entropy_min),
    ]
    for name, cond in checks:
        print("  [%s] %s" % ("OK" if cond else "FAIL", name))
        ok = ok and cond
    print("selftest:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Sparrow2 IM*H/SDRH inspector")
    ap.add_argument("files", nargs="*", help="firmware files to inspect")
    ap.add_argument("--json", action="store_true", help="emit JSON")
    ap.add_argument("--compare", action="store_true", help="header diff across files")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)
    if args.selftest:
        return _selftest()
    if not args.files:
        ap.error("no files given")
    outs = []
    for p in args.files:
        try:
            outs.append(inspect_file(p))
        except Exception as e:  # noqa: BLE001
            outs.append({"path": p, "error": str(e)})
    if args.json:
        print(json.dumps(outs, indent=2))
        return 0
    if args.compare:
        print(compare(outs))
        return 0
    for o in outs:
        if "error" in o:
            print("# %s  ERROR: %s" % (o["path"], o["error"]))
        else:
            print(human(o))
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
