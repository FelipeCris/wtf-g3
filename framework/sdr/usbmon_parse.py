#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
usbmon_parse.py -- PC-side parser/reassembler for the "USB tcpdump" capture tool.

Reads a USB capture taken on the goggles and reconstructs the payload of the
BULK transfers of a given endpoint/direction, reassembling the chunks (fastboot
downloads the modem image in blocks) into a single local file.

Two input formats are supported, both producing the same internal record model:

  1. usbmon TEXT stream  -- what `cat /sys/kernel/debug/usb/usbmon/<N>u` emits.
     Needs no on-device binary. IMPORTANT: the kernel text interface truncates the
     captured data to DATA_MAX = 32 bytes per URB (drivers/usb/mon/mon_text.c), so
     it is perfect for *seeing* URBs/directions/lengths/drops/endpoints (the SDR
     debugging use case) but CANNOT reconstruct a full firmware image by itself.
     The reassembler reports truncation so this is never silent.

  2. UBC1 binary capture -- what `usbmon_cap` (framework/sdr/usbmon_cap.c) writes,
     using the kernel binary interface (/dev/usbmonN, MON_IOCX_GETX). This carries
     the FULL payload bytes and is the format used for firmware reassembly.

Nothing here ever touches hardware. It only reads a capture file produced on the
device by Felipe. Captured firmware/payloads stay local (framework/sdr/build/usbcap/,
git-ignored) and are never committed.

-----------------------------------------------------------------------------
usbmon TEXT line format (fields are whitespace-separated), e.g. a bulk-OUT URB:

    ffff8800aa 438436037 S Bo:2:004:001 -115 1024 = 00112233 44556677 ...
    |          |         | |            |    |    | |
    (1)URB tag |         | (4)address   |    |    | (9)data words (hex, <=32 B)
            (2)timestamp | Bo:bus:dev:ep|    |    (8)data tag: '=' present,
                      (3)event S/C/E    |    |                 '<'/'>'/'-' none
                                 (5)status  (6)data length (decimal)

  (3) event:   S = submit, C = callback/complete, E = submit error
  (4) address: <type><dir>:<bus>:<dev>:<ep>
                 type: C=control Z=isoc I=interrupt B=bulk
                 dir : i = IN (device->host),  o = OUT (host->device)
  (5) for control submit this is instead `s` + 5 setup fields (bmRequestType
      bRequest wValue wIndex wLength); for bulk/intr it is the integer status.
  (6) data length: requested on S, actual on C (decimal).
  (8) data tag:  '=' data words follow (hex);  '<' not captured;
                 '>' no data on this event;    '-' error / none.

  OUT payload bytes travel on the SUBMIT (S) line; IN payload bytes travel on the
  COMPLETION (C) line. The reassembler uses whichever event actually carries data.
-----------------------------------------------------------------------------
"""

import argparse
import hashlib
import struct
import sys

# Kernel text interface per-URB data cap (drivers/usb/mon/mon_text.c DATA_MAX).
TEXT_DATA_MAX = 32

_XFER_LETTER = {0: "Z", 1: "I", 2: "C", 3: "B"}  # UBC1 xfer_type code -> letter
_DATA_TAGS = {"=", "<", ">", "-"}


class UsbmonRecord:
    """One USB event (submit or completion of one URB)."""

    __slots__ = ("tag", "ts_us", "event", "xfer", "direction",
                 "bus", "dev", "ep", "status", "length", "data")

    def __init__(self, tag="", ts_us=0, event="", xfer="", direction="",
                 bus=0, dev=0, ep=0, status=None, length=0, data=b""):
        self.tag = tag
        self.ts_us = ts_us
        self.event = event          # 'S' | 'C' | 'E'
        self.xfer = xfer            # 'C' | 'Z' | 'I' | 'B'
        self.direction = direction  # 'i' (IN) | 'o' (OUT)
        self.bus = bus
        self.dev = dev
        self.ep = ep                # endpoint number, no direction bit
        self.status = status
        self.length = length        # reported transfer length
        self.data = data            # bytes actually captured (may be < length)

    @property
    def truncated(self):
        """True when fewer bytes were captured than the URB reported."""
        return len(self.data) < self.length

    def __repr__(self):
        return ("UsbmonRecord(%s %s %s%s:%d:%d:%d status=%s len=%d cap=%d%s)" % (
            self.tag, self.event, self.xfer, self.direction, self.bus, self.dev,
            self.ep, self.status, self.length, len(self.data),
            " TRUNC" if self.truncated else ""))


# --------------------------------------------------------------------------- #
# usbmon TEXT parser
# --------------------------------------------------------------------------- #

def parse_text_line(line):
    """Parse one usbmon text line. Returns UsbmonRecord or None (blank/garbage)."""
    s = line.strip()
    if not s:
        return None
    tok = s.split()
    if len(tok) < 4:
        return None
    tag = tok[0]
    try:
        ts_us = int(tok[1])
    except ValueError:
        return None
    event = tok[2]
    if event not in ("S", "C", "E"):
        return None
    addr = tok[3]
    # address: <type><dir>:<bus>:<dev>:<ep>   (e.g. "Bo:2:004:001")
    parts = addr.split(":")
    if len(parts) != 4 or len(parts[0]) != 2:
        return None
    xfer = parts[0][0]
    direction = parts[0][1]
    if xfer not in ("C", "Z", "I", "B") or direction not in ("i", "o"):
        return None
    try:
        bus, dev, ep = int(parts[1]), int(parts[2]), int(parts[3])
    except ValueError:
        return None

    rec = UsbmonRecord(tag=tag, ts_us=ts_us, event=event, xfer=xfer,
                       direction=direction, bus=bus, dev=dev, ep=ep)

    # Locate the data tag; everything after it is hex data words.
    tag_idx = None
    for i in range(4, len(tok)):
        if tok[i] in _DATA_TAGS:
            tag_idx = i
            break

    # status / setup and length live between the address and the data tag.
    # control submit uses `s <5 setup fields>` instead of a status integer.
    body_end = tag_idx if tag_idx is not None else len(tok)
    body = tok[4:body_end]
    if body and body[0] == "s":
        # control setup packet: 's' + 5 fields, then length is the next token.
        rec.status = None
        length_tok = body[6] if len(body) >= 7 else None
    else:
        if body:
            try:
                rec.status = int(body[0])
            except ValueError:
                rec.status = None
        # data length is the last integer token before the tag.
        length_tok = body[-1] if len(body) >= 2 else (body[0] if body else None)
        if len(body) >= 2:
            length_tok = body[-1]
    if length_tok is not None:
        try:
            rec.length = int(length_tok)
        except ValueError:
            rec.length = 0

    # data bytes
    if tag_idx is not None and tok[tag_idx] == "=":
        hexstr = "".join(tok[tag_idx + 1:])
        if len(hexstr) % 2 == 1:
            hexstr = hexstr[:-1]  # drop stray nibble defensively
        try:
            rec.data = bytes.fromhex(hexstr)
        except ValueError:
            rec.data = b""
    return rec


def parse_text(fileobj):
    """Yield UsbmonRecord for each parseable line of a usbmon text stream."""
    for line in fileobj:
        rec = parse_text_line(line)
        if rec is not None:
            yield rec


# --------------------------------------------------------------------------- #
# UBC1 binary parser  (format written by usbmon_cap.c)
# --------------------------------------------------------------------------- #
#
# File header (8 bytes):   magic 'UBC1' (4) | u16 version | u16 flags
# Per record (little-endian, 34-byte header + len_cap data bytes):
#   u64 id | u64 ts_us | u8 event | u8 xfer | u8 epnum(raw,bit7=IN) |
#   u8 devnum | u16 busnum | s32 status | u32 length | u32 len_cap | data[len_cap]
UBC1_MAGIC = b"UBC1"
_UBC1_REC = struct.Struct("<QQBBBBHiII")  # 34 bytes


def parse_ubc1(fileobj):
    """Yield UsbmonRecord for each record in a UBC1 binary capture."""
    head = fileobj.read(8)
    if len(head) < 8 or head[:4] != UBC1_MAGIC:
        raise ValueError("not a UBC1 capture (bad magic)")
    while True:
        hdr = fileobj.read(_UBC1_REC.size)
        if not hdr:
            return
        if len(hdr) < _UBC1_REC.size:
            raise ValueError("truncated UBC1 record header")
        (rid, ts_us, event, xfer, epraw, dev, bus,
         status, length, len_cap) = _UBC1_REC.unpack(hdr)
        data = fileobj.read(len_cap) if len_cap else b""
        if len(data) < len_cap:
            raise ValueError("truncated UBC1 record payload")
        rec = UsbmonRecord(
            tag=("%016x" % rid),
            ts_us=ts_us,
            event=chr(event) if event in (0x53, 0x43, 0x45) else "?",
            xfer=_XFER_LETTER.get(xfer, "?"),
            direction=("i" if (epraw & 0x80) else "o"),
            bus=bus, dev=dev, ep=(epraw & 0x7f),
            status=status, length=length, data=data)
        yield rec


def load_records(path):
    """Auto-detect UBC1 vs text by magic and return a list of records."""
    with open(path, "rb") as fb:
        magic = fb.read(4)
    if magic == UBC1_MAGIC:
        with open(path, "rb") as fb:
            return list(parse_ubc1(fb))
    with open(path, "r", errors="replace") as ft:
        return list(parse_text(ft))


# --------------------------------------------------------------------------- #
# Reassembler
# --------------------------------------------------------------------------- #

def reassemble(records, ep, direction="o", min_len=0, max_records=None):
    """
    Concatenate, in timestamp order, the data of the bulk transfers matching
    (ep, direction). `direction` is 'o' (OUT, e.g. fastboot download) or 'i' (IN).

    Returns (payload_bytes, report_dict). The report flags any truncation so a
    text-interface capture never silently yields a short image.
    """
    sel = [r for r in records
           if r.ep == ep and r.direction == direction
           and r.xfer in ("B", "?")  # bulk (UBC1 may emit '?' only on bad data)
           and len(r.data) > 0
           and r.length >= min_len]
    sel.sort(key=lambda r: (r.ts_us, r.tag))
    if max_records is not None:
        sel = sel[:max_records]

    chunks = []
    lengths = []
    truncated = 0
    reported_total = 0
    for r in sel:
        chunks.append(r.data)
        lengths.append(r.length)
        reported_total += r.length
        if r.truncated:
            truncated += 1
    payload = b"".join(chunks)
    report = {
        "endpoint": ep,
        "direction": direction,
        "min_len": min_len,
        "urbs": len(sel),
        "captured_bytes": len(payload),
        "reported_bytes": reported_total,
        "truncated_urbs": truncated,
        "complete": (truncated == 0),
        "urb_lengths": lengths[:64],
        "sha256": hashlib.sha256(payload).hexdigest() if payload else "",
    }
    return payload, report


def summarize(records):
    """Group records by (xfer,dir,ep); return per-endpoint byte/URB counts."""
    groups = {}
    for r in records:
        key = (r.xfer, r.direction, r.bus, r.dev, r.ep)
        g = groups.setdefault(key, {"urbs": 0, "cap": 0, "rep": 0, "trunc": 0})
        g["urbs"] += 1
        g["cap"] += len(r.data)
        g["rep"] += r.length
        if r.truncated:
            g["trunc"] += 1
    return groups


# --------------------------------------------------------------------------- #
# CLI
# --------------------------------------------------------------------------- #

def _cmd_summary(args):
    recs = load_records(args.capture)
    groups = summarize(recs)
    print("# %d records in %s" % (len(recs), args.capture))
    print("# %-6s %-3s %-5s %-5s %-4s %8s %12s %12s %8s"
          % ("xfer", "dir", "bus", "dev", "ep", "urbs", "cap_bytes",
             "rep_bytes", "trunc"))
    for (xfer, d, bus, dev, ep), g in sorted(groups.items()):
        print("  %-6s %-3s %-5d %-5d 0x%02x %8d %12d %12d %8d"
              % (xfer, d, bus, dev, ep, g["urbs"], g["cap"], g["rep"],
                 g["trunc"]))
    return 0


def _cmd_reassemble(args):
    recs = load_records(args.capture)
    payload, report = reassemble(recs, ep=args.ep, direction=args.dir,
                                 min_len=args.min_len,
                                 max_records=args.max_records)
    for k in ("endpoint", "direction", "urbs", "captured_bytes",
              "reported_bytes", "truncated_urbs", "complete", "sha256"):
        print("%-16s %s" % (k, report[k]))
    print("urb_lengths      %s%s" % (
        report["urb_lengths"],
        " ..." if report["urbs"] > len(report["urb_lengths"]) else ""))
    if not payload:
        print("WARNING: no matching bulk data for ep=0x%02x dir=%s "
              "(check endpoint/direction/min-len)" % (args.ep, args.dir),
              file=sys.stderr)
    if report["truncated_urbs"]:
        print("WARNING: %d URB(s) were truncated -- this capture is a TEXT "
              "capture (32 B/URB cap). Reassembled payload is INCOMPLETE. Use a "
              "UBC1 binary capture (usbmon_cap) or frida for full payloads."
              % report["truncated_urbs"], file=sys.stderr)
    if args.out and payload:
        with open(args.out, "wb") as fb:
            fb.write(payload)
        print("wrote %d bytes -> %s" % (len(payload), args.out))
    return 0


def _cmd_selftest(_args):
    import io
    rc = 0

    def check(name, cond):
        nonlocal rc
        print("  %s %s" % ("PASS" if cond else "FAIL", name))
        if not cond:
            rc = 1

    # ---- text line parsing ----
    out = parse_text_line(
        "ffff8800aa 438436037 S Bo:2:004:001 -115 8 = 00112233 44556677")
    check("text: OUT submit parsed", out is not None)
    check("text: xfer/dir/ep", out.xfer == "B" and out.direction == "o"
          and out.ep == 1 and out.bus == 2 and out.dev == 4)
    check("text: status", out.status == -115)
    check("text: data bytes", out.data == bytes.fromhex("0011223344556677"))
    check("text: length 8", out.length == 8)

    ctrl = parse_text_line(
        "f00 100 S Co:1:001:000 s 21 09 0200 0000 0007 7 = 01020304 05060700")
    check("control setup: parsed", ctrl is not None and ctrl.xfer == "C")
    check("control setup: length 7", ctrl.length == 7)
    check("control setup: data present", len(ctrl.data) == 8)

    inc = parse_text_line("abc 200 C Bi:2:004:002 0 4 = deadbeef")
    check("text: IN completion", inc is not None and inc.direction == "i"
          and inc.ep == 2 and inc.data == bytes.fromhex("deadbeef"))

    nod = parse_text_line("abc 201 S Bi:2:004:002 -115 512 <")
    check("text: no-data tag '<'", nod is not None and nod.data == b""
          and nod.length == 512 and nod.truncated)

    check("text: blank -> None", parse_text_line("   ") is None)
    check("text: garbage -> None", parse_text_line("not a usbmon line") is None)

    # ---- reassembly from a synthetic TEXT stream (fastboot-style) ----
    # Each URB <= 32 B so TEXT carries full bytes; models download in blocks.
    img = bytes((i * 7 + 3) & 0xff for i in range(96))
    lines = []
    ts = 1000
    # a tiny ASCII command frame first ("download:00000060"), must be skippable
    cmd = b"download:00000060"
    lines.append("c0 %d S Bo:3:005:001 -115 %d = %s"
                 % (ts, len(cmd), cmd.hex()))
    ts += 10
    # image in 32-byte blocks
    for off in range(0, len(img), 32):
        blk = img[off:off + 32]
        lines.append("u%d %d S Bo:3:005:001 -115 %d = %s"
                     % (off, ts, len(blk), blk.hex()))
        lines.append("u%d %d C Bo:3:005:001 0 %d >" % (off, ts + 1, len(blk)))
        ts += 10
    stream = io.StringIO("\n".join(lines) + "\n")
    recs = list(parse_text(stream))
    payload, report = reassemble(recs, ep=1, direction="o", min_len=18)
    check("reassemble: skipped the 17 B command frame (min_len)",
          report["urbs"] == 3)
    check("reassemble: exact image bytes", payload == img)
    check("reassemble: reported complete", report["complete"] is True)
    check("reassemble: sha matches", report["sha256"]
          == hashlib.sha256(img).hexdigest())

    # IN-direction records must not match an OUT request.
    p2, r2 = reassemble(recs, ep=1, direction="i")
    check("reassemble: wrong direction -> empty", p2 == b"" and r2["urbs"] == 0)

    # ---- UBC1 round-trip ----
    buf = io.BytesIO()
    buf.write(UBC1_MAGIC + struct.pack("<HH", 1, 0))
    blocks = [img[i:i + 64] for i in range(0, len(img), 64)]
    for n, blk in enumerate(blocks):
        buf.write(_UBC1_REC.pack(0x1000 + n, 2000 + n, 0x53, 3, 0x01, 5, 3,
                                 -115, len(blk), len(blk)))
        buf.write(blk)
    buf.seek(0)
    urecs = list(parse_ubc1(buf))
    check("ubc1: record count", len(urecs) == len(blocks))
    up, ur = reassemble(urecs, ep=1, direction="o")
    check("ubc1: reassembled image", up == img and ur["complete"])

    # ---- UBC1 truncation detection (len_cap < length) ----
    buf2 = io.BytesIO()
    buf2.write(UBC1_MAGIC + struct.pack("<HH", 1, 0))
    blk = img[:16]
    buf2.write(_UBC1_REC.pack(0x1, 3000, 0x53, 3, 0x01, 5, 3, -115, 1024, 16))
    buf2.write(blk)
    buf2.seek(0)
    trec = list(parse_ubc1(buf2))
    _, tr = reassemble(trec, ep=1, direction="o")
    check("ubc1: truncation flagged", tr["truncated_urbs"] == 1
          and tr["complete"] is False)

    # ---- bad UBC1 magic ----
    try:
        list(parse_ubc1(io.BytesIO(b"XXXX....")))
        check("ubc1: bad magic raises", False)
    except ValueError:
        check("ubc1: bad magic raises", True)

    print("usbmon_parse selftest:", "ALL GREEN" if rc == 0 else "FAILURES")
    return rc


def build_argparser():
    p = argparse.ArgumentParser(
        description="Parse/reassemble goggles USB captures (usbmon text or UBC1).")
    sub = p.add_subparsers(dest="cmd")

    ps = sub.add_parser("summary", help="list endpoints and byte counts")
    ps.add_argument("capture")
    ps.set_defaults(func=_cmd_summary)

    pr = sub.add_parser("reassemble",
                        help="reconstruct BULK payload of one endpoint")
    pr.add_argument("capture")
    pr.add_argument("--ep", type=lambda x: int(x, 0), required=True,
                    help="endpoint number (e.g. 1 or 0x01; no direction bit)")
    pr.add_argument("--dir", choices=("o", "i"), default="o",
                    help="o=OUT (host->device, fastboot download), i=IN")
    pr.add_argument("--min-len", type=int, default=0,
                    help="ignore URBs whose reported length < this "
                         "(drops tiny fastboot command frames)")
    pr.add_argument("--max-records", type=int, default=None)
    pr.add_argument("--out", help="write reassembled payload here (LOCAL ONLY)")
    pr.set_defaults(func=_cmd_reassemble)

    pt = sub.add_parser("selftest", help="run host self-tests (no device)")
    pt.set_defaults(func=_cmd_selftest)
    return p


def main(argv=None):
    args = build_argparser().parse_args(argv)
    if not getattr(args, "func", None):
        build_argparser().print_help()
        return 2
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
