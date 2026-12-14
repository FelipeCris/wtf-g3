import struct
import pefile

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
RELAY_OFF = 0x50553
RELAY_SIZE = 2531840

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()
relay_data = gui_data[RELAY_OFF : RELAY_OFF + RELAY_SIZE]

pe = pefile.PE(data=relay_data, fast_load=False)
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

pdata_sec = [s for s in secs if s[0] == ".pdata"][0]
pdata_bytes = relay_data[pdata_sec[3] : pdata_sec[3] + pdata_sec[4]]
funcs = []
for i in range(0, len(pdata_bytes) - 11, 12):
    b, e, u = struct.unpack_from("<III", pdata_bytes, i)
    if b == 0 and e == 0:
        break
    funcs.append((b, e))
funcs.sort()

def find_func(rva):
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

def read_cstr(rva, max_len=2048):
    foff = rva_to_foff(rva)
    if foff is None or foff >= len(relay_data):
        return None
    if relay_data[foff+1:foff+2] == b"\x00" and 0x20 <= relay_data[foff] <= 0x7e and relay_data[foff+3:foff+4] == b"\x00":
        end = foff
        while end + 1 < len(relay_data) and not (relay_data[end] == 0 and relay_data[end+1] == 0) and end - foff < max_len:
            end += 2
        try:
            return "L" + repr(relay_data[foff:end].decode("utf-16le"))
        except Exception:
            pass
    end = relay_data.find(b"\x00", foff, min(len(relay_data), foff + max_len))
    if end == -1:
        end = min(len(relay_data), foff + 256)
    raw = relay_data[foff:end]
    if raw and all(b in (9, 10, 13) or 0x20 <= b <= 0x7e for b in raw):
        return repr(raw.decode("ascii"))
    return f"<hex:{relay_data[foff:foff+16].hex()}>"

def dump_func_leas(fn_start, fn_end, label):
    foff_start = rva_to_foff(fn_start)
    code = relay_data[foff_start : foff_start + (fn_end - fn_start)]
    print(f"\n================ {label}: {hex(fn_start)}..{hex(fn_end)} ({fn_end-fn_start} B) ================")
    rdata_sec = [s for s in secs if s[0] == ".rdata"][0]
    r_lo, r_hi = rdata_sec[1], rdata_sec[1] + rdata_sec[2]
    i = 0
    while i < len(code) - 7:
        if code[i] in (0x48, 0x4C) and code[i+1] == 0x8D and (code[i+2] & 0xC7) == 0x05:
            disp = struct.unpack_from("<i", code, i + 3)[0]
            insn_rva = fn_start + i
            tgt = insn_rva + 7 + disp
            if r_lo <= tgt < r_hi:
                s = read_cstr(tgt)
                if s and not s.startswith("<hex:"):
                    print(f"  {hex(insn_rva)} -> {hex(tgt)}: {s}")
        i += 1

# 1. Dump full untruncated LEA strings for shell builder & bootstrap orchestrator
dump_func_leas(0x14e12c, 0x14f047, "SHELL_HANDOFF_BUILDER")
dump_func_leas(0x15096c, 0x153986, "STOCK_BOOTSTRAP_ORCHESTRATOR")

# 2. Find functions referencing key protocol strings
targets = {
    "DUSS_DESCRIPTOR": 0x206070,       # 'DUSS USB descriptor does not match...'
    "DUSS_DISCOVERY": 0x206810,        # 'No DUSS function returned a valid matched ZV902...'
    "CORE_EVIDENCE_ROUTE": 0x207530,   # 'Core evidence route packet is not the approved command.'
    "DUML_V1_FRAME": 0x208c10,         # 'DUML frame exceeds V1 length'
    "DCS_UPLOAD": 0x207d98,            # 'DCS archive upload was not acknowledged...'
    "STOCK_IDENTITY": 0x208a10,        # 'Invalid stock identity request.'
    "STOCK_FILE_SEND": 0x208d88,       # 'Invalid stock file-send begin request.'
    "THIRDPARTY_BULK_RESP": 0x2072c0,       # 'ThirdParty bulk response timed out'
    "STAGING_POLICY": 0x206910,        # 'DJI upload basename violates the ThirdParty staging policy.'
}

text_sec = [s for s in secs if s[0] == ".text"][0]
text_va, text_rp, text_rs = text_sec[1], text_sec[3], text_sec[4]
text_bytes = relay_data[text_rp : text_rp + text_rs]

target_set = set(targets.values())
found_fns = {}
for i in range(len(text_bytes) - 7):
    if text_bytes[i] in (0x48, 0x4C) and text_bytes[i+1] == 0x8D and (text_bytes[i+2] & 0xC7) == 0x05:
        disp = struct.unpack_from("<i", text_bytes, i + 3)[0]
        insn_rva = text_va + i
        tgt = insn_rva + 7 + disp
        if tgt in target_set:
            fn = find_func(insn_rva)
            for k, v in targets.items():
                if v == tgt:
                    found_fns.setdefault(k, set()).add(fn)

print("\n=== Target Protocol Functions ===")
for k, fset in found_fns.items():
    for fn in sorted(fset):
        print(f"  {k:24s}: {hex(fn[0])}..{hex(fn[1])} (size={fn[1]-fn[0]})")

# 3. Inspect PLB1 parser & builder functions (around 0x134204)
print("\n=== Functions near PLB1 parser (0x133800..0x134a00) ===")
for b, e in funcs:
    if 0x133800 <= b <= 0x134a00:
        print(f"  FUNC {hex(b)}..{hex(e)} (size={e-b})")

# Dump raw hex of PLB1 parser (0x134204..0x1344ad) and immediate sibling functions before it
for b, e in funcs:
    if 0x133e00 <= b <= 0x134500:
        foff = rva_to_foff(b)
        code = relay_data[foff : foff + (e - b)]
        # Search for 0x50 0x4c 0x42 0x31 or 0x31 0x42 0x4c 0x50 or 0x55 or 0x3f or 0x7f
        has_plb = (b"PLB1" in code) or (b"1BLP" in code)
        print(f"  Check {hex(b)}..{hex(e)} ({e-b} B): has_PLB1={has_plb}")
        if has_plb or (0x134000 <= b <= 0x134300):
            # also print any string refs
            dump_func_leas(b, e, f"NEAR_PLB1_{hex(b)}")

# 4. Also check where "PLB1" or "1BLP" (little endian 0x31424c50 vs 0x504c4231) or 0x2ca3 or 0x0020 appear in .text
print("\n=== Search for 1BLP / PLB1 / 0x2CA3 / 0x3F / 0x7F in C++ .text (0x12c000..0x160000) ===")
cpp_start_foff = rva_to_foff(0x12c000)
cpp_end_foff = rva_to_foff(0x160000)
cpp_code = relay_data[cpp_start_foff:cpp_end_foff]
for pat_name, pat in [("PLB1 (504c4231)", b"\x50\x4c\x42\x31"), ("1BLP (31424c50)", b"\x31\x42\x4c\x50"), ("VID 0x2CA3 (a3 2c)", b"\xa3\x2c")]:
    pos = 0
    hits = []
    while True:
        idx = cpp_code.find(pat, pos)
        if idx == -1:
            break
        rva = 0x12c000 + idx
        fn = find_func(rva)
        hits.append((hex(rva), tuple(hex(x) for x in fn) if fn else None))
        pos = idx + 1
    print(f"  {pat_name}: {len(hits)} hits -> {hits[:20]}")
