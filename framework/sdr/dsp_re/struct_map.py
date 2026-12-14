#!/usr/bin/env python3
"""Mapa estructural: entropia por ventana, byte-diff stock/tercero, histogramas.
Solo lectura. Uso: python -I struct_map.py <stock.bin> <alt.bin>
"""
import sys, math, struct
from collections import Counter

def entropy(b):
    if not b:
        return 0.0
    c = Counter(b)
    n = len(b)
    return -sum((v/n)*math.log2(v/n) for v in c.values())

def load(p):
    with open(p,'rb') as f:
        return f.read()

def ent_map(data, win=0x1000):
    rows = []
    for off in range(0, len(data), win):
        chunk = data[off:off+win]
        e = entropy(chunk)
        zr = chunk.count(0)/len(chunk)
        # printable ascii ratio
        pr = sum(1 for x in chunk if 32<=x<127)/len(chunk)
        rows.append((off, e, zr, pr))
    return rows

def main():
    stock = load(sys.argv[1])
    alt = load(sys.argv[2])
    print(f"# stock={len(stock)} (0x{len(stock):x})  alt={len(alt)} (0x{len(alt):x})")

    print("\n## Entropia por 4KiB (off, ent, zero%, ascii%) — STOCK")
    for off,e,zr,pr in ent_map(stock):
        print(f"  {off:06x}  H={e:4.2f}  zero={zr*100:5.1f}%  asc={pr*100:4.1f}%")

    print("\n## Entropia por 4KiB — TERCERO")
    for off,e,zr,pr in ent_map(alt):
        tag = "  <== COLA NUEVA" if off>=0x3c000 else ""
        print(f"  {off:06x}  H={e:4.2f}  zero={zr*100:5.1f}%  asc={pr*100:4.1f}%{tag}")

    # byte diff over common region
    common = min(len(stock), len(alt))
    print("\n## Byte-diff stock vs tercero por 4KiB (region comun 0..0x3c000)")
    first_diff = None
    for off in range(0, common, 0x1000):
        a = stock[off:off+0x1000]; b = alt[off:off+0x1000]
        same = sum(1 for x,y in zip(a,b) if x==y)
        pct = same/len(a)*100
        if first_diff is None:
            for i,(x,y) in enumerate(zip(a,b)):
                if x!=y:
                    first_diff = off+i; break
        print(f"  {off:06x}  igual={pct:5.1f}%")
    print(f"# primera diferencia byte global: 0x{first_diff:x}" if first_diff else "# identicos")

if __name__=='__main__':
    main()
