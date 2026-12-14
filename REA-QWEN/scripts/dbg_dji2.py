import re
from pathlib import Path

for img in ["system.new.dat", "vendor.new.dat"]:
    p = Path("REA-QWEN/work/ota_rootfs/01.00.0900/zip/" + img)
    data = p.read_bytes()
    print("===", img, len(data), "===")
    for needle in [b"libdji_sys", b"dji_system.bin", b"dji_sys.so", b"libdji"]:
        hits = [m.start() for m in re.finditer(re.escape(needle), data)]
        print("  '%s': %d hits %s" % (needle.decode(), len(hits), hits[:6]))
