#!/usr/bin/env python3
"""Volcado estructural de cabecera del contenedor DSP (solo lectura).
Uso: python -I hdr_dump.py <dsp_plain.bin> [nbytes]
"""
import sys, struct

def main():
    path = sys.argv[1]
    n = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x400
    with open(path, 'rb') as f:
        data = f.read()
    print(f"# {path}  size={len(data)} (0x{len(data):x})")
    hdr = data[:n]
    # hexdump
    for off in range(0, n, 16):
        chunk = hdr[off:off+16]
        hexs = ' '.join(f'{b:02x}' for b in chunk)
        asc = ''.join(chr(b) if 32 <= b < 127 else '.' for b in chunk)
        print(f"{off:06x}  {hexs:<47}  {asc}")
    print("# --- as u32 LE, first 64 words ---")
    words = struct.unpack_from('<%dI' % (min(256, len(data))//4), data, 0)
    for i in range(0, 64, 8):
        print(f"[{i:3d}] " + ' '.join(f'{w:08x}' for w in words[i:i+8]))

if __name__ == '__main__':
    main()
