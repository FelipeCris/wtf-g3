import hashlib
import json
import os
import re
import struct

GUI_PATH = r"D:\Descargas\thirdparty-companion.exe"
OUT_STRINGS_DIR = r"<REPO_ROOT>\REA-QWEN\work\strings"
os.makedirs(OUT_STRINGS_DIR, exist_ok=True)

RELAY_OFF = 0x50553
RELAY_SIZE = 2531840
EXPECTED_RELAY_SHA256 = "484c3935c482b5a0b3b33806a3994e7c30bf3906b22feeb056c913057ac89774"

with open(GUI_PATH, "rb") as f:
    gui_data = f.read()

relay_data = gui_data[RELAY_OFF : RELAY_OFF + RELAY_SIZE]
assert hashlib.sha256(relay_data).hexdigest() == EXPECTED_RELAY_SHA256, "Relay SHA-256 mismatch!"

# 1. Parse manifest.json embedded in GUI
manifest_start = gui_data.find(b'{\n  "kind": "unsigned-development-thin-relay"')
if manifest_start == -1:
    manifest_start = gui_data.find(b'manifest.json{')
    if manifest_start != -1:
        manifest_start += len(b'manifest.json')
assert manifest_start != -1, "manifest.json not found"
# Find matching closing brace
depth = 0
manifest_end = manifest_start
for i in range(manifest_start, min(len(gui_data), manifest_start + 8192)):
    if gui_data[i:i+1] == b"{":
        depth += 1
    elif gui_data[i:i+1] == b"}":
        depth -= 1
        if depth == 0:
            manifest_end = i + 1
            break
manifest_raw = gui_data[manifest_start:manifest_end]
manifest = json.loads(manifest_raw.decode("utf-8"))
print("=== Embedded manifest.json ===")
print(f"Offset in GUI: {hex(manifest_start)}..{hex(manifest_end)} ({len(manifest_raw)} B)")
print(json.dumps(manifest, indent=2))

# Locate every file from manifest in GUI .rdata
# Check libusb0.dll @ 0x2ba75e with different sizes (incl. Authenticode)
libusb_off = 0x2ba75e
libusb_expected = [x["sha256"] for x in manifest["files"] if x["file"] == "libusb0.dll"][0]
libusb_size = None
# Check PE security directory in libusb0.dll
lfa = struct.unpack_from("<I", gui_data, libusb_off + 0x3C)[0]
pe_off = libusb_off + lfa
opt_off = pe_off + 24
magic = struct.unpack_from("<H", gui_data, opt_off)[0]
# PE32+ security dir is at opt_off + 144 (data dir index 4: 112 + 4*8 = 144)
sec_dir_off, sec_dir_size = struct.unpack_from("<II", gui_data, opt_off + (144 if magic == 0x20B else 128))
print(f"\nlibusb0.dll PE @ {hex(libusb_off)}: magic={hex(magic)}, security_dir=({hex(sec_dir_off)}, {sec_dir_size})")
if sec_dir_off and sec_dir_size:
    cand_size = sec_dir_off + sec_dir_size
    cand_sha = hashlib.sha256(gui_data[libusb_off : libusb_off + cand_size]).hexdigest()
    print(f"  With security dir ({cand_size} B): sha256={cand_sha} match={cand_sha == libusb_expected}")
    if cand_sha == libusb_expected:
        libusb_size = cand_size

# Locate other embedded text files
embedded_files = [
    {"file": "thirdparty-companion.exe", "offset": RELAY_OFF, "size": RELAY_SIZE, "sha256": EXPECTED_RELAY_SHA256},
    {"file": "libusb0.dll", "offset": libusb_off, "size": libusb_size, "sha256": libusb_expected},
    {"file": "manifest.json", "offset": manifest_start, "size": len(manifest_raw), "sha256": hashlib.sha256(manifest_raw).hexdigest()},
]

search_markers = {
    "licenses/libusb-LGPL.txt": b"GNU LESSER GENERAL PUBLIC LICENSE",
    "licenses/nlohmann-LICENSE.txt": b"MIT License",
    "README.txt": b"ThirdParty Companion",
    "Start ThirdParty Companion.cmd": b"@echo off",
}

for item in manifest["files"]:
    fname = item["file"]
    if fname in ("thirdparty-companion.exe", "libusb0.dll"):
        continue
    target_sha = item["sha256"]
    # Search in GUI binary after libusb_off
    region_start = libusb_off + (libusb_size or 68096)
    region_end = manifest_start
    found = False
    # Check candidate starts (filename often precedes content or nearby)
    bname = fname.encode("ascii")
    pos = gui_data.find(bname, region_start)
    # Try scanning from pos + len(bname) or by marker
    candidates = []
    if pos != -1:
        candidates.append(pos + len(bname))
    # Also search for exact marker after 0x2ba000
    if fname in search_markers:
        m = search_markers[fname]
        p = region_start
        while True:
            idx = gui_data.find(m, p, manifest_end)
            if idx == -1:
                break
            candidates.append(idx)
            p = idx + 1
    for st in candidates:
        h = hashlib.sha256()
        for ln in range(1, min(65536, manifest_end - st + 1)):
            h.update(gui_data[st + ln - 1 : st + ln])
            if h.hexdigest() == target_sha:
                embedded_files.append({"file": fname, "offset": st, "size": ln, "sha256": target_sha})
                found = True
                break
        if found:
            break
    if not found:
        print(f"  [!] Could not exact-match {fname} around {hex(region_start)}..{hex(manifest_end)}")

print("\n=== Verified Embedded Files in GUI .rdata ===")
for ef in embedded_files:
    print(f"  {ef['file']:32s} @ {hex(ef['offset']):10s} size={ef['size']} sha256={ef['sha256'][:16]}...")

# Dump README.txt and Start ThirdParty Companion.cmd
for ef in embedded_files:
    if ef["file"] in ("README.txt", "Start ThirdParty Companion.cmd", "manifest.json"):
        txt = gui_data[ef["offset"] : ef["offset"] + ef["size"]].decode("utf-8", errors="replace")
        print(f"\n--- {ef['file']} ({ef['size']} B) ---")
        print(txt)

# 2. Parse PE sections of Relay and GUI
def parse_pe_sections(data):
    lfa = struct.unpack_from("<I", data, 0x3C)[0]
    num_sec = struct.unpack_from("<H", data, lfa + 6)[0]
    opt_sz = struct.unpack_from("<H", data, lfa + 20)[0]
    sec_off = lfa + 24 + opt_sz
    secs = []
    for i in range(num_sec):
        s = data[sec_off + i * 40 : sec_off + (i + 1) * 40]
        name = s[:8].rstrip(b"\x00").decode("ascii", "replace")
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", s, 8)
        secs.append({"name": name, "vsize": vsize, "vaddr": vaddr, "rsize": rsize, "rptr": rptr})
    return secs

relay_secs = parse_pe_sections(relay_data)
gui_secs = parse_pe_sections(gui_data)
print("\n=== Relay PE Sections ===")
for s in relay_secs:
    print(f"  {s['name']:10s} vaddr={hex(s['vaddr']):10s} vsize={s['vsize']:8d} rptr={hex(s['rptr']):10s} rsize={s['rsize']:8d}")

# 3. Extract ASCII & UTF-16LE strings with file offsets
ASCII_RE = re.compile(rb"[\x20-\x7e]{4,}")
UTF16_RE = re.compile(rb"(?:[\x20-\x7e]\x00){4,}")

def extract_strings(data, base_offset=0):
    asc = [(base_offset + m.start(), m.group().decode("ascii")) for m in ASCII_RE.finditer(data)]
    u16 = [(base_offset + m.start(), m.group().decode("utf-16le")) for m in UTF16_RE.finditer(data)]
    return asc, u16

relay_asc, relay_u16 = extract_strings(relay_data)
# For GUI wrapper only, mask out embedded files region [RELAY_OFF .. manifest_end]
gui_only_chunks = [
    (0, gui_data[:RELAY_OFF]),
    (manifest_end, gui_data[manifest_end:]),
]
gui_only_asc, gui_only_u16 = [], []
for boff, chunk in gui_only_chunks:
    a, u = extract_strings(chunk, boff)
    gui_only_asc.extend(a)
    gui_only_u16.extend(u)

with open(os.path.join(OUT_STRINGS_DIR, "relay_ascii.txt"), "w", encoding="utf-8") as f:
    for off, s in relay_asc:
        f.write(f"{hex(off)}\t{s}\n")

with open(os.path.join(OUT_STRINGS_DIR, "relay_utf16.txt"), "w", encoding="utf-8") as f:
    for off, s in relay_u16:
        f.write(f"{hex(off)}\t{s}\n")

with open(os.path.join(OUT_STRINGS_DIR, "gui_wrapper_ascii.txt"), "w", encoding="utf-8") as f:
    for off, s in gui_only_asc:
        f.write(f"{hex(off)}\t{s}\n")

with open(os.path.join(OUT_STRINGS_DIR, "gui_wrapper_utf16.txt"), "w", encoding="utf-8") as f:
    for off, s in gui_only_u16:
        f.write(f"{hex(off)}\t{s}\n")

print(f"\nExtracted strings:")
print(f"  Relay ASCII: {len(relay_asc)}, UTF-16LE: {len(relay_u16)}")
print(f"  GUI wrapper-only ASCII: {len(gui_only_asc)}, UTF-16LE: {len(gui_only_u16)}")

# 4. Keyword search across Relay and GUI-only strings
PATTERNS = {
    "protocol_plb_duml": r"(?i)(plb1|duml|duss|cmd_set|command_set|cmd_id|command_id|dcs|json.?rpc)",
    "methods_primitives": r"(?i)(core\.status|device\.access|\badb\b|capsule|font|thirdpartypart|vseal|vartd001|thirdpartybundle|\.ipk|stock\.[a-z_.]+|usb\.[a-z_.]+|bulk\.[a-z_.]+|duml\.[a-z_.]+|host\.[a-z_.]+|relay\.[a-z_.]+)",
    "usb_endpoints": r"(?i)(vid_|pid_|2ca3|0020|class_ff|subclass_43|prot_01|endpoint|0x04|0x85|bulk|libusb|interface|duss|win32|setupapi)",
    "crypto_tls": r"(?i)(aes|chacha|poly1305|sha256|sha512|sha1|\bmd5\b|hmac|hkdf|ed25519|x25519|ecdsa|rsa|gcm|cipher|encrypt|decrypt|cryptogams|bcrypt|rustls|webpki|ring-0|signature|verify|pkcs|x509|pem|tls)",
    "device_paths": r"(/blackbox|/data/|/system/|/vendor|/tmp/|/acct/|/dev/|/proc/|thirdparty-upload|thirdparty-bootstrap|thirdparty-removal|thirdparty_evidence|ktop\.log|emmc_index|sys_perf|build\.prop|ustar|\.once)",
    "thirdparty_network_cli": r"(?i)(thirdparty\.technology|/v1/|relay|pairing|discover|17843|THIRDPARTY_EVENT|thirdparty-companion|companion|checkout|plugin|recovery|doctor|usb-presence|usb-diagnostics)",
}

results = {}
for cat, pat in PATTERNS.items():
    rx = re.compile(pat)
    matches = []
    for src_name, slist in [("relay_ascii", relay_asc), ("relay_utf16", relay_u16), ("gui_ascii", gui_only_asc), ("gui_utf16", gui_only_u16)]:
        for off, s in slist:
            if rx.search(s):
                # skip rust stdlib/crate noise for non-crypto categories
                if cat != "crypto_tls" and (r"\.cargo\registry" in s or r"\rustc\\" in s or "Root CA" in s or "Certification Authority" in s):
                    continue
                matches.append({"src": src_name, "offset": hex(off), "text": s})
    results[cat] = matches
    print(f"  Category '{cat}': {len(matches)} matches")

with open(os.path.join(OUT_STRINGS_DIR, "categorized_matches.json"), "w", encoding="utf-8") as f:
    json.dump(results, f, indent=2)
