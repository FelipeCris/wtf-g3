# TODO — Pruebas que requieren las gafas conectadas (`e3t_zv902`)

> **Propósito:** Checklist operativa para ejecutar cuando haya acceso físico a las gafas.
> **Convención:** `[ ]` pendiente · `[x]` hecho · **Bloqueador:** gafas conectadas / estado específico.
> **Actualizado:** 2026-12-04 (auditoría: paso 0 pasivo, LOGH repriorizado, respaldo del par limpio, higiene Windows).
> **Nota:** No ejecutar nada contra el hardware sin autorización explícita de Felipe.

---

## 0. Paso pasivo previo (sin enviar nada a las gafas)

- [ ] Batería de las gafas cargada antes de cualquier sesión.
- [ ] Enumeración USB: `VID_2CA3`/`PID_0020`, interfaces presentes y **driver de cada una**, en especial `MI_04` (¿`libusb-win32` de Zadig o driver DJI/WinUSB?). `pnputil /enum-devices /connected` o Administrador de dispositivos. Registrar el resultado: resuelve parte de la incógnita abierta de `ADB_LOSS_DECISION.md` §6.
- [ ] **No aceptar actualizaciones de firmware** ofrecidas por DJI Assistant 2 ni por las gafas durante las sesiones: las OTAs analizadas tienen `antirollback="0"`, pero una versión futura podría cerrar el camino de ToolYa.
- [ ] Comprobar si el certificado `mitmproxy` sigue en `Cert:\CurrentUser\Root`; retirarlo al terminar cada sesión con MITM (`run-the third-party framework-opera.ps1 -RemoveMitmCertOnExit`).
- [ ] Para aislar la causa de la pérdida de ADB, al menos una sesión **sin** matar `adb` (`run-the third-party framework-opera.ps1 -KeepAdb`).

---

## A. Descifrado LOGH `.enc` — ⬇️ prioridad baja (corrección 2026-12-04)

> **Corrección:** el cifrado de estos `.enc` ocurre **en las gafas** (`liblog_util.so` + clave derivada en TEE vía `libamt_util.so`), no en `DJILog.dll` del PC. El hook Frida de A.1 probablemente **no** obtendrá su clave. Ver [LOGH_ENC_PROVENIENCE_AND_INVENTORY.md](temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md) §0. Además casi todos los `.enc` ya tienen copia legible en la baseline; solo falta el vuelo `S2Whole-0363`.
>
> **Antes de A.1:** decompilar en disco `log_init_encrypt_ctx` / `amt_get_derive_log_key` (0 riesgo). Con root en las gafas, la vía probable es derivar la clave en el propio dispositivo con los 16 B de `0x4c` de cada cabecera.

**Objetivo original:** Obtener la clave AES-256 (32 B) + IV (16 B) de runtime y descifrar `S2Whole-0363-01.log.enc` (61 MB) y `index.enc` (32 B payload).

**Estado:** Hook y descifrador verificados para `DJILog.dll` (PC). Opcional: ejecutar A.1 solo si la sesión ya tiene DJI Assistant abierto, para confirmar o descartar el uso de esa clave.

### A.1 Capturar clave/IV con Frida
- [ ] Conectar gafas + abrir `DJI Assistant 2` / `DJIService_consumer.exe` (para que cargue `DJILog.dll`).
- [ ] Ejecutar (con `DJI Assistant 2` abierto y buscando el PID de `DJIService_consumer.exe`):
  ```powershell
  cd <REPO_ROOT>
  # Opción completa (5 capas + LOGH integrado):
  powershell -ExecutionPolicy Bypass -File capture-kit\run-session.ps1 -Session "logh-01" -AttachPid <PID>
  # Opción ligera (solo clave LOGH):
  python REA-QWEN/scripts/logh_capture_key.py --attach <PID> -o captures/logh_key_captured.jsonl
  ```
- [ ] Provocar una exportación de logs (dispara `WriteLogToFile`→`rijndael_init`).
- [ ] Revisar `captures/logh_key_captured.jsonl` → extraer `key` (64 hex) e `iv` (32 hex).

### A.2 Descifrar los `.enc` pendientes
- [ ] Con la clave/IV capturadas:
  ```bash
  python REA-QWEN/scripts/logh_decrypt.py REA-QWEN/work/install1_enc_samples/index.enc -k <HEX32> -i <HEX16> -o index.dec --show
  python REA-QWEN/scripts/logh_decrypt.py REA-QWEN/work/install1_enc_samples/S2Whole-0363-01.log.enc -k <HEX32> -i <HEX16> -o flight0363.log --show
  ```
- [ ] Verificar que el vuelo `S2Whole-0363` aparece (no está en baseline `0482–0500`).
- [ ] Documentar el resultado (claves + contenido) y actualizar la sección 2 del doc LOGH.

### A.3 Si la captura falla (fallback)
- [ ] Análisis estático profundo de `DJIService_consumer.exe`: rastrear las llamadas virtuales al singleton `DJILogUiService` para encontrar dónde se deriva/pasa la clave AES.

---

## B. WebSocket local `DJIService.exe` (`ws://localhost:19870/general`) — P1.1

**Objetivo:** Verificar si el canal oficial permite listar/descargar rutas de `/blackbox/` (p. ej. `/blackbox/system/the third-party framework/`).

**Estado:** Cliente `REA-QWEN/scripts/dji_ws_client.py` listo (`--selftest` PASS). Claves WS AES-256-CBC verificadas (`ENC_KEY`/`DEC_KEY`, IV=0).

- [ ] Gafas conectadas + `DJIService.exe` corriendo.
- [ ] Ejecutar:
  ```bash
  python REA-QWEN/scripts/dji_ws_client.py --demo   # get_file_list + get_log_list
  ```
- [ ] Capturar respuestas JSON descifradas.
- [ ] Probar `download_file_list`, `export_log_list`, `download_data_file` contra rutas `/blackbox/...`.
- [ ] Documentar qué rutas expone y cuáles restringe.

---

## C. Estado físico y ADB post-flasheos

**Objetivo:** Verificar el estado actual de las gafas tras los 5 flasheos (`1600→0900→1000→1300→1400`) + 1 en `install3`.

- [ ] Conectar y verificar enumeración USB (`VID=0x2CA3`, `PID=0x0020`).
- [ ] Verificar si `toolya adb --yes` (DUML `cmd_id 0x64`) vuelve a habilitar ADB root (`uid=0`):
  ```bash
  <REPO_ROOT>\env\toolya\toolya.exe adb --yes
  adb shell "id; ls /blackbox/system/the third-party framework 2>/dev/null; ls /vendor/lib64 2>/dev/null"
  ```
- [ ] Si responde: **NO borrar nada** — tomar snapshot inmediato (`capture-kit/snapshot/snapshot.py`) para recuperar `pluginloaderd`, `core.the third-party frameworkbundle`, `font-engine`.
- [ ] Verificar si `/vendor` volvió a stock y si `/blackbox/system/the third-party framework/` persiste.

---

## D. Canales en vivo sobre the third-party framework (si sigue instalado) — P2

> **Contrato del frontend (✅ auditado):** ver THIRD-PARTY_FRONTEND_JS_AUDIT.md.
> Todos los jobs pasan por `POST /v1/me/companions/{id}/device-jobs` (`kind` = `sealed-core-bootstrap`, `sealed-core-update`, `sealed-plugin-*`, `device-reboot`, `core-removal`, `diagnostics-export`, etc.).
> Shell remoto: `POST /v1/me/companions/{id}/debug-support` (`open`/`close`/`shell`).
> Companion local: `http://127.0.0.1:17843/v1/pairing/discover`.
> Preflight ADB: instalación gestionada se bloquea con `adb-enabled` / `unsupported-usb-state`.

### D.1 Escaneo USB RNDIS (`192.168.60.2`)
- [ ] the third-party framework activo; escanear servicios TCP/UDP en la interfaz RNDIS.
- [ ] Probar `pluginloader-log-tcp` en `192.168.60.2:9077` (receptor RGB24 de `libgoggles_ui.so`).
- [ ] Documentar qué responde.

### D.2 RPCs / comandos de plugin y ADB
- [ ] El frontend usa `kind: "sealed-plugin-control"` (ex-`plugin-control`) con `plugin_id` + `command` namespaced (`provider.command`). Los comandos concretos llegan del hint `settings_providers` del companion — capturarlos en vivo.
- [ ] Verificar si existe un comando equivalente a `device.adb.*` (falló `toolya adb --yes`) dentro del catálogo de `settings_providers`.
- [ ] Invocar `diagnostics-export` (`kind`) y capturar el resultado.

### D.3 Shell remoto de soporte (`debug-support`) — alta prioridad
- [ ] Con companion conectado + cuenta `account.manage`: `POST /v1/me/companions/{id}/debug-support` con `{action: "open"}` → luego `{action: "shell", command: "..."}`.
- [ ] Ejecutar `id; adb status; ls /blackbox; logcat -d | head` para capturar estado/ADB/LOGH en vivo.
- [ ] Documentar `stdout`/`stderr`/`exit_code` y si expone rutas internas.

### D.4 Desinstalación oficial de the third-party framework (`core-removal`)
- [ ] Confirmar el payload real: `POST /v1/me/companions/{id}/device-jobs` con `{kind: "core-removal"}` (verificado en `app.js`).
- [ ] Requiere `removalReview` + step-up password. Capturar la fase de remoción.
- [ ] Verificar si libera ADB / expone `/blackbox` / permite luego `sealed-core-bootstrap`.

### D.5 Companion local (`127.0.0.1:17843`)
- [ ] Con companion abierto: `curl http://127.0.0.1:17843/v1/pairing/discover` (o inspeccionar el servidor) y mapear otras rutas del companion local.
- [ ] Verificar el estado (`waiting`/`detecting`/`pairing`/`paired`) y el `user_code`.

---

## E. Descifrado de the third-party framework `VARTD001` (bloqueado por TEE)

**Objetivo:** Descifrar `core` (2.52 MB) y `font-engine` (74.9 MB) cifrados con clave envuelta por TEE (`/dev/tee0` RTK).

**Nota:** Probablemente **no** descifrables offline sin el secreto efímero TEE. Requiere acceso live o el RTK extraído.

- [ ] Verificar si existe un RTK extraíble en vivo (`/dev/tee0`) durante el arranque/instalación.
- [ ] Intentar descifrado con `core.pub`/`packages.pub`/`recovery.pub` (ya descartado: son Ed25519 de verificación, no de descifrado).
- [ ] Documentar si es realmente bloqueado por hardware TEE.

---

## F. Captura completa del stream USB (P1.2 / parseo 100 %)

- [ ] Extender `usb_firmware_compare.py` para parsear el 100 % del stream de `I3` (311 MB) e `I1` (692 MB).
- [ ] Extraer `export_list.json` completo de `I1` y dumpear tramas `0x00/0x85`, `0x00/0x42`, `0x00/0x4F`, bloque `0x81 IN`.
- [ ] Comparar `libeagle_md_up.so`, `dji_sys`, librerías DUML/crypto de `01.00.1400` vs `01.00.1600`.

---

## Plan de sesión — 2 parejas disponibles (con the third-party framework + limpia)

> **Escenario confirmado (2026-11-29):** Hay una pareja **con the third-party framework** y una **limpia (sin the third-party framework)**.
> **Regla de seguridad:** NO ejecutar `core-removal` en la pareja con the third-party framework hasta terminar A/B/D, porque destruye el entorno.

### Fase 1 — Pareja CON the third-party framework (no destructivo)

> Paso 1.2/1.3 (LOGH) queda **opcional**: ver corrección en §A.
| Paso | Test | Comando / Acción |
|---|---|---|
| 1.1 | **C** Verificar estado/ADB | Conectar; `env\toolya\toolya.exe adb --yes`; `adb devices`; `adb shell "id; ls /blackbox/system/the third-party framework"`. Si responde → snapshot (`capture-kit/snapshot/snapshot.py`), NO borrar. |
| 1.2 | **A** Capturar clave LOGH | **Opción completa (recomendada, attach a proceso ya activo):** abrir `DJI Assistant 2`, localizar PID de `DJIService_consumer.exe` (`Get-Process DJIService_consumer`) y lanzar `powershell -ExecutionPolicy Bypass -File capture-kit\run-session.ps1 -Session "<nombre>" -AttachPid <PID>` — activa USBPcap + mitm + Procmon + **Frida recursivo con hijos** (`master.js` incluye hook LOGH `FUN_10014390` + 4 rutas + `libusb0_dji.dll`). Requiere **Administrador**. *(No usar `-Exe` directo con `DJIService_consumer.exe`: el spawn standalone falla; si usas `-Exe`, apunta a `DJI Assistant 2.exe`, teniendo en cuenta que si el servicio arranca vía SCM necesitas `-AttachPid`).* La clave queda en `captures\<sesión>\frida\logs\logh_key.jsonl`. **Opción rápida (solo clave):** `python REA-QWEN\scripts\logh_capture_key.py --attach <PID>`. Provocar exportación de logs para disparar `rijndael_init`. |
| 1.3 | **A** Descifrar | `python REA-QWEN\scripts\logh_decrypt.py REA-QWEN\work\install1_enc_samples\index.enc -k <KEY> -i <IV> --show` (y `S2Whole-0363-01.log.enc`). |
| 1.4 | **B** WS local | `python REA-QWEN\scripts\dji_ws_client.py --demo` (get_file_list / get_log_list / download contra `/blackbox/`). |
| 1.5 | **D.5** Companion local | `curl http://127.0.0.1:17843/v1/pairing/discover` + mapear otras rutas del servidor local. |
| 1.6 | **D.3** Shell remoto | Web the third-party framework (scope `account.manage`): `POST /v1/me/companions/{id}/debug-support` `{action:"open"}` → `{action:"shell", command:"id; adb status; ls /blackbox; logcat -d\|head"}`. Capturar `stdout`/`exit_code`. |
| 1.7 | **D.2** RPC/comandos | Capturar `settings_providers` en vivo (comandos namespaced). Probar `diagnostics-export`. Verificar si existe comando `adb.*`. |

### Fase 2 — Pareja LIMPIA (sin the third-party framework) — baseline propio + bootstrap

> **Restricción confirmada por Felipe (2026-12-04):** tras instalar the third-party framework **no hay ADB** (the third-party framework lo bloquea), así que un snapshot post-instalación por ADB **no es posible**. Por eso el baseline del par limpio debe tomarse **antes**, y lo posterior se observa por el canal oficial DJI (driver DJI / `DJIService.exe` / WS `:19870`) y por USB.
> `snapshots/baseline-20261124/` es de la **Unidad A**; no sirve como referencia "antes" del par limpio.

| Paso | Test | Comando / Acción |
|---|---|---|
| 2.0a | **Paso 0** | Repetir el paso pasivo §0 con este par (driver `MI_04`, versión de firmware, batería). |
| 2.0b | **Baseline par limpio** | Mientras ADB funcione (`toolya adb --yes`): baseline completo equivalente a D4 (mounts + 26 particiones raw) en `snapshots/baseline-<fecha>-unidadB/`. **Es la única oportunidad** de tener el "antes" de este par. |
| 2.0c | **Licencia** | Verificar en `/v1/me/core-installations` si hay token disponible (`has_available_token`) antes de iniciar; tras la Unidad A quedó `false` (`01_ESTADO_ACTUAL.md` §4.2.4). |
| 2.1 | **Bootstrap** | En the third-party framework web iniciar `sealed-core-bootstrap` (`kind: "sealed-core-bootstrap"` vía `POST .../device-jobs` o UI "the third-party framework setup"). Capturar la instalación completa (USB + MITM + Frida + logs), con `-KeepAdb` para observar cuándo y cómo se pierde ADB. |
| 2.2 | **Post-instalación (sin ADB)** | Inmediatamente después: enumeración USB/drivers (¿qué interfaces desaparecen?), `dji_ws_client.py --demo` (`get_file_list` / `download_file_list` sobre `/blackbox/system/the third-party framework/`) y exportación de logs vía DJI Assistant. Documentar qué expone el canal DJI. |
| 2.3 | **Comparar** | Comparar baseline 2.0b con lo recuperado en 2.2, y con la Unidad A. |

### Fase 3 — Remoción (destructivo, AL FINAL)
| Paso | Test | Comando / Acción |
|---|---|---|
| 3.1 | **Remoción** | En la pareja **con the third-party framework** (o en la limpia recién actualizada): `POST /v1/me/companions/{id}/device-jobs` `{kind:"core-removal"}` + review + step-up. Capturar la fase U. |
| 3.2 | **Verificar** | ¿Libera ADB? ¿Expone `/blackbox`? ¿Permite luego `sealed-core-bootstrap`? Snapshot post-remoción. |

> **Bloqueos físicos/externos:** Si `DJIService_consumer.exe` no arranca en la pareja con the third-party framework (falló el spawn standalone antes), la Fase 1.2 depende de que el companion se abra manualmente con las gafas conectadas. Si ADB no responde en 1.1, saltar a 1.2 (el LOGH no requiere ADB, solo el companion).

### Orden sugerido al tener acceso (resumen, revisado 2026-12-04)
1. **0** (pasivo: drivers USB, sin actualizar firmware, certificado MITM).
2. **C** (estado/ADB) — 5 min, define el estado. Si entra ADB: snapshot antes de nada.
3. **B** (WS DJI) + **D.5/D.3/D.2** (companion/shell/RPC). El shell `debug-support` pasa por servidores de the third-party framework y queda registrado allí: usar solo comandos de lectura.
4. **Par limpio:** baseline 2.0b → bootstrap → canal DJI post-instalación.
5. **Remoción** al final (destructivo).
6. **A** (LOGH, opcional tras decompilar `liblog_util.so`), **E / F** — según resultados.

## Artefactos listos para usar
| Tarea | Script / Herramienta |
|---|---|
| A (LOGH) | `capture-kit/run-session.ps1` (5 capas + LOGH integrado en `master.js`), `REA-QWEN/scripts/logh_capture_key.py`, `logh_decrypt.py` |
| B (WS) | `REA-QWEN/scripts/dji_ws_client.py` |
| C (ADB/snapshot) | `env/toolya/toolya.exe`, `capture-kit/snapshot/snapshot.py` |
| D (RNDIS/RPC/shell) | `REA-QWEN/scripts/usb_endpoint_survey.py`, `plb1_extract.py`; endpoint companion `127.0.0.1:17843`; ver THIRD-PARTY_FRONTEND_JS_AUDIT.md |
| F (USB parse) | `REA-QWEN/scripts/usb_firmware_compare.py`, `usb_ep85_extract_files.py` |
