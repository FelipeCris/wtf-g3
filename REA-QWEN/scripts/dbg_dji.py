import re
from pathlib import Path

p = Path("REA-QWEN/work/ota_rootfs/01.00.0900/zip/system.new.dat")
data = p.read_bytes()
hits = [m.start() for m in re.finditer(rb"dji_sys", data)]
print("dji_sys hits:", len(hits))
shown = 0
seen = set()
for h in hits:
    ctx = data[max(0, h - 25):h + 25]
    # ASCII-safe repr
    s = ctx.replace(b"\x00", b"\\0")
    key = s[10:40]
    if key in seen:
        continue
    seen.add(key)
    print(ascii(s.decode(errors="replace")))
    shown += 1
    if shown >= 20:
        break
