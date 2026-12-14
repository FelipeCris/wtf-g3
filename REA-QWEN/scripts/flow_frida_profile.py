#!/usr/bin/env python3
"""flow_frida_profile.py - perfil de logs Frida + correlacion temporal con flows.jsonl (solo lectura).

Uso: python -I flow_frida_profile.py <captures_dir> [bucket_seconds=30]
Por captura imprime: procesos instrumentados; sockets a 127.0.0.1/::1:19870 (WS) y bytes recv; dumps
usb_write*/net_recv_* (solo metadatos: los .bin de frida/dumps NO existen en el arbol); escrituras
kernel32 WriteFile sobre libusb0 (grandes); y una tabla por buckets con:
   MITM djicdn bytes | WS recv bytes | dumps usb_write bytes | libusb0 WriteFile bytes
Limitacion verificada: los campos ioctl/inLen/outLen de DeviceIoControl parecen punteros (no sirven) y
el nombre 'device' de WriteFile se resuelve por tabla de handles sin CloseHandle -> solo fiable si dice libusb0.
"""
import json, os, sys, collections, datetime

CAPS = ['dji-originalfirm-install', 'dji-originalfirm-install2', 'dji-originalfirm-install3']
UTC = datetime.timezone.utc


def L(path):
    with open(path, encoding='utf-8', errors='replace') as f:
        for l in f:
            try:
                yield json.loads(l)
            except ValueError:
                pass


def T(ms):
    return datetime.datetime.fromtimestamp(ms / 1000, UTC).strftime('%H:%M:%S')


def main():
    root = sys.argv[1]
    B = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    for cap in CAPS:
        p = os.path.join(root, cap, 'frida', 'logs')
        print(f'\n===== {cap}')
        for r in L(os.path.join(p, 'process.jsonl')):
            if r.get('event') == 'frida_attached':
                print('  attached pid', r['pid'], r['label'].split('\\')[-1])
        # WS sockets
        ws = set(); conn = []
        recv = collections.Counter(); recv_t = []
        for r in L(os.path.join(p, 'net.jsonl')):
            d = r['data']
            if d['fn'] == 'connect' and d.get('port') == 19870:
                ws.add((r['pid'], d['socket'])); conn.append((r['ts'], r['pid'], d['socket']))
        for r in L(os.path.join(p, 'net.jsonl')):
            d = r['data']
            if d['fn'] == 'recv' and (r['pid'], d['socket']) in ws:
                recv[(r['pid'], d['socket'])] += d['n']; recv_t.append((r['ts'], d['n']))
        print(f'  WS(19870) connects={len(conn)}  first={T(conn[0][0]) if conn else None} last={T(conn[-1][0]) if conn else None}')
        print('  WS recv bytes por socket (top):', recv.most_common(5), ' total', sum(recv.values()))
        # dumps metadata
        usb = []; nrecv = collections.Counter(); nsz = collections.Counter()
        for r in L(os.path.join(p, 'dumps.jsonl')):
            if r['tag'].startswith('usb_write'):
                usb.append((r['ts'], r['size']))
            elif r['tag'].startswith('net_recv'):
                nrecv[r['tag']] += 1; nsz[r['tag']] += r['size']
        print(f'  dumps usb_write: n={len(usb)} bytes={sum(s for _, s in usb)}  '
              f'rango={T(usb[0][0]) if usb else None}..{T(usb[-1][0]) if usb else None}')
        print('  dumps net_recv por socket (n, bytes) top3:', [(k, nrecv[k], nsz[k]) for k, _ in nrecv.most_common(3)])
        lib = []
        for r in L(os.path.join(p, 'kernel32_usb.jsonl')):
            d = r['data']
            if d['fn'] == 'WriteFile' and 'libusb0' in str(d.get('device')):
                lib.append((r['ts'], r['pid'], d['len'], d['device'].split('\\')[-1]))
        print(f'  libusb0 WriteFile: n={len(lib)} bytes={sum(x[2] for x in lib)}')
        for x in lib:
            print('    ', T(x[0]), 'pid', x[1], x[3], 'len', x[2])
        # buckets
        flows = [json.loads(l) for l in open(os.path.join(root, cap, 'mitm-bodies', 'flows.jsonl'), encoding='utf-8')]
        mit = [(datetime.datetime.fromisoformat(r['ts']).timestamp() * 1000, r['body_bytes'])
               for r in flows if r.get('kind') == 'response' and 'djicdn' in r.get('host', '') and r.get('body_bytes')]
        allt = [t for t, _ in mit] + [t for t, _ in recv_t] + [t for t, _ in usb] + [x[0] for x in lib]
        t0 = int(min(allt) // 1000 // B * B)
        tab = collections.defaultdict(lambda: [0, 0, 0, 0])
        for t, n in mit: tab[int(t // 1000 - t0) // B][0] += n
        for t, n in recv_t: tab[int(t // 1000 - t0) // B][1] += n
        for t, n in usb: tab[int(t // 1000 - t0) // B][2] += n
        for t, _, n, _ in lib: tab[int(t // 1000 - t0) // B][3] += n
        print(f'  -- buckets de {B}s (UTC) : MITM_djicdn | WS_recv | usb_write_dumps | libusb0_WriteFile')
        for k in sorted(tab):
            a = tab[k]
            if any(a):
                print(f'   {T((t0 + k * B) * 1000)}  {a[0]:>11} {a[1]:>9} {a[2]:>10} {a[3]:>11}')


if __name__ == '__main__':
    main()
