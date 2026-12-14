import os
import re
import struct
import pefile

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
RELAY_OFF = 0x50553
RELAY_SIZE = 2531840

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()
relay_data = gui_data[RELAY_OFF : RELAY_OFF + RELAY_SIZE]

pe = pefile.PE(data=relay_data, fast_load=False)
image_base = pe.OPTIONAL_HEADER.ImageBase

# Build RVA <-> foff helpers
secs = []
for s in pe.sections:
    name = s.Name.rstrip(b"\x00").decode("ascii", "replace")
    secs.append((name, s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData))

def foff_to_rva(foff):
    for name, va, vs, rp, rs in secs:
        if rp <= foff < rp + rs:
            return va + (foff - rp)
    return None

def rva_to_foff(rva):
    for name, va, vs, rp, rs in secs:
        if va <= rva < va + max(vs, rs):
            return rp + (rva - va)
    return None

# Parse .pdata RUNTIME_FUNCTION entries: (BeginAddress, EndAddress, UnwindData)
pdata_sec = [s for s in secs if s[0] == ".pdata"][0]
pdata_bytes = relay_data[pdata_sec[3] : pdata_sec[3] + pdata_sec[4]]
funcs = []
for i in range(0, len(pdata_bytes) - 11, 12):
    b, e, u = struct.unpack_from("<III", pdata_bytes, i)
    if b == 0 and e == 0:
        break
    funcs.append((b, e))
funcs.sort()
print(f"Loaded {len(funcs)} .pdata functions")

def find_func(rva):
    # binary search
    lo, hi = 0, len(funcs) - 1
    while lo <= hi:
        mid = (lo + hi) // 2
        b, e = funcs[mid]
        if b <= rva < e:
            return (b, e)
        elif rva < b:
            hi = mid - 1
        else:
            lo = mid + 1
    return None

# 1. Check exact match for "adb" and "PLB1"
print("\n=== Context for 'adb' (case-insensitive) in Relay ===")
for m in re.finditer(rb"adb", relay_data, re.IGNORECASE):
    off = m.start()
    rva = foff_to_rva(off)
    print(f"  foff={hex(off)} rva={hex(rva)} ctx={relay_data[max(0,off-16):off+32]!r}")

print("\n=== Context for 'PLB1' in Relay ===")
for m in re.finditer(rb"PLB1", relay_data):
    off = m.start()
    rva = foff_to_rva(off)
    fn = find_func(rva)
    print(f"  foff={hex(off)} rva={hex(rva)} func={tuple(hex(x) for x in fn) if fn else None}")
    print(f"  bytes[-32..+48]: {relay_data[off-32:off+48].hex(' ')}")

# 2. Scan .text for RIP-relative LEA (48 8D / 4C 8D with ModRM mod=00 rm=101 -> (modrm & 0xC7) == 0x05)
text_sec = [s for s in secs if s[0] == ".text"][0]
text_va, text_vs, text_rp, text_rs = text_sec[1], text_sec[2], text_sec[3], text_sec[4]
text_bytes = relay_data[text_rp : text_rp + text_rs]

# Map RVA -> null-terminated ASCII or UTF-16 string in C++ rdata [0x201a00..0x207d00]
target_lo_rva = foff_to_rva(0x201a00)
target_hi_rva = foff_to_rva(0x207d00)
print(f"\nScanning .text for RIP-relative LEAs into C++ .rdata RVA {hex(target_lo_rva)}..{hex(target_hi_rva)}...")

def read_str_at_rva(rva):
    foff = rva_to_foff(rva)
    if foff is None or foff >= len(relay_data):
        return None
    # Check UTF-16LE first (e.g., USB\VID_2CA3)
    if relay_data[foff+1:foff+2] == b"\x00" and 0x20 <= relay_data[foff] <= 0x7e and relay_data[foff+3:foff+4] == b"\x00":
        end = foff
        while end + 1 < len(relay_data) and not (relay_data[end] == 0 and relay_data[end+1] == 0) and end - foff < 512:
            end += 2
        try:
            return "L" + repr(relay_data[foff:end].decode("utf-16le"))
        except Exception:
            pass
    # ASCII
    end = relay_data.find(b"\x00", foff, min(len(relay_data), foff + 512))
    if end == -1:
        end = min(len(relay_data), foff + 128)
    raw = relay_data[foff:end]
    if raw and all(0x09 <= b <= 0x7e for b in raw):
        return repr(raw.decode("ascii"))
    return f"<bytes:{relay_data[foff:foff+16].hex()}>"

func_xrefs = {}  # (b, e) -> list of (insn_rva, target_rva, str_val)
i = 0
n = len(text_bytes) - 7
while i < n:
    b0 = text_bytes[i]
    if b0 in (0x48, 0x4C) and text_bytes[i + 1] == 0x8D:
        modrm = text_bytes[i + 2]
        if (modrm & 0xC7) == 0x05:
            disp = struct.unpack_from("<i", text_bytes, i + 3)[0]
            insn_rva = text_va + i
            target_rva = insn_rva + 7 + disp
            if target_lo_rva <= target_rva < target_hi_rva:
                fn = find_func(insn_rva)
                sval = read_str_at_rva(target_rva)
                func_xrefs.setdefault(fn, []).append((insn_rva, target_rva, sval))
    i += 1

print(f"Found {len(func_xrefs)} functions referencing C++ .rdata strings.")

# Save complete function -> string xrefs map for forensic reference
out_xref_path = r"<REPO_ROOT>\REA-QWEN\work\strings\cpp_func_xrefs.txt"
with open(out_xref_path, "w", encoding="utf-8") as f:
    for fn in sorted(func_xrefs.keys(), key=lambda x: x[0] if x else 0):
        fn_label = f"{hex(fn[0])}..{hex(fn[1])} (size={fn[1]-fn[0]})" if fn else "UNKNOWN"
        f.write(f"\n=== FUNC {fn_label} ===\n")
        for insn_rva, target_rva, sval in func_xrefs[fn]:
            f.write(f"  {hex(insn_rva)} -> {hex(target_rva)}: {sval}\n")

print(f"Wrote {out_xref_path}")

# Also print the function containing PLB1 (0x1336a1 -> rva 0x1342a1) and its xrefs!
plb_rva = foff_to_rva(0x1336a1)
plb_fn = find_func(plb_rva)
print(f"\n=== Function containing 'PLB1' @ RVA {hex(plb_rva)}: {tuple(hex(x) for x in plb_fn)} ===")
if plb_fn in func_xrefs:
    for insn_rva, target_rva, sval in func_xrefs[plb_fn]:
        print(f"  {hex(insn_rva)} -> {hex(target_rva)}: {sval}")

# Print functions referencing shell script ("#!/system/bin/sh") and "ktop.log.999999" and "DUML"
for kw in ["#!/system/bin/sh", "ktop.log.999999", "Core evidence route", "zv902", "DUSS USB", "stock.bootstrap.launch", "duml.send", "DJI receiver rejected the final MD5"]:
    print(f"\n--- Functions referencing {kw!r} ---")
    for fn, refs in sorted(func_xrefs.items(), key=lambda x: x[0][0] if x[0] else 0):
        if any(kw in (s or "") for _, _, s in refs):
            print(f"  FUNC {hex(fn[0])}..{hex(fn[1])} (size={fn[1]-fn[0]}, {len(refs)} string refs)")
            for insn_rva, target_rva, sval in refs[:60]:
                print(f"    {hex(insn_rva)} -> {hex(target_rva)}: {sval}")
