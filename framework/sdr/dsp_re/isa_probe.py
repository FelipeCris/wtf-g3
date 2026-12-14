#!/usr/bin/env python3
"""Sondas estadisticas de ISA sobre una region de codigo (solo lectura).
- entropia posicional a stride N (2,3,4,8) -> ancho de instruccion probable
- histograma de bytes y de 16/32-bit units (NOP/filler)
- autocorrelacion de bytes
python -I isa_probe.py <bin> <start_hex> <end_hex>
"""
import sys, math
from collections import Counter

def entropy_counter(c, n):
    if n==0: return 0.0
    return -sum((v/n)*math.log2(v/n) for v in c.values())

def main():
    data = open(sys.argv[1],'rb').read()
    s = int(sys.argv[2],0); e = int(sys.argv[3],0)
    reg = data[s:e]
    N = len(reg)
    print(f"# region 0x{s:x}-0x{e:x} ({N} B)")

    # 1) positional entropy at strides
    print("\n## Entropia posicional por columna (stride W): opcode fijo => columna de baja H")
    for W in (2,3,4,6,8):
        cols = [Counter() for _ in range(W)]
        for i,b in enumerate(reg):
            cols[i%W][b]+=1
        Hs = [entropy_counter(c, sum(c.values())) for c in cols]
        spread = max(Hs)-min(Hs)
        print(f"  W={W}: " + ' '.join(f'{h:4.2f}' for h in Hs) + f"   (spread={spread:.2f})")

    # 2) 16-bit and 32-bit unit histograms (LE)
    print("\n## Unidades 16-bit LE mas comunes (posible NOP/filler)")
    u16 = Counter()
    for i in range(0, N-1, 2):
        u16[reg[i] | (reg[i+1]<<8)] += 1
    for v,c in u16.most_common(12):
        print(f"   0x{v:04x}  x{c}  ({c*2/N*100:.1f}% del stream)")
    print("\n## Unidades 32-bit LE mas comunes")
    u32 = Counter()
    for i in range(0, N-3, 4):
        u32[int.from_bytes(reg[i:i+4],'little')] += 1
    for v,c in u32.most_common(12):
        print(f"   0x{v:08x}  x{c}")

    # 3) byte histogram top
    print("\n## Bytes mas comunes")
    bh = Counter(reg)
    for v,c in bh.most_common(10):
        print(f"   0x{v:02x}  {c/N*100:4.1f}%")

    # 4) autocorrelation of byte stream (normalized), lags 1..16
    print("\n## Autocorrelacion de bytes (lag: coef)")
    mean = sum(reg)/N
    var = sum((b-mean)**2 for b in reg)/N
    for lag in range(1,17):
        cov = sum((reg[i]-mean)*(reg[i+lag]-mean) for i in range(N-lag))/(N-lag)
        print(f"   lag{lag:2d}: {cov/var:+.3f}")

if __name__=='__main__':
    main()
