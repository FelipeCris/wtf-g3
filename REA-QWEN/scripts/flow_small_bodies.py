#!/usr/bin/env python3
"""flow_small_bodies.py - inspecciona cuerpos HTTP de djicdn (solo lectura, solo cabeceras en archivos grandes).

Uso: python -I flow_small_bodies.py <captures_dir> [cap_name ...]
Para cada cuerpo RESP distinto (por sha256) de *.djicdn.com: tamano, magic, primeros 96 B (hex),
entropia de los primeros 64 KiB, strings ASCII >= 6 dentro de los primeros 4 KiB, offsets de magic 'IM*H'/'PRak'.
Archivos > 1 MiB: SOLO se leen los primeros 64 KiB (no se carga el firmware completo).
"""
import json, os, sys, math, re, collections

CAPS = ['dji-originalfirm-install', 'dji-originalfirm-install2', 'dji-originalfirm-install3']


def entropy(b):
    if not b:
        return 0.0
    c = collections.Counter(b)
    n = len(b)
    return -sum(v / n * math.log2(v / n) for v in c.values())


def main():
    root = sys.argv[1]
    caps = sys.argv[2:] or CAPS
    done = set()
    for cap in caps:
        bodies = os.path.join(root, cap, 'mitm-bodies')
        for l in open(os.path.join(bodies, 'flows.jsonl'), encoding='utf-8'):
            r = json.loads(l)
            if r.get('kind') != 'response' or 'djicdn' not in r.get('host', '') or not r.get('body_file'):
                continue
            sha = r['body_sha256']
            if not sha:
                continue
            if sha in done:
                continue
            done.add(sha)
            fn = r['path'].split('?')[0].rsplit('/', 1)[1]
            p = os.path.join(bodies, r['body_file'])
            size = os.path.getsize(p)
            with open(p, 'rb') as f:
                head = f.read(65536)
            strs = re.findall(rb'[\x20-\x7e]{6,}', head[:4096])
            print(f'--- [{cap}] {fn}  size={size}  sha256={sha[:16]}..')
            print('  head96 :', head[:96].hex())
            print('  magic  :', head[:4], ' IM*H@0' if head[:4] == b'IM*H' else '',
                  ' PRak@0x40' if head[0x40:0x44] == b'PRak' else '')
            print(f'  entropy(first {len(head)}B)= {entropy(head):.3f}')
            print('  strings:', [s.decode() for s in strs[:12]])


if __name__ == '__main__':
    main()
