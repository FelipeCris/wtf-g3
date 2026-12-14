#!/usr/bin/env python3
"""Read bounded windows of classic USBPcap files and summarize observed framing."""

import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
import re
import struct

from dumlv1_parser import crc8_dji, crc16_dji


MIB = 1024 * 1024
RECORD = struct.Struct("<IIII")
USB = struct.Struct("<HQIHBHHBBI")
RESYNC = re.compile(b"\x1b\x00|\x1c\x00")
MAGIC_IMH = b"IM*H"


def utc(microseconds):
    return datetime.fromtimestamp(microseconds / 1_000_000, timezone.utc).isoformat()


@dataclass
class Packet:
    offset: int
    time: int
    size: int
    header_size: int
    info: int
    bus: int
    device: int
    endpoint: int
    transfer: int
    declared: int
    payload: bytes

    @property
    def data_direction(self):
        return bool(self.endpoint & 0x80) == bool(self.info & 1)


def packet_at(window, pos, base, snaplen, first_sec):
    if len(window) - pos < RECORD.size + USB.size:
        return None
    sec, usec, captured, original = RECORD.unpack_from(window, pos)
    usb_pos = pos + RECORD.size
    header, _, _, _, info, bus, dev, ep, transfer, length = USB.unpack_from(window, usb_pos)
    if not (first_sec <= sec <= first_sec + 86400 and usec < 1_000_000
            and USB.size <= header <= captured <= snaplen and captured <= original
            and captured == min(original, snaplen) and header + length <= original
            and info in (0, 1) and dev <= 127 and ep & 0x70 == 0
            and transfer in (0, 1, 2, 3, 0xfe, 0xff)
            and (transfer != 3 or header == 27)
            and (transfer != 2 or header == 28)):
        return None
    start = usb_pos + header
    end = min(start + length, usb_pos + captured)
    return Packet(base + pos, sec * 1_000_000 + usec, RECORD.size + captured,
                  header, info, bus, dev, ep, transfer, length, window[start:end])


def synchronize(window, base, snaplen, first_sec):
    if base == 24:
        return 0
    # A single plausible header can occur in payload. Require a chain of 12
    # records with exact boundaries and timestamps within one second.
    for mark in RESYNC.finditer(window, RECORD.size):
        start = mark.start() - RECORD.size
        pos = start
        previous = None
        for _ in range(12):
            p = packet_at(window, pos, base, snaplen, first_sec)
            if p is None or (previous is not None and abs(p.time - previous) > 1_000_000):
                break
            previous = p.time
            pos += p.size
        else:
            if pos <= len(window):
                return start
    raise ValueError(f"no USBPcap record chain at window 0x{base:x}")


def sampled_windows(path, percentages, offsets=()):
    file_size = path.stat().st_size
    with path.open("rb", buffering=0) as handle:
        header = handle.read(24)
        if len(header) != 24:
            raise ValueError("truncated PCAP header")
        typ, major, minor, _, _, snaplen, linktype = struct.unpack("<IHHIIII", header)
        if (typ, major, minor, linktype) != (0xa1b2c3d4, 2, 4, 249):
            raise ValueError("expected classic little-endian PCAP v2.4, microseconds, USBPcap 249")
        first = handle.read(4)
        if len(first) != 4:
            raise ValueError("PCAP has no records")
        first_sec = int.from_bytes(first, "little")
        specs = [("head", 24, min(file_size, 2 * MIB) - 24)]
        specs.extend((f"{pct:g}%", int(file_size * pct / 100), MIB) for pct in percentages)
        specs.extend((f"offset-0x{off:x}", off, MIB) for off in offsets if 24 <= off < file_size)
        specs.append(("tail", max(24, file_size - MIB), min(MIB, file_size - 24)))
        for label, base, length in specs:
            handle.seek(base)
            buf = handle.read(length)
            pos = synchronize(buf, base, snaplen, first_sec)
            packets = []
            while len(buf) - pos >= RECORD.size + USB.size:
                packet = packet_at(buf, pos, base, snaplen, first_sec)
                if packet is None:
                    raise ValueError(f"invalid record at 0x{base + pos:x}")
                if pos + packet.size > len(buf):
                    break
                packets.append(packet)
                pos += packet.size
            if label == "tail" and base + pos != file_size:
                raise ValueError("tail window did not land on EOF")
            yield label, base, len(buf), packets


def duml_frames(data):
    """Yield only complete frames validated by both CRCs."""
    offset = data.find(b"\x55")
    while 0 <= offset <= len(data) - 13:
        packed = int.from_bytes(data[offset + 1:offset + 3], "little")
        size = packed & 0x3ff
        end = offset + size
        if (packed >> 10 == 1 and 13 <= size and end <= len(data)
                and crc8_dji(data[offset:offset + 3]) == data[offset + 3]
                and crc16_dji(data[offset:end - 2]) == int.from_bytes(data[end - 2:end], "little")):
            yield offset, data[offset:end]
            offset = data.find(b"\x55", end)
        else:
            offset = data.find(b"\x55", offset + 1)


def framing(payload, frames):
    if (payload.startswith(b"\x21\x12\xad\xde") and len(payload) >= 24
            and int.from_bytes(payload[20:24], "little") == len(payload) - 24):
        return "DUSS"
    if frames and frames[0][0] == 0 and sum(len(frame) for _, frame in frames) == len(payload):
        return "DUML"
    if frames:
        return "DUML-inside"
    return "opaque"


def summarize(path, percentages, first_n, additional_offsets):
    print(f"\n{path} size={path.stat().st_size}")
    spent = 28
    for label, base, budget, records in sampled_windows(path, percentages, additional_offsets):
        spent += budget
        if not records:
            continue
        groups = defaultdict(Counter)
        commands = Counter()
        examples = {}
        offsets = defaultdict(Counter)
        descriptors = set()
        control = Counter()
        special = Counter()
        print(f"{label} read=0x{base:x}+{budget} start=0x{records[0].offset:x} "
              f"records={len(records)} {utc(records[0].time)}..{utc(records[-1].time)}")
        shown = 0
        for packet in records:
            data = packet.payload
            if packet.transfer == 2:
                control[packet.header_size] += 1
                if packet.info & 1 and data[:2] == b"\x12\x01" and len(data) >= 18:
                    vid, pid = struct.unpack_from("<HH", data, 8)
                    descriptors.add((packet.bus, packet.device, f"{vid:04x}:{pid:04x}"))
            if packet.transfer != 3:
                continue
            ep = f"{packet.bus}/{packet.device}/0x{packet.endpoint:02x}"
            counts = groups[ep]
            counts["records"] += 1
            if label == "head" and shown < first_n:
                print(f"  first bulk 0x{packet.offset:x} {utc(packet.time)} {ep} "
                      f"info={packet.info} header={packet.header_size} "
                      f"len={packet.declared} prefix={data[:24].hex(' ')}")
                shown += 1
            if not data or not packet.data_direction:
                continue
            counts["data"] += 1
            counts["bytes"] += len(data)
            if len(data) != packet.declared:
                counts["truncated"] += 1
            frames = list(duml_frames(data))
            kind = framing(data, frames)
            counts[kind] += 1
            offsets[ep]["len", len(data)] += 1
            if kind == "opaque":
                offsets[ep]["prefix", data[:4].hex()] += 1
            for off, frame in frames:
                offsets[ep]["DUML", off] += 1
                src, dst, cmd_set, cmd = frame[4], frame[5], frame[9], frame[10]
                route = f"{src:02x}>{dst:02x} {cmd_set:02x}/{cmd:02x}"
                commands[ep, route] += 1
                if 0x97 in (src, dst):
                    special["address 0x97"] += 1
                if b"PLB1" in frame[11:-2]:
                    counts["PLB1"] += 1
                    special["PLB1 magic inside valid DUML"] += 1
            imh_offset = data.find(MAGIC_IMH)
            if imh_offset >= 0:
                counts["IM*H"] += 1
                print(f"  IM*H {ep} record=0x{packet.offset:x} payload=0x{imh_offset:x} "
                      f"{utc(packet.time)} prefix={data[imh_offset:imh_offset + 16].hex(' ')}")
            examples.setdefault((ep, kind), (packet.offset, len(data), data[:48].hex(" ")))
        print(f"  control headers={dict(control)} descriptors={sorted(descriptors)}")
        print(f"  special DUML: {dict(special)}")
        for ep, counts in sorted(groups.items()):
            routes = [(route, n) for (key, route), n in commands.most_common() if key == ep]
            print(f"  {ep} {dict(counts)}")
            print(f"    modes={offsets[ep].most_common(12)} DUML routes={routes[:12]}")
            for (key, kind), (off, length, prefix) in examples.items():
                if key == ep:
                    print(f"    {kind} record=0x{off:x} len={length} prefix={prefix}")
    print(f"bytes read (including header and timestamp): {spent}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pcaps", nargs="+", type=Path)
    parser.add_argument("--percent", nargs="*", type=float, default=[10, 25, 50, 75, 90, 98])
    parser.add_argument("--offset", action="append", type=lambda value: int(value, 0), default=[],
                        help="additional 1 MiB window at a file byte offset, repeatable")
    parser.add_argument("--first", type=int, default=12, help="first physical Bulk records to display")
    args = parser.parse_args()
    if len(args.percent) + len(args.offset) > 24 or any(not 0 < value < 100 for value in args.percent):
        parser.error("select up to 24 additional windows with percentages in (0, 100)")
    if args.first < 0:
        parser.error("--first must be nonnegative")
    for path in args.pcaps:
        summarize(path, args.percent, args.first, args.offset)


if __name__ == "__main__":
    main()
