#!/usr/bin/env python3
"""Analisis estatico de libeagle_md_up.so con resolcion de strings y PLT->imports.
Usa pyelftools + capstone. Imprime desensamblado anotado de funciones clave.
"""
import io, sys
from elftools.elf.elffile import ELFFile
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM

def load(path):
    with open(path, "rb") as f:
        data = f.read()
    return data, ELFFile(io.BytesIO(data))

def symbol_maps(elf):
    exports, imports = {}, {}
    for sec in elf.iter_sections():
        if sec.name == ".dynsym":
            for sym in sec.iter_symbols():
                if not sym.name:
                    continue
                if sym.entry["st_shndx"] == "SHN_UNDEF":
                    imports[sym.name] = True
                elif sym.entry["st_value"]:
                    exports[sym.name] = (sym.entry["st_value"], sym.entry["st_size"])
    return exports, imports

def string_map(data, elf):
    smap = {}
    for sec in elf.iter_sections():
        if sec.name not in (".rodata", ".dynstr"):
            continue
        base = sec.header["sh_addr"]; raw = sec.data(); i = 0
        while i < len(raw):
            if 32 <= raw[i] < 127:
                j = i
                while j < len(raw) and 32 <= raw[j] < 127:
                    j += 1
                if j - i >= 3:
                    smap[base + i] = raw[i:j].decode("latin1", "replace")
                i = j
            else:
                i += 1
    return smap

def plt_import_map(elf):
    """Map PLT entry address -> imported symbol name via .rela.plt and .got.plt."""
    plt_map = {}
    # .plt section entries are at 0x1330 + n*0x10 (each 16 bytes)
    # .rela.plt relocations point to .got.plt slots; the corresponding PLT entry is index-aligned
    plt_sec = None; gotplt_sec = None; dynsym = None
    for sec in elf.iter_sections():
        if sec.name == ".plt": plt_sec = sec
        if sec.name == ".got.plt": gotplt_sec = sec
        if sec.name == ".dynsym": dynsym = sec
    if not (plt_sec and gotplt_sec and dynsym):
        return plt_map
    plt_base = plt_sec.header["sh_addr"]
    gotplt_base = gotplt_sec.header["sh_addr"]
    syms = list(dynsym.iter_symbols())
    for sec in elf.iter_sections():
        if sec.name == ".rela.plt":
            relocs = list(sec.iter_relocations())
            for idx, r in enumerate(relocs):
                # got slot index = idx + 1 (got[0]=link, [1]=unused, [2]=base?) 
                # standard: got.plt[idx] corresponds to reloc idx
                got_slot = r["r_offset"]
                # find which PLT entry uses this GOT slot: PLT entry i uses GOT slot (i-1) roughly
                # simpler: map the GOT slot address and also compute PLT slot = plt_base + 0x20 + idx*0x10
                plt_entry = plt_base + 0x20 + idx * 0x10
                # resolve symbol: reloc r_info_sym points into dynsym
                sym_idx = r["r_info_sym"]
                if sym_idx < len(syms) and syms[sym_idx].name:
                    plt_map[plt_entry] = syms[sym_idx].name
    return plt_map

def resolve_str(smap, addr):
    if addr in smap:
        return smap[addr]
    # try near (pointer alignment)
    for k in range(max(0,addr-8), min(len(smap)+1, addr+1)):
        pass
    return None

def annotate(data, elf, smap, pltmap, start, size):
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    sec = None
    for s in elf.iter_sections():
        if s.header["sh_addr"] <= start < s.header["sh_addr"] + s.header["sh_size"]:
            sec = s; break
    off = sec.header["sh_offset"] + (start - sec.header["sh_addr"])
    code = data[off:off+size]
    out = []
    for ins in md.disasm(code, start):
        line = f"{ins.address:08x}  {ins.mnemonic:7s} {ins.op_str}"
        # resolve adrp/add string refs
        if ins.mnemonic == "adrp":
            reg, page = ins.op_str.split(",")
            page = page.strip()
            if page.startswith("#"):
                pval = int(page[1:], 16) << 12
                # next instruction is usually add with offset; check next in list later
        if ins.mnemonic == "add" and "x" in ins.op_str and "#" in ins.op_str:
            # check if this completes an adrp/add pair pointing to rodata
            pass
        # annotate PLT calls
        if ins.mnemonic == "bl":
            tgt = int(ins.op_str.lstrip("#"), 16)
            if tgt in pltmap:
                line += f"   ; CALL {pltmap[tgt]}"
        out.append(line)
    return out

def disasm_func(data, elf, smap, pltmap, name, addr, size):
    print(f"\n===== {name} @ {addr:#x} (size={size}) =====")
    # resolve adrp/add pairs to strings
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    sec = None
    for s in elf.iter_sections():
        if s.header["sh_addr"] <= addr < s.header["sh_addr"] + s.header["sh_size"]:
            sec = s; break
    off = sec.header["sh_offset"] + (addr - sec.header["sh_addr"])
    code = data[off:off+size]
    insns = list(md.disasm(code, addr))
    # first pass: detect adrp/add -> string
    pair = {}
    for i in range(len(insns)-1):
        a = insns[i]; b = insns[i+1]
        if a.mnemonic == "adrp" and b.mnemonic == "add":
            try:
                reg = a.op_str.split(",")[0].strip()
                page = int(a.op_str.split(",")[1].strip().lstrip("#"), 16) << 12
                addoff = b.op_str.split("#")[1].split(",")[0].strip() if "#" in b.op_str else None
                if addoff and reg in b.op_str:
                    target = page + int(addoff, 16)
                    s = smap.get(target)
                    if s:
                        pair[b.address] = s
            except Exception:
                pass
    for ins in insns:
        line = f"{ins.address:08x}  {ins.mnemonic:7s} {ins.op_str}"
        if ins.mnemonic == "bl":
            tgt = int(ins.op_str.lstrip("#"), 16)
            if tgt in pltmap:
                line += f"   ; CALL {pltmap[tgt]}"
        if ins.address in pair:
            line += f'   ; STR "{pair[ins.address]}"'
        print("  " + line)

def main():
    path = sys.argv[1]
    data, elf = load(path)
    exports, imports = symbol_maps(elf)
    smap = string_map(data, elf)
    pltmap = plt_import_map(elf)

    print("=== IMPORTS (undefined) ===")
    for n in sorted(imports):
        print(f"  {n}")

    print("\n=== EXPORTS (defined) ===")
    for n,(a,s) in sorted(exports.items(), key=lambda x:x[1][0]):
        print(f"  {n:40s} @ {a:#x} size={s}")

    print(f"\n=== PLT->IMPORT map ({len(pltmap)} entries) ===")
    for a in sorted(pltmap):
        print(f"  {a:#x}  {pltmap[a]}")

    # disassemble key functions
    targets = ["init","prepare","transfer","upgrade","continue_upgrade",
               "eagle_lib_reboot","reboot","get_base_sha1","get_version",
               "check_online","deinit","accident_continue_upgrade"]
    seen = set()
    for t in targets:
        if t in exports and exports[t][0] not in seen:
            a,s = exports[t]
            seen.add(a)
            disasm_func(data, elf, smap, pltmap, t, a, min(s, 900))

if __name__ == "__main__":
    main()
