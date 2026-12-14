#!/usr/bin/env python3
"""Dump formatted ELF symbols, strings, and THIRDPARTYBND IPK metadata for documentation."""
import io
import json
import struct
import tarfile
from pathlib import Path

BASE = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_extracted")
S = json.loads(Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_static_analysis.json").read_text(encoding="utf-8"))
D = json.loads(Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_detail.json").read_text(encoding="utf-8"))
OUT = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_dump.txt")

lines = []
def p(msg=""):
    lines.append(str(msg))

p("=== FULL 19-MEMBER INVENTORY (SHA-256) ===")
for name, m in S["members"].items():
    p(f"{name}\t{m['kind']}\t{m['size']}\t{m['sha256']}\t{m['md5']}")

for name, e in S["elfs"].items():
    sz = S["members"][name]["size"]
    p(f"\n================ {name} ({sz:,} B) ================")
    p(f"Type: {e['type']} | Arch: {e['machine']} | Entry: {e['entry']} | Interp: {e['interp']} | SONAME: {e['soname']} | Symtab: {e['has_symtab']}")
    p(f"NEEDED: {e['needed']}")
    p(f"Exports ({e['exports_count']}): {e['exports']}")
    p(f"Imports ({e['imports_count']}): {e['imports']}")
    raw = (BASE / name).read_bytes()
    for sec in e["sections"]:
        if sec["name"] == ".comment":
            off = int(sec["offset"], 16)
            p("Comment: " + raw[off:off + sec["size"]].replace(b"\x00", b" | ").decode("utf-8", "replace"))
    p("Sections:")
    for sec in e["sections"]:
        if sec["size"] > 0:
            p(f"  {sec['name']:22s} {sec['type']:16s} addr={sec['addr']:10s} off={sec['offset']:10s} size={sec['size']}")
    dt = D["elfs"][name]
    p(f"Symtab funcs ({dt['symtab_func_count']}): {[f['name'] for f in dt['symtab_funcs_sample']]}")
    if name in ("thirdparty-native-bootstrap", "thirdparty-recovery-verify", "thirdparty-gui-files"):
        p(f"ALL rodata strings ({len(dt['ro_strings'])}):")
        for st in dt["ro_strings"]:
            p("  " + st)
    else:
        p(f"Interesting strings ({e['interesting_strings_count']} total, showing up to 160):")
        for st in e["interesting_strings_sample"][:160]:
            p("  " + st)

# Inspect THIRDPARTYBND IPK controls and file lists
vb = (BASE / "standard.thirdpartybundle").read_bytes()
magic, ver, hdr_sz, cnt, man_len, flags, pay_len = struct.unpack_from("<8sHHIIIQ", vb, 0)
pay_off = hdr_sz + man_len + 64
pos = hdr_sz
p("\n================ THIRDPARTYBND IPK CONTROLS ================")
for i in range(cnt):
    nlen, flags_e, off_e, sz_e = struct.unpack_from("<IIQQ", vb, pos)
    sha_e = vb[pos + 24:pos + 56].hex()
    name = vb[pos + 120:pos + 120 + nlen].decode("utf-8")
    pos += 120 + nlen
    raw = vb[pay_off + off_e:pay_off + off_e + sz_e]
    ap = 8
    ctrl_txt = ""
    ctrl_files = []
    data_list = []
    while ap + 60 <= len(raw):
        h = raw[ap:ap + 60]
        an = h[:16].decode("ascii", "replace").strip().rstrip("/")
        asz = int(h[48:58].decode("ascii").strip())
        ab = raw[ap + 60:ap + 60 + asz]
        if an == "control.tar.gz":
            with tarfile.open(fileobj=io.BytesIO(ab), mode="r:gz") as tf:
                ctrl_files = [m.name for m in tf.getmembers()]
                for m in tf.getmembers():
                    if m.name.endswith("control") and m.isfile():
                        ctrl_txt = tf.extractfile(m).read().decode("utf-8", "replace")
        elif an == "data.tar.gz":
            with tarfile.open(fileobj=io.BytesIO(ab), mode="r:gz") as tf:
                data_list = [(m.name, m.size, "sym:" + m.linkname if m.issym() else "file") for m in tf.getmembers() if m.isfile() or m.issym()]
        ap += 60 + asz + (asz % 2)
    p(f"\n--- {name} ({sz_e:,} B, sha256={sha_e}) ---")
    p(f"control_files: {ctrl_files}")
    p(ctrl_txt.strip())
    p(f"data_files ({len(data_list)}):")
    for fn, fs, fk in data_list[:35]:
        p(f"  {fn} ({fs} B, {fk})")

OUT.write_text("\n".join(lines), encoding="utf-8")
print(f"Wrote {len(lines)} lines to {OUT}")
