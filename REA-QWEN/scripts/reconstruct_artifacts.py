#!/usr/bin/env python3
"""
ETAPA 4 — Reconstruct all transferred files from DUML 0x00/0x2a streams.

Reconstructs:
  1. All 12 uploaded files (OUT: PC -> Goggles, dst=0x5d and dst=0x97) into artifacts/
  2. All downloaded files (IN: Goggles -> PC, src=0x97 and nested DUML in src=0x5d dead1221) into work/downloaded/

Verifies:
  - Exact byte count vs op=0x01 declared size
  - Exact MD5 digest vs op=0x03 wire MD5
  - SHA-256 cross-checks (e.g., against PLB1 sealed.begin artifact_sha256)
  - File format magic + TAR member listing (without modifying capture sources)
"""

import hashlib
import io
import json
import os
import struct
import tarfile

WORK_DIR = r"<REPO_ROOT>\REA-QWEN\work"
ART_DIR = r"<REPO_ROOT>\REA-QWEN\artifacts"
DL_DIR = os.path.join(WORK_DIR, "downloaded")

OUT_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_out.jsonl")
IN_JSONL = os.path.join(WORK_DIR, "dumlv1_frames_in.jsonl")
OUT_BIN_PATH = os.path.join(WORK_DIR, "usb_out_stream.bin")
IN_BIN_PATH = os.path.join(WORK_DIR, "usb_in_stream.bin")

MANIFEST_PATH = os.path.join(ART_DIR, "manifest.json")

EXPECTED_SIZES = {
    "launch": 6179,
    "capsule": 4290560,
    "core": 2520519,
    "font-engine": 74906677,
}
EXPECTED_FONT_ENGINE_SHA256 = "16718d9ff2147eb6fea15a892378125d5a18cd8c6eb1d3ffa6ad5ccc2c16c25e"


def classify_alias(filename: str) -> str:
    if filename.startswith("thirdparty-upload-launch-"):
        return "launch"
    if filename.startswith("thirdparty-upload-capsule-"):
        return "capsule"
    if filename.startswith("thirdparty-upload-core-"):
        return "core"
    if filename == "thirdparty-upload-07f7bef3e58ffe35d8cfd0d8.thirdpartypart":
        return "font-engine"
    if filename.startswith("thirdparty-upload-recovery-"):
        return "recovery-ticket"
    if filename.startswith("thirdparty-upload-files-ready-"):
        return "files-ready"
    if filename.startswith("thirdparty-upload-wrap-ready-"):
        return "wrap-ready"
    if filename.startswith("thirdparty-upload-wrap-"):
        return "wrap"
    if filename.endswith(".tar"):
        return f"bootstrap-tar:{filename[:3]}"
    return "other"


def inspect_format(data: bytes) -> dict:
    info = {"magic_hex": data[:16].hex()}
    if data.startswith(b"#!/"):
        info["type"] = "shell_script"
        info["first_line"] = data.splitlines()[0].decode("utf-8", errors="replace")
    elif data.startswith(b"VARTD001"):
        info["type"] = "VARTD001_encrypted"
        info["header32_hex"] = data[:32].hex()
    elif len(data) >= 265 and data[257:262] == b"ustar":
        info["type"] = "tar_ustar"
        try:
            with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as tf:
                members = []
                for m in tf.getmembers():
                    entry = {"name": m.name, "size": m.size, "type": m.type.decode("ascii", errors="replace")}
                    if m.issym() or m.islnk():
                        entry["linkname"] = m.linkname
                    members.append(entry)
                info["tar_members_count"] = len(members)
                info["tar_members"] = members
        except Exception as e:
            info["tar_error"] = str(e)
    else:
        try:
            txt = data.decode("utf-8")
            info["type"] = "utf8_text"
            if len(txt) <= 512:
                info["text"] = txt
        except UnicodeDecodeError:
            info["type"] = "binary"
    return info


def reconstruct_uploads():
    os.makedirs(ART_DIR, exist_ok=True)
    with open(OUT_BIN_PATH, "rb") as fb:
        raw = fb.read()

    active = {}  # keyed by dst -> transfer state
    completed = []

    with open(OUT_JSONL, "r", encoding="utf-8") as fj:
        for line in fj:
            r = json.loads(line)
            if r["cmd_set"] != 0x00 or r["cmd_id"] != 0x2A:
                continue
            p = raw[r["payload_offset"] : r["payload_offset"] + r["payload_len"]]
            if not p:
                continue
            op = p[0]
            dst = r["dst"]

            if op == 0x01:
                declared_size = struct.unpack_from("<I", p, 1)[0]
                nlen = p[5]
                fname = p[6 : 6 + nlen].decode("utf-8", errors="replace")
                active[dst] = {
                    "filename": fname,
                    "alias": classify_alias(fname),
                    "dst": f"0x{dst:02x}",
                    "dev": r["dev"],
                    "start_frame_i": r["i"],
                    "start_ts": r["ts"],
                    "declared_size": declared_size,
                    "chunks": {},
                    "chunk_op": None,
                    "dup_chunks": 0,
                }
            elif op in (0x02, 0x04):
                st = active.get(dst)
                if st is None:
                    continue
                cidx = struct.unpack_from("<I", p, 1)[0]
                cdata = p[5:]
                st["chunk_op"] = f"0x{op:02x}"
                if cidx in st["chunks"]:
                    st["dup_chunks"] += 1
                st["chunks"][cidx] = cdata
            elif op == 0x03:
                st = active.pop(dst, None)
                if st is None:
                    continue
                wire_md5 = p[1:17].hex()
                max_idx = max(st["chunks"].keys()) if st["chunks"] else -1
                missing = [i for i in range(max_idx + 1) if i not in st["chunks"]]
                buf = bytearray()
                for i in range(max_idx + 1):
                    if i in st["chunks"]:
                        buf.extend(st["chunks"][i])
                data = bytes(buf)

                calc_md5 = hashlib.md5(data).hexdigest()
                calc_sha256 = hashlib.sha256(data).hexdigest()

                out_path = os.path.join(ART_DIR, st["filename"])
                with open(out_path, "wb") as fout:
                    fout.write(data)

                fmt = inspect_format(data)
                rec = {
                    "order": len(completed) + 1,
                    "alias": st["alias"],
                    "filename": st["filename"],
                    "output_path": out_path,
                    "dev": st["dev"],
                    "dst": st["dst"],
                    "chunk_op": st["chunk_op"],
                    "start_frame_i": st["start_frame_i"],
                    "finish_frame_i": r["i"],
                    "start_ts": st["start_ts"],
                    "finish_ts": r["ts"],
                    "duration_s": round(r["ts"] - st["start_ts"], 3),
                    "chunks_count": len(st["chunks"]),
                    "dup_chunks": st["dup_chunks"],
                    "missing_chunks": len(missing),
                    "declared_size": st["declared_size"],
                    "actual_size": len(data),
                    "size_match": len(data) == st["declared_size"],
                    "wire_md5": wire_md5,
                    "calc_md5": calc_md5,
                    "md5_match": wire_md5 == calc_md5,
                    "sha256": calc_sha256,
                    "format": fmt,
                }
                if st["alias"] in EXPECTED_SIZES:
                    rec["expected_size"] = EXPECTED_SIZES[st["alias"]]
                    rec["expected_size_match"] = len(data) == EXPECTED_SIZES[st["alias"]]
                if st["alias"] == "font-engine":
                    rec["plb1_sha256_match"] = (calc_sha256 == EXPECTED_FONT_ENGINE_SHA256)
                completed.append(rec)

    return completed


def reconstruct_downloads():
    """Also reconstruct files sent FROM goggles TO PC over IN 0x00/0x2a (0x97 & nested 0x5d)."""
    os.makedirs(DL_DIR, exist_ok=True)
    with open(IN_BIN_PATH, "rb") as fb:
        raw = fb.read()

    active = {}
    completed = []

    with open(IN_JSONL, "r", encoding="utf-8") as fj:
        for line in fj:
            r = json.loads(line)
            if r["cmd_set"] != 0x00 or r["cmd_id"] != 0x2A:
                continue
            p = raw[r["payload_offset"] : r["payload_offset"] + r["payload_len"]]
            if not p:
                continue

            src = r["src"]
            # Unwrap nested DUML v1 inside src=0x5d duss_dead1221 download frames
            if r["framing"] == "duss_dead1221" and p[0] == 0x55 and len(p) >= 13:
                vl = struct.unpack_from("<H", p, 1)[0]
                flen = vl & 0x03FF
                if flen <= len(p):
                    p = p[11 : flen - 2]
            elif r["framing"] == "duss_dead1221":
                continue
            elif r["cmd_type"] != 0x40:
                continue

            if not p:
                continue
            op = p[0]
            if op == 0x01:
                declared_size = struct.unpack_from("<I", p, 1)[0]
                nlen = p[5]
                fname = p[6 : 6 + nlen].decode("utf-8", errors="replace").strip("\x00")
                active[src] = {
                    "filename": fname,
                    "src": f"0x{src:02x}",
                    "dev": r["dev"],
                    "start_ts": r["ts"],
                    "declared_size": declared_size,
                    "chunks": {},
                }
            elif op in (0x02, 0x04):
                st = active.get(src)
                if st is None:
                    continue
                cidx = struct.unpack_from("<I", p, 1)[0]
                st["chunks"][cidx] = p[5:]
            elif op == 0x03:
                st = active.pop(src, None)
                if st is None:
                    continue
                wire_md5 = p[1:17].hex()
                max_idx = max(st["chunks"].keys()) if st["chunks"] else -1
                buf = bytearray()
                for i in range(max_idx + 1):
                    if i in st["chunks"]:
                        buf.extend(st["chunks"][i])
                data = bytes(buf)
                calc_md5 = hashlib.md5(data).hexdigest()
                idx_num = len(completed) + 1
                safe_name = f"{idx_num:02d}_dev{st['dev']}_{os.path.basename(st['filename'])}"
                out_path = os.path.join(DL_DIR, safe_name)
                with open(out_path, "wb") as fout:
                    fout.write(data)
                completed.append({
                    "order": idx_num,
                    "filename": st["filename"],
                    "saved_as": safe_name,
                    "src": st["src"],
                    "dev": st["dev"],
                    "ts": r["ts"],
                    "declared_size": st["declared_size"],
                    "actual_size": len(data),
                    "size_match": len(data) == st["declared_size"],
                    "wire_md5": wire_md5,
                    "calc_md5": calc_md5,
                    "md5_match": wire_md5 == calc_md5,
                    "sha256": hashlib.sha256(data).hexdigest(),
                })

    return completed


def main():
    uploads = reconstruct_uploads()
    downloads = reconstruct_downloads()

    manifest = {
        "uploads_count": len(uploads),
        "uploads_all_size_match": all(u["size_match"] for u in uploads),
        "uploads_all_md5_match": all(u["md5_match"] for u in uploads),
        "uploads_total_bytes": sum(u["actual_size"] for u in uploads),
        "downloads_count": len(downloads),
        "downloads_all_size_match": all(d["size_match"] for d in downloads),
        "downloads_all_md5_match": all(d["md5_match"] for d in downloads),
        "uploads": uploads,
        "downloads": downloads,
    }

    with open(MANIFEST_PATH, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)

    print(f"Uploads: {len(uploads)} | size_ok={manifest['uploads_all_size_match']} | md5_ok={manifest['uploads_all_md5_match']} | total_bytes={manifest['uploads_total_bytes']}")
    for u in uploads:
        extra = ""
        if "expected_size_match" in u:
            extra += f" expected_sz_ok={u['expected_size_match']}"
        if "plb1_sha256_match" in u:
            extra += f" plb1_sha256_ok={u['plb1_sha256_match']}"
        print(f"  [{u['order']:2d}] {u['alias']:18s} {u['actual_size']:10d} B  md5_ok={u['md5_match']}  type={u['format']['type']:18s}  {u['filename']}{extra}")

    print(f"\nDownloads (IN -> work/downloaded): {len(downloads)} | size_ok={manifest['downloads_all_size_match']} | md5_ok={manifest['downloads_all_md5_match']}")
    for d in downloads:
        print(f"  [{d['order']:2d}] dev={d['dev']} src={d['src']} {d['actual_size']:6d} B  md5_ok={d['md5_match']}  {d['filename']}")


if __name__ == "__main__":
    main()
