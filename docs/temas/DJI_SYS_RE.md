# RE — `dji_sys` (PerformanceManagerService + servicio de sistema DJI)

> **Fecha:** 2026-11-26 · **Fase:** 4.1 (RE estática) · **Veredicto:** `✅ Confirmado`
> **Método:** ELF + exports/imports + strings con `pyelftools`. Sin hardware.
> **Fuente:** `REA-QWEN/work/ota_rootfs/01.00.1400/extracted/dji_sys` (1,718,432 B, AArch64).
> **Nota:** Es el binario que **varía entre versiones OTA** (1718464→1718464→1718472→1718432 B en 0900→1400).

---

## 1. Identidad

`dji_sys` **no es parte del stack OTA** (`libeagle`/`libupgrade_*`). Es el **servicio de sistema central de DJI** que ejecuta:
- **`PerformanceManagerService`** (`PerfManagerService`) — el manager de hints de rendimiento (`android::perfmgr`).
- **HAL/DUSS para GPS** (`duss_hal_gps_*`, `sec_tee_encrypt_and_sign_gog_gps`).
- **Comunicación USB** (`usbsocket_*`, `init_libusb`, `libusb.so`).
- **Autenticación challenge-response** (protocolo `a100x` / `bECC` / `uECC`).

> **Relevancia directa:** Esto aloja el vector RCE documentado en `docs/INDEX.md` (`sys_perf` / `android::perfmgr` / `ktop.log`).

---

## 2. Performance Manager (el vector RCE)

Imports/strings confirman que `dji_sys` **registra y ejecuta** el servicio de rendimiento:

| Símbolo / String | Rol |
|---|---|
| `PerformanceManagerService`, `PerfManagerService` | Nombre del servicio registrado |
| `android::perfmgr::HintManager::DoHint / EndHint / GetFromJSON / DumpToFd` | API pública de hints |
| `android::perfmgr::NodeLooperThread::Stop` | Hilo looper interno |
| `/system/etc/powerhint.json` | Configuración de hints |
| `performance init module=%d, hintName=%s, capability=%d` | Log de inicialización |
| `requestPerfCapability`, `requestSystemPerfLevel`, `doHint`, `endAllHint` | Operaciones de rendimiento |
| `libperfmgr.so` | Librería del framework de rendimiento |

> **Hipótesis:** El exploit RCE (`sys_perf`) interactúa con este servicio para forzar estados de rendimiento/energía (posiblemente para desactivar protecciones o mantener el dispositivo despierto durante la inyección). Requiere validación dinámica (Fase 3).

---

## 3. Capas funcionales (por imports)

### 3.1 USB / Comunicación
- `init_libusb`, `usbsocket_create_handle`, `usbsocket_init`, `usbsocket_is_conn`, `usbsocket_send`, `libusb.so`.
- **Interpretación:** `dji_sys` habla USB directamente (probablemente el canal hacia la cámara/the third-party framework o el puerto de debug).

### 3.2 GPS / DUSS HAL / TEE
- `duss_hal_attach_gps`, `duss_hal_detach_gps`, `duss_hal_gps_get_gnss_sv_status`, `duss_hal_gps_get_location`, `duss_hal_gps_get_status`.
- `sec_tee_encrypt_and_sign_gog_gps` — firma/cifrado de datos GPS en TEE (Trusted Execution Environment).

### 3.3 Autenticación (challenge-response)
- **A100x:** `a100x_v1_challenge`, `a100x_v1_verify_response`, `a100x_generateChallenge`, `a100x_verifyResponse`, `a100x_decompressCert`, `a100x_verifyDERSig`.
- **bECC / uECC:** `bECC_generateChallenge`, `bECC_verifyResponse`, `uECC_verify` (3436 B — verificación ECDSA/Ed25519).
- **TLS/SSL:** `SSL_read/write/verify`, `RSA_verify`, `SHA256_hash`.

### 3.4 Cifrado
- `dji_aes_ccm_init/setkey/encrypt_and_tag/auth_decypt` — AES-CCM (autenticación + cifrado).
- `sha224_init/update/final`, `md5_append/finish`.

### 3.5 Ejecución de comandos
- **`popen`**, **`system`** — capacidad de ejecutar shell commands (similar al `popen_run_cmd_and_log` del motor OTA).
- `__register_atfork` — maneja fork (posiblemente para spawn de procesos).

### 3.6 Conexión con OTA
- `dji_upgrade_get_unrd` — acceso a la herramienta `unrd` (recovery/boot mode) que usan `libeagle` y el motor OTA.

---

## 4. IPC / Binder

- `android::BBinder::linkToDeath / unlinkToDeath` —DeathRecipient para detección de muerte del proceso remoto.
- `socket_local_client` — cliente de sockets locales (IPC de Android).

---

## 5. Síntesis

`dji_sys` es el **daemon de sistema multi-función** de las gafas:
1. **Rendimiento:** `PerformanceManagerService` (vector RCE).
2. **Ubicación/Seguridad:** GPS DUSS + TEE signing.
3. **Transporte:** USB (`libusb`) para comunicación con dispositivos externos.
4. **Auth:** Challenge-response `a100x` + verificación ECC/RSA.
5. **Ejecución:** `popen`/`system` para comandos shell.

> **Conexión con el proyecto:** Entender `dji_sys` explica **dónde vive el RCE** (`android::perfmgr`) y **cómo se comunica** (USB + sockets locales). La inyección the third-party framework probablemente requiere interactuar con este servicio o su canal USB.

---

## 6. Pendiente / siguiente

- **`libduml_frwk.so` (2.5 MB)** y `libduml_hal.so` (986 KB): framework de comunicación DUML — analizar protocolos de transporte.
- **`libperfmgr.so`:** la librería que implementa `HintManager` — analizar si hay entrada no validada (root cause del RCE).
- **Dinámico (Fase 3):** Confirmar en vivo el flujo `sys_perf` → `PerformanceManagerService` y si `dji_sys` es el proceso víctima del RCE.
- **Comparación de versiones:** Extraer strings/dif de `dji_sys` entre 0900 y 1400 para ver qué cambió en el servicio.
