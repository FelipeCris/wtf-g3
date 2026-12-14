import re, os
d = r"<REPO_ROOT>\REA-QWEN\work\dji_assistant\asar_extract"
targets = {
    "build__utils.js": [r"aes_encryption", r"aes_decryption", r"createCipheriv", r"createDecipheriv",
                       r"aes-256-cbc", r"Base64", r"secret_key", r"function encrypt", r"function decrypt",
                       r"encrypt:", r"decrypt:"],
    "build__dass.js": [r"secret_key_enc", r"secret_key_dec", r"genrpivate", r"encrypt", r"decrypt",
                      r"secret_key"],
}
for fn, pats in targets.items():
    p = os.path.join(d, fn)
    text = open(p, encoding="utf-8", errors="replace").read()
    print("\n" + "="*78)
    print(fn, "len=", len(text))
    for pat in pats:
        ms = list(re.finditer(pat, text))
        if not ms:
            continue
        print("\n  [%s] %d hits" % (pat, len(ms)))
        for m in ms[:4]:
            s = max(0, m.start()-110); e = min(len(text), m.end()+150)
            print("     ..." + text[s:e].replace("\n", " ") + "...")
