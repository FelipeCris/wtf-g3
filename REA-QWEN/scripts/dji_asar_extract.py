import struct, json

path = r"C:\Program Files (x86)\DJI Product\DJI Assistant 2 (Consumer Drones Series)\DJIApp\app.asar"
data = open(path,'rb').read()

json_start = 16
decoder = json.JSONDecoder()
header, end_rel = decoder.raw_decode(data[json_start:json_start+300000].decode('utf-8','replace'))
json_len = end_rel
# data starts after json + padding to 4
raw_data_start = json_start + json_len
data_start = (raw_data_start + 3) & ~3
print("json_start=%d json_len=%d data_start=%d" % (json_start, json_len, data_start))

# Build path -> (offset,size) map
target_map = {}
def walk(node, prefix):
    for name, meta in node.get('files',{}).items():
        full = prefix + '/' + name if prefix else name
        if 'files' in meta:
            walk(meta, full)
        else:
            target_map[full] = (meta.get('offset',''), meta.get('size',0))
walk(header, '')

targets = [
    "build/fileupload.js",
    "build/ws-v2.js",
    "build/ws.js",
    "build/dass.js",
    "build/general-for-upgrade1.js",
    "build/main.js",
    "main.js",
    "build/index.js",
]
out_dir = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\asar_extract"
import os
os.makedirs(out_dir, exist_ok=True)

for t in targets:
    if t not in target_map:
        print("MISSING: %s" % t); continue
    off_str, size = target_map[t]
    off = int(off_str)
    blob = data[data_start+off : data_start+off+size]
    safe = t.replace('/','__')
    outp = os.path.join(out_dir, safe)
    with open(outp,'wb') as f:
        f.write(blob)
    # quick sanity: is it text?
    sample = blob[:60]
    printable = sum(1 for b in sample if 32<=b<127 or b in (9,10,13))
    print("EXTRACTED %s (%d bytes) printable_ratio=%.2f -> %s" % (t, len(blob), printable/len(sample), outp))
