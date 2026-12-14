"""
mitm_addon.py — Addon de mitmproxy para thirdparty-companion (Fase C / D3).

- Guarda cada body (request/response) en mitm-bodies/ con nombre legible.
- Escribe un JSONL de resumen por flow (host, path, status, tamaños, hash).
- Log de conexiones y TLS errores (para detectar si el relay usa rustls y rechaza la CA).

Uso:
  mitmdump --mode proxy -p 8080 -w flows.flow --set flow_detail=3 -s mitm_addon.py --set savedir=<outdir>/mitm
"""
import hashlib
import json
import os
import time
from datetime import datetime, timezone
from pathlib import Path

try:
    from mitmproxy import http as mhttp
except ImportError:
    mhttp = None

BODIES_DIR = Path(os.environ.get("THIRDPARTY_MITM_SAVEDIR", "mitm-bodies"))
LOG_PATH = BODIES_DIR / "flows.jsonl"

_INVALID_FN = '<>:"|?*\n\r\t'


def _safe_path_component(p: str) -> str:
    """Elimina query y sanitiza path para uso seguro en nombres de archivo."""
    path_only = p.split('?', 1)[0]
    comp = path_only.replace('/', '_').replace('\\', '_')
    for ch in _INVALID_FN:
        comp = comp.replace(ch, '_')
    return comp[:60] or 'root'


class ThirdPartyAddon:
    def __init__(self):
        BODIES_DIR.mkdir(parents=True, exist_ok=True)
        self.count = 0
        print(f"[addon] bodies dir = {BODIES_DIR.resolve()}", flush=True)

    def _log(self, obj):
        obj["ts"] = datetime.now(timezone.utc).isoformat()
        with open(LOG_PATH, "a", encoding="utf-8") as f:
            f.write(json.dumps(obj, ensure_ascii=False, default=str) + "\n")

    def request(self, flow):
        req = flow.request
        self.count += 1
        query = req.path.split('?', 1)[1] if '?' in req.path else ''
        fname = f"{self.count:04d}_REQ_{req.host}_{req.port}_{_safe_path_component(req.path)}.bin"
        body = (req.get_content() if hasattr(req, 'get_content') else getattr(req, 'raw_body', None)) or b""
        (BODIES_DIR / fname).write_bytes(body)
        self._log({
            "kind": "request",
            "id": self.count,
            "method": req.method,
            "host": req.host,
            "port": req.port,
            "path": req.path,
            "query": query,
            "headers": dict(req.headers),
            "body_bytes": len(body),
            "body_sha256": hashlib.sha256(body).hexdigest() if body else None,
            "body_file": fname,
        })
        print(f"[req] {req.method} {req.host}{req.path} ({len(body)}B)", flush=True)

    def response(self, flow):
        req = flow.request
        resp = flow.response
        if resp is None:
            return
        self.count += 1
        query = req.path.split('?', 1)[1] if '?' in req.path else ''
        fname = f"{self.count:04d}_RESP_{req.host}_{req.port}_{_safe_path_component(req.path)}.bin"
        body = (resp.get_content() if hasattr(resp, 'get_content') else getattr(resp, 'raw_body', None)) or b""
        (BODIES_DIR / fname).write_bytes(body)
        self._log({
            "kind": "response",
            "id": self.count,
            "status": resp.status_code,
            "host": req.host,
            "port": req.port,
            "path": req.path,
            "query": query,
            "headers": dict(resp.headers),
            "body_bytes": len(body),
            "body_sha256": hashlib.sha256(body).hexdigest() if body else None,
            "body_file": fname,
            "duration_ms": (flow.response.timestamp_end - flow.request.timestamp_start) * 1000 if flow.response.timestamp_end else None,
        })
        print(f"[resp] {resp.status_code} {req.host}{req.path} ({len(body)}B)", flush=True)

    def error(self, flow):
        self._log({
            "kind": "error",
            "error": flow.error,
            "host": getattr(flow.request, "host", None),
        })
        print(f"[err] {flow.error}", flush=True)

    def tls_clienthello(self, data):
        try:
            sni = data.client_hello.server_name
            print(f"[tls] ClientHello SNI={sni} alpn={data.client_hello.alpn_protocols}", flush=True)
            self._log({"kind": "tls_clienthello", "sni": sni, "alpn": data.client_hello.alpn_protocols})
        except Exception as e:
            print(f"[tls-err] {e}", flush=True)


addons = [ThirdPartyAddon()]
