import os, re, sys, io

d = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\asar_extract"
pattern = re.compile(sys.argv[1], re.I)
outpath = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\search_results.txt"
ctx = 110
buf = io.open(outpath, "w", encoding="utf-8")
total = 0
for fn in sorted(os.listdir(d)):
    if not fn.endswith('.js'):
        continue
    p = os.path.join(d,fn)
    text = open(p, encoding='utf-8', errors='replace').read()
    seen = set()
    cnt = 0
    for m in pattern.finditer(text):
        s = max(0, m.start()-ctx)
        e = min(len(text), m.end()+ctx)
        snippet = text[s:e].replace('\n',' ')
        key = m.start()//300
        if key in seen: continue
        seen.add(key)
        buf.write("[%s] ...%s...\n" % (fn, snippet))
        cnt += 1
        total += 1
        if cnt > 40: break
buf.close()
print("Wrote %d matches to %s" % (total, outpath))
