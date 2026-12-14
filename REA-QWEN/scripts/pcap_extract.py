#!/usr/bin/env python3
"""
ETAPA 1 — USBPcap extractor for DJI Goggles 3 (session-20261124-04).

Reads D:\\repo\\G3\\captures\\session-20261124-04\\usb-bus.pcap (read-only, linktype 249),
parses the true USBPcap packet header (dynamic u16 headerLen: 27B for Bulk/Int, 28B for Control),
filters bulk data packets on EP 0x04 (OUT -> goggles) and EP 0x85 (IN <- goggles), and writes:
  - work/usb_out_stream.bin
  - work/usb_in_stream.bin
  - work/frames_index.jsonl
  - work/pcap_extract_summary.json
"""

import collections
import hashlib
import json
import os
import struct
import sys

PCAP_PATH = r"<REPO_ROOT>\captures\session-20261124-04\usb-bus.pcap"
WORK_DIR = r"<REPO_ROOT>\REA-QWEN\work"

OUT_STREAM_PATH = os.path.join(WORK_DIR, "usb_out_stream.bin")
IN_STREAM_PATH = os.path.join(WORK_DIR, "usb_in_stream.bin")
INDEX_PATH = os.path.join(WORK_DIR, "frames_index.jsonl")
SUMMARY_PATH = os.path.join(WORK_DIR, "pcap_extract_summary.json")

# Standard PCAP global header (24 bytes) & per-packet record header (16 bytes)
PCAP_GLOBAL_HDR = struct.Struct("<IHHiIII")
PCAP_PKT_HDR = struct.Struct("<IIII")

# USBPcap base header (27 bytes, little-endian):
#   offset  0 (2B, H): headerLen (27 for Bulk/Interrupt, 28 for Control, >27 for Isoch)
#   offset  2 (8B, Q): irpId
#   offset 10 (4B, I): status (USBD_STATUS)
#   offset 14 (2B, H): function (URB_FUNCTION_*)
#   offset 16 (1B, B): info (bit 0: 0=FDO->PDO host->dev, 1=PDO->FDO dev->host)
#   offset 17 (2B, H): bus
#   offset 19 (2B, H): device
#   offset 21 (1B, B): endpoint (bit 7: 0=OUT, 1=IN)
#   offset 22 (1B, B): transfer (0=ISO, 1=INT, 2=CTRL, 3=BULK, 254=IRP_INFO/URB_COMPLETE)
#   offset 23 (4B, I): dataLength
USBPCAP_BASE_HDR = struct.Struct("<HQIHBHHBBI")
assert USBPCAP_BASE_HDR.size == 27

TARGET_EPS = {0x04, 0x85}


def extract() -> dict:
    os.makedirs(WORK_DIR, exist_ok=True)

    total_packets = 0
    ep_all_counts = collections.Counter()
    ep_data_counts = collections.Counter()
    ep_data_bytes = collections.Counter()
    per_dev_ep = collections.defaultdict(lambda: {"packets": 0, "bytes": 0, "first_ts": None, "last_ts": None})
    anomalies = []
    devices_seen = {}

    out_hasher = hashlib.sha256()
    in_hasher = hashlib.sha256()
    out_offset = 0
    in_offset = 0
    out_pkt_count = 0
    in_pkt_count = 0

    with (
        open(PCAP_PATH, "rb") as f_in,
        open(OUT_STREAM_PATH, "wb") as f_out,
        open(IN_STREAM_PATH, "wb") as f_in_stream,
        open(INDEX_PATH, "w", encoding="utf-8") as f_idx,
    ):
        gh = f_in.read(PCAP_GLOBAL_HDR.size)
        if len(gh) < PCAP_GLOBAL_HDR.size:
            raise RuntimeError("Truncated PCAP global header")
        magic, v_maj, v_min, thiszone, sigfigs, snaplen, linktype = PCAP_GLOBAL_HDR.unpack(gh)
        if magic != 0xA1B2C3D4 or linktype != 249:
            raise RuntimeError(f"Unexpected PCAP magic={magic:#x} linktype={linktype}")

        while True:
            ph = f_in.read(PCAP_PKT_HDR.size)
            if not ph:
                break
            if len(ph) < PCAP_PKT_HDR.size:
                anomalies.append({"pkt_index": total_packets, "reason": "truncated_pcap_pkt_hdr"})
                break
            ts_sec, ts_usec, incl_len, orig_len = PCAP_PKT_HDR.unpack(ph)
            pkt = f_in.read(incl_len)
            if len(pkt) < incl_len:
                anomalies.append({"pkt_index": total_packets, "reason": "truncated_pcap_pkt_body"})
                break
            pkt_idx = total_packets
            total_packets += 1

            if len(pkt) < USBPCAP_BASE_HDR.size:
                anomalies.append({"pkt_index": pkt_idx, "reason": "pkt_shorter_than_27B", "incl_len": incl_len})
                continue

            (
                hlen,
                irp,
                status,
                urb_func,
                info,
                bus,
                dev,
                ep,
                xfer,
                dlen,
            ) = USBPCAP_BASE_HDR.unpack_from(pkt, 0)

            # Track USB VID/PID from Device Descriptor responses (Control IN, 18 bytes)
            if xfer == 2 and info == 1 and dlen == 18 and len(pkt) >= hlen + 18:
                pay_dd = pkt[hlen : hlen + 18]
                if pay_dd[0] == 18 and pay_dd[1] == 1:
                    vid, pid = struct.unpack_from("<HH", pay_dd, 8)
                    devices_seen[f"{bus}:{dev}"] = {"bus": bus, "dev": dev, "vid": f"0x{vid:04x}", "pid": f"0x{pid:04x}"}

            if incl_len != hlen + dlen:
                anomalies.append({
                    "pkt_index": pkt_idx,
                    "reason": "incl_ne_hlen_plus_dlen",
                    "incl_len": incl_len,
                    "orig_len": orig_len,
                    "hlen": hlen,
                    "dlen": dlen,
                    "bus": bus,
                    "dev": dev,
                    "ep": f"0x{ep:02x}",
                    "xfer": xfer,
                })

            if ep not in TARGET_EPS:
                continue

            ep_all_counts[f"0x{ep:02x}"] += 1

            # Extract only data-bearing Bulk transfers on EP 0x04 (OUT, info==0) and EP 0x85 (IN, info==1)
            if xfer != 3 or dlen == 0:
                continue

            payload = pkt[hlen : hlen + dlen]
            if len(payload) != dlen:
                anomalies.append({
                    "pkt_index": pkt_idx,
                    "reason": "payload_truncated_on_target_ep",
                    "ep": f"0x{ep:02x}",
                    "expected": dlen,
                    "actual": len(payload),
                })

            ts_float = round(ts_sec + ts_usec / 1_000_000.0, 6)
            if ep == 0x04:
                direction = "OUT"
                stream_offset = out_offset
                f_out.write(payload)
                out_hasher.update(payload)
                out_offset += len(payload)
                out_pkt_count += 1
            else:
                direction = "IN"
                stream_offset = in_offset
                f_in_stream.write(payload)
                in_hasher.update(payload)
                in_offset += len(payload)
                in_pkt_count += 1

            ep_key = f"0x{ep:02x}"
            ep_data_counts[ep_key] += 1
            ep_data_bytes[ep_key] += len(payload)

            d_key = f"bus{bus}_dev{dev}_ep{ep:02x}"
            st = per_dev_ep[d_key]
            st["packets"] += 1
            st["bytes"] += len(payload)
            if st["first_ts"] is None:
                st["first_ts"] = ts_float
            st["last_ts"] = ts_float

            rec = {
                "pkt_index": pkt_idx,
                "ts_sec": ts_sec,
                "ts_usec": ts_usec,
                "ts": ts_float,
                "bus": bus,
                "dev": dev,
                "ep": ep,
                "dir": direction,
                "hlen": hlen,
                "urb_func": urb_func,
                "xfer": xfer,
                "info": info,
                "status": status,
                "irp": f"0x{irp:016x}",
                "data_len": len(payload),
                "stream_offset": stream_offset,
            }
            f_idx.write(json.dumps(rec, separators=(",", ":")) + "\n")

    summary = {
        "pcap_path": PCAP_PATH,
        "pcap_global": {
            "magic": f"0x{magic:08x}",
            "version": f"{v_maj}.{v_min}",
            "snaplen": snaplen,
            "linktype": linktype,
        },
        "usbpcap_header_verified": {
            "base_size_bytes": 27,
            "bulk_header_len": 27,
            "control_header_len": 28,
            "struct_format": "<HQIHBHHBBI",
            "fields": [
                "headerLen@0(u16)",
                "irpId@2(u64)",
                "status@10(u32)",
                "urbFunction@14(u16)",
                "info@16(u8)",
                "bus@17(u16)",
                "device@19(u16)",
                "endpoint@21(u8)",
                "transfer@22(u8)",
                "dataLength@23(u32)",
            ],
        },
        "total_pcap_packets": total_packets,
        "ep_all_packets_incl_empty": dict(ep_all_counts),
        "ep_data_packets": dict(ep_data_counts),
        "ep_data_bytes": dict(ep_data_bytes),
        "out_stream": {
            "path": OUT_STREAM_PATH,
            "packets": out_pkt_count,
            "bytes": out_offset,
            "sha256": out_hasher.hexdigest(),
        },
        "in_stream": {
            "path": IN_STREAM_PATH,
            "packets": in_pkt_count,
            "bytes": in_offset,
            "sha256": in_hasher.hexdigest(),
        },
        "per_dev_ep": dict(sorted(per_dev_ep.items())),
        "dji_devices_detected": {k: v for k, v in sorted(devices_seen.items()) if v["vid"] == "0x2ca3"},
        "anomalies_count": len(anomalies),
        "anomalies": anomalies[:20],
    }

    with open(SUMMARY_PATH, "w", encoding="utf-8") as f_sum:
        json.dump(summary, f_sum, indent=2)

    return summary


if __name__ == "__main__":
    res = extract()
    print(json.dumps(res, indent=2))
