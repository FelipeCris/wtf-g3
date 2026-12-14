"""Find AArch64 adrp+add references to given file offsets in an llvm-objdump listing.

Usage: python -I a64_string_xrefs.py DISASM.txt 0xOFF [0xOFF ...]
Assumes vaddr == file offset for the referenced segment (true for this .so's rodata).
"""
import re
import sys

lines = open(sys.argv[1]).read().splitlines()
for arg in sys.argv[2:]:
    t = int(arg, 16)
    page, lo = t & ~0xfff, t & 0xfff
    fn = None
    hits = []
    for i, l in enumerate(lines):
        m = re.match(r'^([0-9a-f]+) <(.+)>:', l)
        if m:
            fn = m.group(2)
            continue
        if 'adrp' in l and ('0x%x' % page) in l:
            reg = l.split('adrp')[1].split(',')[0].strip()
            for j in range(i + 1, min(i + 10, len(lines))):
                if 'add' in lines[j] and reg in lines[j] and (re.search(r'#(0x%x|%d)\b' % (lo, lo), lines[j]) is not None):
                    hits.append((fn, lines[i].split(':')[0].strip()))
                    break
    print(arg, hits)
