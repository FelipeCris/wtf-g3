import struct, sys, os, re

def parse_pe_imports(data):
    """Minimal PE parser: returns (imports list, exports list, sections)."""
    e_lfanew = struct.unpack_from('<I', data, 0x3C)[0]
    if data[e_lfanew:e_lfanew+4] != b'PE\0\0':
        return None, None, None
    coff = e_lfanew + 4
    machine, nsec, ts, symtab_ptr, nsyms, optsize, flags = struct.unpack_from('<HHIIIHH', data, coff)
    opt = coff + 20
    magic = struct.unpack_from('<H', data, opt)[0]
    pe32plus = (magic == 0x20b)
    # Data directories start at opt + 96 (PE32) or opt + 112 (PE32+)
    dd_start = opt + (112 if pe32plus else 96)
    def get_dd(idx):
        va, sz = struct.unpack_from('<II', data, dd_start + idx*8)
        return va, sz
    # Section table
    sec_off = opt + optsize
    sections = []
    for i in range(nsec):
        so = sec_off + i*40
        name = data[so:so+8].rstrip(b'\0').decode('latin1','replace')
        vsize, va, rawsize, rawptr = struct.unpack_from('<IIII', data, so+8)
        sections.append({'name':name,'vsize':vsize,'va':va,'rawsize':rawsize,'rawptr':rawptr})
    def rva2off(rva):
        for s in sections:
            if s['va'] <= rva < s['va']+max(s['vsize'],s['rawsize']):
                return s['rawptr'] + (rva - s['va'])
        return None
    imports = []
    iva, isz = get_dd(1)  # import table
    if iva:
        io = rva2off(iva)
        if io is not None:
            while True:
                dll, th, t2, t3, faddr = struct.unpack_from('<IIIII', data, io)
                if dll == 0 and th == 0: break
                dname_off = rva2off(dll)
                dname = data[dname_off:dname_off+64].split(b'\0')[0].decode('latin1','replace')
                imports.append(dname)
                if th:
                    tmo = rva2off(th)
                    if tmo is not None:
                        funcs = []
                        j = tmo
                        while True:
                            hintname = struct.unpack_from('<Q', data, j)[0]
                            if hintname == 0: break
                            if hintname & 0x80000000:
                                j += 8; continue
                            hno = rva2off(hintname)
                            if hno is not None:
                                nm = data[hno+2:hno+2+64].split(b'\0')[0].decode('latin1','replace')
                                funcs.append(nm)
                            j += 8
                        imports.extend(['  '+f for f in funcs[:200]])
                io += 20
    return imports, sections, (machine, nsec, optsize)

def extract_strings(data, minlen=6):
    out = []
    for m in re.finditer(rb'[\x20-\x7e]{%d,}' % minlen, data):
        s = m.group().decode('latin1','replace')
        out.append(s)
    return out

def main():
    paths = sys.argv[1:]
    for p in paths:
        print("="*80)
        print("FILE:", p)
        if not os.path.exists(p):
            print("  MISSING"); continue
        data = open(p,'rb').read()
        print("  SIZE: %d bytes" % len(data))
        try:
            imports, sections, info = parse_pe_imports(data)
            if imports is None:
                print("  NOT PE")
                continue
            machine, nsec, optsize = info
            print("  MACHINE: 0x%x  SECTIONS: %d  OPTSIZE: %d" % (machine, nsec, optsize))
            print("  --- SECTIONS ---")
            for s in sections:
                print("    %-16s va=0x%x vsize=%d raw=0x%x/%d" % (s['name'], s['va'], s['vsize'], s['rawptr'], s['rawsize']))
            print("  --- IMPORTS (DLLs + functions, first 40) ---")
            shown = 0
            for i in imports:
                if shown > 60: break
                print("    %s" % i)
                shown += 1
            print("  --- STRINGS (USB/log/device/protocol keywords) ---")
            kws = re.compile(r'(usb|endpoint|bulk|0x04|0x85|duml|plb1|0x2a|0x3f|blackbox|export|log|upgrade|sys_perf|ktop|download|upload|file|transfer|0x97|0x5d|dji|goggle|device|serial|adbd)', re.I)
            strings = extract_strings(data, 5)
            seen = set()
            cnt = 0
            for s in strings:
                if kws.search(s) and s not in seen:
                    seen.add(s)
                    print("    %s" % s[:120])
                    cnt += 1
                    if cnt > 120: break
        except Exception as e:
            print("  ERROR: %s" % e)

if __name__ == '__main__':
    main()
