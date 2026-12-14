#!/usr/bin/env python3
"""Extrae EP 0x81 (interrupt) de dji-originalfirm-install/usb-bus.pcap a un stream y busca JSON/export_list."""
import struct, json, os

PCAP = r"<REPO_ROOT>\captures\dji-originalfirm-install\usb-bus.pcap"
OUT_DIR = r"<REPO_ROOT>\REA-QWEN\work\install_ep81"
os.makedirs(OUT_DIR, exist_ok=True)

PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")
TARGET_EP = 0x81

in_path = os.path.join(OUT_DIR, "ep81_in_stream.bin")
out_path = os.path.join(OUT_DIR, "ep81_out_stream.bin")
idx_path = os.path.join(OUT_DIR, "ep81_index.jsonl")

in_bytes = 0
out_bytes = 0
in_pkts = 0
out_pkts = 0
total = 0

with open(PCAP, "rb") as f, open(in_path, "wb") as fi, open(out_path, "wb") as fo, open(idx_path, "w") as fidx:
    gh = f.read(PCAP_GLOBAL_HDR.size)
    magic, v_maj, v_min, tz, sig, snaplen, linktype = PCAP_GLOBAL_HDR.unpack(gh)
    while True:
        ph = f.read(PCAP_PKT_HDR.size)
        if len(ph) < 16:
            break
        ts_s, ts_u, incl_len, orig_len = PCAP_PKT_HDR.unpack(ph)
        pkt = f.read(incl_len)
        total += 1
        if len(pkt) < 27:
            continue
        hlen, irp, status, func, info, bus, dev, ep, xfer, dlen = USBPCAP.unpack_from(pkt, 0)
        if ep != TARGET_EP:
            continue
        if dlen == 0 or xfer != 3 and xfer != 1:
            # permitir interrupt (xfer=1) y bulk (xfer=3) con data
            if dlen == 0:
                continue
        payload = pkt[hlen : hlen + dlen]
        if len(payload) != dlen:
            continue
        is_in = (ep & 0x80) != 0 or info == 1
        if is_in:
            fi.write(payload)
            in_bytes += len(payload)
            in_pkts += 1
        else:
            fo.write(payload)
            out_bytes += len(payload)
            out_pkts += 1
        fidx.write(json.dumps({"pkt": total, "ts": ts_s + ts_u/1e6, "dir": "IN" if is_in else "OUT", "len": dlen, "dev": f"{bus}:{dev}"}) + "\n")

print(f"total packets scanned: {total}")
print(f"EP 0x81 IN:  {in_pkts} pkts, {in_bytes} bytes -> {os.path.basename(in_path)}")
print(f"EP 0x81 OUT: {out_pkts} pkts, {out_bytes} bytes -> {os.path.basename(out_path)}")
