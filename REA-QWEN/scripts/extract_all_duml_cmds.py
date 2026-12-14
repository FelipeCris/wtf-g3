import struct
import pefile

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
RELAY_OFF = 0x50553
RELAY_SIZE = 2531840

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()
relay_data = gui_data[RELAY_OFF : RELAY_OFF + RELAY_SIZE]

pe = pefile.PE(data=relay_data, fast_load=False)
secs = [(s.Name.rstrip(b"\x00").decode("ascii", "replace"), s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData) for s in pe.sections]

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

text_sec = [s for s in secs if s[0] == ".text"][0]
text_va, text_rp, text_rs = text_sec[1], text_sec[3], text_sec[4]
text_bytes = relay_data[text_rp : text_rp + text_rs]

# Inspect callers of:
# - 0x148de4 (used by THIRDPARTY_BULK_RESP to send DUML)
# - 0x153be8 (used by DCS_UPLOAD to send DUML)
# - 0x155868 (DUML_V1_FRAME builder)
# - Also inspect 0x148de4 and 0x153be8 themselves to see their signatures!
def find_callers(target_rva):
    res = []
    for i in range(len(text_bytes) - 5):
        if text_bytes[i] == 0xE8:
            rel = struct.unpack_from("<i", text_bytes, i + 1)[0]
            insn_rva = text_va + i
            if insn_rva + 5 + rel == target_rva:
                res.append((insn_rva, find_func(insn_rva), text_bytes[max(0, i-40):i]))
    return res

for label, tgt in [
    ("SEND_DUML_A (0x148de4)", 0x148de4),
    ("SEND_DUML_B (0x153be8)", 0x153be8),
    ("DUML_V1_FRAME (0x155868)", 0x155868),
]:
    cs = find_callers(tgt)
    print(f"\n=== Callers of {label}: {len(cs)} ===")
    for rva, fn, pre in cs:
        print(f"  call @ {hex(rva)} in {tuple(hex(x) for x in fn) if fn else None}")
        print(f"    pre40: {pre.hex(' ')}")

# Also check functions around 0x14c000..0x14e12c (DCS ops) to see all their strings and calls
print("\n=== Functions in DCS / Bootstrap range 0x14be00..0x14e12c ===")
rdata_sec = [s for s in secs if s[0] == ".rdata"][0]
r_lo, r_hi = rdata_sec[1], rdata_sec[1] + rdata_sec[2]
for b, e in funcs:
    if 0x14be00 <= b < 0x14e12c:
        foff = rva_to_foff(b)
        code = relay_data[foff : foff + (e - b)]
        strs = []
        calls = []
        for i in range(len(code) - 7):
            if code[i] in (0x48, 0x4C) and code[i+1] == 0x8D and (code[i+2] & 0xC7) == 0x05:
                disp = struct.unpack_from("<i", code, i + 3)[0]
                tgt = b + i + 7 + disp
                if r_lo <= tgt < r_hi:
                    tf = rva_to_foff(tgt)
                    end = relay_data.find(b"\x00", tf, min(len(relay_data), tf + 120))
                    raw = relay_data[tf:end] if end != -1 else b""
                    if raw and all(0x20 <= x <= 0x7e for x in raw):
                        strs.append(raw.decode())
            if code[i] == 0xE8:
                rel = struct.unpack_from("<i", code, i + 1)[0]
                tgt = b + i + 5 + rel
                if tgt in (0x148de4, 0x153be8, 0x155868):
                    calls.append((hex(b+i), hex(tgt)))
        if strs or calls:
            print(f"  FUNC {hex(b)}..{hex(e)} ({e-b} B) calls={calls} strs={strs[:6]}")

# Also check DUML_V1_FRAME callers 0x13d578 (DUSS_DISCOVERY) and 0x142404 / 0x142e2c / 0x1440a8 (DJI file transfer & stock read)
# Look at bytes around 0x13d9bf, 0x142503, 0x1430d8, 0x144ae7
for label, call_rva in [
    ("DUSS_DISCOVERY_DUML", 0x13d9bf),
    ("STOCK_READ_DUML_1", 0x142503),
    ("STOCK_READ_DUML_2", 0x1430d8),
    ("DJI_UPLOAD_DUML", 0x144ae7),
    ("HELPER_139550", 0x139550),
    ("HELPER_139dbe", 0x139dbe),
    ("HELPER_139e7f", 0x139e7f),
]:
    foff = rva_to_foff(call_rva - 80)
    chunk = relay_data[foff : foff + 96]
    print(f"\n--- {label} (around {hex(call_rva)}) ---")
    for off in range(0, len(chunk), 32):
        print(f"  {hex(call_rva - 80 + off)}: {chunk[off:off+32].hex(' ')}")
