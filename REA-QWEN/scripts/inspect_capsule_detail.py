#!/usr/bin/env python3
"""Inspect ELF .symtab, sections, strings, and THIRDPARTYBND header in detail."""
import hashlib
import io
import json
import re
import struct
import tarfile
from pathlib import Path

CAPSULE_DIR = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_extracted")
ANALYSIS_JSON = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_static_analysis.json")
DETAIL_JSON = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_detail.json")

data_base = json.loads(ANALYSIS_JSON.read_text(encoding="utf-8"))

def read_cstr(buf: bytes, offset: int) -> str:
    if offset < 0 or offset >= len(buf):
        return ""
    end = buf.find(b"\x00", offset)
    if end == -1:
        end = len(buf)
    return buf[offset:end].decode("utf-8", errors="replace")

def parse_symtab_and_all_strings(path: Path) -> dict:
    raw = path.read_bytes()
    e_shoff = struct.unpack_from("<Q", raw, 40)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", raw, 58)
    secs = []
    for i in range(e_shnum):
        sh = struct.unpack_from("<IIQQQQIIQQ", raw, e_shoff + i * e_shentsize)
        secs.append(sh)
    shstr = raw[secs[e_shstrndx][4]:secs[e_shstrndx][4] + secs[e_shstrndx][5]]
    by_name = {}
    sec_summary = []
    for i, sh in enumerate(secs):
        name = read_cstr(shstr, sh[0])
        sec_summary.append({"name": name, "addr": hex(sh[3]), "off": hex(sh[4]), "size": sh[5], "type": sh[1]})
        by_name[name] = sh

    symtab_funcs = []
    if ".symtab" in by_name and ".strtab" in by_name:
        st = by_name[".symtab"]
        strt = by_name[".strtab"]
        strbuf = raw[strt[4]:strt[4] + strt[5]]
        entsize = st[9] or 24
        count = st[5] // entsize
        for i in range(count):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", raw, st[4] + i * entsize)
            stype = st_info & 0xf
            sbind = st_info >> 4
            if stype == 2 and st_shndx != 0:  # STT_FUNC defined
                nm = read_cstr(strbuf, st_name)
                if nm and not nm.startswith("$"):
                    symtab_funcs.append({"name": nm, "addr": hex(st_value), "size": st_size, "bind": sbind})

    # Also scan full file strings for small ELFs or .rodata for big ones
    pat = re.compile(rb"[ -~]{4,240}")
    if path.name == "libthirdparty-native-installer.so":
        # Check largest sections and scan first 1000 strings from .rodata + .data + .text? No, rodata/data/dynstr
        ro_strings = []
        for sn in (".rodata", ".data.rel.ro", ".data"):
            if sn in by_name:
                s = by_name[sn]
                for m in pat.finditer(raw[s[4]:s[4]+s[5]]):
                    ro_strings.append(m.group(0).decode("ascii", errors="ignore"))
        # Also check if there is embedded compressed/ELF data in .rodata or elsewhere
        # Check high-entropy / embedded signatures
        embeds = []
        for sig, label in [(b"\x7fELF", "ELF"), (b"\x1f\x8b\x08", "GZIP"), (b"THIRDPARTY", "THIRDPARTY"), (b"ustar", "USTAR"), (b"VARTD", "VARTD"), (b"VPSIGN", "VPSIGN")]:
            pos = 0
            found = []
            while len(found) < 10:
                idx = raw.find(sig, pos)
                if idx == -1:
                    break
                found.append(hex(idx))
                pos = idx + 1
            if found:
                embeds.append({label: found})
    else:
        ro_strings = []
        for sn in (".rodata", ".data.rel.ro", ".data"):
            if sn in by_name:
                s = by_name[sn]
                for m in pat.finditer(raw[s[4]:s[4]+s[5]]):
                    ro_strings.append(m.group(0).decode("ascii", errors="ignore"))
        embeds = []

    return {
        "sections_nonzero": [s for s in sec_summary if s["size"] > 0],
        "symtab_func_count": len(symtab_funcs),
        "symtab_funcs_sample": symtab_funcs[:200],
        "ro_strings_count": len(ro_strings),
        "ro_strings": ro_strings[:1000],
        "embeds": embeds,
    }

def parse_thirdpartybnd(path: Path) -> dict:
    raw = path.read_bytes()
    hdr = raw[:64]
    # Header bytes: 5649534f52424e44 0100 2000 04000000 7f020000 01000000 a6af0e00 00000000
    magic, ver, hdr_size, entry_count, manifest_len, flags, payload_len = struct.unpack_from("<8sHHIIIQ", raw, 0)
    res = {
        "size": len(raw),
        "magic": magic.decode("ascii", errors="replace"),
        "version": ver,
        "hdr_size": hdr_size,
        "entry_count": entry_count,
        "manifest_len": manifest_len,
        "flags": flags,
        "payload_len": payload_len,
        "hdr_plus_manifest_plus_payload": hdr_size + manifest_len + payload_len,
        "trailing_bytes": len(raw) - (hdr_size + manifest_len + payload_len),
    }
    # Dump bytes right after hdr_size (manifest?) and trailing bytes (signature?)
    man_bytes = raw[hdr_size:hdr_size + manifest_len]
    res["manifest_hex_head"] = man_bytes[:128].hex()
    res["manifest_ascii"] = "".join(chr(b) if 32 <= b < 127 else "." for b in man_bytes)
    # Check if trailing bytes is 64-byte Ed25519 signature or similar
    tail_off = hdr_size + manifest_len + payload_len
    if tail_off < len(raw):
        res["trailing_hex"] = raw[tail_off:].hex()
    # Check what starts at hdr_size + manifest_len
    pay_start = hdr_size + manifest_len
    res["payload_magic_hex"] = raw[pay_start:pay_start+32].hex()
    # Try parsing manifest_bytes as table of entries or JSON or binary records
    # Also check if payload starts with gzip (1f 8b) or tar or ar
    pay = raw[pay_start:pay_start + payload_len]
    # Search for .ipk or gzip headers inside payload or manifest
    gz_offsets = []
    pos = 0
    while len(gz_offsets) < 20:
        idx = pay.find(b"\x1f\x8b\x08", pos)
        if idx == -1:
            break
        gz_offsets.append(idx)
        pos = idx + 1
    res["payload_gzip_offsets"] = gz_offsets
    # Check if manifest is JSON or binary records
    try:
        res["manifest_utf8"] = man_bytes.decode("utf-8")
    except UnicodeDecodeError:
        pass
    # Also check if payload itself is gzip/tar
    if pay.startswith(b"\x1f\x8b"):
        try:
            with tarfile.open(fileobj=io.BytesIO(pay), mode="r:gz") as tf:
                res["payload_tar_members"] = [{"name": m.name, "size": m.size} for m in tf.getmembers()]
        except Exception as e:
            res["payload_tar_err"] = str(e)
    return res

detail = {"elfs": {}, "thirdpartybnd": parse_thirdpartybnd(CAPSULE_DIR / "standard.thirdpartybundle")}
for name in data_base["elfs"]:
    detail["elfs"][name] = parse_symtab_and_all_strings(CAPSULE_DIR / name)

DETAIL_JSON.write_text(json.dumps(detail, indent=2, ensure_ascii=False), encoding="utf-8")

print("=== THIRDPARTYBND ===")
print(json.dumps(detail["thirdpartybnd"], indent=2))
print("\n=== ELFS SECTIONS & SYMTAB ===")
for name, d in detail["elfs"].items():
    top_secs = sorted(d["sections_nonzero"], key=lambda x: -x["size"])[:8]
    print(f"\n[{name}] symtab_funcs={d['symtab_func_count']} ro_strings={d['ro_strings_count']} embeds={d['embeds']}")
    print("  top sections:", [(s["name"], s["size"]) for s in top_secs])
    print("  sample funcs:", [f["name"] for f in d["symtab_funcs_sample"][:35]])
