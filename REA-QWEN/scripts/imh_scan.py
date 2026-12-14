"""Scan a captured IM*H v2 body for magic bytes and inspect a visible OTA ZIP."""

import argparse
import io
import json
import math
import mmap
import re
import struct
import zipfile
import zlib
from collections import Counter
from pathlib import Path

from imh_inventory import parse_header


MAGICS = {
    "IM*H": b"IM*H",
    "THIRDPARTYBND": b"THIRDPARTYBND",
    "VARTD001": b"VARTD001",
    "M-!FL": b"M-!FL",
    "ELF": b"\x7fELF",
    "gzip_2": b"\x1f\x8b",
    "gzip_deflate": b"\x1f\x8b\x08",
    "ustar": b"ustar",
    "ar_ipk_candidate": b"!<arch>\n",
    "zip_local": b"PK\x03\x04",
    "zip_central": b"PK\x01\x02",
    "zip_end": b"PK\x05\x06",
    "shebang": b"#!/",
    "android_boot": b"ANDROID!",
    "android_sparse": b"\x3a\xff\x26\xed",
    "squashfs_le": b"hsqs",
}
SAMPLE_SIZE = 1024 * 1024
MAX_SMALL_MEMBER = 64 * 1024


def looks_like_tar(data, offset):
    if offset < 257:
        return False
    header = data[offset - 257:offset + 255]
    if len(header) != 512 or header[257:263] not in (b"ustar\0", b"ustar "):
        return False
    try:
        checksum = int(header[148:156].strip(b" \0"), 8)
    except ValueError:
        return False
    return checksum == sum(header[:148]) + 8 * 32 + sum(header[156:])


def looks_like_elf(data, offset):
    header = data[offset:offset + 64]
    if len(header) < 52 or header[4:6] not in (b"\x01\x01", b"\x02\x01", b"\x01\x02", b"\x02\x02"):
        return False
    is_64 = header[4] == 2
    size = 64 if is_64 else 52
    endian = "<" if header[5] == 1 else ">"
    if len(header) < size or header[6] != 1:
        return False
    kind, machine, version = struct.unpack_from(endian + "HHI", header, 16)
    header_size = struct.unpack_from(endian + "H", header, 52 if is_64 else 40)[0]
    return kind in (1, 2, 3, 4) and machine != 0 and version == 1 and header_size == size


def looks_like_gzip(data, offset):
    header = data[offset:offset + 10]
    if len(header) < 10 or header[3] & 0xE0:
        return False
    try:
        decoder = zlib.decompressobj(wbits=31)
        # Only a bounded probe. Report this as a candidate, never as a complete member.
        return bool(decoder.decompress(data[offset:offset + 4096], 65536)) or decoder.eof
    except zlib.error:
        return False


def looks_like_shebang(data, offset):
    newline = data.find(b"\n", offset, offset + 96)
    if newline < 0:
        return False
    line = data[offset:newline].rstrip(b"\r")
    return len(line) >= 6 and all(byte == 9 or 32 <= byte <= 126 for byte in line)


def scan_signatures(data):
    validators = {
        "ELF": looks_like_elf, "ustar": looks_like_tar,
        "gzip_deflate": looks_like_gzip, "shebang": looks_like_shebang,
    }
    results = {}
    for label, magic in MAGICS.items():
        count = 0
        first = []
        candidates = []
        plausible_count = 0
        offset = data.find(magic)
        validator = validators.get(label)
        while offset != -1:
            count += 1
            if len(first) < 8:
                first.append(f"0x{offset:X}")
            if validator and validator(data, offset):
                plausible_count += 1
                if len(candidates) < 8:
                    candidates.append(f"0x{offset:X}")
            offset = data.find(magic, offset + 1)
        result = {"raw_count": count, "first_offsets": first}
        if validator:
            result.update({"plausible_count": plausible_count, "first_plausible_offsets": candidates})
        results[label] = result
    return results


def sample_entropy(data, start, end):
    width = min(end - start, SAMPLE_SIZE)
    if width == 0:
        return []
    positions = sorted({start, start + (end - start - width) // 2, end - width})
    return [
        {
            "offset": f"0x{offset:X}",
            "size": width,
            "bits_per_byte": round(
                -sum((count / width) * math.log2(count / width)
                     for count in Counter(data[offset:offset + width]).values()), 5
            ),
        }
        for offset in positions
    ]


def read_small_member(archive, name):
    entry = archive.getinfo(name)
    if entry.file_size > MAX_SMALL_MEMBER:
        raise ValueError(f"Metadata member is too large: {name}")
    return archive.read(entry)


def inspect_zip(source, data, start, end, check_crc):
    signature = b"PK\x05\x06"
    eocd = data.rfind(signature, max(start, end - 65557), end)
    if eocd < start or eocd + 22 > end:
        raise ValueError("Missing ZIP end record")
    comment_size = struct.unpack_from("<H", data, eocd + 20)[0]
    if eocd + 22 + comment_size != end:
        raise ValueError("ZIP end record does not match the chunk end")
    with zipfile.ZipFile(source) as archive:
        members = archive.infolist()
        if not members or min(item.header_offset for item in members) != start:
            raise ValueError("ZIP does not start at the declared chunk offset")
        if not all(start <= item.header_offset < archive.start_dir < eocd for item in members):
            raise ValueError("ZIP directory is out of bounds")
        metadata = read_small_member(archive, "META-INF/com/android/metadata").decode()
        updater_script = read_small_member(archive, "META-INF/com/google/android/updater-script").decode()
        with archive.open("META-INF/com/google/android/update-binary") as updater:
            updater_header = updater.read(20)

        images = {}
        for member in members:
            if not member.filename.endswith(".img"):
                continue
            with archive.open(member) as image:
                prefix = image.read(24)
            details = {"prefix": prefix.hex()}
            if prefix.startswith(b"IM*H"):
                with archive.open(member) as image:
                    details["imh_header"], _ = parse_header(image, member.file_size)
            images[member.filename] = details
        compatibility_zip = read_small_member(archive, "compatibility.zip")
        with zipfile.ZipFile(io.BytesIO(compatibility_zip)) as compatibility:
            compatibility_members = compatibility.namelist()
        return {
            "start": f"0x{start:X}", "central_directory": f"0x{archive.start_dir:X}",
            "end_record": f"0x{eocd:X}", "end_exclusive": f"0x{end:X}",
            "comment_size": comment_size,
            "crc_all_members_match": archive.testzip() is None if check_crc else None,
            "metadata": metadata.splitlines(),
            "script_has_partition_paths": sorted(set(re.findall(r'/dev/block/[^"\s]+', updater_script))),
            "updater_binary_first_20": updater_header.hex(),
            "images": images, "compatibility_members": compatibility_members,
            "members": [
                {"name": item.filename, "local_header": f"0x{item.header_offset:X}",
                 "size": item.file_size, "compressed": item.compress_size,
                 "method": item.compress_type, "crc32": f"{item.CRC:08x}"}
                for item in members
            ],
        }


def inspect(path, check_crc):
    with path.open("rb") as source:
        header, _ = parse_header(source, path.stat().st_size)
        with mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as data:
            result = {"file": str(path), "header": header, "magic": scan_signatures(data)}
            if len(header["chunks"]) == 1:
                chunk = header["chunks"][0]
                start = chunk["file_offset"]
                end = start + chunk["size"]
                result.update({
                    "first_chunk_bytes": data[start:min(start + 16, end)].hex(),
                    "last_chunk_bytes": data[max(start, end - 16):end].hex(),
                    "tail_size": len(data) - end,
                    "tail_all_zero": all(
                        not any(data[pos:pos + SAMPLE_SIZE])
                        for pos in range(end, len(data), SAMPLE_SIZE)
                    ),
                    "entropy": sample_entropy(data, start, end),
                })
                if data[start:start + 4] == MAGICS["zip_local"]:
                    result["ota_zip"] = inspect_zip(source, data, start, end, check_crc)
            return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--zip-crc", action="store_true", help="Stream all visible ZIP entries and verify CRC")
    args = parser.parse_args()
    print(json.dumps([inspect(path, args.zip_crc) for path in args.files], indent=2))


if __name__ == "__main__":
    main()
