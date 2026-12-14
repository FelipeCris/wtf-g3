#!/usr/bin/env python3
"""
ETAPA 3 — PLB1 (DUML 0x3f/0x7f) extractor and fragment reassembler.

Reads:
  - work/dumlv1_frames_out.jsonl & work/usb_out_stream.bin
  - work/dumlv1_frames_in.jsonl  & work/usb_in_stream.bin

Writes:
  - work/plb1_messages.jsonl (chronological reassembled PLB1 requests & responses)
  - work/plb1_summary.json   (methods taxonomy, header stats, paired RPC log)
"""

import collections
import json
import os
import struct

WORK_DIR = r"<REPO_ROOT>\REA-QWEN\work"
OUT_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_out.jsonl")
IN_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_in.jsonl")
OUT_BIN_PATH = os.path.join(WORK_DIR, "usb_out_stream.bin")
IN_BIN_PATH = os.path.join(WORK_DIR, "usb_in_stream.bin")

PLB1_JSONL = os.path.join(WORK_DIR, "plb1_messages.jsonl")
PLB1_SUMMARY = os.path.join(WORK_DIR, "plb1_summary.json")

# 24-byte PLB1 header:
#   magic(4s) "PLB1", version(B), msg_type(B), flags(B), reserved(B),
#   tx_id(I), total_len(I), chunk_offset(I), chunk_len(I)
PLB1_HDR = struct.Struct("<4sBBBBIIII")
assert PLB1_HDR.size == 24


def extract_fragments(jsonl_path: str, bin_path: str, direction: str):
    with open(bin_path, "rb") as fb:
        raw = fb.read()

    frags = []
    bad_magic = 0
    bad_len = 0

    with open(jsonl_path, "r", encoding="utf-8") as fj:
        for line in fj:
            r = json.loads(line)
            if r["cmd_set"] != 0x3F or r["cmd_id"] != 0x7F:
                continue
            pay = raw[r["payload_offset"] : r["payload_offset"] + r["payload_len"]]
            if len(pay) < 24 or pay[:4] != b"PLB1":
                bad_magic += 1
                continue
            magic, ver, mtype, flags, resv, tx_id, total_len, chunk_off, chunk_len = PLB1_HDR.unpack_from(pay, 0)
            body = pay[24:]
            if len(body) != chunk_len:
                bad_len += 1
            frags.append({
                "dir": direction,
                "frame_i": r["i"],
                "pkt_index": r["pkt_index"],
                "ts": r["ts"],
                "dev": r["dev"],
                "duml_seq": r["seq"],
                "ver": ver,
                "msg_type": mtype,
                "flags": flags,
                "reserved": resv,
                "tx_id": tx_id,
                "total_len": total_len,
                "chunk_offset": chunk_off,
                "chunk_len": chunk_len,
                "body": body,
            })

    return frags, bad_magic, bad_len


def reassemble(frags):
    """Group fragments by (dir, dev, tx_id, msg_type) and reassemble full payloads.
    msg_type == 0x04 are 24-byte Fragment Pull/Continue control packets (no body).
    """
    groups = collections.OrderedDict()
    pulls = []
    for fr in frags:
        if fr["msg_type"] == 0x04:
            pulls.append({
                "dir": fr["dir"],
                "dev": fr["dev"],
                "ts": fr["ts"],
                "pkt_index": fr["pkt_index"],
                "tx_id": fr["tx_id"],
                "tx_id_hex": f"0x{fr['tx_id']:08x}",
                "msg_type": fr["msg_type"],
                "flags": f"0x{fr['flags']:02x}",
                "total_len": fr["total_len"],
                "req_offset": fr["chunk_offset"],
                "chunk_len": fr["chunk_len"],
            })
            continue
        key = (fr["dir"], fr["dev"], fr["tx_id"], fr["msg_type"])
        groups.setdefault(key, []).append(fr)

    messages = []
    reassembly_errors = []

    for (direction, dev, tx_id, mtype), flist in groups.items():
        flist.sort(key=lambda x: (x["chunk_offset"], x["ts"]))
        total_len = flist[0]["total_len"]
        buf = bytearray(total_len)
        covered = 0
        ok = True
        for fr in flist:
            off = fr["chunk_offset"]
            b = fr["body"]
            if off + len(b) > total_len:
                ok = False
                reassembly_errors.append({"key": f"{direction}:dev{dev}:0x{tx_id:08x}", "reason": "overflow"})
                break
            buf[off : off + len(b)] = b
            covered += len(b)

        if covered != total_len:
            ok = False
            reassembly_errors.append({
                "key": f"{direction}:dev{dev}:0x{tx_id:08x}",
                "reason": "incomplete",
                "covered": covered,
                "total_len": total_len,
            })

        raw_bytes = bytes(buf)
        parsed_json = None
        raw_text = None
        if total_len > 0:
            raw_text = raw_bytes.decode("utf-8", errors="replace")
            try:
                parsed_json = json.loads(raw_text)
            except Exception as e:
                reassembly_errors.append({
                    "key": f"{direction}:dev{dev}:0x{tx_id:08x}",
                    "reason": f"json_error: {e}",
                })

        messages.append({
            "dir": direction,
            "dev": dev,
            "ts_first": flist[0]["ts"],
            "ts_last": flist[-1]["ts"],
            "pkt_first": flist[0]["pkt_index"],
            "pkt_last": flist[-1]["pkt_index"],
            "ver": flist[0]["ver"],
            "msg_type": mtype,
            "flags_seq": [f"0x{x['flags']:02x}" for x in flist],
            "reserved": flist[0]["reserved"],
            "tx_id": tx_id,
            "tx_id_hex": f"0x{tx_id:08x}",
            "total_len": total_len,
            "fragments": len(flist),
            "reassembled_ok": ok,
            "json": parsed_json,
            "raw_text": None if parsed_json is not None else raw_text,
        })

    return messages, pulls, reassembly_errors


def main():
    out_frags, out_bad_m, out_bad_l = extract_fragments(OUT_JSONL, OUT_BIN_PATH, "OUT")
    in_frags, in_bad_m, in_bad_l = extract_fragments(IN_JSONL, IN_BIN_PATH, "IN")

    out_msgs, out_pulls, out_errs = reassemble(out_frags)
    in_msgs, in_pulls, in_errs = reassemble(in_frags)

    # Map tx_id -> method from OUT requests
    tx_to_method = {}
    for m in out_msgs:
        if isinstance(m["json"], dict) and "method" in m["json"]:
            tx_to_method[(m["dev"], m["tx_id"])] = m["json"]["method"]

    for m in in_msgs:
        m["paired_method"] = tx_to_method.get((m["dev"], m["tx_id"]))

    all_msgs = sorted(out_msgs + in_msgs, key=lambda x: (x["ts_first"], 0 if x["dir"] == "OUT" else 1))

    with open(PLB1_JSONL, "w", encoding="utf-8") as f:
        for m in all_msgs:
            f.write(json.dumps(m, separators=(",", ":")) + "\n")

    # Build summary
    method_stats = collections.defaultdict(lambda: {
        "req_count": 0,
        "resp_count": 0,
        "devs": set(),
        "sample_req": None,
        "sample_resp": None,
        "ok_true": 0,
        "ok_false": 0,
    })
    mtype_counts = collections.Counter()
    flag_counts = collections.Counter()

    for fr in out_frags + in_frags:
        mtype_counts[f"{fr['dir']}_type=0x{fr['msg_type']:02x}"] += 1
        flag_counts[f"{fr['dir']}_flags=0x{fr['flags']:02x}"] += 1

    for m in out_msgs:
        j = m["json"]
        meth = j.get("method", "<no_method>") if isinstance(j, dict) else "<empty_or_nonjson>"
        st = method_stats[meth]
        st["req_count"] += 1
        st["devs"].add(m["dev"])
        if st["sample_req"] is None:
            st["sample_req"] = j

    for m in in_msgs:
        meth = m.get("paired_method") or "<unpaired>"
        st = method_stats[meth]
        st["resp_count"] += 1
        st["devs"].add(m["dev"])
        j = m["json"]
        if isinstance(j, dict):
            if j.get("ok") is True:
                st["ok_true"] += 1
            elif j.get("ok") is False:
                st["ok_false"] += 1
        if st["sample_resp"] is None:
            st["sample_resp"] = j

    summary = {
        "fragments": {
            "OUT": len(out_frags),
            "IN": len(in_frags),
            "out_bad_magic": out_bad_m,
            "out_bad_len": out_bad_l,
            "in_bad_magic": in_bad_m,
            "in_bad_len": in_bad_l,
        },
        "reassembled_messages": {
            "OUT_requests": len(out_msgs),
            "OUT_fragment_pulls_type04": len(out_pulls),
            "IN_responses": len(in_msgs),
            "IN_fragment_pulls_type04": len(in_pulls),
            "total_rpc_messages": len(all_msgs),
            "out_errors": out_errs,
            "in_errors": in_errs,
        },
        "msg_type_counts": dict(sorted(mtype_counts.items())),
        "flag_counts": dict(sorted(flag_counts.items())),
        "unique_methods_count": len(method_stats),
        "methods": {
            k: {
                "req_count": v["req_count"],
                "resp_count": v["resp_count"],
                "ok_true": v["ok_true"],
                "ok_false": v["ok_false"],
                "devs": sorted(v["devs"]),
                "sample_req": v["sample_req"],
                "sample_resp_keys": list(v["sample_resp"].get("result", {}).keys())
                if isinstance(v["sample_resp"], dict) and isinstance(v["sample_resp"].get("result"), dict)
                else type(v["sample_resp"].get("result")).__name__
                if isinstance(v["sample_resp"], dict) and "result" in v["sample_resp"]
                else None,
            }
            for k, v in sorted(method_stats.items())
        },
    }

    with open(PLB1_SUMMARY, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)

    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
