# 04 — Ingeniería Inversa Pendiente (Backlog Priorizado)

> **Propósito:** Mapa accionable de todo lo que sigue siendo caja negra o hipótesis (`🟡/🔴`), ordenado por **relación impacto / esfuerzo / riesgo**, especificando qué se desconoce, qué evidencia ya existe en disco y qué experimento o payload concreto lo destraba.

---

## Prioridad P0 — Victorias Rápidas (0 Riesgo en Hardware, Datos Ya en Disco)

### P0.1 — Auditar el Frontend JS Completo de `the third-party framework.technology` (YA CAPTURADO)
- **Qué se desconoce:** Qué `kind` de `device-jobs` y flujos existen en la web de the third-party framework para: (a) desinstalación (`the third-party framework.remove.*`), (b) autorización de ADB (`device.adb.temporary`, `device.adb.persistent`, `debug-support.js`), (c) aprobación/reinstalación de Core tras remoción (`core-approval.js`, `core-eligibility.js`, `repeat_review_units`), y (d) esquema exacto de `security.challenge`/`authorize`.
- **Evidencia ya en disco (sin explotar):** `captures/session-20261124-clean/mitm-bodies/` contiene en HTTP 200 todos los archivos JS en claro: `/app.js`, `/workspace-model.js`, `/debug-support.js`, `/core-approval.js`, `/core-eligibility.js`, `/storage-consent.js`, `/companion-discovery.js`, `/plugin-publisher.js`, `/account-security.js`, etc.
- **Experimento concreto:** Parsear `captures/session-20261124-clean/mitm-bodies/flows.jsonl` para localizar los `.bin` correspondientes a cada `.js`, extraer y buscar `device-jobs`, `device.adb`, `the third-party framework.remove`, `removal`, `repeat_review`, `diagnostics`, `security.authorize` y documentar todos los payloads JSON del frontend.

### P0.2 — Descomprimir las 4 OTAs Oficiales en Claro (`01.00.0900`–`01.00.1400`)
- **Qué se desconoce:**
  - Cómo implementan los binarios stock DJI (`libeagle_md_up.so`, `libstandard_md_up.so`, `dji_sys`, servicio DCS `0x97`, demonio `0xBC`/`0x5D`) la recepción de `0x00/0x2A`, la validación de firmas RSA-3072 de `IM*H`, el descifrado `UFIE` (o su ausencia en `1400` vs presencia en `system_2` de `baseline-20261124` que es `01.00.1600`!), y qué comandos DUML aceptan (`0x00/0x85`, `0x00/0x42`, `0x00/0x4F`, `0x64`).
  - Diferencias exactas entre `01.00.1400` (build `32055`, OTA en claro) y `01.00.1600` (build `38460`, ya volcado en claro en `snapshots/baseline-20261124/raw_partitions/system_2.img` y `vendor_2.img`!).
- **Evidencia ya en disco:** Los 4 módulos `2805` en claro están en `captures/dji-originalfirm-install2/mitm-bodies/` (`ftyv52` 0900, `v7nk0w` 1000, `vhyaja` 1300, `gbtloc` 1400) y el `01.00.1600` vivo está extraído en `snapshots/baseline-20261124/files/{system,vendor}/`.
- **Experimento concreto:**
  1. Recortar el header `IM*H` (608 B = `0x260`) de `gbtloc` (`01.00.1400`), descomprimir el ZIP OTA (`system.new.dat.br` + `vendor.new.dat.br` vía Brotli + `sdat2img`) y extraer `updater-script` y `update-binary`.
  2. Comparar `libeagle_md_up.so`, `dji_sys` y librerías DUML/crypto de `01.00.1400` contra las de `01.00.1600` (`snapshots/baseline-20261124/files/system/`), buscando claves públicas `PRAK`, handlers `UFIE` y verificación de firmas `IM*H`.

### P0.3 — Verificación de Estado Físico Actual de las Gafas (Lectura No Destructiva) ✅ **CERRADO (2026-12-04)**
- **Resuelto:** the third-party framework sigue activo, `/blackbox/system/the third-party framework/` intacto, y `toolya.exe adb --yes` **da ADB root transitorio** (confirmado con driver WinUSB en `MI_04`). Binarios ya extraídos: `pluginloaderd`, `the third-party framework-device-access`, `bulk.token`, etc. (`captures/{pull-core-145521,devaccess-150253}/`). Ver [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md).
- **P0.3b ✅ CERRADO:** ADB persistente activado (`adb.conf`=`persistent=1`) y **confirmado en hardware** con cold-test real (Paso 9, `captures/coldtest-persist-20261204-172751/`: ADB arriba sin `toolya`, sin reversión tras reboot). **Objetivo #1 (ADB persistente) cerrado.** El **snapshot/extracción COMPLETA de las gafas-con-the third-party framework** ya se hizo (vía root transitorio + congelado del watchdog, no se esperó a la persistencia): `captures/full-dump-20261204-160932/` (3.9 GB, 5344 archivos) — ver `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`.

---

## Prioridad P1 — Ruta E (DJI Assistant 2), Protocolo USB Oficial y Prueba Viva

### P1.1 — Prueba Viva del WebSocket Local `DJIService.exe` (`dji_ws_client.py`)
- **Qué se desconoce:** Si el canal oficial de exportación de logs/archivos de `DJIService.exe` (`ws://localhost:19870/general`) permite listar o descargar rutas arbitrarias en `/blackbox/` (p. ej. `/blackbox/system/the third-party framework/`) o si el firmware/servicio restringe la lista a directorios predefinidos (`export_list.json`, `iq_log_v1_6.dat`).
- **Evidencia existente:** Claves AES-256-CBC verificadas y cliente listo en `REA-QWEN/scripts/dji_ws_client.py` (`--selftest` PASS); comandos WS vistos en ASAR: `get_file_list`, `get_log_list`, `download_file_list`, `export_log_list`, `download_data_file`.
- **Experimento concreto:**
  1. Con `DJIService.exe` corriendo y gafas conectadas, ejecutar `dji_ws_client.py --demo` (`get_file_list` y `get_log_list`) y capturar las respuestas JSON descifradas.
  2. Probar `download_file_list` / `download_data_file` con rutas benignas primero y luego evaluar si acepta rutas fuera de la lista estándar (lectura pasiva, 0 escritura).

### P1.2 — RE Estático de `DJIService.exe` y `fs_usb.dll`
- **Qué se desconoce:**
  - Cómo se generan/obtienen las URLs firmadas `auth_key` de `terra-2-g-a.djicdn.com` (que no aparecieron en MITM).
  - Qué hace el ciclo `firm_cache\...fw.sig.cache → .fw → <md5>.cache` (cómo se deriva el nombre `<md5>.cache`).
  - Qué protocolos y destinos DUML implementa `fs_usb.dll` (`BULK-v1` / `BULK-v2`).
- **Evidencia ya en disco:** Strings ya extraídos en `REA-QWEN/work/dji_assistant/strings_{DJIService_exe,fs_usb_dll,DJIDevice_dll,DJILog_dll,DJILogWin_exe}.txt` y bundles JS en `REA-QWEN/work/dji_assistant/asar_extract/`.
- **Experimento concreto:** Analizar xrefs de `firm_cache`, `auth_key`, `djicdn`, `export_list`, `BULK-v1`/`BULK-v2` y `0x2A`/`0xBC`/`0x5D` en `DJIService.exe` y `fs_usb.dll` usando Ghidra (`D:\Pipeline\Documents\Developer\REA\.tools\ghidra_12.1.4_PUBLIC`).

### P1.3 — Desencapsulado Completo de `dji-originalfirm-install{1,2,3}` (`usb-bus.pcap`)
- **Qué se desconoce:**
  - Contenido exacto de los **737,280 B IN por `EP 0x81`** tras cada flasheo (prefijo `08 00 00 00 0c 00 00 00 8c 01 00 00`, 45×16,384 B).
  - Máquina de estados exacta de DUML `0x00/0x85`, `0x00/0x42` y `0x00/0x4F` (278 B con `IM*H` en offset `0x14`).
  - Por qué el overhead de `0x04 OUT` varía entre `+1.0 %` y `+1.8 %` en `I2` (posibles reintentos de bloques).
  - Contenido completo de los **683.5 MB IN** exportados en `I1` (`export_list.json`, `iq_log_v1_6.dat` y demás archivos).
- **Evidencia ya en disco:** `captures/dji-originalfirm-install{,2,3}/usb-bus.pcap` y scripts base `REA-QWEN/scripts/usb_firmware_compare.py` y `dumlv1_parser.py`.
- **Experimento concreto:** Extender `usb_firmware_compare.py` para parsear el 100 % del stream (sin muestreo) de `I3` (311 MB) y `I1` (692 MB), extraer `export_list.json` de `I1` y dumpear las tramas `0x00/0x85`, `0x00/0x42`, `0x00/0x4F` y el bloque `0x81 IN`.

---

## Prioridad P2 — Canales en Vivo Sobre the third-party framework (Solo si the third-party framework Sigue Instalado)

### P2.1 — Ruta C: Escaneo Pasivo USB RNDIS (`192.168.60.2`)
- **Qué se desconoce:** Qué servicios TCP/UDP responden realmente en la interfaz USB RNDIS de las gafas cuando the third-party framework está activo (`pluginloader-log-tcp` configurado en `192.168.60.2:9077`, receptor RGB24 de `libgoggles_ui.so`, o servicios stock).
- **Experimento concreto (bajo riesgo, solo lectura):** Asignar IP estática `192.168.60.1/24` al adaptador RNDIS en Windows, hacer `ping 192.168.60.2`, conectar a `192.168.60.2:9077` (leer stream de logs en vivo) y realizar escaneo ligero de puertos locales.

### P2.2 — Probar RPCs Públicos de `PLB1` (`device.adb.*` / `diagnostics.export`) y Capturar Fase U (`the third-party framework-removal`)
- **Qué se desconoce:**
  - ~~Qué hacen `device.adb.*` / `device.access.*`~~ ✅ *(act. 12-04)* Resuelto por RE del helper `the third-party framework-device-access` y `pluginloaderd` — ver [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md). En vez de invocar el RPC (que exige el token `bulk.token` + `security.challenge`), se ejecuta el helper oficial como root en la ventana del `0x64`. Queda abierto: params exactos de `diagnostics.export` y `the third-party framework.removal.context`.
  - Cómo se comporta la desinstalación oficial (`the third-party framework-removal`) en vivo, qué endpoints HTTP toca y qué pasa con el token/licencia en `/v1/me/core-installations` (Fase U de `PLAN.md`).
- **Prerrequisito obligatorio:** Corregir primero `capture-kit` (ver P3.2) y consultar P0.1 (`debug-support.js` / `app.js`) antes de ejecutar nada.

---

## Prioridad P3 — Ingeniería Inversa Profunda de Binarios Protegidos e Infraestructura

### P3.1 — RE de Segmentos Virtualizados en `libthe third-party framework-native-installer.so` (`2.62 MB`) 🟡 **OPCIONAL / fuera del camino crítico**
> **Reclasificado 2026-12-04:** la parte **cripto** (`cmac_wrap`, AAD `VARTD001`/`WRAP`, TA `/dev/tee0`)
> autentica el **canal de instalación sellada** de the third-party framework y **NO** hace falta para el framework propio
> open-source (instalación por ADB con root, sin cifrado — ver
> [`02_CONOCIMIENTO_CONFIRMADO.md`](02_CONOCIMIENTO_CONFIRMADO.md) §6.1 "Mapa de cripto"). Queda como
> curiosidad opcional. **Excepción (sigue relevante):** la lógica **no-cripto**
> `the third-party framework_prepare_boot_security`/`try_set_permissive`/`boot_state_find_unique` (pasar SELinux a
> permissive en boot) **sí** importa para el inyector independiente de the third-party framework (Fase 5.1); se cruza con **P4.3**.
- **Qué se desconoce:**
  - Fórmula exacta de `cmac_wrap`, AAD de `VARTD001`/`WRAP` y comandos exactos del TA `/dev/tee0` (`command_30`, `command_17`, `command_0d`, `ta_decrypt`).
  - Lógica exacta de `the third-party framework_prepare_boot_security` / `try_set_permissive` / `boot_state_find_unique` sobre `/dev/mem` (`etc/boot-permissive-pa = scan:0x17b0000:65536`) — relevante para entender cómo the third-party framework pasa SELinux a permissive en tiempo de arranque en un kernel `enforcing`.
  - Predicados exactos de `installer_admission_check` y `usb_has_adb`.
- **Evidencia ya en disco:** `REA-QWEN/work/capsule_extracted/libthe third-party framework-native-installer.so` (`2,733,760 B`, `.symtab` intacta).
- **Técnica recomendada:** Cargar en Ghidra 12.1.4 los 2 `PT_LOAD` sin sección (`0x15340` y `0x1a0d60`), identificar el dispatcher de la VM/ofuscación en `e_entry=0x235330` o instrumentar dinámicamente si se recupera acceso root.

### P3.2 — Corrección del `capture-kit` Antes de Nuevas Capturas (Fase U / DJI)
- **Qué corregir:**
  1. `capture-kit/frida/master.js`: corregir firmas/índices de `usb_control_msg` y `DeviceIoControl`; añadir hook en `CloseHandle` para limpiar la tabla de handles; filtrar `WriteFile` estrictamente a handles `libusb0` (eliminando ruido `\\.\pipe\chrome.*` / `qt-*`); hookear `libusb0_dji.dll` y funciones AES del WebSocket de `DJIService.exe`; aumentar o hacer configurable el tope de dump >256 KiB.
  2. `capture-kit/mitm/mitm_addon.py`: sanitizar query strings (`?`, `&`, `=`) en nombres de archivo para no perder flujos como `/v1/me/companions?view=current`.
  3. Documentar el procedimiento actualizado de captura dentro de `docs/` sincronizado con `capture-kit/run-session.ps1` (puerto `8888`, `--mode regular`, `toolya.exe adb --yes`, sin `su -c`, ProcMon `/BackingFile` + cierre limpio `/Terminate`).

### P3.3 — Semántica Residual de `IM*H` v2 (`0x0C = 0x82`, `UFIE`)
- **Qué se desconoce:** Significado del byte `0x82` en offset `0x0C` (ausente solo en `CPLD`), verificación criptográfica de las firmas RSA-3072 (`0xE0..0x25F`) con la clave `PRAK` extraída del firmware stock (P0.2), y mecanismo de descifrado `UFIE` en `01.00.1500`–`1600`.

---

## Prioridad P4 — Firmware Stock / RF (fuera de the third-party framework)

> Territorio NO explorado todavía por la RE de the third-party framework de esta sesión: vive en el firmware stock de
> DJI / el SoC de banda base, no en `/blackbox/system/the third-party framework/`. Añadido 2026-12-04 tras cerrar
> Objetivo #2 (the third-party framework reversado a fondo).

### P4.1 — Subsistema de Transmisión/Radio O4 🔴 (el mayor territorio inexplorado)
- **Qué se desconoce:** Cómo funciona el enlace aire↔gafas O4 a nivel de protocolo/firmware: el SoC
  de banda base (pista: módem `sparrow2`/`za530`, código "pigeon"), el firmware en
  `/vendor/modem_firmware` y el protocolo del enlace. Relevante para cualquier idea de vídeo propio y
  para la factibilidad de [`temas/EXTENSION_O4_V2.md`](temas/EXTENSION_O4_V2.md) (O4→V2).
- **Evidencia ya en disco:** `libanalog_loader.so` (plugin `analog-video` de the third-party framework) **carga** —no
  implementa— el firmware de ese módem on-demand; ver
  `temas/RE_PLUGIN_ANALOG_VIDEO.md` y
  `temas/DIFF_LIMPIO_VS_THIRD-PARTY.md` (fila `vendor/modem_firmware/sparrow2/za530_pro/`).
- **Experimento concreto:** Extraer y reversar los binarios de `/vendor/modem_firmware/sparrow2/` y
  `za530_pro/` del dump completo (`captures/full-dump-20261204-160932/`); identificar el SoC real
  (datasheet/strings) y el protocolo sobre el aire.

### P4.2 — Pipeline de Vídeo Digital Stock 🟡
- **Qué se desconoce:** Cómo decodifica DJI el vídeo O4 digital (no el analógico de `analog-video`)
  de punta a punta: demux → decodificación → entrega a display/DUSS a bajo nivel. `analog-video`
  cubre solo el modo analógico/DSP propio; el pipeline digital stock no se reversó esta sesión.
- **Experimento concreto:** Mapear los binarios/libs stock de decodificación (`dji_media_server`,
  libs OMX/MDC referenciadas en los feature-contracts de
  `temas/THIRD-PARTY_PLUGINS_ARQUITECTURA.md` §4) y correlacionar
  con el framing DUSS ya documentado en [`temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md).

### P4.3 — Gancho de arranque de the third-party framework ✅ **RESUELTO (2026-12-04)**
> **Resuelto y cerrado en disco:** NO es un `/vendor/etc/init` (no existe). the third-party framework copia
> `/system/etc/dji.json` → `/vendor/lib64/the third-party framework-gui.json` añadiendo su `.so` en `self_lib` (línea 657,
> bloque `process`), planta 2 `.so` content-addressed en `/vendor/lib64` (`u:object_r:vendor_file:s0`),
> fija `u:object_r:system_file:s0` en `the third-party framework-gui.json` y añade **1 línea** a `/vendor/default.prop`
> (`ro.boot.json=/vendor/lib64/the third-party framework-gui.json`; no depende del cmdline). Gancho **plano, sin cifrado**;
> plantarlo = remount `/vendor` rw + permissive (root) + `chcon`. Detalle y evidencia:
> `temas/RE_BOOT_HOOK_THIRD-PARTY.md`. Implementado en el instalador unificado
> [`framework/install/install-the third-party framework.ps1`](../framework/install/install-the third-party framework.ps1) (escenario B listo
> para prueba en la 2ª G3). **Ya NO bloquea** Fase 5.1.

### P4.3-old — (nota histórica) Override de Init (`/vendor/etc/init`) 🟡
- **Qué se desconoce:** Cómo se instala exactamente el wrapper de the third-party framework al boot (el punto que
  dispara `/blackbox/system/boot.d/50-pluginloader.sh` → `boot_handoff.sh` → `the third-party framework-boot-handoff`).
  El baseline sin the third-party framework no capturó `/` (rootfs cifrado `normal`/`LRFS`), así que no se puede afirmar
  si the third-party framework modifica `init.rc` — ver `temas/DIFF_LIMPIO_VS_THIRD-PARTY.md` §B.
  **Bloquea** el objetivo de un inyector 100 % independiente de the third-party framework (Fase 5.1,
  [`temas/IDEAS_PLUGINS_PROPIOS.md`](temas/IDEAS_PLUGINS_PROPIOS.md)).
- **Experimento concreto:** Con ADB (ya persistente, Objetivo #1 cerrado), capturar `/init.rc` y los
  `.rc` de `/vendor/etc/init` vivos en el dispositivo (no en el dump actual) y diffearlos contra el
  rootfs `normal`/`LRFS` descifrado si se logra acceso.

> **P3.1 (TEE `/dev/tee0`/`VARTD001`) sigue abierto** — ver arriba; es el único pendiente de la RE de
> the third-party framework propiamente dicho que no se cerró esta sesión.

### P4.4 — `the third-party framework-security` (unlock), Flag "Par Privilegiado" y Plugins/Módulos Menores 🟡 (alto nivel)
- **Qué se desconoce:** Esquema completo del unlock de `the third-party framework-security` (Ed25519 + nonce,
  `authorization.pub`) que gatea mutantes/acciones privilegiadas del dispatcher — ver mención en
  `temas/RE_PLUGINLOADERD_DISPATCHER.md`; el flag de "par
  privilegiado" del dispatcher (quién lo setea, qué habilita exactamente); y el detalle interno
  (más allá de catálogo/alto-nivel ya cubierto en
  `temas/THIRD-PARTY_PLUGINS_ARQUITECTURA.md`) de los plugins/
  módulos menores: `pip-camera`, `bitrate`, `liveview-stream`, `sim-display`, `telemetry-out`,
  `bulk`/`log-tcp`.
- **Evidencia ya en disco:** Binarios y configuración de estos módulos están en el dump completo
  (`captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/`); no se cargaron en Ghidra
  todavía (solo los 3 plugins de `RE_PLUGIN_*.md` se reversaron a fondo esta sesión).
- **Experimento concreto:** Repetir el patrón de los `RE_PLUGIN_*.md` (Ghidra, tabla de comandos,
  hooks) sobre cada binario menor, priorizando `the third-party framework-security` por ser el gate de unlock.
