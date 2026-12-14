"""Dump the ISO-BMFF atom tree of an MP4 (stdlib only, read-only).

Usage: python -I mp4_atoms.py FILE [--hex-small]
Prints offset, size, type, and for leaf boxes of interest a short decode.
"""
import struct
import sys

CONTAINERS = {b"moov", b"trak", b"mdia", b"minf", b"stbl", b"dinf", b"edts",
              b"udta", b"mvex", b"moof", b"traf", b"meta", b"ilst", b"sinf"}


def walk(f, start, end, depth, out):
    pos = start
    while pos + 8 <= end:
        f.seek(pos)
        hdr = f.read(8)
        size, typ = struct.unpack(">I4s", hdr)
        hlen = 8
        if size == 1:
            size = struct.unpack(">Q", f.read(8))[0]
            hlen = 16
        elif size == 0:
            size = end - pos
        name = typ.decode("latin-1")
        out.append((depth, pos, size, name))
        print(f"{'  ' * depth}{name:4s} off=0x{pos:08x} size={size}")
        body = pos + hlen
        if typ == b"meta":
            body += 4  # full box
        if typ in CONTAINERS:
            walk(f, body, pos + size, depth + 1, out)
        elif typ == b"stsd":
            # full box + count, then sample entries
            f.seek(body + 4)
            n = struct.unpack(">I", f.read(4))[0]
            sp = body + 8
            for _ in range(n):
                f.seek(sp)
                es, et = struct.unpack(">I4s", f.read(8))
                print(f"{'  ' * (depth + 1)}{et.decode('latin-1')} (sample entry) size={es}")
                f.seek(sp + 8 + 6 + 2 + 16)
                w, h = struct.unpack(">HH", f.read(4))
                f.seek(sp + 8 + 6 + 2 + 16 + 4 + 8 + 4 + 2)
                cname = f.read(32)
                print(f"{'  ' * (depth + 2)}width={w} height={h} compressor={cname[1:1 + cname[0]]!r}")
                walk(f, sp + 86, sp + es, depth + 2, out)
                sp += es
        elif typ in (b"hdlr", b"mvhd", b"tkhd", b"mdhd", b"elst", b"stss", b"stts", b"ctts",
                     b"stsc", b"stco", b"co64", b"stsz", b"pasp", b"colr", b"btrt", b"ftyp",
                     b"vmhd", b"dref", b"url ", b"hvcC", b"avcC", b"fiel") or not name.isprintable():
            f.seek(body)
            n = min(size - hlen, 96)
            data = f.read(n)
            print(f"{'  ' * (depth + 1)}hex: {data.hex()}")
            if typ == b"hdlr":
                print(f"{'  ' * (depth + 1)}handler={data[8:12]!r} name={data[24:]!r}")
        elif typ not in (b"mdat", b"free", b"skip"):
            f.seek(body)
            data = f.read(min(size - hlen, 256))
            print(f"{'  ' * (depth + 1)}raw: {data!r}")
        pos += size


def main():
    path = sys.argv[1]
    with open(path, "rb") as f:
        f.seek(0, 2)
        end = f.tell()
        out = []
        walk(f, 0, end, 0, out)
        covered = sum(s for d, p, s, n in out if d == 0)
        print(f"file_size={end} top_level_covered={covered} trailing={end - covered}")


if __name__ == "__main__":
    main()
