import os, re
cache_dir = os.path.join(os.path.expanduser("~"), "AppData", "Roaming", "DJIAssistant2", "Cache")
out = []
magic = b"IM\x2aH"  # 49 4D 2A 48
for fn in ["data_1","data_2","data_3"]:
    p = os.path.join(cache_dir, fn)
    if not os.path.exists(p):
        continue
    data = open(p,"rb").read()
    out.append("=== %s (%d bytes) ===" % (fn, len(data)))
    # find IM*H magic
    idx = 0
    hits = []
    while True:
        i = data.find(magic, idx)
        if i < 0: break
        hits.append(i)
        idx = i+1
    out.append("  IM*H magic hits: %d" % len(hits))
    for h in hits[:8]:
        out.append("    at 0x%x: %s" % (h, data[h:h+32].hex()))
    # extract printable ASCII strings > 6 chars that look like URLs/paths/keywords
    strs = re.findall(rb"[\x20-\x7e]{6,}", data)
    interesting = [s for s in strs if re.search(rb"terra|dji|firm|glass|GLASS|get_file|download|\.bin|upgrade|firmware|19870|websocket|ws://|http", s, re.IGNORECASE)]
    out.append("  Interesting strings: %d" % len(interesting))
    seen = set()
    for s in interesting[:40]:
        t = s.decode("latin-1")
        if t not in seen:
            seen.add(t)
            out.append("    " + t[:160])
open(r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\cache_scan.txt","w",encoding="utf-8").write("\n".join(out))
print("WROTE cache_scan.txt, total lines:", len(out))
