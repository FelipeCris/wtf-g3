#!/usr/bin/env python3
"""Compare indexed DUML file blocks from sampled USBPcap windows to saved CDN bodies."""

import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path

from usb_pcap_sample import duml_frames, sampled_windows, utc


PERCENTAGES = [10, 16, 25, 45, 50, 60, 70, 75, 79.3, 80, 90, 98, 99, 99.5]
OUT_FILE = b"\x2a\xbc"
IN_FILE = b"\x5d\x0a"
READ_DUMP_SIZE = 15616


def cdn_objects(root):
    objects = {}
    with (root / "mitm-bodies/flows.jsonl").open(encoding="utf-8") as handle:
        for line in handle:
            entry = json.loads(line)
            if entry.get("kind") != "response" or not entry.get("host", "").endswith("djicdn.com"):
                continue
            filename = entry["path"].partition("?")[0].rsplit("/", 1)[-1]
            if filename.endswith((".cfg.sig", ".fw.sig")):
                objects.setdefault(entry["body_sha256"], (filename, entry))
    return objects.values()


def frames_by_endpoint(records):
    groups = defaultdict(list)
    for packet in records:
        if packet.transfer == 3 and packet.data_direction and packet.payload:
            key = packet.bus, packet.device, packet.endpoint
            if packet.endpoint in (0x04, 0x85):
                groups[key].append(packet)
    for key, packets in sorted(groups.items()):
        if key[2] == 0x85:
            for packet in packets:
                for off, frame in duml_frames(packet.payload):
                    yield key, packet, off, frame
            continue
        # The OUT endpoint splits DUML frames across 2048-byte USB records.
        # Concatenate only within the same endpoint, device and sample window.
        run = bytearray()
        starts = []
        owners = []
        for packet in packets:
            if len(packet.payload) != packet.declared:
                raise ValueError(f"OUT capture truncated at 0x{packet.offset:x}")
            starts.append(len(run))
            owners.append(packet)
            run.extend(packet.payload)
        for off, frame in duml_frames(bytes(run)):
            owner = bisect_right(starts, off) - 1
            yield key, owners[owner], off - starts[owner], frame


def read_dump_index(folder):
    indexed = defaultdict(list)
    for dump in sorted(folder.glob(f"dump_*_usb_write_{READ_DUMP_SIZE}.bin")):
        with dump.open("rb") as handle:
            indexed[handle.read(32)].append(dump)
    return indexed


def compare_read_dumps(rows, indexed, label, matched):
    # 15,616 bytes = 16 consecutive full 976-byte IN data blocks.
    for start in range(len(rows) - 15):
        key, index, data, loc = rows[start]
        for dump in indexed.get(data[:32], ()):
            span = rows[start:start + 16]
            if not all(block_key == key and i == index + delta and len(block) == 976
                       for delta, (block_key, i, block, _) in enumerate(span)):
                continue
            if dump.read_bytes() == b"".join(block for _, _, block, _ in span) and dump not in matched:
                if not matched:
                    print(f"  {label} first full Frida/USB IN match {dump.name} index={index} ({loc})")
                matched.add(dump)


def compare(root, percentages, offsets):
    print(f"\n{root}")
    indexed = read_dump_index(root / "frida/dumps")
    matched = set()
    with ExitStack() as scope:
        bodies = []
        for filename, entry in cdn_objects(root):
            body = scope.enter_context((root / "mitm-bodies" / entry["body_file"]).open("rb"))
            etag = next((v for k, v in entry["headers"].items() if k.lower() == "etag"), "")
            bodies.append((filename, entry["body_bytes"], body, etag.strip('"').lower()))
        match_hash = {etag: name for name, _, _, etag in bodies if etag}
        budget = 28
        for label, _, length, packets in sampled_windows(root / "usb-bus.pcap", percentages, offsets):
            budget += length
            matches = defaultdict(list)
            missed = Counter()
            sizes = Counter()
            routes = Counter()
            status_examples = set()
            read_blocks = []
            active = {}
            last_body = None
            for key, packet, off, frame in frames_by_endpoint(packets):
                cmd = frame[9:11]
                payload = frame[11:-2]
                route = frame[4:6].hex()
                loc = f"dev={key[1]} ep=0x{key[2]:02x} rec=0x{packet.offset:x} urbbuf=0x{off:x} {utc(packet.time)}"
                if (cmd in (b"\x00\x42", b"\x00\x85") or
                        (cmd == b"\x00\x2a" and payload == b"\0" and route == "bc2a")):
                    status = key, route, cmd, len(payload)
                    if status not in status_examples:
                        status_examples.add(status)
                        print(f"  {label} status example {loc} route={route} "
                              f"cmd={cmd.hex()} payload={payload[:12].hex()}")
                if frame[9:11] != b"\x00\x2a" or len(frame) < 14:
                    continue
                routes[key[2], route, payload[0]] += 1
                if (indexed and key[2] == 0x85 and frame[4:6] == IN_FILE
                        and payload[0] == 4 and len(payload) >= 5):
                    read_blocks.append((key, int.from_bytes(payload[1:5], "little"), payload[5:], loc))
                if key[2] != 4 or frame[4:6] != OUT_FILE:
                    continue
                if payload[0] == 1 and len(payload) >= 6 and 6 + payload[5] <= len(payload):
                    size = int.from_bytes(payload[1:5], "little")
                    name = payload[6:6 + payload[5]].rstrip(b"\0").decode("ascii", errors="replace")
                    active[key] = (name, size, {})
                    print(f"  {label} announcement {loc} size={size} name={name}")
                elif payload[0] == 3 and len(payload) == 17:
                    digest = payload[1:].hex()
                    print(f"  {label} digest field {loc} md5={digest} CDN={match_hash.get(digest, '-')}")
                    name, size, blocks = active.pop(key, ("", 0, {}))
                    if blocks and sorted(blocks) == list(range(len(blocks))):
                        body = b"".join(block for _, block in sorted(blocks.items()))
                        if len(body) == size:
                            computed = hashlib.md5(body).hexdigest()
                            print(f"    complete small body {name} size={len(body)} md5={computed} "
                                  f"digest_equal={computed == digest}")
                elif payload[0] == 4 and len(payload) > 5:
                    index = int.from_bytes(payload[1:5], "little")
                    block = payload[5:]
                    position = index * 980
                    sizes[len(block)] += 1
                    if key in active and active[key][1] <= 262144:
                        active[key][2][index] = block
                    if index == 0 and block.startswith(b"IM*H"):
                        print(f"  {label} IM*H {loc} module={block[0x40:0x44]!r} "
                              f"bytes={int.from_bytes(block[8:12], 'little')}")
                    candidates = [last_body] if last_body else []
                    candidates.extend(body for body in bodies if body != last_body)
                    for candidate in candidates:
                        filename, size, file, _ = candidate
                        if position + len(block) > size:
                            continue
                        file.seek(position)
                        if file.read(len(block)) == block:
                            matches[filename].append((index, len(block), loc))
                            last_body = candidate
                            break
                    else:
                        missed[active[key][0] if key in active else "(outside announcement)"] += 1
            compare_read_dumps(read_blocks, indexed, label, matched)
            print(f"{label} routes={dict(routes)} OUT data sizes={dict(sizes)} unmatched={dict(missed)}")
            for name, blocks in sorted(matches.items()):
                first_i, first_n, first_loc = blocks[0]
                last_i, last_n, last_loc = blocks[-1]
                print(f"  match {name} blocks={len(blocks)} bytes={sum(n for _, n, _ in blocks)} "
                      f"first={first_i}/0x{first_i * 980:x}+{first_n} ({first_loc}) "
                      f"last={last_i}/0x{last_i * 980:x}+{last_n} ({last_loc})")
        print(f"PCAP bytes read (including header and timestamp): {budget}")
        if indexed:
            print(f"distinct full Frida/USB IN matches of {READ_DUMP_SIZE} bytes: {len(matched)}")
        # Direct check of the WriteFile dump which contains the small GFSK module.
        for dump in (root / "frida/dumps").glob("dump_*_usb_write_68288.bin"):
            data = dump.read_bytes()
            for name, size, body, _ in bodies:
                if len(data) == size:
                    body.seek(0)
                    if body.read(size) == data:
                        print(f"full Frida/CDN match {dump.name} {name} "
                              f"bytes={size} sha256={hashlib.sha256(data).hexdigest()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--percent", nargs="*", type=float, default=PERCENTAGES)
    parser.add_argument("--offset", action="append", type=lambda value: int(value, 0), default=None)
    args = parser.parse_args()
    offsets = [0x200000] if args.offset is None else args.offset
    if len(args.percent) + len(offsets) > 24 or any(not 0 < value < 100 for value in args.percent):
        parser.error("select up to 24 interior windows with percentages in (0, 100)")
    for root in args.captures:
        compare(root, args.percent, offsets)


if __name__ == "__main__":
    main()
