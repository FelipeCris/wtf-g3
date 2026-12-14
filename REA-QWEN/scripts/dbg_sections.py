import sys
sys.path.insert(0, "REA-QWEN/scripts")
from pathlib import Path
from elf_dynstr_scan import parse_sections, find_dynstr

p = Path("REA-QWEN/work/ota_rootfs/01.00.0900/zip/system.new.dat")
data = p.read_bytes()
off = 0xf512000
secs, shstr = parse_sections(data, off)
print("sections:", len(secs))
for s in secs[:25]:
    print("  [%d] %s off=%d size=%d" % (s["idx"], s["name"], s["offset"], s["size"]))
ds = find_dynstr(data, off)
print("dynstr:", ds)
