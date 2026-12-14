#!/usr/bin/env python3
"""Static structural analysis of a decrypted Sparrow2 DSP dump.

Usage:  python -I analyze_dsp.py <dsp.bin> [--window 4096]

Prints: size, head/tail hexdump, byte-value histogram summary, Shannon entropy
per window (to separate code vs coefficient/data regions), zero-run map.
No third-party content is embedded; operates read-only on the given path.
"""
import sys, math, argparse, collections

def entropy(b):
    if not b:
        return 0.0
    c = collections.Counter(b)
    n = len(b)
    return -sum((v / n) * math.log2(v / n) for v in c.values())

def hexdump(b, base=0, n=256):
    out = []
    for i in range(0, min(len(b), n), 16):
        chunk = b[i:i + 16]
        hexs = ' '.join(f'{x:02x}' for x in chunk)
        asc = ''.join(chr(x) if 32 <= x < 127 else '.' for x in chunk)
        out.append(f'{base + i:08x}  {hexs:<47}  {asc}')
    return '\n'.join(out)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('path')
    ap.add_argument('--window', type=int, default=4096)
    a = ap.parse_args()
    data = open(a.path, 'rb').read()
    n = len(data)
    print(f'file={a.path}  size={n} (0x{n:x})')
    print(f'overall entropy={entropy(data):.4f}')
    print('\n--- head ---')
    print(hexdump(data, 0, 256))
    print('\n--- tail ---')
    print(hexdump(data[-256:], n - 256, 256))

    hist = collections.Counter(data)
    print('\n--- top byte values ---')
    for v, cnt in hist.most_common(8):
        print(f'  0x{v:02x}: {cnt} ({100 * cnt / n:.2f}%)')

    w = a.window
    print(f'\n--- entropy per {w}B window ---')
    lows = []
    for i in range(0, n, w):
        e = entropy(data[i:i + w])
        if i % (w * 8) == 0 or e < 4.0:
            print(f'  0x{i:06x}: {e:.3f}')
        if e < 5.0:
            lows.append((i, e))
    print(f'  windows with entropy<5.0: {len(lows)}')

    runs = []
    i = 0
    while i < n:
        if data[i] == 0:
            j = i
            while j < n and data[j] == 0:
                j += 1
            if j - i >= 16:
                runs.append((i, j - i))
            i = j
        else:
            i += 1
    print(f'\n--- zero runs >=16B: {len(runs)} ---')
    for off, ln in runs[:20]:
        print(f'  0x{off:06x}  len={ln}')

if __name__ == '__main__':
    main()
