#!/usr/bin/env python3
"""Escaneo rápido de endpoints en usb-bus.pcap (solo headers USBPcap, sin extraer streams completos)."""
import struct, collections, sys

PCAP = r"<REPO_ROOT>\captures\dji-originalfirm-install\usb-bus.pcap"
PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")

ep_stats = collections.defaultdict(lambda: {"packets": 0, "bytes": 0, "in_pkts": 0, "out_pkts": 0})
total = 0
devices = {}

with open(PCAP, "rb") as f:
    gh = f.read(PCAP_GLOBAL_HDR.size)
    magic, v_maj, v_min, tz, sig, snaplen, linktype = PCAP_GLOBAL_HDR.unpack(gh)
    print(f"magic={magic:#x} linktype={linktype} snaplen={snaplen}")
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
        key = f"0x{ep:02x}"
        s = ep_stats[key]
        s["packets"] += 1
        s["bytes"] += dlen
        if info == 1:
            s["in_pkts"] += 1
        else:
            s["out_pkts"] += 1
        # device descriptor
        if xfer == 2 and info == 1 and dlen >= 18 and len(pkt) >= hlen + 18 and pkt[hlen] == 18 and pkt[hlen+1] == 1:
            vid, pid = struct.unpack_from("<HH", pkt, hlen + 8)
            devices[f"{bus}:{dev}"] = f"vid={vid:#06x} pid={pid:#06x}"

print(f"\ntotal packets: {total}")
print(f"devices: {devices}")
print(f"\n{'EP':>6} {'packets':>10} {'bytes':>14} {'IN':>8} {'OUT':>8}")
for ep in sorted(ep_stats, key=lambda x: int(x, 16)):
    s = ep_stats[ep]
    print(f"{ep:>6} {s['packets']:>10} {s['bytes']:>14} {s['in_pkts']:>8} {s['out_pkts']:>8}")
