#!/usr/bin/env python3
"""Runner de Frida para capturar la clave/IV AES-256 de DJILog.dll (LOGH).

Estrategia:
  1. Spawn o attach a DJIService_consumer.exe (el orquestador que carga DJILog.dll).
  2. Cargar frida_hook_logh_key.js, que espera la carga del módulo e instala hooks
     sobre Rijndael::init (FUN_10014390) y las 4 rutas crypto.
  3. Escribir cada captura (clave/IV) a un JSONL.

Uso:
  python logh_capture_key.py --spawn <path> DJIService_consumer.exe
  python logh_capture_key.py --attach <pid>

Salida:
  captures/logh_key_captured.jsonl (cada línea: {event, key, iv, ...})

Nota: el cifrado solo se dispara cuando DJIService escribe/serializa logs .enc.
Si el proceso no genera actividad crypto, no habrá capturas: hay que provocar la
operación (p. ej. exportar logs de las gafas) mientras el hook está activo.
"""
import argparse
import json
import sys
import time
from pathlib import Path

try:
    import frida
except ImportError:
    sys.exit("frida-py no disponible: pip install frida")

HOOK_JS = Path(__file__).with_name("frida_hook_logh_key.js")


def main():
    ap = argparse.ArgumentParser()
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--spawn", metavar="PATH", help="Ruta a DJIService_consumer.exe")
    g.add_argument("--attach", metavar="PID", type=int, help="PID existente")
    ap.add_argument("-o", "--out", default="captures/logh_key_captured.jsonl")
    ap.add_argument("-t", "--timeout", type=float, default=0, help="Segundos de captura (0=infinito)")
    args = ap.parse_args()

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)

    js_raw = HOOK_JS.read_text(encoding="utf-8")
    js = f"globalThis.__outPath = {json.dumps(str(out_path))};\n" + js_raw

    device = frida.get_local_device()
    if args.spawn:
        print(f"[*] Spawn: {args.spawn}", flush=True)
        proc = device.spawn([args.spawn])
    else:
        proc = args.attach
        print(f"[*] Attach PID: {proc}", flush=True)

    session = device.attach(proc)

    records = []

    def on_message(message, data):
        if message.get("type") == "send":
            payload = message.get("payload", {})
            if payload.get("type") == "logh_key":
                rec = payload.get("data", {})
                records.append(rec)
                with out_path.open("a", encoding="utf-8") as fh:
                    fh.write(json.dumps(rec) + "\n")
                print(f"[+] {rec.get('event')}: " +
                      (f"key={rec.get('key','')[:16]}... iv={rec.get('iv','')}"
                       if rec.get("event") == "rijndael_init" else json.dumps(rec)),
                      flush=True)
        elif message.get("type") == "error":
            print("[-] script error:", message.get("description"), flush=True)

    script = session.create_script(js)
    script.on("message", on_message)
    script.on("destroyed", lambda: print("[!] script destroyed", flush=True))
    script.load()
    if args.spawn:
        device.resume(proc)

    print("[*] Hooks cargados. Esperando actividad crypto (exportar logs para disparar)...")
    start = time.time()
    try:
        while True:
            time.sleep(1)
            if args.timeout and (time.time() - start) > args.timeout:
                break
    except KeyboardInterrupt:
        pass
    finally:
        print(f"[*] Cerrando. {len(records)} registros -> {out_path}")
        try:
            session.detach()
        except Exception:
            pass


if __name__ == "__main__":
    main()
