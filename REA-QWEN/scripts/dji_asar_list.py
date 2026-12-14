import struct, json, re

path = r"C:\Program Files (x86)\DJI Product\DJI Assistant 2 (Consumer Drones Series)\DJIApp\app.asar"
data = open(path,'rb').read()
print("ASAR size: %d" % len(data))

# JSON starts at offset 16 per hex inspection
json_start = 16
decoder = json.JSONDecoder()
header, end_rel = decoder.raw_decode(data[json_start:json_start+300000].decode('utf-8','replace'))
print("Header parsed. JSON consumed ~%d chars" % end_rel)

files = []
def walk(node, prefix):
    for name, meta in node.get('files',{}).items():
        full = prefix + '/' + name if prefix else name
        if 'files' in meta:
            walk(meta, full)
        else:
            files.append((full, meta.get('size',0), meta.get('offset','')))
walk(header, '')
print("Total files: %d" % len(files))

with open(r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\app_asar_files.txt","w",encoding='utf-8') as f:
    for full,size,off in files:
        f.write("%s\t%d\t%s\n" % (full,size,off))

kw = re.compile(r'(?i)(usb|log|device|download|upload|extract|protocol|bulk|duml|plb1|blackbox|export|serial|adbd|goggle|firmware|upgrade|flash|transfer)')
related = [(f,s,o) for (f,s,o) in files if kw.search(f)]
print("Related files: %d" % len(related))
with open(r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\app_asar_related.txt","w",encoding='utf-8') as f:
    for full,size,off in related[:800]:
        f.write("%s\t%d\t%s\n" % (full,size,off))

js_only = [f for (f,s,o) in files if f.endswith('.js')]
print("JS files total: %d" % len(js_only))
print("Sample JS (first 30):")
for f in js_only[:30]:
    print("  ", f)
