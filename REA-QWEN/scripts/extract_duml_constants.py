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

# 1. Inspect callers of DUML_V1_FRAME (0x155868) and all DCS functions (0x14c000..0x14e12c)
# Also inspect libusb imports IAT RVAs to find exact callers of usb_bulk_write / usb_bulk_read / usb_control_msg
iat = {}
for entry in pe.DIRECTORY_ENTRY_IMPORT:
    dll = entry.dll.decode("ascii", "replace").lower()
    if dll in ("libusb0.dll", "bcrypt.dll"):
        for imp in entry.imports:
            name = imp.name.decode("ascii", "replace") if imp.name else f"ord_{imp.ordinal}"
            iat[imp.address - pe.OPTIONAL_HEADER.ImageBase] = f"{dll}!{name}"

print("=== Tracked IAT Entries ===")
for rva, name in sorted(iat.items()):
    print(f"  {hex(rva)}: {name}")

# Find indirect CALL [rip + disp32] (FF 15 disp32) to libusb0 / bcrypt
print("\n=== Direct Calls to libusb0.dll and bcrypt.dll ===")
for i in range(len(text_bytes) - 6):
    if text_bytes[i] == 0xFF and text_bytes[i+1] == 0x15:
        disp = struct.unpack_from("<i", text_bytes, i + 2)[0]
        insn_rva = text_va + i
        tgt = insn_rva + 6 + disp
        if tgt in iat:
            fn = find_func(insn_rva)
            print(f"  {hex(insn_rva)} CALL [{hex(tgt)}] {iat[tgt]:36s} in FUNC {tuple(hex(x) for x in fn) if fn else None}")

# 2. Dump hex of THIRDPARTY_BULK_RESP (0x13eba0..0x13f02d) first 256 bytes & check calls to DUML send
def dump_slice(label, rva_s, rva_e):
    foff = rva_to_foff(rva_s)
    d = relay_data[foff : foff + (rva_e - rva_s)]
    print(f"\n=== {label} ({hex(rva_s)}..{hex(rva_e)}, {len(d)} B) ===")
    for off in range(0, len(d), 32):
        print(f"  {hex(rva_s + off)}: {d[off:off+32].hex(' ')}")

# Inspect DUML_V1_FRAME (0x155868..0x1559a8) and neighboring DUML functions (0x155400..0x156200)
print("\n=== Functions around DUML_V1_FRAME (0x155400..0x156200) ===")
for b, e in funcs:
    if 0x155400 <= b <= 0x156200:
        print(f"  FUNC {hex(b)}..{hex(e)} (size={e-b})")

# Inspect CORE_EVIDENCE_ROUTE (0x14572c..0x145b00) to see approved command check!
dump_slice("CORE_EVIDENCE_ROUTE_HEAD", 0x14572c, 0x145b00)

# Inspect THIRDPARTY_BULK_RESP (0x13eba0..0x13ee00) to see PLB1-over-DUML cmd_set/cmd_id (0x3f/0x7f?)!
dump_slice("THIRDPARTY_BULK_RESP_HEAD", 0x13eba0, 0x13ee00)

# Check DUML_DISPATCH_CALLS in DCS (0x14c000..0x14d800) and STOCK_IDENTITY (0x14fdd4..0x150400)
# First find what function is called to send DUML commands by checking callers inside 0x13eba0..0x13f02d and 0x14cd7c..0x14ceb9
for label, s, e in [
    ("DCS_UPLOAD", 0x14cd7c, 0x14ceb9),
    ("STOCK_FILE_SEND", 0x157b44, 0x157c71),
    ("DUSS_DESCRIPTOR_HEAD", 0x147f10, 0x148280),
]:
    dump_slice(label, s, e)
