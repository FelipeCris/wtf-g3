#!/usr/bin/env python3
"""
ETAPA 2 — Complete DUML v1 (+ DJI DUSS 0xDEAD1221) frame parser.

Reads:
  - work/usb_out_stream.bin
  - work/usb_in_stream.bin
  - work/frames_index.jsonl (for pkt_index, ts, dev correlation)

Writes:
  - work/dumlv1_frames_out.jsonl
  - work/dumlv1_frames_in.jsonl
  - work/dumlv1_summary.json
"""

import collections
import hashlib
import json
import os
import struct

WORK_DIR = r"<REPO_ROOT>\REA-QWEN\work"
OUT_STREAM = os.path.join(WORK_DIR, "usb_out_stream.bin")
IN_STREAM = os.path.join(WORK_DIR, "usb_in_stream.bin")
FRAMES_INDEX = os.path.join(WORK_DIR, "frames_index.jsonl")

OUT_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_out.jsonl")
IN_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_in.jsonl")
SUMMARY_JSON = os.path.join(WORK_DIR, "dumlv1_summary.json")

# Precompute DJI DUML CRC-8 (init 0x77, poly 0x31 reflected 0x8C)
CRC8_TAB = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = ((_c >> 1) ^ 0x8C) if (_c & 1) else (_c >> 1)
    CRC8_TAB.append(_c)

# Precompute DJI DUML CRC-16 (init 0x3692, poly 0x1021 reflected 0x8408)
CRC16_TAB = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = ((_c >> 1) ^ 0x8408) if (_c & 1) else (_c >> 1)
    CRC16_TAB.append(_c)


def crc8_dji(buf: memoryview) -> int:
    c = 0x77
    tab = CRC8_TAB
    for b in buf:
        c = tab[c ^ b]
    return c


def crc16_dji(buf: memoryview) -> int:
    c = 0x3692
    tab = CRC16_TAB
    for b in buf:
        c = (c >> 8) ^ tab[(c ^ b) & 0xFF]
    return c


def load_usb_offset_maps():
    """Map stream_offset -> (pkt_index, ts, dev) for OUT and IN streams."""
    out_map = {}
    in_map = {}
    with open(FRAMES_INDEX, "r", encoding="utf-8") as f:
        for line in f:
            r = json.loads(line)
            val = (r["pkt_index"], r["ts"], r["dev"], r["data_len"])
            if r["dir"] == "OUT":
                out_map[r["stream_offset"]] = val
            else:
                in_map[r["stream_offset"]] = val
    return out_map, in_map


def decode_endpoint_id(val: int) -> str:
    dev_type = val & 0x1F
    dev_id = (val >> 5) & 0x07
    return f"0x{val:02x}(t={dev_type},id={dev_id})"


def parse_stream(stream_path: str, out_jsonl_path: str, usb_map: dict, direction: str) -> dict:
    with open(stream_path, "rb") as f:
        raw = f.read()
    mv = memoryview(raw)
    n = len(raw)

    off = 0
    frame_idx = 0
    unparsed_bytes = 0
    bad_crc8 = 0
    bad_crc16 = 0
    framing_counts = collections.Counter()
    cat_counts = collections.Counter()
    cat_stats = collections.defaultdict(lambda: {"count": 0, "pay_min": 10**9, "pay_max": 0, "pay_total": 0})
    route_counts = collections.Counter()
    per_dev_cats = collections.defaultdict(collections.Counter)
    samples = {}

    with open(out_jsonl_path, "w", encoding="utf-8") as fout:
        while off < n:
            usb_info = usb_map.get(off)
            pkt_index, ts, dev, usb_len = usb_info if usb_info else (None, None, None, None)

            # 1) Try standard DUML v1 (0x55)
            if raw[off] == 0x55 and off + 13 <= n:
                ver_len = struct.unpack_from("<H", raw, off + 1)[0]
                flen = ver_len & 0x03FF
                ver = ver_len >> 10
                if ver == 1 and flen >= 13 and off + flen <= n:
                    c8_calc = crc8_dji(mv[off : off + 3])
                    c8_pkt = raw[off + 3]
                    if c8_calc == c8_pkt:
                        c16_calc = crc16_dji(mv[off : off + flen - 2])
                        c16_pkt = struct.unpack_from("<H", raw, off + flen - 2)[0]
                        crc16_ok = (c16_calc == c16_pkt)
                        if not crc16_ok:
                            bad_crc16 += 1

                        src, dst, seq, ctype, cmd_set, cmd_id = struct.unpack_from("<BBHBBB", raw, off + 4)
                        payload = raw[off + 11 : off + flen - 2]
                        plen = len(payload)

                        framing_counts["dumlv1"] += 1
                        key = f"0x{cmd_set:02x}/0x{cmd_id:02x}"
                        cat_counts[key] += 1
                        st = cat_stats[key]
                        st["count"] += 1
                        st["pay_min"] = min(st["pay_min"], plen)
                        st["pay_max"] = max(st["pay_max"], plen)
                        st["pay_total"] += plen

                        rkey = f"dumlv1 0x{src:02x}->0x{dst:02x} ct=0x{ctype:02x} {key}"
                        route_counts[rkey] += 1
                        if dev is not None:
                            per_dev_cats[f"dev{dev}"][key] += 1

                        if key not in samples:
                            samples[key] = {
                                "framing": "dumlv1",
                                "offset": off,
                                "dev": dev,
                                "src": f"0x{src:02x}",
                                "dst": f"0x{dst:02x}",
                                "seq": seq,
                                "cmd_type": f"0x{ctype:02x}",
                                "len": flen,
                                "payload_len": plen,
                                "payload_head_hex": payload[:64].hex(),
                            }

                        rec = {
                            "i": frame_idx,
                            "dir": direction,
                            "framing": "dumlv1",
                            "offset": off,
                            "len": flen,
                            "pkt_index": pkt_index,
                            "ts": ts,
                            "dev": dev,
                            "src": src,
                            "dst": dst,
                            "seq": seq,
                            "cmd_type": ctype,
                            "cmd_set": cmd_set,
                            "cmd_id": cmd_id,
                            "crc_ok": crc16_ok,
                            "payload_offset": off + 11,
                            "payload_len": plen,
                        }
                        # Include inline hex for small non-bulk-data frames to aid quick inspection
                        if plen <= 64 and not (cmd_set == 0x00 and cmd_id == 0x2A and plen > 32):
                            rec["payload_hex"] = payload.hex()
                        fout.write(json.dumps(rec, separators=(",", ":")) + "\n")

                        frame_idx += 1
                        off += flen
                        continue
                    else:
                        bad_crc8 += 1

            # 2) Try DJI DUSS internal framing (0xDEAD1221, 24B header + payload)
            if off + 24 <= n and raw[off : off + 4] == b"\x21\x12\xad\xde":
                (
                    _magic,
                    u4,
                    dst_id,
                    dst_type,
                    src_id,
                    src_type,
                    u10,
                    seq,
                    ctype,
                    cmd_set,
                    cmd_id,
                    p0,
                    p1,
                    p2,
                    plen,
                ) = struct.unpack_from("<IHBBBBHHBBBBBBI", raw, off)
                flen = 24 + plen
                if off + flen <= n:
                    src = ((src_id & 0x07) << 5) | (src_type & 0x1F)
                    dst = ((dst_id & 0x07) << 5) | (dst_type & 0x1F)
                    payload = raw[off + 24 : off + flen]

                    framing_counts["duss_dead1221"] += 1
                    key = f"0x{cmd_set:02x}/0x{cmd_id:02x}"
                    cat_counts[key] += 1
                    st = cat_stats[key]
                    st["count"] += 1
                    st["pay_min"] = min(st["pay_min"], plen)
                    st["pay_max"] = max(st["pay_max"], plen)
                    st["pay_total"] += plen

                    rkey = f"dead1221 0x{src:02x}->0x{dst:02x} ct=0x{ctype:02x} {key}"
                    route_counts[rkey] += 1
                    if dev is not None:
                        per_dev_cats[f"dev{dev}"][key] += 1

                    skey = f"{key} (dead1221)"
                    if skey not in samples:
                        samples[skey] = {
                            "framing": "duss_dead1221",
                            "offset": off,
                            "dev": dev,
                            "src": f"0x{src:02x}",
                            "dst": f"0x{dst:02x}",
                            "seq": seq,
                            "cmd_type": f"0x{ctype:02x}",
                            "len": flen,
                            "payload_len": plen,
                            "payload_head_hex": payload[:64].hex(),
                        }

                    rec = {
                        "i": frame_idx,
                        "dir": direction,
                        "framing": "duss_dead1221",
                        "offset": off,
                        "len": flen,
                        "pkt_index": pkt_index,
                        "ts": ts,
                        "dev": dev,
                        "src": src,
                        "dst": dst,
                        "seq": seq,
                        "cmd_type": ctype,
                        "cmd_set": cmd_set,
                        "cmd_id": cmd_id,
                        "crc_ok": True,
                        "payload_offset": off + 24,
                        "payload_len": plen,
                    }
                    if plen <= 64:
                        rec["payload_hex"] = payload.hex()
                    fout.write(json.dumps(rec, separators=(",", ":")) + "\n")

                    frame_idx += 1
                    off += flen
                    continue

            unparsed_bytes += 1
            off += 1

    return {
        "stream_path": stream_path,
        "stream_bytes": n,
        "frames_total": frame_idx,
        "framing_counts": dict(framing_counts),
        "unparsed_bytes": unparsed_bytes,
        "bad_crc8": bad_crc8,
        "bad_crc16": bad_crc16,
        "categories": {k: cat_stats[k] for k in sorted(cat_stats)},
        "routes": dict(sorted(route_counts.items())),
        "per_dev_categories": {d: dict(sorted(c.items())) for d, c in sorted(per_dev_cats.items())},
        "samples": samples,
    }


def main():
    out_map, in_map = load_usb_offset_maps()
    out_summary = parse_stream(OUT_STREAM, OUT_JSONL, out_map, "OUT")
    in_summary = parse_stream(IN_STREAM, IN_JSONL, in_map, "IN")

    summary = {"OUT": out_summary, "IN": in_summary}
    with open(SUMMARY_JSON, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)

    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
