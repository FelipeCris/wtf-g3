#!/usr/bin/env python3
"""Escanea EP 0x85 IN de dji-originalfirm-install para anuncios de archivo DUML (0x00/0x2a, payload[0]==1)."""
import struct, json, sys
sys.path.insert(0, r"<REPO_ROOT>\REA-QWEN\scripts")
from usb_pcap_sample import duml_frames

PCAP = r"<REPO_ROOT>\captures\dji-originalfirm-install\usb-bus.pcap"
PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")
TARGET_EP = 0x85

announcements = []   # (pkt_idx, name, size, stream_offset_approx)
block_counts = {}     # name -> count of data blocks seen
total_eps = 0
ep85_pkts = 0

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
        ep85_pkts += 1
        payload = pkt[hlen : hlen + dlen]
        if len(payload) != dlen:
            continue
        for off, frame in duml_frames(payload):
            if len(frame) < 13:
                continue
            cmd_set = frame[9]
            cmd = frame[10]
            if cmd_set != 0x00 or cmd != 0x2a:
                continue
            fpayload = frame[11:-2]
            if not fpayload:
                continue
            ptype = fpayload[0]
            if ptype == 1 and len(fpayload) >= 6:
                size = int.from_bytes(fpayload[1:5], "little")
                nlen = fpayload[5]
                name = fpayload[6:6 + nlen].rstrip(b"\x00").decode("ascii", "replace")
                announcements.append({"pkt": idx, "name": name, "size": size, "nlen": nlen, "raw": fpayload[:6 + nlen].hex()})
            elif ptype == 4 and len(fpayload) > 5:
                bindex = int.from_bytes(fpayload[1:5], "little")
                # rastrear por último anuncio conocido (aproximado)
                pass

print(f"EP 0x85 IN packets scanned: {ep85_pkts}")
print(f"ANUNCIOS DE ARCHIVO encontrados: {len(announcements)}")
# mostrar únicos
seen = set()
unique = []
for a in announcements:
    key = (a["name"], a["size"])
    if key not in seen:
        seen.add(key)
        unique.append(a)
print(f"archivos únicos: {len(unique)}")
for a in unique:
    flag = " <== TARGET" if "export_list" in a["name"].lower() else ""
    print(f"  {a['name']!r} size={a['size']} (pkt={a['pkt']}){flag}")

# guardar
with open(r"<REPO_ROOT>\REA-QWEN\work\install_ep85_announcements.json", "w") as fo:
    json.dump({"ep85_in_packets": ep85_pkts, "announcements_unique": unique, "total_announcements": len(announcements)}, fo, indent=2)
print("guardado en work/install_ep85_announcements.json")
