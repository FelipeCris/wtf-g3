#!/usr/bin/env python3
"""Intenta desensamblar la region con cada ISA de capstone y mide coherencia.
Metrica: cobertura (bytes decodificados sin hueco), densidad de ramas plausibles,
presencia de NOP de esa ISA. Objetivo: descartar ISAs soportadas.
python -I capstone_ruleout.py <bin> <start_hex> <end_hex>
"""
import sys
import capstone as cs

def try_arch(name, arch, mode, data, base=0):
    try:
        md = cs.Cs(arch, mode)
    except Exception as ex:
        return name, None, f"init-fail {ex}"
    md.detail = False
    off = 0; decoded = 0; covered = 0; branch = 0; gaps = 0
    N = len(data)
    step = 4 if (mode & cs.CS_MODE_ARM) else 2
    while off < N - 4:
        first = next(md.disasm(data[off:off+16], base+off), None)
        if first is not None:
            decoded += 1; covered += first.size
            m = first.mnemonic.lower()
            if any(m.startswith(p) for p in ('b','j','call','ret','bl','jmp','jr','bx','cb')):
                branch += 1
            off += first.size
        else:
            off += step; gaps += 1
    cov = covered/N*100
    return name, cov, f"instr={decoded} cov={cov:.1f}% gaps={gaps} branch={branch}({branch*100//max(decoded,1)}%)"

def main():
    data = open(sys.argv[1],'rb').read()
    s=int(sys.argv[2],0); e=int(sys.argv[3],0); reg=data[s:e]
    arches = [
        ("ARM(le)", cs.CS_ARCH_ARM, cs.CS_MODE_ARM|cs.CS_MODE_LITTLE_ENDIAN),
        ("THUMB(le)", cs.CS_ARCH_ARM, cs.CS_MODE_THUMB|cs.CS_MODE_LITTLE_ENDIAN),
        ("ARM64", cs.CS_ARCH_ARM64, cs.CS_MODE_LITTLE_ENDIAN),
        ("MIPS32(le)", cs.CS_ARCH_MIPS, cs.CS_MODE_MIPS32|cs.CS_MODE_LITTLE_ENDIAN),
        ("MIPS32(be)", cs.CS_ARCH_MIPS, cs.CS_MODE_MIPS32|cs.CS_MODE_BIG_ENDIAN),
        ("PPC32(be)", cs.CS_ARCH_PPC, cs.CS_MODE_32|cs.CS_MODE_BIG_ENDIAN),
        ("SH(le)", cs.CS_ARCH_SH, cs.CS_MODE_LITTLE_ENDIAN) if hasattr(cs,'CS_ARCH_SH') else None,
        ("TriCore", getattr(cs,'CS_ARCH_TRICORE',None), 0),
    ]
    print(f"# region 0x{s:x}-0x{e:x} ({len(reg)} B)")
    for a in arches:
        if a is None or a[1] is None:
            continue
        name,cov,msg = try_arch(a[0], a[1], a[2], reg, s)
        print(f"  {name:12s} {msg}")

if __name__=='__main__':
    main()
