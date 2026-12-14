#!/usr/bin/env python3
"""
oracle_coverage.py -- cobertura de la cola del DSP del tercero contra TODOS los
dsp.img de DJI descifrados por el oraculo (captures/dsp-plain-oracle/<sha>/dsp.bin).

Responde: que fraccion de la "cola" del tercero (bytes mas alla de la base
za530_pro, 244800) existe verbatim en ALGUN dsp de DJI (cualquier perfil/build),
y caracteriza el residuo no-DJI (entropia + densidad de NOP VLIW 0x3ca0).

Sin red, stdlib. Uso: python -I framework/sdr/dsp_re/oracle_coverage.py
"""
import os, json, math, struct, array
ROOT=os.path.abspath(os.path.join(os.path.dirname(__file__),"..","..",".."))
ORA=os.path.join(ROOT,"captures","dsp-plain-oracle")
WL =os.path.join(ROOT,"captures","_oracle_worklist.json")
TERC_SHA="1e985cf98e6d"   # dsp del tercero (iv 341f8e89, payload 367456)
TBASE=244800; K=32

def rd(p):
    with open(p,"rb") as f: return f.read()

def ent(b):
    from collections import Counter
    if not b: return 0.0
    c=Counter(b); n=len(b)
    return -sum((v/n)*math.log2(v/n) for v in c.values())

def nopdens(b):
    n=len(b)//2
    if not n: return 0.0
    w=struct.unpack_from("<%dH"%n,b,0)
    return sum(1 for x in w if x==0x3ca0)/n

def main():
    wl={w["sha"]:w for w in json.load(open(WL))}
    terc_dir=os.path.join(ORA,TERC_SHA,"dsp.bin")
    terc=rd(terc_dir)
    tpay=wl[TERC_SHA]["pay"]
    # fuentes DJI = todos menos el tercero
    srcs={}
    for sha,meta in wl.items():
        if sha==TERC_SHA: continue
        p=os.path.join(ORA,sha,"dsp.bin")
        if os.path.exists(p):
            srcs[sha]=(meta,rd(p)[:meta["pay"]])
    print(f"fuentes DJI descifradas: {len(srcs)}/{len(wl)-1}")

    def cov(lo,hi,idx):
        tot=hit=0
        for off in range(lo,hi-K,K):
            blk=terc[off:off+K]
            if blk.count(0)>=K-2: continue
            tot+=1
            if blk in idx: hit+=1
        return hit,tot

    # por fuente
    print("\n=== cobertura de la COLA por fuente (top/bottom) ===")
    percov=[]
    for sha,(m,b) in srcs.items():
        idx=set(b[i:i+K] for i in range(0,len(b)-K))
        h,t=cov(TBASE,tpay,idx)
        percov.append((100*h/t,m["build"],m["prof"],sha))
    for pc,bld,pr,sha in sorted(percov,reverse=True)[:6]:
        print(f"  {pc:5.1f}%  {bld:<22} {pr}")
    # union total
    allidx=set()
    for sha,(m,b) in srcs.items():
        for i in range(0,len(b)-K): allidx.add(b[i:i+K])
    h,t=cov(TBASE,tpay,allidx)
    print(f"\n=== UNION de las {len(srcs)} fuentes DJI ===")
    print(f"  cola cubierta: {h}/{t} = {100*h/t:.1f}%   NO-DJI: {100*(t-h)/t:.1f}%")

    # caracterizar residuo no-DJI vs matcheado
    unk=bytearray(); dji=bytearray()
    for off in range(TBASE,tpay-K,K):
        blk=terc[off:off+K]
        if blk.count(0)>=K-2: continue
        (dji if blk in allidx else unk).extend(blk)
    print(f"\n  NO-DJI: {len(unk)} B  entropia={ent(bytes(unk)):.3f}  NOP0x3ca0={nopdens(bytes(unk)):.3f}")
    print(f"  DJI   : {len(dji)} B  entropia={ent(bytes(dji)):.3f}  NOP0x3ca0={nopdens(bytes(dji)):.3f}")

if __name__=="__main__":
    main()
