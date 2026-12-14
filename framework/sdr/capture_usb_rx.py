#!/usr/bin/env python3
"""Captura ACOTADA del flujo USB de RX del analogico v2 en las DJI Goggles 3.

Se adjunta por PID al proceso `thirdparty-analog-host --reader` ya vivo (NO lo lanza
ni sigue a sus hijos: ese modo minimo es el que no rompio el video en la traza 4),
carga `frida_usb_rx_dump.js`, espera a juntar N volcados o -Seconds, se desengancha
y hace `adb pull` de la carpeta de volcado.

Requiere frida-server corriendo en las gafas: usar antes
  Trace-ThirdPartyAnalog.ps1 -Phase setup
y al terminar
  Trace-ThirdPartyAnalog.ps1 -Phase stop

Uso:
  python -I framework/sdr/capture_usb_rx.py --adb <adb.exe> --seconds 20 \
         --max-dumps 200 --out framework/sdr/build/usbrx

Solo lectura en el objetivo (el .js solo lee memoria y escribe en /data/local/tmp).
No sube los .bin a git: el script los deja en una carpeta ignorada.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_JS = os.path.join(HERE, 'frida_usb_rx_dump.js')
DEV_OUT = '/data/local/tmp/usbrx'


def adb(adb_path: str, *args: str, timeout: float = 30.0) -> str:
    p = subprocess.run([adb_path, *args], capture_output=True, text=True, timeout=timeout)
    return (p.stdout or '').strip()


def reader_pid(adb_path: str) -> int | None:
    out = adb(adb_path, 'shell',
              "ps -A -o PID,ARGS | grep 'thirdparty-analog-host --reader' | grep -v grep")
    for line in out.splitlines():
        parts = line.split(None, 1)
        if parts and parts[0].isdigit():
            return int(parts[0])
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--adb', required=True)
    ap.add_argument('--js', default=DEFAULT_JS)
    ap.add_argument('--seconds', type=float, default=20.0)
    ap.add_argument('--max-dumps', type=int, default=200)
    ap.add_argument('--ep', default='0x88')
    ap.add_argument('--out', default=os.path.join(HERE, 'build', 'usbrx'))
    ap.add_argument('--pid', type=int, default=0, help='forzar PID del lector')
    a = ap.parse_args()

    try:
        import frida
    except ImportError:
        print('ERROR: falta el modulo frida en el PC (pip install frida==17.27.5)', file=sys.stderr)
        return 2

    pid = a.pid or reader_pid(a.adb)
    if not pid:
        print('ERROR: no encuentro "thirdparty-analog-host --reader". Entra al analogico y deja video antes de lanzar.',
              file=sys.stderr)
        return 3
    print(f'[rx] objetivo: thirdparty-analog-host --reader pid={pid}')

    import json
    dev = frida.get_usb_device(timeout=10)
    sess = dev.attach(pid)
    cfg = {'epMatch': int(a.ep, 0), 'maxDumps': a.max_dumps}
    with open(a.js, 'r', encoding='utf-8') as f:
        src = 'globalThis.RX_CFG = %s;\n' % json.dumps(cfg) + f.read()

    last = {'seq': 0, 'dumped': 0}
    os.makedirs(a.out, exist_ok=True)
    man = open(os.path.join(a.out, 'manifest.txt'), 'w', encoding='utf-8')

    def on_message(msg, data):
        if msg.get('type') == 'send':
            p = msg.get('payload') or {}
            if p.get('t') == 'dump' and data is not None:
                fn = os.path.join(a.out, 'rx-%d-%d.bin' % (p.get('seq', 0), p.get('actual', 0)))
                with open(fn, 'wb') as bf:
                    bf.write(data)
                man.write('%d\t%d\tep=0x%x\tstatus=%d\tactual=%d\tsaved=%d\n' % (
                    p.get('seq', 0), int(time.time() * 1000), p.get('ep', 0),
                    p.get('status', 0), p.get('actual', 0), len(data)))
                man.flush()
            elif p.get('t') == 'rate':
                last['seq'] = p.get('seq', last['seq'])
                last['dumped'] = p.get('dumped', last['dumped'])
                print(f"[rx] {p.get('urbs_s')} urb/s  {p.get('bytes_s')} B/s  "
                      f"seq={p.get('seq')} dumped={p.get('dumped')} tot={p.get('tot')}")
            elif p.get('t') == 'ready':
                print(f"[rx] gancho listo en ep=0x{p.get('ep'):x}")
        elif msg.get('type') == 'error':
            print('[rx][js-error] ' + msg.get('description', ''), file=sys.stderr)

    script = sess.create_script(src, runtime='qjs')
    script.on('message', on_message)
    script.load()

    t0 = time.time()
    try:
        while time.time() - t0 < a.seconds:
            time.sleep(0.5)
            try:
                st = script.exports_sync.status()
                if st and st.get('dumped', 0) >= a.max_dumps:
                    print('[rx] alcanzado max-dumps; cierro.')
                    break
            except Exception:
                pass
    except KeyboardInterrupt:
        print('[rx] Ctrl+C')
    finally:
        try:
            st = script.exports_sync.flush()
            print(f'[rx] final: seq={st.get("seq")} dumped={st.get("dumped")} totBytes={st.get("totBytes")}')
        except Exception:
            pass
        try:
            script.unload()
        except Exception:
            pass
        try:
            sess.detach()
        except Exception:
            pass
        try:
            man.close()
        except Exception:
            pass

    print(f'[rx] guardado en {a.out}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
