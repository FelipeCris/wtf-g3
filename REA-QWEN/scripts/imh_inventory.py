"""Read-only inventory of DJI IM*H v2 bodies and captured CNFG manifests."""

import argparse
import base64
import hashlib
import json
import struct
import sys
import xml.etree.ElementTree as ET
from array import array
from pathlib import Path


HEADER_SIZE = 0xC0
CHUNK = struct.Struct("<4sIIIQ8s")
BLOCK_SIZE = 1024 * 1024


def text_field(data):
    return data.rstrip(b"\0").decode("ascii", errors="replace")


def word_sum(data):
    words = array("I")
    if words.itemsize != 4:
        raise RuntimeError("This interpreter does not use 32-bit unsigned int")
    words.frombytes(data + bytes(-len(data) % 4))
    if sys.byteorder != "little":
        words.byteswap()
    return sum(words) & 0xFFFFFFFF


def parse_header(source, file_size):
    fixed = source.read(HEADER_SIZE)
    if len(fixed) != HEADER_SIZE or fixed[:8] != b"IM*H\x02\x00\x00\x00":
        raise ValueError("Expected a complete IM*H v2 fixed header")

    size = struct.unpack_from("<I", fixed, 0x08)[0]
    header_size, signature_size, payload_size, target_size = struct.unpack_from(
        "<4I", fixed, 0x10
    )
    count = struct.unpack_from("<I", fixed, 0x9C)[0]
    payload_start = header_size + signature_size
    if size != target_size or size != file_size or size != payload_start + payload_size:
        raise ValueError("Declared sizes do not match the file length")
    if header_size != HEADER_SIZE + count * CHUNK.size or signature_size not in (256, 384):
        raise ValueError("Invalid chunk table or signature size")
    if header_size > BLOCK_SIZE:
        raise ValueError("Header exceeds the inspection limit")

    table = bytearray()
    chunks = []
    prior_end = 0
    for _ in range(count):
        entry = source.read(CHUNK.size)
        if len(entry) != CHUNK.size:
            raise ValueError("Truncated chunk table")
        table.extend(entry)
        chunk_id, offset, length, flags, address, reserved = CHUNK.unpack(entry)
        if offset < prior_end or offset + length > payload_size:
            raise ValueError("Chunk overlaps or exceeds the payload")
        prior_end = offset + length
        chunks.append({
            "id": text_field(chunk_id), "offset": offset, "size": length,
            "file_offset": payload_start + offset, "flags": flags,
            "address": address, "reserved": reserved.hex(),
        })

    version = ".".join(f"{part:02d}" for part in fixed[0x64:0x68][::-1])
    date = fixed[0x68:0x6C][::-1].hex()
    header = {
        "magic": "IM*H", "header_version": 2,
        "size": size, "target_size": target_size, "header_size": header_size,
        "reserved_0c": fixed[0x0C:0x10].hex(), "signature_size": signature_size,
        "payload_size": payload_size, "payload_offset": payload_start,
        "os_arch_compression_antiversion": list(fixed[0x20:0x24]),
        "auth_alg": struct.unpack_from("<I", fixed, 0x24)[0],
        "auth_id": text_field(fixed[0x28:0x2C]), "enc_id": text_field(fixed[0x2C:0x30]),
        "scramble_field_nonzero": any(fixed[0x30:0x40]),
        "name": text_field(fixed[0x40:0x60]), "type": text_field(fixed[0x60:0x64]),
        "version": version, "date_hex": date,
        "stored_checksum": f"{struct.unpack_from('<I', fixed, 0x6C)[0]:08x}",
        "reserved2": fixed[0x70:0x80].hex(), "userdata": fixed[0x80:0x90].hex(),
        "entry": fixed[0x90:0x98].hex(),
        "plain_checksum": f"{struct.unpack_from('<I', fixed, 0x98)[0]:08x}",
        "payload_sha256": fixed[0xA0:0xC0].hex(), "chunk_count": count,
        "chunks": chunks,
    }
    return header, fixed + table


def inspect_body(path):
    with path.open("rb") as source:
        layout, signed_header = parse_header(source, path.stat().st_size)
        signature = source.read(layout["signature_size"])
        if len(signature) != layout["signature_size"]:
            raise ValueError("Truncated signature region")
        body_sha = hashlib.sha256(signed_header + signature)
        body_md5 = hashlib.md5(signed_header + signature, usedforsecurity=False)
        payload_sha = hashlib.sha256()
        payload_checksum = 0
        header_checksum = word_sum(signed_header[:0x6C] + bytes(4) + signed_header[0x70:])
        remaining = layout["payload_size"]
        while remaining:
            block = source.read(min(BLOCK_SIZE, remaining))
            if not block:
                raise ValueError("Truncated payload")
            body_sha.update(block)
            body_md5.update(block)
            payload_sha.update(block)
            payload_checksum += word_sum(block)
            remaining -= len(block)
        layout.update({
            "body_sha256": body_sha.hexdigest(), "body_md5": body_md5.hexdigest(),
            "payload_sha256_matches": payload_sha.hexdigest() == layout["payload_sha256"],
            "stored_checksum_matches": f"{-(header_checksum + payload_checksum) & 0xFFFFFFFF:08x}"
            == layout["stored_checksum"],
        })

        if len(layout["chunks"]) == 1:
            chunk = layout["chunks"][0]
            source.seek(chunk["file_offset"])
            remaining = chunk["size"]
            md5 = hashlib.md5(usedforsecurity=False)
            checksum = 0
            while remaining:
                block = source.read(min(BLOCK_SIZE, remaining))
                if not block:
                    raise ValueError("Truncated chunk")
                md5.update(block)
                checksum += word_sum(block)
                remaining -= len(block)
            layout["chunk_md5"] = md5.hexdigest()
            if not layout["enc_id"]:
                layout["plain_checksum_matches"] = (
                    f"{checksum & 0xFFFFFFFF:08x}" == layout["plain_checksum"]
                )
        if layout["type"] == "CNFG" and len(layout["chunks"]) == 1:
            chunk = layout["chunks"][0]
            if chunk["size"] > BLOCK_SIZE:
                raise ValueError("Manifest exceeds the inspection limit")
            source.seek(chunk["file_offset"])
            document = ET.fromstring(source.read(chunk["size"]))
            layout["manifests"] = parse_manifests(document)
        return layout


def parse_manifests(document):
    manifests = []
    for device in document.findall("device"):
        for firmware in device.findall("firmware"):
            for release in firmware.findall("release"):
                manifests.append({
                    "device": device.attrib["id"], "formal": firmware.attrib["formal"],
                    "release": release.attrib["version"],
                    "modules": [
                        {**{key: module.attrib[key] for key in (
                            "id", "name", "version", "size", "md5", "md5_unsign",
                            "upgrade_order", "is_upgrade_center",
                        )}, "filename": (module.text or "").strip()}
                        for module in release.findall("module")
                    ],
                })
    return manifests


def inventory(captures):
    objects = {}
    for capture in captures:
        bodies = capture / "mitm-bodies"
        with (bodies / "flows.jsonl").open(encoding="utf-8") as log:
            for line in log:
                item = json.loads(line)
                if item.get("kind") != "response" or item.get("host") != "terra-2-g-a.djicdn.com":
                    continue
                path = bodies / item["body_file"]
                with path.open("rb") as source:
                    if source.read(4) != b"IM*H":
                        continue
                layout = inspect_body(path)
                result = objects.setdefault(layout["body_sha256"], {**layout, "copies": []})
                headers = {key.lower(): value for key, value in item["headers"].items()}
                content_range = headers.get("content-range")
                result["copies"].append({
                    "capture": capture.name, "file": path.name, "status": item["status"],
                    "content_range": content_range,
                    "content_range_is_full": (
                        content_range == f"bytes 0-{layout['size'] - 1}/{layout['size']}"
                        if item["status"] == 206 else None
                    ),
                    "content_md5_matches": (
                        base64.b64decode(headers["content-md5"]).hex() == layout["body_md5"]
                        if "content-md5" in headers else None
                    ),
                    "etag_matches_md5": headers.get("etag", "").strip('"').lower()
                    == layout["body_md5"],
                    "capture_hash_matches": item["body_sha256"] == layout["body_sha256"],
                })

    by_module = {
        (obj["name"], obj["version"], obj["size"], obj["body_md5"]): obj
        for obj in objects.values()
    }
    for obj in objects.values():
        for manifest in obj.get("manifests", []):
            for module in manifest["modules"]:
                key = (module["id"], module["version"], int(module["size"]), module["md5"])
                target = by_module.get(key)
                module["captured_sha256"] = target["body_sha256"] if target else None
                module["md5_unsign_matches_raw_chunk"] = (
                    module["md5_unsign"] == target["chunk_md5"] if target else None
                )
    return list(objects.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path, help="Capture directories")
    args = parser.parse_args()
    print(json.dumps(inventory(args.captures), indent=2))


if __name__ == "__main__":
    main()
