#!/usr/bin/env python3
"""Localiza fronteras finas de regiones identicas y extrae strings ASCII.
python -I boundaries.py <stock> <alt>
"""
import sys, re

def load(p):
    with open(p,'rb') as f: return f.read()

def diff_runs(a, b):
    """Reporta runs contiguos iguales/distintos (resolucion 256B)."""
    n = min(len(a), len(b)); W = 256
    prev = None; start = 0; out = []
    for off in range(0, n, W):
        same = sum(1 for x,y in zip(a[off:off+W], b[off:off+W]) if x==y)
        state = 'EQ' if same/W > 0.90 else ('DIFF' if same/W < 0.30 else 'MIX')
        if state != prev:
            if prev is not None: out.append((start, off, prev))
            start = off; prev = state
    out.append((start, n, prev))
    return out

def strings(data, minlen=5):
    return re.findall(rb'[\x20-\x7e]{%d,}' % minlen, data)

def main():
    stock = load(sys.argv[1]); alt = load(sys.argv[2])
    print("## Runs stock-vs-tercero (resol 256B, region comun)")
    for s,e,st in diff_runs(stock, alt):
        print(f"  0x{s:06x}-0x{e:06x}  {st}  ({e-s} B)")

    for name, data in [("STOCK", stock), ("TERCERO", alt)]:
        ss = strings(data, 5)
        print(f"\n## Strings ASCII (>=5) en {name}: {len(ss)} total")
        # print unique-ish, first 80
        seen=set(); cnt=0
        for s in ss:
            t=s.decode('latin1')
            if t in seen: continue
            seen.add(t); cnt+=1
            if cnt<=120: print(f"   {t!r}")

if __name__=='__main__':
    main()
