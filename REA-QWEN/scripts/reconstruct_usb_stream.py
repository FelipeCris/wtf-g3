#!/usr/bin/env python3
"""
USB stream reconstructor for session-20261124-04.
Reads frida dumps index, reconstructs the OUT (ep4) and IN (ep133/0x85) streams,
parses DUML frames, categorizes by (cmd_set, cmd_id), and reconstructs file payloads.

Read-only on the capture folder; writes everything to REA-QWEN/work and artifacts.
"""
import json, os, sys, hashlib, struct, collections

CAP = r"<REPO_ROOT>\captures\session-20261124-04"
DUMPS_DIR = os.path.join(CAP, "frida", "dumps")
IDX = os.path.join(CAP, "frida", "logs", "dumps.jsonl")
OUT_WORK = r"<REPO_ROOT>\REA-QWEN\work"
OUT_ART = r"<REPO_ROOT>\REA-QWEN\artifacts"

os.makedirs(OUT_WORK, exist_ok=True)
os.makedirs(OUT_ART, exist_ok=True)

def load_index(prefix):
    rows = []
    with open(IDX, encoding="utf-8") as f:
        for line in f:
            r = json.loads(line)
            if r["tag"].startswith(prefix):
                rows.append(r)
    rows.sort(key=lambda r: r["seq"])
    return rows

def load_bytes(r):
    p = os.path.join(DUMPS_DIR, os.path.basename(r["file"]))
    with open(p, "rb") as fh:
        return fh.read()

def main():
    out_rows = load_index("usb_bulk_write_ep4")
    in_rows = load_index("usb_bulk_read_ep133")
    print(f"OUT frames: {len(out_rows)}  IN frames: {len(in_rows)}")

    # --- OUT stream: concatenate all frames in order ---
    out_buf = bytearray()
    frame_offsets = []
    for i, r in enumerate(out_rows):
        b = load_bytes(r)
        frame_offsets.append((i, r["seq"], len(b), len(out_buf)))
        out_buf.extend(b)
    with open(os.path.join(OUT_WORK, "usb_out_stream.bin"), "wb") as f:
        f.write(bytes(out_buf))
    print(f"OUT stream total: {len(out_buf)} bytes")

    in_buf = bytearray()
    for r in in_rows:
        b = load_bytes(r)
        in_buf.extend(b)
    with open(os.path.join(OUT_WORK, "usb_in_stream.bin"), "wb") as f:
        f.write(bytes(in_buf))
    print(f"IN stream total: {len(in_buf)} bytes")

    # Save frame index for correlation
    with open(os.path.join(OUT_WORK, "out_frames_index.jsonl"), "w", encoding="utf-8") as f:
        for i, seq, sz, off in frame_offsets:
            f.write(json.dumps({"i": i, "seq": seq, "size": sz, "offset": off}) + "\n")

    # --- Parse DUML frames in OUT stream ---
    # Frame format (empirical):
    # [0]=0x55  [1]=total_len  [2]=0x04  [3]=?  [4]=0x0a  ... 
    # Need to identify cmd_set/cmd_id location.
    # From 74-byte PLB1 frame: bytes 9,10 = 0x3f 0x7f (cmd_set/cmd_id for PLB1).
    # From 13-byte probe: bytes 9,10 = 0x00 0x01.
    # So layout: [0]0x55 [1]len [2]0x04 [3]? [4]0x0a [5]? [6]? [7]0x7f [8]0x40 [9]cmd_set [10]cmd_id [11..]payload
    # Wait — for the 74-byte frame: [7]=0x7f [8]=0x40 [9]=0x3f [10]=0x7f.
    # For the 13-byte frame: [7]=0x7f [8]=0x40 [9]=0x00 [10]=0x01.
    # So [9]=cmd_set, [10]=cmd_id is consistent.
    # But [4]=0x0a always? and [5],[6] vary? Let's verify with more frames.

    frames = []
    off = 0
    n = len(out_buf)
    parse_errors = 0
    while off < n:
        if out_buf[off] != 0x55:
            # resync
            parse_errors += 1
            off += 1
            continue
        if off + 2 > n: break
        flen = out_buf[off+1]
        if flen < 11 or off + flen > n:
            parse_errors += 1
            off += 1
            continue
        cmd_set = out_buf[off+9]
        cmd_id = out_buf[off+10]
        payload = bytes(out_buf[off+11:off+flen-2])  # minus 2 trailing CRC?
        frames.append({
            "offset": off,
            "len": flen,
            "cmd_set": cmd_set,
            "cmd_id": cmd_id,
            "payload": payload,
        })
        off += flen

    print(f"Parsed OUT frames: {len(frames)}  parse_errors(resyncs): {parse_errors}")

    # Categorize
    cat = collections.Counter((f["cmd_set"], f["cmd_id"]) for f in frames)
    print("\n=== OUT frame categories (cmd_set, cmd_id) ===")
    for (cs, ci), cnt in sorted(cat.items()):
        print(f"  0x{cs:02x}/0x{ci:02x}: {cnt}")

    # Save parsed frames summary (without huge payloads)
    with open(os.path.join(OUT_WORK, "out_frames_parsed.jsonl"), "w", encoding="utf-8") as f:
        for i, fr in enumerate(frames):
            f.write(json.dumps({
                "i": i, "offset": fr["offset"], "len": fr["len"],
                "cmd_set": fr["cmd_set"], "cmd_id": fr["cmd_id"],
                "payload_len": len(fr["payload"]),
                "payload_sha256": hashlib.sha256(fr["payload"]).hexdigest()[:16],
                "payload_head": fr["payload"][:32].hex(),
            }) + "\n")

    # --- Extract PLB1 messages (cmd_set=0x3f, cmd_id=0x7f) ---
    plb1_msgs = []
    for fr in frames:
        if fr["cmd_set"] == 0x3f and fr["cmd_id"] == 0x7f:
            p = fr["payload"]
            if p[:4] == b"PLB1":
                # Parse PLB1 body: after "PLB1"
                body = p[4:]
                plb1_msgs.append({"offset": fr["offset"], "len": fr["len"], "body_hex": body.hex()[:200], "body": body})
    print(f"\nPLB1 frames: {len(plb1_msgs)}")

    # Save PLB1 bodies
    with open(os.path.join(OUT_WORK, "plb1_out.jsonl"), "w", encoding="utf-8") as f:
        for m in plb1_msgs:
            f.write(json.dumps({
                "offset": m["offset"], "len": m["len"],
                "body": m["body"].hex(),
            }) + "\n")

    print("\nDone.")

if __name__ == "__main__":
    main()
