import os, glob, re
base = os.path.join(os.path.expanduser("~"), "AppData", "Roaming", "DJI Assistant 2")
files = []
for root, dirs, names in os.walk(base):
    for n in names:
        if n.endswith(".log"):
            files.append(os.path.join(root, n))
files = sorted(files, key=lambda p: os.path.getsize(p), reverse=True)
out = []
out.append("LOG FILES (%d) by size:" % len(files))
for f in files[:15]:
    out.append("  %8.1f KB  %s" % (os.path.getsize(f)/1024, os.path.relpath(f, base)))
big = files[0]
out.append("\n=== BIGGEST: %s (%d bytes) ===" % (os.path.relpath(big, base), os.path.getsize(big)))
text = open(big, encoding="utf-8", errors="replace").read()
out.append("First 40 lines:")
for line in text.splitlines()[:40]:
    out.append("  " + line[:180].encode("utf-8","replace").decode("utf-8"))
out.append("\n=== KEYWORD SEARCH ===")
pats = ["get_file_list","download_file","download_data","terra","IM*H","firm_cache","usb",
        "19870","GLASS","glass","get_log","export_log","save_path","file_index","upgrade",
        "firmware","VID_2CA3","19871","9999","19881","encrypt","decrypt","AES",".bin",".img","download"]
for pat in pats:
    idxs = [m.start() for m in re.finditer(re.escape(pat), text, re.IGNORECASE)]
    if idxs:
        out.append("  [%s] %d hits" % (pat, len(idxs)))
        for i in idxs[:3]:
            s=max(0,i-50); e=min(len(text),i+90)
            out.append("     ..." + text[s:e].replace("\n"," ")[:150].encode("utf-8","replace").decode("utf-8") + "...")
open(r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\log_scan.txt","w",encoding="utf-8").write("\n".join(out))
print("WROTE log_scan.txt")
