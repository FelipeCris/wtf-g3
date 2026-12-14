#!/usr/bin/env python3
"""Escaneo + extraccion de export_list.json en un capture dir (dji-originalfirm-install*)."""
import struct, json, os, sys
sys.path.insert(0, r"<REPO_ROOT>\REA-QWEN\scripts")
from usb_pcap_sample import duml_frames

PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")
USBPCAP = struct.Struct("<HQIHBHHBBI")

def run(capture_dir, out_dir):
    pcap = os.path.join(capture_dir, "usb-bus.pcap")
    os.makedirs(out_dir, exist_ok=True)
    if not os.path.exists(pcap):
        print(f"NO existe: {pcap}"); return None
    size_mb = os.path.getsize(pcap) / 1e6

    # encuesta EP + anuncios + extraccion en una pasada
    ep_stats = {}
    announcements = {}
    current = None
    files_done = {}
    target_names = {"export_list.json"}
    ep85_pkts = 0
    total = 0

    with open(pcap, "rb") as f:
        gh = f.read(PCAP_GLOBAL_HDR.size)
        magic, v_maj, v_min, tz, sig, snaplen, linktype = PCAP_GLOBAL_HDR.unpack(gh)
        idx = 0
        while True:
            ph = f.read(PCAP_PKT_HDR.size)
            if len(ph) < 16: break
            ts_s, ts_u, incl_len, orig_len = PCAP_PKT_HDR.unpack(ph)
            pkt = f.read(incl_len)
            idx += 1; total += 1
            if len(pkt) < 27: continue
            hlen, irp, status, func, info, bus, dev, ep, xfer, dlen = USBPCAP.unpack_from(pkt, 0)
            key = f"0x{ep:02x}"
            s = ep_stats.setdefault(key, {"packets":0,"bytes":0})
            s["packets"] += 1; s["bytes"] += dlen
            if ep != 0x85 or info != 1 or dlen == 0: continue
            ep85_pkts += 1
            payload = pkt[hlen:hlen+dlen]
            if len(payload) != dlen: continue
            for off, frame in duml_frames(payload):
                if len(frame) < 13 or frame[9] != 0 or frame[10] != 0x2a: continue
                fp = frame[11:-2]
                if not fp: continue
                pt = fp[0]
                if pt == 1 and len(fp) >= 6:
                    if current and current[0] in target_names:
                        files_done.setdefault(current[0], current[2])
                    size = int.from_bytes(fp[1:5], "little")
                    nlen = fp[5]
                    name = fp[6:6+nlen].rstrip(b"\x00").decode("ascii","replace")
                    announcements[name] = announcements.get(name, 0) + 1
                    if name in target_names:
                        current = (name, size, {})
                    else:
                        current = (name, size, None)
                elif pt == 4 and len(fp) > 5 and current and current[0] in target_names:
                    bindex = int.from_bytes(fp[1:5], "little")
                    current[2][bindex] = fp[5:]
    if current and current[0] in target_names:
        files_done.setdefault(current[0], current[2])

    # escribir export_list.json
    extracted = {}
    for name, blocks in files_done.items():
        if not blocks: continue
        max_idx = max(blocks)
        data = bytearray()
        missing = [i for i in range(max_idx+1) if i not in blocks]
        for i in range(max_idx+1):
            if i in blocks: data.extend(blocks[i])
        extracted[name] = {"blocks":len(blocks),"bytes":len(data),"missing":len(missing)}
        outp = os.path.join(out_dir, name)
        with open(outp,"wb") as fo: fo.write(bytes(data))

    result = {
        "capture_dir": capture_dir,
        "pcap_mb": round(size_mb,1),
        "total_packets": total,
        "ep_stats": ep_stats,
        "ep85_in_packets": ep85_pkts,
        "unique_files_announced": len(announcements),
        "announcement_counts_sample": dict(list(sorted(announcements.items()))[:10]),
        "extracted": extracted,
    }
    with open(os.path.join(out_dir, "compare_summary.json"), "w") as fo:
        json.dump(result, fo, indent=2)
    print(f"\n=== {os.path.basename(capture_dir)} === pcap={size_mb:.1f}MB pkts={total} ep85={ep85_pkts}")
    print(f"  archivos unicos anunciados: {len(announcements)}")
    for name, info in extracted.items():
        print(f"  {name}: {info['blocks']} bloques, {info['bytes']} bytes, missing={info['missing']}")
    return result

if __name__ == "__main__":
    cap = sys.argv[1]
    out = sys.argv[2]
    run(cap, out)
