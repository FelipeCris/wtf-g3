#!/usr/bin/env python3
"""flow_cfg_manifest.py - parsea los manifiestos CNFG (*.pro.cfg.sig) y cabeceras IM*H de djicdn.

Solo lectura. Para archivos grandes lee unicamente el encabezado (<= 4 KiB) y NO calcula hashes
del cuerpo; la verificacion de integridad se hace comparando ETag / Content-MD5 de la respuesta
HTTP con el md5 declarado en el manifiesto (sin leer el firmware completo).

Uso: python -I flow_cfg_manifest.py <captures_dir>
"""
import json, os, struct, sys, base64
import xml.etree.ElementTree as ET

CAPS = ['dji-originalfirm-install', 'dji-originalfirm-install2', 'dji-originalfirm-install3']


def txt(b):
    return b.rstrip(b'\0').decode('ascii', 'replace')


def imh_header(head):
    """Campos segun layout ya usado en imh_inventory.py (IM*H v2, 0xC0 bytes fijos)."""
    size =struct.unpack_from('<I', head, 0x08)[0]
    header_size, sig_size, payload_size, target_size = struct.unpack_from('<4I', head, 0x10)
    return {
        'size': size, 'header_size': header_size, 'sig_size': sig_size,
        'payload_size': payload_size, 'target_size': target_size,
        'auth_id': txt(head[0x28:0x2C]), 'enc_id': txt(head[0x2C:0x30]),
        'name': txt(head[0x40:0x60]), 'type': txt(head[0x60:0x64]),
        'version_raw': head[0x64:0x68][::-1].hex(), 'date_raw': head[0x68:0x6C][::-1].hex(),
        'chunk_count': struct.unpack_from('<I', head, 0x9C)[0],
    }


def main():
    root = sys.argv[1]
    modules = {}   # (cap, formal) -> modules
    http = {}      # filename -> dict(etag, content_md5, status, range, size, caps)
    for cap in CAPS:
        bodies = os.path.join(root, cap, 'mitm-bodies')
        for l in open(os.path.join(bodies, 'flows.jsonl'), encoding='utf-8'):
            r = json.loads(l)
            if r.get('kind') != 'response' or 'terra-2' not in r.get('host', '') or not r.get('body_file'):
                continue
            fn = r['path'].split('?')[0].rsplit('/', 1)[1]
            h = {k.lower(): v for k, v in r['headers'].items()}
            e = http.setdefault(fn, {'etag': h.get('etag', '').strip('"').lower(),
                                     'cmd5': base64.b64decode(h['content-md5']).hex() if 'content-md5' in h else None,
                                     'status': set(), 'range': h.get('content-range'),
                                     'size': r['body_bytes'], 'caps': set(),
                                     'obj': r['path'].split('/')[2], 'lastmod': h.get('last-modified')})
            e['status'].add(r['status']); e['caps'].add(cap[-1] if cap[-1].isdigit() else '1')
            if fn.endswith('.cfg.sig'):
                with open(os.path.join(bodies, r['body_file']), 'rb') as f:
                    d = f.read()
                hd = imh_header(d)
                i, j = d.find(b'<?xml'), d.rfind(b'</dji>')
                doc = ET.fromstring(d[i:j + 6])
                rel = doc.find('device/firmware/release')
                mods = [dict(m.attrib, filename=(m.text or '').strip()) for m in rel.findall('module')]
                modules[fn] = {'hdr': hd, 'release': dict(rel.attrib), 'mods': mods,
                               'xml_off': i, 'xml_len': j + 6 - i}
    print('### MANIFIESTOS (cfg.sig)')
    for fn, m in sorted(modules.items()):
        rl = m['release']
        print(f"\n{fn}  hdr={m['hdr']}  xml@{m['xml_off']} len={m['xml_len']}")
        print(f"  release={rl['version']} antirollback={rl['antirollback']}({rl['antirollback_ext']}) "
              f"enforce={rl['enforce']} enforce_time={rl['enforce_time']} from={rl['from']} expire={rl['expire']}")
        for x in m['mods']:
            f = http.get(x['filename'])
            chk = '(no descargado en estas capturas)'
            if f:
                chk = ('ETag==md5_manifiesto' if f['etag'] == x['md5'] else 'ETag!=md5') + \
                      ('' if f['cmd5'] is None else (' ContentMD5==' + str(f['cmd5'] == x['md5'])))
            print(f"  mod {x['id']} {x['name']:<11} v{x['version']:<12} size={x['size']:>10} "
                  f"order={x['order']} upg_order={x['upgrade_order']} center={x['is_upgrade_center']} "
                  f"lib={x['op_lib_name']} prama1={x['com_prama1']} md5={x['md5']} md5_unsign={x['md5_unsign']} "
                  f"file={x['filename']} -> {chk}")
    print('\n### OBJETOS .fw.sig (HTTP)')
    for fn, f in sorted(http.items()):
        if fn.endswith('.fw.sig'):
            print(fn, f['obj'], 'status', sorted(f['status']), 'size', f['size'], 'range', f['range'],
                  'etag', f['etag'], 'lastmod', f['lastmod'], 'caps', sorted(f['caps']))


if __name__ == '__main__':
    main()
