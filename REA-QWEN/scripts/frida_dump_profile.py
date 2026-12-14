#!/usr/bin/env python3
"""Inventory Frida dumps, inspect content samples and correlate with WriteFile logs."""

import argparse
from collections import Counter, defaultdict
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct

from usb_pcap_sample import duml_frames, utc


NAME = re.compile(r"dump_(\d+)_(\d+)_(.+)\.bin")
FOCUS = {16, 20, 24, 28, 40, 44, 56, 92, 132, 148, 164, 180, 192, 256, 304,
         344, 360, 6896, 7060, 7224, 8048, 8680, 15616, 18888}
LARGE_PAIR = {7060, 7224}
QT_PREFIX = r"\\.\pipe\qt-"
CHROME_PREFIX = r"\\.\pipe\chrome."
REPEATED_WORDS = bytes.fromhex("02000000012600000001000000010000")


def records(path):
    with path.open(encoding="utf-8") as handle:
        for line in handle:
            yield json.loads(line)


def inventory(folder):
    sizes = defaultdict(list)
    wrong_size = 0
    other = Counter()
    with os.scandir(folder) as entries:
        for entry in entries:
            match = NAME.fullmatch(entry.name)
            if not match:
                other["unrecognized name"] += 1
                continue
            seq, stamp, tag = match.groups()
            declared = tag.removeprefix("usb_write_")
            if declared == tag or not declared.isdecimal():
                other[tag.split("_", 2)[0]] += 1
                continue
            seq, stamp = int(seq), int(stamp)
            actual = entry.stat().st_size
            wrong_size += int(declared) != actual
            sizes[actual].append((stamp, seq, entry.name))
    for entries in sizes.values():
        entries.sort()
    print(f"{sum(map(len, sizes.values()))} usb_write files, "
          f"{sum(size * len(entries) for size, entries in sizes.items())} bytes, "
          f"{len(sizes)} sizes, {wrong_size} length mismatches, "
          f"{other.total()} other names ({other.most_common(8)})")
    return sizes


def samples(sizes, count):
    focus = FOCUS | {size for size, _ in Counter({k: len(v) for k, v in sizes.items()}).most_common(12)}
    for size in sorted(focus & sizes.keys()):
        group = sizes[size]
        n = len(group)
        if size in LARGE_PAIR or n <= count:
            yield size, group, group
        else:
            yield size, group, [group[i * (n - 1) // (count - 1)] for i in range(count)]


def write_matches(log, targets):
    candidates = defaultdict(list)
    usb = []
    pipe_opens = Counter()
    writes = Counter()
    # The hook timestamps the WriteFile event before copying and base64-encoding
    # the dump. Preserve ambiguous matches and report the nearest prior time.
    keys = {(stamp - delta, size) for stamp, size in targets for delta in range(6)}
    for event in records(log):
        data = event["data"]
        if data.get("fn") == "CreateFileW_result" and data["name"].lower().startswith(QT_PREFIX):
            pipe_opens[data["name"]] += 1
        if data.get("fn") != "WriteFile":
            continue
        stamp, size, device = event["ts"], data["len"], data["device"]
        folded = device.lower()
        if folded.startswith(QT_PREFIX):
            kind = "Qt pipe"
        elif folded.startswith(CHROME_PREFIX):
            kind = "Chrome pipe"
        elif folded.startswith(r"\\.\libusb0"):
            kind = "libusb0"
            usb.append((stamp, size, event["pid"], device))
        else:
            kind = "other"
        writes[kind] += 1
        if (stamp, size) in keys:
            candidates[stamp, size].append((kind, event["pid"], device))
    print(f"Qt pipe opens={pipe_opens.total()} distinct={len(pipe_opens)}, sample={pipe_opens.most_common(2)}")
    print(f"WriteFile categories={dict(writes)}")
    for stamp, length, pid, device in sorted(usb):
        print(f"libusb0 {utc(stamp * 1000)} len={length} pid={pid} path={device}")
    return candidates


def match_label(candidates, stamp, size):
    _, label, events = nearest_write(candidates, stamp, size)
    return label + (" multiple" if len(events) > 1 else "")


def nearest_write(candidates, stamp, size):
    for delta in range(6):
        events = candidates.get((stamp - delta, size), ())
        if events:
            labels = "/".join(sorted({event[0] for event in events}))
            return delta, f"{labels} +{delta}ms", events
    return None, "unmatched", ()


def content(folder, size, chosen, candidates, by_name):
    counts = Counter()
    match_counts = Counter()
    prefixes = Counter()
    common_bytes = set(range(size))
    reference = None
    entropies = []
    for stamp, seq, name in chosen:
        data = (folder / name).read_bytes()
        metadata = by_name.get(name)
        if metadata is not None and hashlib.sha256(data).hexdigest() == metadata["sha256"]:
            counts["SHA-256 OK"] += 1
        match_counts[match_label(candidates, stamp, size)] += 1
        prefixes[data[4:12].hex(" ")] += 1
        if size >= 16 and int.from_bytes(data[:4], "little") == size - 16:
            counts["u32 length minus 16"] += 1
        if data.startswith(b"\x55"):
            counts["starts 55"] += 1
        if any(duml_frames(data)):
            counts["DUML valid"] += 1
        for mark in (b"IM*H", b"PLB1"):
            if mark in data:
                counts[mark.decode("ascii")] += 1
        if size in LARGE_PAIR:
            if reference is None:
                reference = data
            common_bytes = {off for off in common_bytes if data[off] == reference[off]}
            entropies.append(-sum((v / size) * math.log2(v / size) for v in Counter(data).values()))
    print(f"  content={dict(counts)} offset_04={prefixes.most_common(4)} matches={dict(match_counts)}")
    if entropies:
        print(f"  entropy={min(entropies):.3f}..{max(entropies):.3f}, constant bytes "
              f"across size group={len(common_bytes)}/{size}")
    examples = [chosen[0], chosen[len(chosen) // 2], chosen[-1]] if size in LARGE_PAIR else [chosen[0]]
    for stamp, seq, name in dict.fromkeys(examples):
        data = (folder / name).read_bytes()
        delta, _, hits = nearest_write(candidates, stamp, size)
        print(f"  e.g. {name} {utc(stamp * 1000)} prefix={data[:72].hex(' ', 4)} "
              f"write delta={delta}ms candidates={hits[:4]}")
        if size in LARGE_PAIR:
            print(f"    floats 0x14={struct.unpack_from('<f', data, 0x14)[0]:g} "
                  f"0x20..0x38={struct.unpack_from('<7f', data, 0x20)}")
            marks = [f"0x{off:x}" for off in range(0, size, 4) if data.startswith(REPEATED_WORDS, off)]
            print(f"    repeated 16-byte pattern: count={len(marks)} first offsets={marks[:8]}")


def timeline(root, sizes, seconds):
    timestamps = defaultdict(Counter)
    for size, group in sizes.items():
        for stamp, _, _ in group:
            bucket = stamp // (seconds * 1000) * seconds * 1_000_000
            counts = timestamps[bucket]
            counts["dumps"] += 1
            counts["bytes"] += size
            if size in LARGE_PAIR:
                counts[str(size)] += 1
    net = [e for e in records(root / "frida/logs/net.jsonl")
           if e["data"].get("fn") == "connect" and e["data"].get("port") == 19870]
    if net:
        print(f"connect port 19870={len(net)} pids={Counter(e['pid'] for e in net)} "
              f"{utc(min(e['ts'] for e in net) * 1000)}..{utc(max(e['ts'] for e in net) * 1000)}")
    for bucket, counts in sorted(timestamps.items()):
        print(f"bucket {utc(bucket)} {dict(counts)}")
    cdn = []
    for entry in records(root / "mitm-bodies/flows.jsonl"):
        if entry.get("kind") != "response" or not entry.get("host", "").endswith("djicdn.com"):
            continue
        short_name = entry["path"].partition("?")[0].rsplit("/", 1)[-1]
        if short_name.endswith((".cfg.sig", ".fw.sig")):
            cdn.append((datetime.fromisoformat(entry["ts"]), short_name, entry["body_bytes"]))
    for time, name, size in sorted(cdn):
        print(f"CDN {time.isoformat()} {size} {name}")


def analyze(root, count, seconds, full_histogram):
    print(f"\n{root}")
    folder = root / "frida/dumps"
    sizes = inventory(folder)
    hist = Counter({size: len(group) for size, group in sizes.items()})
    print(f"histogram (size, count): {sorted(hist.items()) if full_histogram else hist.most_common(30)}")
    selected = list(samples(sizes, count))
    targets = {(stamp, size) for size, _, chosen in selected for stamp, _, _ in chosen}
    names = {name for _, _, chosen in selected for _, _, name in chosen}
    log = root / "frida/logs"
    by_name = {}
    for entry in records(log / "dumps.jsonl"):
        name = entry["file"].replace("\\", "/").rsplit("/", 1)[-1]
        if name in names:
            by_name[name] = entry
    candidates = write_matches(log / "kernel32_usb.jsonl", targets)
    for size, group, chosen in selected:
        first, last = group[0], group[-1]
        print(f"size={size} n={len(group)} samples={len(chosen)} first={first[2]} last={last[2]}")
        content(folder, size, chosen, candidates, by_name)
    if LARGE_PAIR <= sizes.keys():
        short, long = ((folder / sizes[size][-1][2]).read_bytes() for size in sorted(LARGE_PAIR))
        displacement = len(long) - len(short)
        equal = sum(a == b for a, b in zip(short, long[displacement:]))
        print(f"latest 7060/7224 comparison with shift {displacement}: {equal}/{len(short)} equal bytes")
    timeline(root, sizes, seconds)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--samples", type=int, default=9)
    parser.add_argument("--bucket", type=int, default=30)
    parser.add_argument("--full-histogram", action="store_true")
    args = parser.parse_args()
    if args.samples < 2 or args.bucket <= 0:
        parser.error("at least two samples and a positive bucket are required")
    for root in args.captures:
        analyze(root, args.samples, args.bucket, args.full_histogram)


if __name__ == "__main__":
    main()
