import struct, json, os

path = r"C:\Program Files (x86)\DJI Product\DJI Assistant 2 (Consumer Drones Series)\DJIApp\app.asar"
data = open(path,'rb').read()
json_start = 16
decoder = json.JSONDecoder()
header, end_rel = decoder.raw_decode(data[json_start:json_start+300000].decode('utf-8','replace'))
json_len = end_rel
data_start = (json_start + json_len + 3) & ~3

target_map = {}
def walk(node, prefix):
    for name, meta in node.get('files',{}).items():
        full = prefix + '/' + name if prefix else name
        if 'files' in meta:
            walk(meta, full)
        else:
            target_map[full] = (meta.get('offset',''), meta.get('size',0))
walk(header, '')

targets = ["build/utils.js", "build/holder.js"]
out_dir = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\asar_extract"
os.makedirs(out_dir, exist_ok=True)
for t in targets:
    if t not in target_map:
        print("MISSING %s" % t); continue
    off = int(target_map[t][0]); size = target_map[t][1]
    blob = data[data_start+off : data_start+off+size]
    outp = os.path.join(out_dir, t.replace('/','__'))
    open(outp,'wb').write(blob)
    print("EXTRACTED %s (%d bytes)" % (t, len(blob)))
