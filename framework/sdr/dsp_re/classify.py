#!/usr/bin/env python3
"""Clasifica regiones: codigo / ceros / packed(alta-H) / tabla-suave(coef/LUT).
Heuristica tabla-suave: interpretar como int16 LE y medir |diff lag1| pequena
(autocorrelacion alta) => coeficientes/LUT. Solo lectura.
python -I classify.py <bin> [win_hex]
"""
import sys, math
from collections import Counter

def entropy(b):
    if not b: return 0.0
    c=Counter(b); n=len(b)
    return -sum((v/n)*math.log2(v/n) for v in c.values())

def i16_smooth(chunk):
    """Devuelve (frac_small_delta, i16_autocorr_lag1) tratando como int16 LE."""
    import struct
    m=len(chunk)//2
    if m<8: return (0.0,0.0)
    v=struct.unpack_from('<%dh'%m, chunk, 0)
    # mean/var
    mean=sum(v)/m
    var=sum((x-mean)**2 for x in v)/m
    if var<1e-9: return (1.0,1.0)
    ac=sum((v[i]-mean)*(v[i+1]-mean) for i in range(m-1))/(m-1)/var
    small=sum(1 for i in range(m-1) if abs(v[i+1]-v[i])<256)/(m-1)
    return (small, ac)

def classify(chunk):
    n=len(chunk); z=chunk.count(0)/n; H=entropy(chunk)
    small,ac=i16_smooth(chunk)
    if z>0.85: return "ZERO ", H, z, small, ac
    if H>7.3: return "PACK ", H, z, small, ac   # packed/compressed/encrypted-like
    if ac>0.6 or small>0.55: return "TABLE", H, z, small, ac  # smooth int16 -> coef/LUT
    return "code ", H, z, small, ac

def main():
    data=open(sys.argv[1],'rb').read()
    win=int(sys.argv[2],0) if len(sys.argv)>2 else 0x800
    print(f"# {sys.argv[1]} size=0x{len(data):x} win=0x{win:x}")
    print("# off      class  H     zero  i16small i16ac")
    cur=None;start=0
    for off in range(0,len(data),win):
        c=data[off:off+win]
        cl,H,z,small,ac=classify(c)
        print(f"  {off:06x}  {cl}  {H:4.2f}  {z*100:4.0f}%  {small*100:4.0f}%   {ac:+.2f}")

if __name__=='__main__':
    main()
