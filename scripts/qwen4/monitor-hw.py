#!/usr/bin/env python3
"""Monitor de Qwen 4: sirve monitor.html y datos de GPU, RAM, proceso y enlace RPC.

Abrir http://127.0.0.1:8099/ en el PC. Con --lan, desde la Mac:
http://<nombre-del-PC>.local:8099/ (sin IP). Reenvia solo lecturas GET del
llama-server (/slots, /props, /v1/models, /metrics, /health) bajo /api.

Solo biblioteca estandar. Escucha en 127.0.0.1 y no necesita conocer la IP
del PC ni de la Mac: el enlace RPC se descubre leyendo las conexiones TCP
establecidas del proceso llama-server.

Coste: un unico nvidia-smi en modo bucle (-lms) en vez de lanzar un proceso
por muestra, y netstat/tasklist cada 5 s. Atiende un JSON pequeno en /hw.

Uso:  python scripts/qwen4/monitor-hw.py [--port 8099] [--server-port 8080]
"""
from __future__ import annotations

import argparse
import csv
import ctypes
import io
import json
import socket
import subprocess
import urllib.error
import urllib.request
from pathlib import Path
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

NO_WINDOW = 0x08000000 if sys.platform == "win32" else 0
STATE: dict = {"gpu": [], "ram": None, "proc": None, "rpc": [], "errors": {}}
LOCK = threading.Lock()


def _set(key: str, value) -> None:
    with LOCK:
        STATE[key] = value
        STATE["ts"] = time.time()


def _err(key: str, msg: str | None) -> None:
    with LOCK:
        if msg:
            STATE["errors"][key] = msg
        else:
            STATE["errors"].pop(key, None)


GPU_FIELDS = ("index", "name", "mem_used_mib", "mem_total_mib", "util_pct",
              "mem_util_pct", "temp_c", "power_w", "power_limit_w", "sm_clock_mhz")


def gpu_loop(interval_ms: int) -> None:
    query = ("index,name,memory.used,memory.total,utilization.gpu,utilization.memory,"
             "temperature.gpu,power.draw,power.limit,clocks.sm")
    while True:
        try:
            proc = subprocess.Popen(
                ["nvidia-smi", f"--query-gpu={query}", "--format=csv,noheader,nounits",
                 f"-lms={interval_ms}"],
                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                creationflags=NO_WINDOW)
            _err("gpu", None)
            batch: list[dict] = []
            for line in proc.stdout:  # type: ignore[union-attr]
                parts = [p.strip() for p in line.split(",")]
                if len(parts) != len(GPU_FIELDS):
                    continue
                row: dict = {}
                for k, v in zip(GPU_FIELDS, parts):
                    if k == "name":
                        row[k] = v
                    else:
                        try:
                            row[k] = float(v)
                        except ValueError:
                            row[k] = None
                if not row["index"]:  # GPU 0 abre una muestra nueva
                    batch = []
                batch.append(row)
                _set("gpu", list(batch))
            proc.wait()
        except FileNotFoundError:
            _err("gpu", "nvidia-smi no encontrado")
            return
        except Exception as exc:  # noqa: BLE001
            _err("gpu", repr(exc))
        time.sleep(5)


class MEMORYSTATUSEX(ctypes.Structure):
    _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]


def read_ram() -> dict | None:
    if sys.platform != "win32":
        return None
    st = MEMORYSTATUSEX()
    st.dwLength = ctypes.sizeof(MEMORYSTATUSEX)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
        return None
    gib = 1024 ** 3
    return {"total_gib": st.ullTotalPhys / gib, "avail_gib": st.ullAvailPhys / gib,
            "load_pct": st.dwMemoryLoad,
            "commit_total_gib": st.ullTotalPageFile / gib,
            "commit_avail_gib": st.ullAvailPageFile / gib}


def _run(cmd: list[str]) -> str:
    return subprocess.run(cmd, capture_output=True, text=True, timeout=10,
                          creationflags=NO_WINDOW, errors="replace").stdout


def find_server_pid(server_port: int) -> int | None:
    for line in _run(["netstat", "-ano", "-p", "tcp"]).splitlines():
        cols = line.split()
        if len(cols) >= 5 and cols[1].endswith(f":{server_port}") and cols[3] in ("LISTENING", "ESCUCHANDO"):
            return int(cols[4])
    return None


def slow_loop(server_port: int, interval: float) -> None:
    while True:
        try:
            _set("ram", read_ram())
            pid = find_server_pid(server_port)
            proc = None
            rpc: list[dict] = []
            if pid:
                out = _run(["tasklist", "/fi", f"PID eq {pid}", "/fo", "csv", "/nh"])
                row = next(csv.reader(io.StringIO(out)), None)
                if row and len(row) >= 5:
                    mem_kb = int("".join(ch for ch in row[4] if ch.isdigit()) or 0)
                    proc = {"pid": pid, "name": row[0], "working_set_gib": mem_kb / 1024 ** 2}
                for line in _run(["netstat", "-ano", "-p", "tcp"]).splitlines():
                    cols = line.split()
                    if len(cols) < 5 or cols[4] != str(pid):
                        continue
                    if cols[3] not in ("ESTABLISHED", "ESTABLECIDO"):
                        continue
                    remote = cols[2]
                    if remote.startswith("127.") or remote.startswith("[::1]"):
                        continue  # clientes HTTP locales
                    rpc.append({"local": cols[1], "remote": remote})
            _set("proc", proc)
            _set("rpc", rpc)
            _err("slow", None)
        except Exception as exc:  # noqa: BLE001
            _err("slow", repr(exc))
        time.sleep(interval)


HTML_PATH = Path(__file__).with_name("monitor.html")
# Solo lecturas del llama-server; nunca se reenvian inferencias ni POST.
PROXY_OK = {"/slots", "/props", "/v1/models", "/metrics", "/health"}
SERVER = "http://127.0.0.1:8080"


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        path = self.path.split("?")[0]
        if path in ("/", "/index.html", "/monitor.html"):
            self._send(200, HTML_PATH.read_bytes(), "text/html; charset=utf-8")
        elif path == "/hw":
            with LOCK:
                body = json.dumps(STATE).encode()
            self._send(200, body, "application/json")
        elif path.startswith("/api/") and path[4:] in PROXY_OK:
            try:
                with urllib.request.urlopen(SERVER + path[4:], timeout=5) as r:
                    self._send(r.status, r.read(), r.headers.get("Content-Type", "application/json"))
            except urllib.error.HTTPError as e:
                self._send(e.code, e.read(), "application/json")
            except Exception:  # noqa: BLE001  servidor caido o sin respuesta
                self._send(502, b'{"error":"llama-server sin respuesta"}', "application/json")
        else:
            self._send(404, b"{}", "application/json")

    def log_message(self, *_args) -> None:  # silencio: sin E/S por peticion
        pass


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8099)
    ap.add_argument("--server-port", type=int, default=8080)
    ap.add_argument("--gpu-ms", type=int, default=2000)
    ap.add_argument("--slow-s", type=float, default=5.0)
    ap.add_argument("--lan", action="store_true",
                    help="escuchar tambien en la red local (para abrir el monitor desde la Mac)")
    args = ap.parse_args()
    global SERVER
    SERVER = f"http://127.0.0.1:{args.server_port}"
    threading.Thread(target=gpu_loop, args=(args.gpu_ms,), daemon=True).start()
    threading.Thread(target=slow_loop, args=(args.server_port, args.slow_s), daemon=True).start()
    srv = ThreadingHTTPServer(("0.0.0.0" if args.lan else "127.0.0.1", args.port), Handler)
    print(f"Monitor: http://127.0.0.1:{args.port}/  (Ctrl+C para salir)")
    if args.lan:
        print(f"Desde la Mac: http://{socket.gethostname()}.local:{args.port}/  (nombre del PC, no IP)")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
