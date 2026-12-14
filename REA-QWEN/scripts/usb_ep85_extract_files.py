#!/usr/bin/env python3
"""Reensambles export_list.json (y otros pequeños) desde bloques DUML 0x00/0x2a en EP 0x85 IN."""
import struct, json, os, sys
sys.path.insert(0, r"<REPO_ROOT>\REA-QWEN\scripts")
from usb_pcap_sample import duml_frames

PCAP = r"<REPO_ROOT>\captures\dji-originalfirm-install\usb-bus.pcap"
OUT_DIR = r"<REPO_ROOT>\REA-QWEN\work\install_extracted_files"
os.makedirs(OUT_DIR, exist_ok=True)

PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")
TARGET_EP = 0x85
TARGET_NAMES = {"export_list.json", "list.json", "boot_list.json.enc", "log_list.json.enc"}

# estado: current file being received
current = None  # (name, size, blocks_dict)
files_done = {}  # name -> {blocks, size, complete}
pending = {}

with open(PCAP, "rb") as f:
    gh = f.read(PCAP_GLOBAL_HDR.size)
    PCAP_GLOBAL_HDR.unpack(gh)
    idx = 0
    while True:
        ph = f.read(PCAP_PKT_HDR.size)
        if len(ph) < 16:
            break
        ts_s, ts_u, incl_len, orig_len = PCAP_PKT_HDR.unpack(ph)
        pkt = f.read(incl_len)
        idx += 1
        if len(pkt) < 27:
            continue
        hlen, irp, status, func, info, bus, dev, ep, xfer, dlen = USBPCAP.unpack_from(pkt, 0)
        if ep != TARGET_EP or info != 1 or dlen == 0:
            continue
        payload = pkt[hlen : hlen + dlen]
        if len(payload) != dlen:
            continue
        for off, frame in duml_frames(payload):
            if len(frame) < 13 or frame[9] != 0x00 or frame[10] != 0x2a:
                continue
            fp = frame[11:-2]
            if not fp:
                continue
            ptype = fp[0]
            if ptype == 1 and len(fp) >= 6:
                # anuncio: finalizar anterior si estaba en TARGET
                if current and current[0] in TARGET_NAMES:
                    files_done.setdefault(current[0], current[2])
                size = int.from_bytes(fp[1:5], "little")
                nlen = fp[5]
                name = fp[6:6 + nlen].rstrip(b"\x00").decode("ascii", "replace")
                if name in TARGET_NAMES:
                    current = (name, size, {})
                else:
                    current = (name, size, None)  # no recolectar
            elif ptype == 4 and len(fp) > 5 and current is not None and current[0] in TARGET_NAMES:
                bindex = int.from_bytes(fp[1:5], "little")
                block = fp[5:]
                current[2][bindex] = block
            elif ptype == 3 and len(fp) == 17 and current is not None and current[0] in TARGET_NAMES:
                # digest al final del archivo
                if current and current[0] in TARGET_NAMES and current[0] not in files_done:
                    files_done[current[0]] = current[2]

# finalizar último
if current and current[0] in TARGET_NAMES and current[0] not in files_done:
    files_done[current[0]] = current[2]

print(f"archivos TARGET recolectados: {list(files_done.keys())}")
results = {}
for name, blocks in files_done.items():
    if not blocks:
        continue
    # reensamblar por índice
    max_idx = max(blocks.keys())
    data = bytearray()
    missing = []
    for i in range(max_idx + 1):
        if i in blocks:
            data.extend(blocks[i])
        else:
            missing.append(i)
    results[name] = {
        "blocks": len(blocks),
        "max_index": max_idx,
        "reassembled_bytes": len(data),
        "missing_blocks": missing[:20],
        "missing_count": len(missing),
    }
    # guardar si está completo o casi completo
    out_path = os.path.join(OUT_DIR, name.replace(".enc", "").replace("/", "_"))
    with open(out_path, "wb") as fo:
        fo.write(bytes(data))
    print(f"  {name}: {len(blocks)} bloques, {len(data)} bytes, missing={len(missing)} -> {os.path.basename(out_path)}")

with open(os.path.join(OUT_DIR, "extraction_summary.json"), "w") as fo:
    json.dump(results, fo, indent=2)
print("resumen guardado en extraction_summary.json")
