import re

def js_unescape(s):
    # JS unescape: %XX -> byte XX; leave other chars. Returns bytes.
    out = bytearray()
    i = 0
    while i < len(s):
        if s[i] == '%' and i+2 < len(s)+1 and i+2 < len(s):
            hexpart = s[i+1:i+3]
            if all(c in '0123456789abcdefABCDEF' for c in hexpart):
                out.append(int(hexpart, 16))
                i += 3
                continue
        out.append(ord(s[i]) & 0xFF)
        i += 1
    return bytes(out)

def decode_chunk(chunk_bytes, idx):
    # r[0] = c[0] - len - (2*idx+1)
    # r[n] = c[n] - r[n-1]
    if not chunk_bytes:
        return b''
    r = bytearray()
    prev = chunk_bytes[0] - len(chunk_bytes) - (2*idx+1)
    r.append(prev & 0xFF)
    for n in range(1, len(chunk_bytes)):
        val = (chunk_bytes[n] - r[n-1]) & 0xFF
        r.append(val)
    return bytes(r)

def decode_key(obf):
    parts = obf.split('*$')
    out = bytearray()
    for i, part in enumerate(parts):
        raw = js_unescape(part)
        dec = decode_chunk(raw, i)
        out.extend(dec)
    return bytes(out)

enc_obf = "m%9Dl%99%CB%C9%CA%96*$%3C%97%9Fojfim*$F%9B%C6%9Cj%95%C4%91*$Hq%9C%95din%9E"
dec_obf = "n%9Dn%97%C2%C5%C5%94*$%3F%9A%9Cmnlgk*$%3D%92%C3%97h%97%CB%99*$Fi%98%96bjq%9F"

enc = decode_key(enc_obf)
dec = decode_key(dec_obf)

print("ENC key (%d bytes): %s" % (len(enc), enc.hex()))
print("  repr: %r" % enc.decode('latin1'))
print("DEC key (%d bytes): %s" % (len(dec), dec.hex()))
print("  repr: %r" % dec.decode('latin1'))

# Verify: each should be 32 bytes (AES-256) for aes-256-cbc
print("enc len ok (32):", len(enc)==32)
print("dec len ok (32):", len(dec)==32)
