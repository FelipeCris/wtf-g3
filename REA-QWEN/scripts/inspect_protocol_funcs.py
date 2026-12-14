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

def dump_hex(label, rva_start, rva_end):
    foff = rva_to_foff(rva_start)
    data = relay_data[foff : foff + (rva_end - rva_start)]
    print(f"\n=== {label} ({hex(rva_start)}..{hex(rva_end)}, {len(data)} B) ===")
    for off in range(0, len(data), 32):
        chunk = data[off:off+32]
        print(f"  {hex(rva_start + off)}: {chunk.hex(' ')}")

# 1. Dump PLB1 parser (0x134204..0x1344ad) and PLB1 serializer candidate right before/after
dump_hex("PLB1_PARSER", 0x134204, 0x1344ad)
# Also check 0x1340bc..0x134202 and 0x1344b0..0x134658 (likely PLB1 builder!)
dump_hex("PLB1_SIBLING_BEFORE", 0x1340bc, 0x134202)
dump_hex("PLB1_SIBLING_AFTER", 0x1344b0, 0x134658)

# 2. Dump DUML V1 frame builder (0x155868..0x1559a8)
dump_hex("DUML_V1_FRAME", 0x155868, 0x1559a8)

# 3. Check all functions calling DUML_V1_FRAME (0x155868) or nearby DUML send helpers!
text_sec = [s for s in secs if s[0] == ".text"][0]
text_va, text_rp, text_rs = text_sec[1], text_sec[3], text_sec[4]
text_bytes = relay_data[text_rp : text_rp + text_rs]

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

def find_callers(target_rva):
    callers = []
    for i in range(len(text_bytes) - 5):
        if text_bytes[i] == 0xE8:
            rel = struct.unpack_from("<i", text_bytes, i + 1)[0]
            insn_rva = text_va + i
            if insn_rva + 5 + rel == target_rva:
                callers.append((insn_rva, find_func(insn_rva)))
    return callers

for name, tgt in [
    ("PLB1_PARSER(0x134204)", 0x134204),
    ("DUML_V1_FRAME(0x155868)", 0x155868),
    ("DUSS_DESCRIPTOR(0x147f10)", 0x147f10),
    ("CORE_EVIDENCE_ROUTE(0x14572c)", 0x14572c),
    ("DCS_UPLOAD(0x14cd7c)", 0x14cd7c),
]:
    cs = find_callers(tgt)
    print(f"\nCallers of {name}: {len(cs)}")
    for c_rva, fn in cs[:20]:
        print(f"  call @ {hex(c_rva)} in FUNC {tuple(hex(x) for x in fn) if fn else None}")

# 4. Inspect THIRDPARTY_BULK_RESP (0x13eba0..0x13f02d) and CORE_EVIDENCE_ROUTE (0x14572c..0x145daa) for DUML constants
# Specifically look for calls inside 0x13eba0..0x13f02d and 0x14572c..0x145daa and 0x147f10..0x148698
def dump_bytes_summary(label, rva_start, rva_end):
    foff = rva_to_foff(rva_start)
    code = relay_data[foff : foff + (rva_end - rva_start)]
    # Print all E8 calls and RIP-relative LEAs in order
    print(f"\n=== Calls & String LEAs in {label} ({hex(rva_start)}..{hex(rva_end)}) ===")
    rdata_sec = [s for s in secs if s[0] == ".rdata"][0]
    r_lo, r_hi = rdata_sec[1], rdata_sec[1] + rdata_sec[2]
    i = 0
    while i < len(code) - 5:
        if code[i] == 0xE8:
            rel = struct.unpack_from("<i", code, i + 1)[0]
            tgt = rva_start + i + 5 + rel
            if text_va <= tgt < text_va + text_rs:
                # verify tgt is a function start in .pdata
                fn = find_func(tgt)
                if fn and fn[0] == tgt:
                    # show 16 bytes before call to see register arg setup
                    pre = code[max(0, i-20):i].hex(" ")
                    print(f"  {hex(rva_start+i)} CALL {hex(tgt)}  | pre: {pre}")
        if i < len(code) - 7 and code[i] in (0x48, 0x4C) and code[i+1] == 0x8D and (code[i+2] & 0xC7) == 0x05:
            disp = struct.unpack_from("<i", code, i + 3)[0]
            tgt = rva_start + i + 7 + disp
            if r_lo <= tgt < r_hi:
                tf = rva_to_foff(tgt)
                end = relay_data.find(b"\x00", tf, min(len(relay_data), tf + 160))
                raw = relay_data[tf:end] if end != -1 else b""
                if raw and all(0x20 <= b <= 0x7e for b in raw):
                    print(f"  {hex(rva_start+i)} LEA  {hex(tgt)}  -> {raw.decode()!r}")
        i += 1

dump_bytes_summary("THIRDPARTY_BULK_RESP", 0x13eba0, 0x13f02d)
dump_bytes_summary("CORE_EVIDENCE_ROUTE", 0x14572c, 0x145daa)
dump_bytes_summary("DUSS_DESCRIPTOR", 0x147f10, 0x148698)
