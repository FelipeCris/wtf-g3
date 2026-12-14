#!/usr/bin/env python3
"""DJI Assistant 2 WebSocket client (replicates app.asar build__ws.js / build__ws-v2.js).

Architecture:
  Electron UI --(WebSocket, AES-256-CBC encrypted JSON)--> DJIService.exe --(USB BULK)--> Goggles

Crypto (from build__utils.js / build__dass.js):
  - AES-256-CBC, IV = 16 zero bytes, PKCS7 padding, Base64 encoding
  - Request  : encrypt(JSON.stringify({CMD,SEQ,VALUE,...})) with secret_key_enc
  - Response : decrypt(base64) -> JSON.parse with secret_key_dec

Keys (decoded from obfuscated strings in build__dass.js via genrpivate):
  secret_key_enc = "‹keyvault:ws_secret_key_enc›"  (32 bytes, used to encrypt requests)
  secret_key_dec = "‹keyvault:ws_secret_key_dec›"  (32 bytes, used to decrypt responses)

Endpoints (build__ws.js module 931 / build__ws-v2.js, wsHost = ws://localhost:19870):
  /general                      -> canal de CONTROL (login, activación, add_device, uploads).
                                   NO expone get_file_list.
  /controller/p4_ext/<deviceID> -> ficheros/logs del dispositivo (get_file_list, download_data_file)
  /controller/flight_record/<deviceID>
  /export_flight_log/           -> get_file_list / get_log_list de logs de vuelo
  /developer_mode/              -> login + enable_adb["count"]  (lead para ADB vía WS)

CORRECCIÓN CLAVE (RE verificado 2026-12-04, app.asar DJI Assistant 2):
  - get_file_list NO existe en /general. La identidad del dispositivo va en la URL
    (sufijo = activeDevice.FILE, un handle que se obtiene primero vía /general con
    add_device_prepare + add_device, o la lista de dispositivos), NO en el JSON.
  - No hay mensaje de handshake WS automático: onopen solo habilita el envío.
  - Shape del mensaje difiere por versión del protocolo:
      v2: {"CMD","SEQ","VALUE":{"dir": "<ruta>"}}   (params anidados, minúsculas)
      v1: {"CMD","SEQ","DIR": "<ruta>"}             (params planos, MAYÚSCULAS)
    Si NO hay params, se OMITE VALUE por completo (enviar "VALUE":{} puede ser rechazado).
  - El resultado NO es un EVENT aparte: es una respuesta correlada por SEQ con el mismo CMD.
    Veredicto en obj["ERROR"]: v1 "SUCCESS"/"FAILURE"/"TIMEOUT"; v2 "success"/"failure".
    Si v2 no reconoce ERROR, sintetiza {error_type_code:1000} (el "1000" es error interno
    de la app, NO el close 1000 del WebSocket).
  - app.asar NO contiene strings blackbox/thirdparty/goggle: las rutas /blackbox/system/thirdparty
    son hipótesis externas; el host/path y el deviceID de las gafas deben confirmarse con
    una captura real del tráfico de las gafas.
"""
import asyncio
import base64
import json
import sys
import time

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives import padding

# Claves AES del WS local de DJI Assistant 2: NO viven en el repo. Se cargan del
# keyvault local (ver secrets/README.md); extrae las tuyas con:
#   python secrets/keyvault.py --extract-ws-keys <build__dass.js>
import os as _os
sys.path.insert(0, _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "..", "secrets"))
from keyvault import get as _kv_get
ENC_KEY = _kv_get("ws_secret_key_enc").encode()
DEC_KEY = _kv_get("ws_secret_key_dec").encode()
IV = b"\x00" * 16

try:
    import websockets
except ImportError:
    websockets = None


def aes_encrypt(plaintext: str, key: bytes = ENC_KEY) -> str:
    """AES-256-CBC encrypt, PKCS7, Base64 output. Matches utils.aes_encryption."""
    padder = padding.PKCS7(128).padder()
    padded = padder.update(plaintext.encode("utf-8")) + padder.finalize()
    enc = Cipher(algorithms.AES(key), modes.CBC(IV)).encryptor()
    ct = enc.update(padded) + enc.finalize()
    return base64.b64encode(ct).decode("ascii")


def aes_decrypt(b64data: str, key: bytes = DEC_KEY) -> str:
    """AES-256-CBC decrypt, Base64 input, PKCS7 unpad, UTF-8 output. Matches utils.aes_decryption."""
    ct = base64.b64decode(b64data)
    dec = Cipher(algorithms.AES(key), modes.CBC(IV)).decryptor()
    pt = dec.update(ct) + dec.finalize()
    unpadder = padding.PKCS7(128).unpadder()
    return (unpadder.update(pt) + unpadder.finalize()).decode("utf-8", errors="replace")


def _decrypt_with(b64data: str, key: bytes) -> str:
    ct = base64.b64decode(b64data)
    dec = Cipher(algorithms.AES(key), modes.CBC(IV)).decryptor()
    pt = dec.update(ct) + dec.finalize()
    unpadder = padding.PKCS7(128).unpadder()
    return (unpadder.update(pt) + unpadder.finalize()).decode("utf-8", errors="replace")


def roundtrip_check():
    """Verify both key paths round-trip with themselves.

    Protocol (build__dass.js):
      - Client -> Server: encrypt with secret_key_enc
      - Server -> Client: encrypt with secret_key_dec (client decrypts with secret_key_dec)
    So ENC_KEY and DEC_KEY are DIFFERENT; each must round-trip with itself.
    """
    msg = json.dumps({"CMD": "get_file_list", "SEQ": "test-001", "VALUE": {"dir": "/"}})

    # Request path (client encrypts with ENC_KEY; server decrypts with ENC_KEY)
    ct_enc = aes_encrypt(msg, ENC_KEY)
    assert _decrypt_with(ct_enc, ENC_KEY) == msg, "ENC_KEY roundtrip failed"
    print("[selftest] ENC_KEY roundtrip OK (request path)")
    print("  plaintext :", msg[:80], "...")
    print("  b64       :", ct_enc[:80], "...")

    # Response path (server encrypts with DEC_KEY; client decrypts with DEC_KEY)
    resp_msg = json.dumps({"EVENT": "get_file_list_result", "SEQ": "test-001", "VALUE": {"files": []}})
    ct_dec = aes_encrypt(resp_msg, DEC_KEY)
    assert aes_decrypt(ct_dec, DEC_KEY) == resp_msg, "DEC_KEY roundtrip failed"
    print("[selftest] DEC_KEY roundtrip OK (response path)")
    print("  b64       :", ct_dec[:80], "...")


class DJIWSClient:
    """Async WebSocket client for DJIService.exe."""

    def __init__(self, url="ws://localhost:19870/general", timeout=30.0):
        self.url = url
        self.timeout = timeout
        self._ws = None
        self._seq = 0
        self._pending = {}  # seq -> asyncio.Future

    def _next_seq(self):
        self._seq += 1
        return "seq_%d_%d" % (int(time.time() * 1000), self._seq)

    async def connect(self):
        if websockets is None:
            raise RuntimeError("websockets library not installed")
        self._ws = await websockets.connect(self.url, max_size=None, open_timeout=10)
        print("[ws] connected to", self.url)

    async def send_command(self, cmd: str, value=None, seq=None, wait=True, flat=False):
        """Envía un comando cifrado y (opcional) espera la respuesta correlada por SEQ.

        value: dict de parámetros. Si está vacío o es None se OMITE (no se manda "VALUE":{},
               que el app rechaza). flat=True usa el shape v1 (claves de primer nivel en
               MAYÚSCULAS, p.ej. {"CMD","SEQ","DIR":...}); flat=False usa v2 ({"VALUE":{...}}).
        """
        seq = seq or self._next_seq()
        payload = {"CMD": cmd, "SEQ": seq}
        if value:  # dict no vacío
            if flat:
                for k, v in value.items():
                    payload[k.upper()] = v
            else:
                payload["VALUE"] = value
        raw = json.dumps(payload)
        encrypted = aes_encrypt(raw)
        print("[ws] >> %s (%s)%s encrypted=%d chars" % (cmd, seq, " [flat/v1]" if flat else "", len(encrypted)))
        await self._ws.send(encrypted)

        if not wait:
            return None

        fut = asyncio.get_event_loop().create_future()
        self._pending[seq] = fut
        try:
            return await asyncio.wait_for(fut, self.timeout)
        finally:
            self._pending.pop(seq, None)

    async def _handle_message(self, msg):
        try:
            decrypted = aes_decrypt(msg)
            obj = json.loads(decrypted)
        except Exception as e:
            print("[ws] !! decrypt/parse failed:", e, "| raw[:80]=", msg[:80])
            return
        seq = obj.get("SEQ") or obj.get("seq")
        event = obj.get("EVENT")
        cmd = obj.get("CMD")
        err = obj.get("ERROR")
        verdict = ""
        if err is not None:
            # v1: SUCCESS/FAILURE/TIMEOUT ; v2: success/failure. 1000 = error interno app.
            verdict = " ERROR=%s%s" % (err, "" if str(err).upper() == "SUCCESS" else " (¿fallo?)")
        print("[ws] << EVENT=%s CMD=%s SEQ=%s%s" % (event, cmd, seq, verdict))
        print("      ", json.dumps(obj, ensure_ascii=False)[:400])
        # Resolve pending request if SEQ matches
        if seq and seq in self._pending:
            fut = self._pending[seq]
            if not fut.done():
                fut.set_result(obj)

    async def listen(self):
        print("[ws] listening for messages...")
        async for msg in self._ws:
            await self._handle_message(msg)

    async def close(self):
        if self._ws:
            await self._ws.close()
            self._ws = None
            print("[ws] closed")


async def demo():
    """Example: connect, request file list, listen for a bit."""
    client = DJIWSClient("ws://localhost:19870/general")
    await client.connect()
    # Start listener in background
    listen_task = asyncio.create_task(client.listen())
    try:
        # Request file list (root dir). VALUE shape from ws-v2.js get_file_list([dir])
        resp = await client.send_command("get_file_list", value={})
        print("[demo] response:", json.dumps(resp, ensure_ascii=False) if resp else "(timeout)")
    except asyncio.TimeoutError:
        print("[demo] timeout waiting for response")
    except Exception as e:
        print("[demo] error:", e)
    await asyncio.sleep(3)
    listen_task.cancel()
    await client.close()


WS_BASE = "ws://localhost:19870"


async def _drain(client, secs=1.5):
    await asyncio.sleep(secs)


async def _one_shot(host, cmd, value=None, flat=False, drain=2.0):
    """Conecta, envía UN comando y escucha unos segundos (una conexión por comando, porque
    DJIService cierra el WS con 1000 ante un comando desconocido)."""
    url = WS_BASE + host
    try:
        c = DJIWSClient(url)
        await c.connect()
        lt = asyncio.create_task(c.listen())
        try:
            resp = await c.send_command(cmd, value=value, flat=flat)
            tag = "%s%s" % (cmd, " [v1]" if flat else "")
            print("[%s] %s -> %s" % (host, tag, json.dumps(resp, ensure_ascii=False)[:400] if resp else "(sin respuesta sincrónica; mira EVENTs arriba)"))
        except Exception as e:
            print("[%s] %s error: %s" % (host, cmd, e))
        await _drain(c, drain)
        lt.cancel(); await c.close()
    except Exception as e:
        print("[%s] no se pudo conectar/operar: %s" % (host, e))


async def discover_general():
    """Sondea /general con sus comandos REALES (confirmados en build__ws.js):
    get_connect_status y refresh_device_status. OJO: /general NO expone login_status ni
    add_device_prepare (enviarlos hace que DJIService cierre con 1000). El handle del
    dispositivo (activeDevice.FILE) NO se consulta por WS: lo crea addDevice y se guarda en
    localStorage('devices') de la app. get_connect_status/refresh_device_status son la mejor
    vía para ver el estado del dispositivo ya conectado y, con suerte, su identificador."""
    print("=== /general: get_connect_status (sin params) ===")
    await _one_shot("/general", "get_connect_status", value=None, drain=2.0)
    print("\n=== /general: refresh_device_status QUICK (shape v1) ===")
    await _one_shot("/general", "refresh_device_status", value={"QUICK": True}, flat=True, drain=2.5)


async def probe(device_id=None):
    """Aplica el RE verificado: get_file_list vive en hosts de DISPOSITIVO con el deviceID
    en la URL, no en /general. Si se pasa device_id, prueba esos hosts; además prueba
    /export_flight_log/ y /developer_mode/ (que no requieren sufijo de deviceID).

    Uso: probe("<deviceID>")  — el deviceID = activeDevice.FILE visto en discover_general()."""
    # 1) Descubrimiento en el canal de control
    print("=== /general (control: login / alta de dispositivo) ===")
    await discover_general()

    # 2) Hosts que no necesitan deviceID en la URL
    for host, cmds in (("/export_flight_log/", ("get_file_list", "get_log_list")),
                       ("/developer_mode/", ("login_status",))):
        print("\n=== %s ===" % host)
        try:
            c = DJIWSClient(WS_BASE + host)
            await c.connect()
            lt = asyncio.create_task(c.listen())
            for cmd in cmds:
                for flat in (False, True):  # v2 anidado y v1 plano
                    try:
                        resp = await c.send_command(cmd, value=None, flat=flat)
                        print("[%s] %s (%s) -> %s" % (host, cmd, "v1" if flat else "v2",
                              json.dumps(resp, ensure_ascii=False)[:250] if resp else "(sin respuesta)"))
                    except Exception as e:
                        print("[%s] %s error: %s" % (host, cmd, e))
            await _drain(c)
            lt.cancel(); await c.close()
        except Exception as e:
            print("[%s] no se pudo conectar: %s" % (host, e))

    # 3) Hosts de dispositivo (requieren deviceID en la URL)
    if not device_id:
        print("\n[probe] Sin deviceID: omito /controller/p4_ext/<id> y /controller/flight_record/<id>.")
        print("        Ejecuta discover_general() y pásame el handle (activeDevice.FILE) para listarlos.")
        return
    for host in ("/controller/p4_ext/", "/controller/flight_record/"):
        url = WS_BASE + host + device_id
        print("\n=== %s%s ===" % (host, device_id))
        try:
            c = DJIWSClient(url)
            await c.connect()
            lt = asyncio.create_task(c.listen())
            # get_file_list con ambos shapes: v2 {"dir":"/"} y v1 {"DIR":"/"}
            for flat, params in ((False, {"dir": "/"}), (True, {"DIR": "/"})):
                try:
                    resp = await c.send_command("get_file_list", value=params, flat=flat)
                    print("[%s] get_file_list (%s) -> %s" % (host, "v1" if flat else "v2",
                          json.dumps(resp, ensure_ascii=False)[:300] if resp else "(sin respuesta)"))
                except Exception as e:
                    print("[%s] get_file_list error: %s" % (host, e))
            await _drain(c)
            lt.cancel(); await c.close()
        except Exception as e:
            print("[%s] no se pudo conectar: %s" % (host, e))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--selftest":
        roundtrip_check()
    elif len(sys.argv) > 1 and sys.argv[1] == "--discover":
        asyncio.run(discover_general())
    elif len(sys.argv) > 1 and sys.argv[1] == "--probe":
        extra = [a for a in sys.argv[2:] if not a.startswith("-")]
        asyncio.run(probe(device_id=(extra[0] if extra else None)))
    elif len(sys.argv) > 1 and sys.argv[1] == "--encrypt":
        # Encrypt a JSON string and print base64 (for manual injection / testing)
        print(aes_encrypt(sys.argv[2]))
    elif len(sys.argv) > 1 and sys.argv[1] == "--decrypt":
        # Decrypt a base64 string
        print(aes_decrypt(sys.argv[2]))
    else:
        print("Usage:")
        print("  dji_ws_client.py --selftest")
        print("  dji_ws_client.py --discover            (descubre el deviceID vía /general)")
        print("  dji_ws_client.py --probe [deviceID]    (lista hosts de fichero; con deviceID prueba p4_ext/flight_record)")
        print("  dji_ws_client.py --encrypt '<json>'")
        print("  dji_ws_client.py --decrypt '<base64>'")
        print("  (requiere DJIService.exe corriendo con el dispositivo conectado)")
        # Run demo only if explicitly requested via --demo
        if "-d" in sys.argv or "--demo" in sys.argv:
            asyncio.run(demo())
