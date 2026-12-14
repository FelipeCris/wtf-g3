import re, os

d = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\asar_extract"
files = ["build__ws.js", "build__ws-v2.js"]
pats = [
    r"ws://[^\"']+",
    r"wss://[^\"']+",
    r"wsHost[^,;]{0,50}",
    r"\.send\([^)]{0,90}",
    r"JSON\.stringify\(\{[^}]{0,140}",
    r"msg_id|seq_id|message_id|cmd_id|seq|ack|callback_id",
    r"getMessageHander|onmessage|register",
]
out = io = open(r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\ws_analysis.txt", "w", encoding="utf-8")
for fn in files:
    p = os.path.join(d, fn)
    text = open(p, encoding="utf-8", errors="replace").read()
    out.write("="*70 + "\n" + fn + " len=%d\n" % len(text))
    for pat in pats:
        rx = re.compile(pat)
        ms = list(rx.finditer(text))
        out.write("\n  PAT %r -> %d matches\n" % (pat, len(ms)))
        for m in ms[:6]:
            s = max(0, m.start()-70)
            e = min(len(text), m.end()+90)
            out.write("     ...%s...\n" % text[s:e].replace("\n", " "))
out.close()
print("done")
