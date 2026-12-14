import hashlib
import json
import os
import re
import struct

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
RELAY_PATH = os.path.join(os.path.expanduser("~"), r"AppData\Local\ThirdParty\Companion\0.1.20-4d3a7a905e22ac3f\thirdparty-companion.exe")
EXPECTED_RELAY_SHA256 = "484c3935c482b5a0b3b33806a3994e7c30bf3906b22feeb056c913057ac89774"
EXPECTED_RELAY_SIZE = 2531840

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()

print(f"GUI size: {len(gui_data)}, sha256: {hashlib.sha256(gui_data).hexdigest()}")

# Find all MZ headers inside GUI binary
mz_offsets = []
pos = 0
while True:
    idx = gui_data.find(b"MZ", pos)
    if idx == -1:
        break
    # Check if PE signature exists at e_lfanew
    if idx + 0x40 <= len(gui_data):
        e_lfanew = struct.unpack_from("<I", gui_data, idx + 0x3C)[0]
        if 0x40 <= e_lfanew <= 0x1000 and idx + e_lfanew + 4 <= len(gui_data):
            if gui_data[idx + e_lfanew : idx + e_lfanew + 4] == b"PE\x00\x00":
                mz_offsets.append((idx, e_lfanew))
    pos = idx + 1

print("Embedded PE headers found:", [(hex(off), hex(lfa)) for off, lfa in mz_offsets])

for off, lfa in mz_offsets:
    if off == 0:
        continue
    # Try parsing PE sections to compute embedded PE size
    pe_off = off + lfa
    machine, num_sec = struct.unpack_from("<HH", gui_data, pe_off + 4)
    opt_hdr_size = struct.unpack_from("<H", gui_data, pe_off + 20)[0]
    sec_off = pe_off + 24 + opt_hdr_size
    max_end = 0
    secs = []
    for i in range(num_sec):
        s = gui_data[sec_off + i * 40 : sec_off + (i + 1) * 40]
        name = s[:8].rstrip(b"\x00").decode("ascii", "replace")
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", s, 8)
        secs.append((name, vsize, vaddr, rsize, rptr))
        if rptr + rsize > max_end:
            max_end = rptr + rsize
    emb_bytes = gui_data[off : off + max_end]
    emb_sha = hashlib.sha256(emb_bytes).hexdigest()
    print(f"  PE @ {hex(off)}: machine={hex(machine)}, sections={num_sec}, calc_size={max_end}, sha256={emb_sha}")
    if emb_sha == EXPECTED_RELAY_SHA256:
        print("    >>> EXACT MATCH WITH APPDATA RELAY BUILD! <<<")
    # Also check exact EXPECTED_RELAY_SIZE slice
    if off + EXPECTED_RELAY_SIZE <= len(gui_data):
        s2 = hashlib.sha256(gui_data[off : off + EXPECTED_RELAY_SIZE]).hexdigest()
        if s2 == EXPECTED_RELAY_SHA256:
            print("    >>> EXACT MATCH AT EXPECTED_RELAY_SIZE! <<<")

# Inspect manifest_0x2cfa29.txt cleanly
mpath = r"<REPO_ROOT>\analysis\static\extracted\manifest_0x2cfa29.txt"
with open(mpath, "rb") as f:
    mdata = f.read()
print("\n=== manifest_0x2cfa29.txt (printable) ===")
print(mdata.decode("utf-8", errors="replace"))
