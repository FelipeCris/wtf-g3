#!/usr/bin/env python3
"""Extrae un conjunto de archivos (enc/json/dat pequeños) de install1 para analizar formato de cifrado."""
import struct, json, os, sys
sys.path.insert(0, r"<REPO_ROOT>\REA-QWEN\scripts")
from usb_pcap_sample import duml_frames

PCAP = r"<REPO_ROOT>\captures\dji-originalfirm-install\usb-bus.pcap"
OUT_DIR = r"<REPO_ROOT>\REA-QWEN\work\install1_enc_samples"
os.makedirs(OUT_DIR, exist_ok=True)

PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")
TARGET = {
    "iq_log_v1_6.dat.enc", "iq_log_v1.dat.enc", "iq_log_v1_1.dat.enc",
    "list.json.enc", "list.json", "export_list.json.enc",
    "upgrade_report_tmp.enc", "dfall00.log.enc", "S2Whole-0363-01.log.enc",
    "ET_e3t_zv902_latest_index.enc", "poweron_count.enc", "index.enc",
}

current = None
files_done = {}

with open(PCAP, "rb") as f:
    gh = f.read(PCAP_GLOBAL_HDR.size)
    PCAP_GLOBAL_HDR.unpack(gh)
    idx = 0
    while True:
        ph = f.read(PCAP_PKT_HDR.size)
        if len(ph) < 16: break
        ts_s, ts_u, incl_len, orig_len = PCAP_PKT_HDR.unpack(ph)
        pkt = f.read(incl_len)
        idx += 1
        if len(pkt) < 27: continue
        hlen, irp, status, func, info, bus, dev, ep, xfer, dlen = USBPCAP.unpack_from(pkt, 0)
        if ep != 0x85 or info != 1 or dlen == 0: continue
        payload = pkt[hlen:hlen+dlen]
        if len(payload) != dlen: continue
        for off, frame in duml_frames(payload):
            if len(frame) < 13 or frame[9] != 0 or frame[10] != 0x2a: continue
            fp = frame[11:-2]
            if not fp: continue
            pt = fp[0]
            if pt == 1 and len(fp) >= 6:
                if current and current[0] in TARGET:
                    files_done.setdefault(current[0], current[2])
                size = int.from_bytes(fp[1:5], "little")
                nlen = fp[5]
                name = fp[6:6+nlen].rstrip(b"\x00").decode("ascii","replace")
                current = (name, size, {}) if name in TARGET else (name, size, None)
            elif pt == 4 and len(fp) > 5 and current and current[0] in TARGET:
                bindex = int.from_bytes(fp[1:5], "little")
                current[2][bindex] = fp[5:]
if current and current[0] in TARGET:
    files_done.setdefault(current[0], current[2])

print(f"extraidos: {list(files_done.keys())}")
summary = {}
for name, blocks in files_done.items():
    if not blocks: continue
    max_idx = max(blocks)
    data = bytearray()
    missing = [i for i in range(max_idx+1) if i not in blocks]
    for i in range(max_idx+1):
        if i in blocks: data.extend(blocks[i])
    outp = os.path.join(OUT_DIR, name)
    with open(outp, "wb") as fo: fo.write(bytes(data))
    summary[name] = {"bytes": len(data), "missing": len(missing)}
    print(f"  {name}: {len(data)} bytes (missing={len(missing)})")

# analizar headers de los .enc
print("\n=== headers (hex) de los .enc extraidos ===")
for name in files_done:
    if not name.endswith(".enc"): continue
    p = os.path.join(OUT_DIR, name)
    if not os.path.exists(p): continue
    raw = open(p, "rb").read()
    print(f"  {name} ({len(raw)}B): {raw[:32].hex(' ')}")

with open(os.path.join(OUT_DIR, "enc_summary.json"), "w") as fo:
    json.dump(summary, fo, indent=2)
