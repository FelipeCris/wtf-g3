# 02 — Conocimiento Técnico Confirmado

> **Criterio de inclusión:** Únicamente hechos **✅ confirmados** con evidencia directa (hashes, logs, capturas PCAP/MITM/Frida, binarios extraídos o dumps eMMC). Cada bloque cita sus fuentes exactas relativas a `<REPO_ROOT>\`.  
> Para layouts binarios byte a byte ver [`temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md).  
> Para internals on-device, 6 ELFs, 6 scripts, 37 RPCs y desinstalación ver `temas/THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md`.

---

## 1. Dispositivo Objetivo, Baseline eMMC y Frontera de Cifrado

Fuentes: `snapshots/baseline-20261124/VERIFICATION-D4.md`, `RESTRICTED-FILES-ANALYSIS.md`, `raw_partitions/raw_manifest.json`, `My Backup/manifest.json`, `gem/front2/system_build.prop`.

- **Hardware / Sistema:** DJI Goggles 3 (`e3t_zv902`), SoC Exynos 9810 (`cortex-a55`, `arm64-v8a`), Android 9 (SDK 28, `ro.build.display.id=e3t_zv902-userdebug 9 PD1A.180720.031 38460 test-keys`, fecha build `2026-10-19`, security patch `2018-09-05`), kernel `5.4.123-rt59` aarch64.
- **Identificadores observados:** USB `VID=0x2CA3`, `PID=0x0020`, `bcdDevice=0x0504`; `production_sn=753XM4V7024J4Z`; serial ADB `987654321ABCDEF`; firmware base `01.00.1600` (`10.00.67.17`, incremental `38460`).
- **Slot y seguridad del kernel:** Slot activo B (`ro.boot.slot_suffix=2` → `system_2` en `dm-0`, `vendor_2`, `normal_2`, `scp_2`, `tos_2`), `selinux=enforcing`, `verity=1` (`enforcing`), `secure_debug=0`, `ro.crypto.state=unsupported` (las particiones `ext4` y `exFAT` **NO** están cifradas).
- **Acceso ADB en stock:** `adb` corre directamente como `uid=0(root)` bajo contexto `u:r:su:s0` (`su` no es invocable). Aunque SELinux deniega 54 archivos VFS + `/` + `/mnt/media_rw/emulated`, `u:r:su:s0` **tiene lectura raw de bloque sobre toda `mmcblk0`**.
- **Baseline inmutable completo (`snapshots/baseline-20261124/`):**
  - 8 mounts `tar` verificados contra `My Backup` (`4.84 GB`, 0 errores): `factory_data`, `cache` y `system` idénticos bit a bit; `cali`, `vendor` y `blackbox_upgrade` con contenido idéntico (solo diferencia de orden tar/hardlinks); `data` (+6 KB de logs `.snap_tmp` y `.natartos_{bootcount,status}` ya presentes en `My Backup`); `blackbox` (rotación normal de logs de vuelo).
  - **26/26 particiones raw eMMC** en `raw_partitions/` (`7,826,550,784 B` = **7.29 GiB**, 0 fallos, excluyendo microSD): incluye en claro `system`/`system_2` (624 MiB c/u), `vendor`/`vendor_2` (144 MiB c/u), `userdata` (512 MiB), `upgrade` (612 MiB), `blackbox` (3.97 GiB), `cache` (336 MiB), `media` (140 MiB, `EXFAT` = `/mnt/media_rw/emulated`), `factory`, `cali`, `gpt`, `env`/`factory_raw`/`cali_raw*` (`UNR0`), `mmcblk0boot0/1`.
- **Único contenido genuinamente cifrado en eMMC:** `normal`/`normal_2` (32 MiB c/u, contiene `LRFS` = rootfs `/` + `KERN`/`LDTB`), `scp`/`scp_2` (16 MiB) y `tos`/`tos_2` (16 MiB) son contenedores `IM*H` v2 cifrados con **`PRAK` + `TBIE` (`enc=4`)**.
- **Descriptores USB stock (`2CA3:0020`, Config 213 B, 8 interfaces):** `IF0/1` RNDIS (`e0/01/03` + `0a/00/00`, EP `0x82`, `0x01/0x81`), `IF2` Mass Storage SCSI/BOT (`08/06/50`, EP `0x02/0x83`, LUN 0 de 58.25 GiB), `IF3..7` 5× Vendor Bulk (`ff/43/01`, EPs `0x03/84`, **`0x04/85` canal principal DUML**, `0x05/86`, `0x06/87`, `0x07/88`).

---

## 2. Arquitectura de the third-party framework Companion (`0.1.20-4d3a7a905e22ac3f`) en Windows

Fuentes: `analysis/static/report.md`, `analysis/static/appdata/report.md`, `analysis/static/extracted/manifest_0x2cfa29.txt`, `analysis/the third-party framework-front-B.md`, `gem/front3/deep_front3_api_host.md`.

- **Modelo de 2 binarios (Rust + C++ MSVC/`nlohmann/json`):**
  1. **Launcher GUI (`D:\Descargas\the third-party framework-companion.exe`, `3,171,840 B`, SHA-256 `cf013131...b7ea764`):** Sin imports USB ni de red. Embebe en `.rdata` (2.79 MB) el paquete completo del runtime, valida que `%LOCALAPPDATA%\the third-party framework\Companion\0.1.20-4d3a7a905e22ac3f\` no sea symlink ni difiera de `manifest.json` y lanza un único proceso hijo (`CreateProcessW`).
  2. **Thin Relay (`...\0.1.20-4d3a7a905e22ac3f\the third-party framework-companion.exe`, `2,531,840 B`, SHA-256 `484c3935...7ac89774`):** Invocado con `connect --server https://the third-party framework.technology --desktop`. Usa `tokio-1.54.1` + `rustls-0.23.46` + `rustls-webpki-0.103.16` + `ring-0.17.14` + `reqwest-0.13.5` + `libusb0.dll` (**libusb 0.1**, 86,016 B, 47 exports, SHA-256 `4f18b5d2...bc2a14`).
- **Comportamiento de red (confirmado en Frida `session-04`):**
  - **Bypass total de proxy MITM:** El relay abre 2 conexiones TLS directas a **`104.207.87.205:443`** (`the third-party framework.technology`, endpoints `/v1/relay/poll`, `/v1/relay/alive`, `application/vnd.the third-party framework.relay-chunk-v1`, User-Agent `the third-party frameworkCompanion/0.1.20`) usando raíces TLS embebidas (`rustls-webpki`). Descargó ~82.28 MB en `session-04`.
  - **Servidor HTTP local de emparejamiento (`src\discovery.rs`):** Escucha en **`http://127.0.0.1:17843/v1/pairing/discover`** con CORS/PNA estrictos (`Access-Control-Allow-Origin: https://the third-party framework.technology`, `Access-Control-Allow-Private-Network: true`). Máquina de estados: `pairing → paired → waiting → pairing → paired` (119 requests en `session-04`: 60 `OPTIONS 204` + 59 `POST 200`).
- **Cero modificación de drivers Windows:** `SETUPAPI.dll` se importa solo para enumeración (`CM_Get_DevNode_Status`, `SetupDi*`); `README.txt` declara que no instala drivers y requiere `libusb-win32` previo en `MI_04`; Frida registró **0 llamadas** a las 7 APIs `usb_install_*` / `usb_touch_inf_file_np`.

---

## 3. API Web de `the third-party framework.technology`, Licencias y Orquestación de Jobs

Fuentes: `analysis/the third-party framework-front-A.md`, `gem/front3/deep_front3_api_host.md`, `gem/front3/api_{mutations,schemas_and_key_states}_redacted.json`.

- **Tráfico web (`mitm.session.flow`, 640 respuestas HTTP 200 JSON, `browser_auth: cookie-csrf-v2`):**
  - **Consultas `GET`:** `/v1/site`, `/v1/me/goggles`, `/v1/me/core-installations`, `/v1/me/plugin-licenses`, `/v1/me/sealed-releases`, `/v1/me/workspace`, `/v1/me/notifications?limit=30`, `/v1/me/companions?view=current`.
  - **8 mutaciones `POST` en `session-04`:**
    1. Emparejamiento #1 (`companion-7e16ba88cdad`): `POST /v1/me/companion-pairings/{inspect,confirm}`.
    2. **Job 1 (`usbjob-547f4bedca13`):** `POST .../device-jobs` `kind="sealed-core-bootstrap"`, `release_id="the third-party framework-core-0.3.156-38460-stable"` → éxito (`the third-party framework_installed=true`, `removal.enabled=true`).
    3. **Job 2 (`usbjob-0477f5dd5c7a`):** `POST .../device-jobs` `kind="sealed-plugin-install"`, `release_id="font-engine-0.5.42"` + `POST .../storage-consent` (`{"consent":true}`) tras reportar 175 MB libres vs 435.7 MB requeridos → `update_state=committed` (`font-engine` queda `state=disabled`, `boot_enabled=true`).
    4. **Job 3 (`usbjob-0490f2f8eb27`):** `POST .../device-jobs` `kind="device-reboot"` → DUML `0x00/0x0b`.
    5. Re-emparejamiento automático #2 (`companion-bdadc0d5d92e`) tras `transport.error="inspection_unavailable"` por el 4º corte USB `-EIO` (mismo `PID 3216`).
- **Modelo de licencias/cuotas confirmado:**
  - `goggles`: `used_units: 0 → 1` (de `max_units: 2`), `unit_id: ‹keyvault:goggles_unit_id›` (`reserved → issued → verified`). *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
  - `core-installations`: `has_available_token: true → false`, unidad pasa a `registered_units`.
  - `plugin-licenses`: catálogo de 9 plugins (`requires_tokens: true`); el grant de `font-engine` ($10 USD) se auto-vinculó a `unit_id` durante `core.bootstrap` y pasó a `state: "active", bound: 1`.
- **Frontend SPA capturado sin explotar:** `captures/session-20261124-clean/mitm-bodies/` contiene en HTTP 200 todos los `.js` de `the third-party framework.technology` (`/app.js`, `/workspace-model.js`, `/debug-support.js`, `/core-approval.js`, `/storage-consent.js`, etc.) + endpoints extra (`/v1/auth/browser-session`, `/v1/companion/release`, `/v1/market/plugins`, `/v1/me/companions/{id}/check-connection`).

---

## 4. Flujo Completo de Instalación de the third-party framework y Estado en las Gafas

Fuentes: `REA-QWEN/analysis/{dumlv1_protocol,plb1_protocol,artifact_reconstruction,capsule_scripts,capsule_binaries,crypto_envelope,the third-party frameworkbundle_format,pluginloader_goggles_ui}.md`, `gem/front1_capsule_log.md`, `gem/front2_usb_logs_log.md`.

### 4.1 Canal USB, Reconstrucción 100 % y Re-enumeraciones
- **Correlación 1:1 Frida ↔ USBPcap:** `83,279,180 B` OUT en `EP 0x04` (`83,772` tramas DUML v1, 0 errores CRC) y `121,261 B` IN en `EP 0x85` (`752` DUML v1 + `787` DUSS `0xDEAD1221`). **0 tramas ADB**, **0 comandos `0x64`**, **0 paquetes RNDIS válidos desde gafas**, **0 `WRITE(10)` en USBSTOR**.
- **12 uploads reconstruidos (`81,756,860 B`, 100 % MD5/tamaño)** y **16 downloads** guardados en `REA-QWEN/artifacts/` y `REA-QWEN/work/downloaded/`.
- **4 transiciones USB (`Dev 24 → 28`, descriptores siempre idénticos `2CA3:0020`):**
  - `Dev 24 → 25` (+17.03 s): **Reboot real #1** (cambio de MAC RNDIS `82:93... → be:c2...` y reset `seq` de `0x5d`).
  - `Dev 25 → 26` (+0.84 s): **Re-enumeración USB sin reboot** (misma MAC RNDIS, `seq` continuo `0x000e→0x000f`, inicio de beacons `0x00/0x81`).
  - `Dev 26 → 27` (+15.07 s): **Reboot real #2** (DUML `0x00/0x0b`, nueva MAC `9e:fc...`, reset `seq` beacons).
  - `Dev 27 → 28` (+1.05 s): **Re-enumeración USB sin reboot** (misma MAC `9e:fc...`).

### 4.2 Cadena de Ejecución Root y Persistencia `gui-v1`
1. **Reconocimiento vía DCS (`0x97`, `0x50/0x10`):** Sube `vbs000*.tar` y `vbsf8b*.tar` (symlinks) para extraer `/system/build.prop`, `/system/etc/sys_perf_common.conf` y `/blackbox/system/sys_perf/emmc_index` (`"2\n"`).
2. **RCE root vía `sys_perf` (`ktop.log`):** Sube `vbrf8b*.tar` (`hf8b*.sh`) y `vbkf8b*.tar` con 16 symlinks que inyectan comandos en nombres de log (`/blackbox/system/sys_perf/2/ktop.log.999999;x=${PATH:0:1};sh ${x}tmp${x}vf8b60077726077dc;# .999999`). Al rotar logs, ejecuta como **`uid=0`** → escapa cgroups (`/acct/tasks`, `/dev/cpuctl/tasks`) → lanza `the third-party framework-upload-launch` (`6,179 B`).
3. **Staging nativo + descifrado TEE:** `the third-party framework-upload-launch` verifica `capsule` (4.29 MB, 19 miembros), copia temporalmente `the third-party framework-native-bootstrap` y `libthe third-party framework-native-installer.so` a `/vendor/lib64/the third-party framework-bootstrap-$SESSION*` y ejecuta `the third-party framework_native_installer_run`. Este valida HW (`e3t_zv902`), FW (`38460`), perfil USB stock (`rndis,mass_storage,bulk,acm` × 5 lecturas), ticket `THIRD-PARTY-BOOTSTRAP-RECOVERY-V2` (`recovery.pub`), consulta **`/dev/tee0`** para emitir `/data/export/exported/the third-party framework_evidence.json` (`rtk_header` 24 B + `rtk_ciphertext` 16 B), espera `the third-party framework-upload-wrap` (`WRAP`) + `GO`, descifra `the third-party framework-upload-core` (`VARTD001`, AES-256-GCM) e instala `core.the third-party frameworkbundle` + `standard.the third-party frameworkbundle` (`THIRD-PARTYBND` v1, 4 `.ipk` verificados con `packages.pub`) vía `the third-party framework-package` + `opkg` bajo `/blackbox/system/the third-party framework/`.
4. **Persistencia exacta en disco (`gui-v1` — NO modifica `/system`, NO toca `gps.default.so`):**
   - `/vendor/default.prop` (backup `the third-party framework-default.prop.stock`) añade `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`.
   - `/vendor/lib64/the third-party framework-gui.json` (copia de `/system/etc/dji.json` añadiendo `self_lib: libthe third-party framework-gui-boot-<hash>.so` en `dji_glasses`) + `libthe third-party framework-boot-prep-<hash>.so`.
   - `/blackbox/system/the third-party framework/` (core `0.3.156`, plugins `bulk 0.2.22`, `goggles-ui 0.3.142`, `log-tcp 0.1.11`, `font-engine 0.5.42`, `etc/boot-permissive-pa = scan:0x17b0000:65536`, `etc/bulk.token`, DB `opkg`, tmpfs `run/`).
   - En el primer arranque (`Dev 25→26`), `capsule-recovery-superthe third-party framework.sh finalize-gui` confirma `pluginloaderctl status`, corre `the third-party framework-pc-link-install prepare` y borra `/vendor/lib64/the third-party framework-bootstrap-$SESSION*` y `recovery-active`.
5. **Plugin `libgoggles_ui.so` (526 KB, ELF limpio sin ofuscar, 449 funciones):** Valida 75 SHA-256 de ABI/activos, instala motor propio de inline hooking ARM64 (`±128 MB`) sobre 17+ funciones de Embedded Wizard/DJI, expone 47 RPCs (menú nativo, temas, PiP cámara `the third-party framework-pip-camera` / RGB24 TCP/UDP en `192.168.60.2`, uinput 5D, captura de pantalla, `pc-link`, `keep-sd`, `security.approve-install`). **0 conexiones externas, 0 DRM propio.**
6. **Plugin `pluginloader-bulk` (51 KB):** Registra DUSS `test:0` (`0x3f/0x7f` `PLB1`) sin modificar `/system/etc/dji.json` (usa copia privada tmpfs `run/bulk-routing.json`) y expone **37 métodos públicos**, incluyendo `device.adb.{temporary,persistent,disable}` y `the third-party framework.remove.{prepare,start}`.

### 4.3 Acceso ADB: activación transitoria, watchdog y persistencia *(verificado 2026-12-04)*

Referencia completa: [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md). Binarios extraídos del dispositivo en `captures/pull-core-145521/` (`pluginloaderd` 135K) y `captures/devaccess-150253/` (`the third-party framework-device-access` 27K, sha256 `949b572c…`).

1. **Activación transitoria (`toolya` `cmd_id 0x64`):** ✅ Da **ADB root** real (shell `uid=0 context=u:r:su:s0`, banner `e3t_zv902`, handshake `CNXN`). El dispositivo re-enumera a composición `acm,adb`. **El watchdog lo revierte en ~4–5 s** → ventana útil ~1.7 s.
2. **Watchdog ADB (en `pluginloaderd`, ✅ confirmado):** `device.access.status` reporta `watchdog.running=true`. En boot y en caliente restaura la USB stock (`"stock USB confirmed"`) y **mata adb/ssh no autorizados** (`"unauthorized ADB restore"`, `"unauthorized ssh server … signal=KILL"`). Delega las acciones de acceso en `libexec/the third-party framework-device-access` (`--device-access-helper`).
3. **Helper `the third-party framework-device-access` (CLI):** `{status|temporary|persistent|persistent-disable|disable|boot}`. **Sin gate de peer/uid** (solo registra `uid/gid/context` en log). Env-vars `THIRD-PARTY_ADB_POLICY`/`THIRD-PARTY_DEVICE_ACCESS_LOG` son overrides de ruta, no rechazan la acción.
4. **Estado runtime vs persistente (clave; NO confundir los dos resultados):**
   - Runtime: flag `/dev/.the third-party framework_adb_authorized` (formato `VA1 <uuid-36> <estado>`). Está en **tmpfs** → se borra en boot y el watchdog lo re-evalúa. **Escribirlo a mano NO persiste** (❌ probado con cold-test 2026-12-04) — esto es solo sobre el flag.
   - Persistente: `write_persistent` → **`/blackbox/system/the third-party framework/etc/adb.conf`** (`persistent=1`, partición persistente). En boot, `the third-party framework-device-access boot` → `read_persistent(adb.conf)` → reaplica `sys.usb.config=rndis,mass_storage,bulk,acm,adb` (stock **+ adb**). **✅ Esta vía SÍ da persistencia tras reboot, confirmado en hardware** con un cold-test real posterior (Paso 9, `captures/coldtest-persist-20261204-172751/`): ADB arriba sin `toolya`, `sys.usb.config=…,acm,adb`, sin reversión. **Objetivo #1 (ADB persistente) cerrado.** Ver [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md) §0/§6.
5. **Autorización del transporte PLB1:** los RPC `device.adb.*`/`device.access.*` autenticados exigen token `/blackbox/system/the third-party framework/etc/bulk.token` (32 B) + `security.challenge`. Con root transitorio se evita ese gate ejecutando el helper oficial directamente.

---

## 5. DJI Assistant 2 (`2.1.40.0`), WebSocket Local y Formato Firmware `IM*H` v2

Fuentes: `REA-QWEN/analysis/{firmware_imh_format,install_flow_correlation,usb_firmware_protocol}.md`, `REA-QWEN/archivos.md` §18–22, `REA-QWEN/scripts/dji_*.py`.

### 5.1 Arquitectura Desktop y WebSocket Cifrado
- **Cadena:** `DJI Assistant 2.exe` / `DJIBrowser.exe` (Electron `DJIApp/app.asar`, 187 MB) → WebSocket local (`ws://localhost:19870/general`, además de `:19871`, `:9999`, `:19881`) → `DJIService.exe` → `fs_usb.dll` (`BULK-v1`/`BULK-v2`) → `libusb0.dll` / `libusb0_dji.dll` → Goggles 3 (`2CA3:0020`).
- **Cifrado WS (verificado con self-test en `REA-QWEN/scripts/dji_ws_client.py`):** AES-256-CBC, IV = 16 bytes cero, PKCS7, Base64.
  - `secret_key_enc` (Cliente→Servidor): `‹keyvault:ws_secret_key_enc›`
  - `secret_key_dec` (Servidor→Cliente): `‹keyvault:ws_secret_key_dec›`
- **Comandos WS descubiertos en `build__ws-v2.js`:** `get_file_list`, `get_log_list`, `download_file_list`, `export_log_list`, `download_data_file`.

### 5.2 Formato `IM*H` v2 y los 6 Releases Públicos de Goggles 3 (`zv902`)
Validado en **116 respuestas CDN** (`terra-2-g-a.djicdn.com`, Alibaba OSS con `auth_key` TTL = 7,200 s) = **15 objetos únicos**:
- **Cabecera `IM*H` v2:** Magic `49 4D 2A 48`, `header_size=0xE0`, `signature_size=0x180` (384 B, RSA-3072), payload en `0x260`, `auth_id="PRAK"`, `checksum@0x6C` y `sha256@0xA0` 100 % verificados.
- **Manifiestos `CNFG` (`0000`, 4,480 B, XML en claro desde `0x260`):** Los **6 releases** declaran **`antirollback="0"` y `enforce="0"`** (downgrade permitido sin bloqueo de versión) y 3 módulos: `2805` (`ZV902_E3T`, `libeagle_md_up.so`), `2803` (`CPLD`, `libstandard_md_up.so`), `1403` (`ZV902_GFSK`, `libstandard_md_up.so`).
- **Frontera de cifrado en `2805` (`ZV902_E3T`):**
  - **En claro (`enc_id=""`):** `01.00.0900` (build `21787`), `01.00.1000` (`24626`), `01.00.1300` (`29020`), `01.00.1400` (`32055`) → todos son **ZIP OTA Android `BLOCK` válidos** (60/60 CRCs verificados) con 15 miembros (`system.new.dat.br` ~220 MB, `vendor.new.dat.br` ~30 MB, `update-binary` ARM64, `updater-script`, y 3 `IM*H` anidados: `normal.img`, `scp.img`, `tos.img`).
  - **Cifrado `UFIE` (`auth_alg=0x00040003`, entropía ~7.9998):** `01.00.1500` (`10.00.62.25`) y `01.00.1600` (`10.00.67.17`, `288,007,328 B`).
- **Módulos auxiliares siempre en claro:** `2803` CPLD (`146,560 B`, v`22.11.11.52`, idéntico en las 6 versiones) y `1403` GFSK (v`48.00.00.83` en 0900/1000; v`48.00.00.84` en 1300–1600).

### 5.3 Protocolo USB Oficial DJI vs the third-party framework
- **Flujo oficial (`dji-originalfirm-install2/3`):** `DJIService.exe` descarga los `IM*H` a `DJIData\firm_cache\`, y los envía **íntegros sin descifrar ni quitar firma** por `EP 0x04 OUT` en DUML v1 `0x00/0x2A` hacia destino **`0xBC`** (`2A → BC`, `op=0x01` anuncio, `op=0x04` bloques de **980 B** a offset `idx*980`, `op=0x03` MD5 de cierre). Orden USB real: **`CNFG → 2803 → 2805 → 1403`**. Verificado byte a byte en 28,342 bloques (27.77 MB, 0 discrepancias).
- **Diferencias clave frente a the third-party framework:**
  - the third-party framework envía 1 trama DUML por URB hacia `0x97` (`op=0x02`) y `0x5D` (`op=0x04`), más RPC `PLB1` (`0x3f/0x7f`).
  - DJI Assistant 2 envía un stream DUML continuo cortado en URBs de 2,048 B hacia `0xBC` (`op=0x04`), con 0 tramas `PLB1` ni `0x97`; en exportaciones (`I1`, 683.5 MB IN) usa `5D → 0A` en contenedores DUSS `0xDEAD1221` de 31,832 B (32×994 B, 976 B útiles/bloque).

## 6. Arquitectura Interna de the third-party framework — Dispatcher, "Firma", Instalación y Plugins (✅ verificado 2026-12-04)

RE estática (Ghidra, subagentes Opus) sobre el dump completo descifrado
(`captures/full-dump-20261204-160932/`). NO se tocó hardware para estos hallazgos.

- **Dispatcher `pluginloaderd` (`control.sock`):** `✅` Habla **NDJSON** (una línea = un objeto JSON
  terminado en `\n`), **no PLB1** (PLB1 es solo el transporte USB del broker `pluginloader-bulk`).
  `command.register` → `g_commands`; `command.invoke` reenvía al proveedor. Gate en dos capas: por
  `kind` de transporte y por los **37 verbos públicos** (`reltable.request_is_public`) del broker
  USB. Ver `temas/RE_PLUGINLOADERD_DISPATCHER.md`.
- **"Firma" `pluginloader-elf-signature`:** `✅` **NO es firma criptográfica.** Es un comprobador de
  **ABI** (estilo FLIRT) sobre libs **stock** de DJI (identidad/ABI del binario anfitrión), y **NO
  valida los `.so` de plugins** cargados por el plan `run/preload/<svc>.list`. Consecuencia directa:
  **inyectar un plugin propio NO requiere firma.** El cripto real vive, desacoplado, en
  `the third-party framework-security` (unlock, Ed25519 + `authorization.pub`) y en `the third-party framework-sealed-installer` (TEE, P3.1).
  Ver `temas/RE_ELF_SIGNATURE_FIRMA.md`.
- **Modelo de instalación (`the third-party framework-sealed-installer`, bundles `VARTD001`):** `✅` La cadena de
  confianza de the third-party framework autentica el **canal** (TEE/`/dev/tee0`, contenedor `VARTD001` AES+CMAC, atado
  al equipo en el momento de instalar/actualizar), **no el contenido**: al **cargar** en runtime no
  se re-verifican los `.so`. Pipeline `inbox → sealed → opkg → receipts`. Con root+escritura ya
  logrados, la inyección propia no necesita derrotar el instalador. Internals del TEE siguen siendo
  el pendiente **P3.1**. Ver `temas/RE_INSTALADOR_SELLADO.md`.
- **Portabilidad entre unidades:** `✅` Copiar el árbol de the third-party framework/plugins entre gafas del **mismo
  modelo+build** funciona **sin firmar nada**, porque el gate de carga valida ABI/hash contra libs
  *stock* (idénticas en unidades iguales), no contra un secreto por-dispositivo. Límite: solo
  mismo-modelo+build; no se probó cripto. (Hay una 2.ª G3 idéntica para pruebas.)
- **Inyección vía `LD_PRELOAD` + shim:** `✅` the third-party framework entra en procesos DJI
  (`dji_glasses`/`dji_sys`/`dji_media_server`) con `pluginloader-service-wrapper` + un shim
  bind-montado a `/vendor/lib64`, siguiendo un plan `run/preload/<svc>.list` +
  `android_dlopen_ext`. Ver `temas/RE_PRELOAD_SHIM_INYECCION.md`.
- **Plugin `libgoggles_ui.so` — API de menú exportada:** `✅` Además de los ~60 comandos
  `goggles-ui.*` y el gate `security.confirm`, expone la API nativa
  `the third-party framework_gui_native_menu_register_v1` / `_osd_register_v1` / `_native_widgets_v1` para que **otros
  plugins** añadan menú/OSD propios secuestrando el render de Embedded Wizard (vtable `nw_api`). Ver
  `temas/RE_PLUGIN_GOGGLES_UI.md`.
- **Plugin `libfont_engine.so`:** `✅` Patrón mínimo de un plugin real: `font_engine_start` → hilos,
  `pluginloader_connect` + 16× `register_command` + `dispatch`, formato de atlas propio `DONF`,
  integridad por SHA-256 (no firma) y hooks GOT sobre el render stock. Ver
  `temas/RE_PLUGIN_FONT_ENGINE.md`.
- **Plugin de vídeo analógico (`libanalog_video.so` / `libanalog_loader.so`):** `✅` Demodulación por
  DSP propio (namespace `parallel::`, no H.264); doble rol plugin-UI/core-decoder según
  `THIRD-PARTY_ANALOG_CORE_HOST`; `libanalog_loader.so` **carga firmware del módem de banda base**
  `sparrow2`/`za530` (código "pigeon") on-demand. Esta es la pista principal hacia el subsistema de
  radio O4 (fuera de the third-party framework, ver §4 de `04_INGENIERIA_INVERSA_PENDIENTE.md`). Ver
  `temas/RE_PLUGIN_ANALOG_VIDEO.md`.

### 6.1 Mapa de cripto de the third-party framework — qué necesita un framework propio (open-source) `✅`

the third-party framework usa cripto en muy pocos sitios, y **ninguno es necesario para instalar ni ejecutar un
plugin** (con root). Inventario (aclaración 2026-12-04):

| Superficie | Cripto | Para qué | ¿La necesita el framework propio? |
|---|---|---|---|
| `the third-party framework-sealed-installer` (**P3.1**) | TEE `/dev/tee0`, `VARTD001` AES+CMAC, atado al equipo | autenticar el **canal** de instalación/actualización | ❌ No — con root, instalar = copiar (ADB u otro canal) |
| `the third-party framework-security` (unlock) | Ed25519 + SHA-256, `authorization.pub`, reto `THIRD-PARTY-AUTHORIZATION-V1`+nonce | gatea comandos **privilegiados** del dispatcher | ❌ No — salvo invocar verbos privilegiados *de the third-party framework*; un stack propio define su política (🟡 alcance exacto del flag "par privilegiado" = P4.4) |
| `bulk.token` + `security.challenge` | token 32 B (`/dev/urandom`, por-unidad) + reto | control de acceso de clientes **externos** (USB/web/companion) | ❌ No — canal remoto; el framework propio define el suyo (o ninguno) |
| Integridad (`DONF` SHA-256, `pluginloader-elf-signature`) | SHA-256 de assets; hashes ABI/FLIRT de libs **stock** | integridad/compat, **no** valida tus `.so` | ❌ No ([[inyeccion-no-requiere-firma]]) |
| Transporte `control.sock` | **ninguno** (NDJSON en claro sobre unix socket) | — | — |

**Consecuencia:** la cripto de the third-party framework queda **fuera del camino crítico** del framework propio. `P3.1`
(TEE/`VARTD001`) se reclasifica a **opcional/no bloqueante** (ver `04_INGENIERIA_INVERSA_PENDIENTE.md`).
**Matiz:** `P3.1` también contiene lógica **no-cripto** (`try_set_permissive` → SELinux a permissive en
boot) que **sí** es relevante para el inyector independiente (Fase 5.1); esa parte se cruza con `P4.3`.
**Arquitectura elegida (Felipe, 2026-12-04):** piggyback primero (Fase 5.0), independiente después (5.1).

---

## Qué modifica the third-party framework en el sistema (✅ confirmado por diff limpio vs con-the third-party framework, 2026-12-04)

Comparación `snapshots/baseline-20261124/files/` (sin the third-party framework) vs `captures/full-dump-20261204-160932/`
(con the third-party framework), verificada por sha256. Detalle y manifiestos en
`temas/DIFF_LIMPIO_VS_THIRD-PARTY.md` e índice del árbol en
`temas/THIRD-PARTY_TREE_INDEX.md`. Fuera del árbol propio de the third-party framework
(`/blackbox/.../system/the third-party framework` + `the third-party framework-update` + cápsula), los cambios al sistema stock son **mínimos
y acotados**:

1. **Secuestro del actualizador:** `system/bin/dji_upgrade` se reemplaza por `the third-party framework-upgrade-launcher`
   (byte-idéntico a `the third-party framework/libexec/the third-party framework-upgrade-launcher`, `91befda3…`); el original stock
   (`edfac369…`) se respalda en `the third-party framework/var/originals/dji_upgrade`.
2. **Bloqueo de updates DJI:** `the third-party framework/lib/libthe third-party framework-upgrade-guard.so` contiene
   *"Blocked new DJI firmware update (%s); uninstall the third-party framework and reboot before updating"*.
3. **Prop de arranque:** `vendor/default.prop` gana `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`;
   el stock se guarda como `vendor/lib64/the third-party framework-default.prop.stock`.
4. **`vendor/lib64` +4 archivos:** `libthe third-party framework-boot-prep-<sha>.so`, `libthe third-party framework-gui-boot-<sha>.so`
   (idénticos a `the third-party framework/share/gui-boot/*.so`), `the third-party framework-gui.json`, `the third-party framework-default.prop.stock`.
5. **`dji_glasses` NO se modifica** (mismo sha, con copia en `var/originals/`); 🟡 the third-party framework probablemente
   lo envuelve en runtime vía shim/service-wrapper (sin confirmar por ejecución).

Esto explica el comportamiento observado: the third-party framework se interpone en el arranque (prop `ro.boot.json`) y en
la actualización (reemplazo de `dji_upgrade` + guard) para sobrevivir, sin tocar el grueso de `/system`.
