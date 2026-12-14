import json
import os
import re
import struct

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
OUT_DIR = r"<REPO_ROOT>\REA-QWEN\work\strings"
RELAY_OFF = 0x50553
RELAY_SIZE = 2531840

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()
relay_data = gui_data[RELAY_OFF : RELAY_OFF + RELAY_SIZE]

# Raw byte searches across GUI and Relay (case-insensitive)
RAW_TERMS = [
    b"PLB1", b"DUML", b"DUSS", b"VARTD001", b"VARTD", b"thirdpartypart", b"vseal",
    b"thirdpartybundle", b".ipk", b"core.status", b"device.access", b"adb",
    b"capsule", b"font", b"upload", b"install", b"removal", b"bootstrap",
    b"cmd_set", b"command_set", b"cmd_id", b"command_id", b"endpoint",
    b"2ca3", b"0020", b"ff&subclass", b"class_ff", b"0x04", b"0x85",
    b"ep4", b"ep85", b"chacha", b"aes", b"md5", b"sha256", b"sha512",
    b"ed25519", b"ecdsa", b"hmac", b"thirdparty_evidence", b"sys_perf",
    b"ktop.log", b"emmc_index", b"thirdparty-upload", b"thirdparty-bootstrap",
    b"thirdparty-removal", b"thirdparty-stock", b"libusb", b"17843", b"thirdparty.technology",
]

print("=== RAW BYTE OCCURRENCE COUNTS (case-insensitive) ===")
for term in RAW_TERMS:
    pat = re.compile(re.escape(term), re.IGNORECASE)
    rc = len(pat.findall(relay_data))
    gc = len(pat.findall(gui_data)) - rc  # outside embedded relay
    if rc > 0 or gc > 0:
        print(f"  {term.decode():20s}  relay={rc:4d}  gui_outside_relay={gc:4d}")
    else:
        print(f"  {term.decode():20s}  [ABSENT IN BOTH]")

# Parse Relay PE headers for RVA <-> file offset mapping
lfa = struct.unpack_from("<I", relay_data, 0x3C)[0]
opt_off = lfa + 24
image_base = struct.unpack_from("<Q", relay_data, opt_off + 24)[0]
num_sec = struct.unpack_from("<H", relay_data, lfa + 6)[0]
opt_sz = struct.unpack_from("<H", relay_data, lfa + 20)[0]
sec_off = lfa + 24 + opt_sz
secs = []
for i in range(num_sec):
    s = relay_data[sec_off + i * 40 : sec_off + (i + 1) * 40]
    name = s[:8].rstrip(b"\x00").decode("ascii", "replace")
    vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", s, 8)
    secs.append((name, vaddr, vsize, rptr, rsize))

def foff_to_rva(foff):
    for name, vaddr, vsize, rptr, rsize in secs:
        if rptr <= foff < rptr + rsize:
            return vaddr + (foff - rptr)
    return None

def rva_to_foff(rva):
    for name, vaddr, vsize, rptr, rsize in secs:
        if vaddr <= rva < vaddr + max(vsize, rsize):
            return rptr + (rva - vaddr)
    return None

# Extract ALL C++ thirdparty::device strings region in Relay .rdata
# Let's locate the bounds of application strings in Relay .rdata
rdata_sec = [s for s in secs if s[0] == ".rdata"][0]
text_sec = [s for s in secs if s[0] == ".text"][0]
print(f"\nRelay image_base={hex(image_base)}, .text rptr={hex(text_sec[3])}..{hex(text_sec[3]+text_sec[4])}, .rdata rptr={hex(rdata_sec[3])}..{hex(rdata_sec[3]+rdata_sec[4])}")

# Find where thirdparty/Rust app strings and C++ app strings live in .rdata
ASCII_RE = re.compile(rb"[\x20-\x7e]{3,}")
rdata_bytes = relay_data[rdata_sec[3] : rdata_sec[3] + rdata_sec[4]]

# Dump interesting ranges in .rdata:
# Range 1: Rust app strings (find src\ or THIRDPARTY_EVENT or /v1/relay/)
markers = [
    b"ThirdPartyCompanion/",
    b"src\\discovery.rs",
    b"usb.diagnostics",
    b"stock.bootstrap.launch",
    b"DUML dispatcher",
    b"/data/export/imported/",
    b"#!/system/bin/sh",
    b"ktop.log.999999",
    b"DJI receiver rejected the final MD5",
    b"VID_2CA3",
    b"CLASS_FF",
    b"thirdparty-website-rollout",
]
print("\n=== Key Marker Offsets in Relay .rdata ===")
for m in markers:
    idx = relay_data.find(m)
    while idx != -1:
        rva = foff_to_rva(idx)
        print(f"  {m.decode('ascii','replace'):40s} foff={hex(idx)} (gui_foff={hex(RELAY_OFF+idx)}) rva={hex(rva) if rva else None}")
        idx = relay_data.find(m, idx + 1)

# Dump ALL printable strings (len >= 3) from C++ native section of Relay .rdata
# Find start of C++ strings (around usb_diagnostics_protocol / USB enumeration failed / DJI)
# and end (around CRYPTOGAMS / SHA256)
s_cpp_start = relay_data.find(b"invalid local text")
s_cpp_end = relay_data.find(b"SHA256 block transform")
print(f"\nC++ thirdparty::device .rdata string block: {hex(s_cpp_start)}..{hex(s_cpp_end)} ({s_cpp_end - s_cpp_start} B)")

# Also check before s_cpp_start for earlier C++ strings (e.g. libusb, VID_2CA3, DJI, DUML)
s_cpp_early = relay_data.find(b"VID_2CA3")
# Let's check UTF-16 too
s_cpp_early_u16 = relay_data.find("VID_2CA3".encode("utf-16le"))
print(f"VID_2CA3 ascii={hex(s_cpp_early) if s_cpp_early!=-1 else None}, utf16={hex(s_cpp_early_u16) if s_cpp_early_u16!=-1 else None}")

# Search for all occurrences of "2CA3" or "2ca3" (ascii and utf16)
for pat in [b"2CA3", b"2ca3", "2CA3".encode("utf-16le"), "2ca3".encode("utf-16le")]:
    pos = 0
    while True:
        idx = relay_data.find(pat, pos)
        if idx == -1:
            break
        ctx = relay_data[max(0, idx-32):idx+64]
        print(f"  Match {pat!r} @ {hex(idx)}: {ctx!r}")
        pos = idx + 1

# Dump full C++ string block (from 0x1fc000 to 0x208000 or dynamic range)
# First find range containing all "thirdparty::" / "DJI" / "DUML" / "DCS" strings
dji_offs = [m.start() for m in re.finditer(rb"(?:DJI|DUML|DUSS|DCS|thirdparty-upload|thirdparty-bootstrap|stock\.|usb\.|bulk\.)", relay_data[rdata_sec[3]:rdata_sec[3]+rdata_sec[4]])]
dji_offs = [rdata_sec[3] + o for o in dji_offs]
print(f"\nAll DJI/DUML/DUSS/DCS/stock/usb/bulk matches in .rdata span: {hex(min(dji_offs))}..{hex(max(dji_offs))} ({len(dji_offs)} hits)")

# Group into clusters (gap > 8192 bytes starts new cluster)
clusters = []
for o in sorted(dji_offs):
    if not clusters or o - clusters[-1][1] > 8192:
        clusters.append([o, o])
    else:
        clusters[-1][1] = o
print("Clusters in Relay .rdata:")
for a, b in clusters:
    print(f"  {hex(a)}..{hex(b)} ({b-a} B)")

# Save all strings in each cluster to files for complete inspection
all_cluster_dump = []
for idx_c, (a, b) in enumerate(clusters):
    lo = max(rdata_sec[3], a - 1024)
    hi = min(rdata_sec[3] + rdata_sec[4], b + 2048)
    chunk = relay_data[lo:hi]
    all_cluster_dump.append(f"\n================ CLUSTER {idx_c}: {hex(lo)}..{hex(hi)} ================\n")
    for m in re.finditer(rb"[\x20-\x7e]{3,}", chunk):
        foff = lo + m.start()
        rva = foff_to_rva(foff)
        all_cluster_dump.append(f"{hex(foff)} (RVA {hex(rva)}): {m.group().decode('ascii')}\n")

with open(os.path.join(OUT_DIR, "relay_app_clusters.txt"), "w", encoding="utf-8") as f:
    f.writelines(all_cluster_dump)

# Also dump ALL UTF-16LE strings in Relay and GUI-wrapper that look relevant (non-empty)
with open(os.path.join(OUT_DIR, "relay_utf16_clean.txt"), "w", encoding="utf-8") as f:
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){3,}", relay_data):
        foff = m.start()
        s = m.group().decode("utf-16le")
        f.write(f"{hex(foff)}\t{s}\n")

# Dump GUI-wrapper unique strings (non-stdlib/non-crt)
gui_rdata = [s for s in [(gui_data[0x3c:0x40])] ]
with open(os.path.join(OUT_DIR, "gui_wrapper_app_strings.txt"), "w", encoding="utf-8") as f:
    # GUI .rdata before RELAY_OFF and after manifest_end (0x2cfd5b)
    for start_off, end_off, label in [(0x3e000, RELAY_OFF, "GUI_RDATA_BEFORE_RELAY"), (0x2cfd5b, 0x2e9000, "GUI_RDATA_AFTER_MANIFEST")]:
        f.write(f"\n=== {label} ({hex(start_off)}..{hex(end_off)}) ===\n")
        chunk = gui_data[start_off:end_off]
        for m in re.finditer(rb"[\x20-\x7e]{4,}", chunk):
            s = m.group().decode("ascii")
            if r"\rustc\\" in s or r"\.cargo\\" in s:
                continue
            f.write(f"{hex(start_off + m.start())}\t{s}\n")

print("Wrote relay_app_clusters.txt, relay_utf16_clean.txt, gui_wrapper_app_strings.txt")
