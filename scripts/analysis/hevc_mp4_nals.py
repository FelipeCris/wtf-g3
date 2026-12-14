"""Walk HEVC samples of a (non-fragmented-index) MP4 and summarise NAL units.

Usage: python -I hevc_mp4_nals.py FILE [--sei]
Reads moov/stbl (stsz, stco, stsc) with stdlib only; prints NAL type histogram,
in-band parameter sets, per-sample SEI user_data_unregistered payloads (--sei).
"""
import struct
import sys
from collections import Counter


def boxes(d, start, end):
    p = start
    while p + 8 <= end:
        s, t = struct.unpack(">I4s", d[p:p + 8])
        h = 8
        if s == 1:
            s = struct.unpack(">Q", d[p + 8:p + 16])[0]
            h = 16
        elif s == 0:
            s = end - p
        yield t, p + h, p + s
        p += s


def find(d, path, start=0, end=None):
    end = len(d) if end is None else end
    for t, b, e in boxes(d, start, end):
        if t == path[0]:
            if len(path) == 1:
                return b, e
            return find(d, path[1:], b, e)
    return None


def unescape(b):
    out = bytearray()
    z = 0
    for x in b:
        if z >= 2 and x == 3:
            z = 0
            continue
        out.append(x)
        z = z + 1 if x == 0 else 0
    return bytes(out)


def main():
    path = sys.argv[1]
    show_sei = "--sei" in sys.argv
    d = open(path, "rb").read()
    stbl = find(d, [b"moov", b"trak", b"mdia", b"minf", b"stbl"])
    tbl = {t: (b, e) for t, b, e in boxes(d, *stbl)}
    b, _ = tbl[b"stsz"]
    _, fixed, n = struct.unpack(">III", d[b:b + 12])
    sizes = list(struct.unpack(f">{n}I", d[b + 12:b + 12 + 4 * n])) if fixed == 0 else [fixed] * n
    b, _ = tbl[b"stco"]
    nc = struct.unpack(">I", d[b + 4:b + 8])[0]
    chunks = struct.unpack(f">{nc}I", d[b + 8:b + 8 + 4 * nc])
    b, _ = tbl[b"stsc"]
    ne = struct.unpack(">I", d[b + 4:b + 8])[0]
    ents = [struct.unpack(">III", d[b + 8 + 12 * i:b + 20 + 12 * i]) for i in range(ne)]
    offsets = []
    si = 0
    for ci, co in enumerate(chunks, 1):
        spc = [e[1] for e in ents if e[0] <= ci][-1]
        o = co
        for _ in range(spc):
            if si >= n:
                break
            offsets.append(o)
            o += sizes[si]
            si += 1
    hist = Counter()
    sei_payloads = []
    for i, (o, s) in enumerate(zip(offsets, sizes)):
        p = o
        while p < o + s:
            ln = struct.unpack(">I", d[p:p + 4])[0]
            nal = d[p + 4:p + 4 + ln]
            typ = (nal[0] >> 1) & 0x3F
            hist[typ] += 1
            if typ in (32, 33, 34) and i > 0:
                print(f"in-band param set type {typ} at sample {i}")
            if typ == 39:
                rb = unescape(nal[2:])
                q = 0
                pt = 0
                while rb[q] == 0xFF:
                    pt += 255; q += 1
                pt += rb[q]; q += 1
                ps = 0
                while rb[q] == 0xFF:
                    ps += 255; q += 1
                ps += rb[q]; q += 1
                pl = rb[q:q + ps]
                if pt == 5:
                    sei_payloads.append((i, pl[:16].hex(), pl[16:]))
            p += 4 + ln
    print("samples", n, "nal_type_hist", dict(sorted(hist.items())))
    uu = Counter(u for _, u, _ in sei_payloads)
    print("sei uuids", dict(uu))
    if show_sei:
        for i, u, pl in sei_payloads:
            print(i, pl)
    else:
        for i, u, pl in sei_payloads[:5] + sei_payloads[-3:]:
            print(i, pl)


if __name__ == "__main__":
    main()
