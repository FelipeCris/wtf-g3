#!/usr/bin/env python3
"""Extract rootfs images from plaintext IM*H v2 OTA releases (0900-1400).

Pipeline: IM*H payload (ZIP) -> unzip -> Brotli-decompress *.dat.br ->
Android sparse -> raw image. Read-only against the capture files.
"""

import argparse
import brotli
import json
import struct
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from imh_inventory import inspect_body

SPARSE_MAGIC = 0x4D3A3AA4  # little-endian 0xED26FF3A
SPARSE_HEADER = struct.Struct("<I BBBB II II II")  # magic, major, minor, blk_sz, page_sz, header_sz, chunks, total_blks, total_pages, unused
CHUNK_TYPES = {0xCACACACE: "raw", 0x3F80F788: "copy", 0xFABA555A: "don't-care", 0xFFFC1DA6: "realloc"}


def sparse_to_raw(sparse_path: Path, raw_path: Path) -> dict:
    info = {"sparse": str(sparse_path), "raw": str(raw_path)}
    with sparse_path.open("rb") as src:
        head = src.read(28)
        (magic, major, minor, blk_sz, page_sz, hdr_sz,
         total_chunks, total_blks, total_pages, _) = SPARSE_HEADER.unpack(head)
        if magic != SPARSE_MAGIC:
            raise ValueError(f"Not sparse (magic={magic:#x})")
        info.update(page_size=page_sz, total_chunks=total_chunks,
                    total_blocks=total_blks, total_pages=total_pages)
        chunks_processed = 0
        max_dest = 0
        with raw_path.open("wb") as dst:
            pos = 0
            for _ in range(total_chunks):
                hdr = src.read(12)
                ctype = struct.unpack_from("<H", hdr, 0)[0]
                dest_block = struct.unpack_from("<H", hdr, 2)[0]
                data_size = struct.unpack_from("<I", hdr, 4)[0]
                total_blocks = struct.unpack_from("<H", hdr, 8)[0]
                data = src.read(data_size)
                if len(data) != data_size:
                    info["errors"] = info.get("errors", []) + ["truncated chunk data"]
                    break
                dest_byte = dest_block * page_sz
                if dest_byte > max_dest:
                    # Fill gap with zeros (rare in practice)
                    gap = dest_byte - pos
                    dst.write(b"\x00" * gap)
                    pos = dest_byte
                if ctype == 0xCACACACE:  # RAW
                    dst.write(data)
                    pos += len(data)
                elif ctype == 0x3F80F788:  # COPY (compressed with zlib)
                    import zlib
                    expanded = zlib.decompress(data)
                    expected = total_blocks * page_sz
                    if len(expanded) != expected:
                        info["errors"] = info.get("errors", []) + [f"copy mismatch {len(expanded)} != {expected}"]
                    dst.write(expanded[:expected])
                    pos += expected
                elif ctype == 0xFABA555A:  # DONT_CARE (zeros)
                    zero_bytes = total_blocks * page_sz
                    dst.write(b"\x00" * zero_bytes)
                    pos += zero_bytes
                else:
                    info["errors"] = info.get("errors", []) + [f"unknown chunk type {ctype:#x}"]
                max_dest = max(max_dest, pos)
                chunks_processed += 1
        info["chunks_processed"] = chunks_processed
        info["raw_size"] = pos
    return info


def extract(imh_path: Path, out_dir: Path) -> dict:
    result = {"imh": str(imh_path), "out": str(out_dir)}
    out_dir.mkdir(parents=True, exist_ok=True)

    layout = inspect_body(imh_path)
    result["version"] = layout["version"]
    result["enc_id"] = layout["enc_id"]
    if layout["enc_id"]:
        result["skipped"] = "encrypted (UFIE)"
        return result

    payload_offset = layout["payload_offset"]
    payload_size = layout["payload_size"]
    payload_path = out_dir / "payload.zip"

    with imh_path.open("rb") as src, payload_path.open("wb") as dst:
        src.seek(payload_offset)
        remaining = payload_size
        while remaining:
            block = src.read(min(8 * 1024 * 1024, remaining))
            if not block:
                break
            dst.write(block)
            remaining -= len(block)

    members = []
    with zipfile.ZipFile(payload_path) as zf:
        for info in zf.infolist():
            members.append({"name": info.filename, "size": info.file_size})
            target = out_dir / "zip" / info.filename
            target.parent.mkdir(parents=True, exist_ok=True)
            if not info.is_dir():
                with zf.open(info) as src, target.open("wb") as dst:
                    while True:
                        block = src.read(8 * 1024 * 1024)
                        if not block:
                            break
                        dst.write(block)
    result["zip_members"] = members

    # Brotli-decompress *.br and convert sparse -> raw
    for br in sorted((out_dir / "zip").rglob("*.br")):
        stem = br.with_suffix("")
        if stem.suffix == ".dat":
            dat_path = stem
        else:
            dat_path = br.parent / (br.stem + ".dat")
        with br.open("rb") as src:
            decompressed = brotli.decompress(src.read())
        with dat_path.open("wb") as dst:
            dst.write(decompressed)
        result.setdefault("brotli", []).append({"compressed": str(br), "decompressed": str(dat_path), "size": len(decompressed)})
        if dat_path.stat().st_size > 28 and struct.unpack_from("<I", _peek(dat_path), 0)[0] == SPARSE_MAGIC:
            raw_path = dat_path.with_suffix(".img")
            try:
                sinfo = sparse_to_raw(dat_path, raw_path)
                result.setdefault("sparse", []).append(sinfo)
            except Exception as exc:
                result.setdefault("sparse_errors", []).append({"file": str(dat_path), "error": str(exc)})
    return result


def _peek(path: Path) -> bytes:
    with path.open("rb") as src:
        return src.read(28)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("imh", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    print(json.dumps(extract(args.imh, args.out), indent=1))


if __name__ == "__main__":
    main()
