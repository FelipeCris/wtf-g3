# ROADMAP — visualRea (DJI Goggles 3 × the third-party framework × DJI Assistant 2)

> **Actualizado:** 2026-12-04 (auditoría)  
> **Estado:** Fase 0, 1 y 2 completadas; Fase 4.1 RE estático avanzado (OTA + DUML + perfmgr; `libthe third-party framework-native-installer.so` pendiente). Cierres: DUML, recuperación, ADB. Corrección 12-04: LOGH se cifra en las gafas (TEE), ver `docs/temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md` §0.  
> **Convención de estado:** `✅` Hecho · `🟡` En curso · `🔴` Pendiente · `⛔` Bloqueado (requiere hardware/autorización)

---

## Visión por Pilares

| Pilar | Objetivo | Fase correspondiente |
|---|---|---|
| **1. Orden y base** | Repositorio limpio, docs únicas de verdad, Git estratégico | Fase 1 |
| **2. Conectividad y extracción** | ADB accesible, datos extraíbles, the third-party framework desbloqueado/restaurado | Fase 2–3 |
| **3. Ingeniería inversa profunda** | the third-party framework inyección/ejecución + firmware Goggles 3 integrados | Fase 2–4 |
| **4. Framework propio** | Herramientas abiertas para inyectar modificaciones/plugins propias | Fase 5 |
| **5. Visión futura** | Abstracciones para extender a otros dispositivos DJI | Fase 6 |

---

## Fase 0 — Inventario y Diagnóstico ✅ (2026-11-25)

**Entregable:** Inventario verificado de docs, evidencias en disco, git y bloqueos.

| Ítem | Resultado |
|---|---|
| Git remoto / ramas | `origin` = `user/visualRea`; solo `main` (1 commit, limpio) |
| Documentación | Consolidada en `docs/` (10 archivos + `temas/`); referencia obsoleta `doczz/` corregida |
| Evidencia Veris | JS frontend en claro (`session-20261124-clean/mitm-bodies/`, 863 archivos); 7 OTAs `IM*H` en `install2/mitm-bodies/`; cápsula extraída en `REA-QWEN/work/capsule_extracted/` |
| Herramientas | `env/toolya/toolya.exe`, `env/platform-tools/`, `REA-QWEN/scripts/` (42 scripts), `capture-kit/` (con bugs activos) |
| Bloqueos identificados | `VARTD001` (TEE), estado físico desconocido, `capture-kit` frágil, `dji_ws_client.py` sin prueba en vivo |

**DoD cumplido:** Se sabe exactamente qué está hecho, qué está a medias y qué requiere hardware.

---

## Fase 1 — Organización, Git y Documentación Base ✅ (2026-11-25)

### 1.1 Consolidación documental ✅
- Corrección de rutas `doczz/` → `docs/`.
- `docs/` como única fuente de verdad (regla vigente en `AGENTS.md`).

### 1.2 Roadmap y estrategia Git ✅ (este documento + `docs/GIT_STRATEGY.md`)
- `ROADMAP.md` (este archivo).
- `docs/GIT_STRATEGY.md` (ramas, worktrees, convenciones).

### 1.3 Estructura de ramas y worktrees 🟡
- Rama base: `main` (integración controlada).
- Ramas por área: `research/*`, `tools/*`, `docs/*`.
- Worktrees principales: `<REPO_ROOT>` (primario) + worktrees auxiliares en `D:\repo\worktrees/<nombre>` para trabajo paralelo aislado.

**Criterio de "hecho" para Fase 1:** `main` publicado con `ROADMAP.md`, `GIT_STRATEGY.md`, `README.md` y `AGENTS.md` actualizados; al menos un worktree activo para investigación en disco.

---

## Fase 2 — Análisis en Disco (Sin Hardware) ✅

Depende de: Fase 1.

### 2.1 Auditoría del Frontend JS de `the third-party framework.technology` (P0.1) ✅ (2026-11-25)
**Objetivo:** Documentar todos los `device-jobs`, flujos de ADB, remoción y aprobación.

**Estado:** Completado. Documento vigente: `docs/temas/THIRD-PARTY_FRONTEND_JS_AUDIT.md` (23 módulos). `docs/temas/THIRD-PARTY_WEB_FRONTEND.md` (10 JS, primera pasada) queda como antecedente.

**Entregable:** `docs/temas/THIRD-PARTY_WEB_FRONTEND.md` con:
- Catálogo de `device-jobs` (uninstall, `device.adb.*`, reinstalación).
- Esquemas JSON de payloads (`security.authorize`, `storage-consent`, `core-approval`).
- Referencias cruzadas a los 37 RPCs de `pluginloader-bulk`.

**Evidencia fuente:** `captures/session-20261124-clean/mitm-bodies/` (`app.js` 284,800 B, `workspace-model.js` 19,571 B, `debug-support.js` 5,681 B, etc.).

### 2.2 Extracción de RootFS de OTAs en Claro `01.00.0900`–`01.00.1400` (P0.2) ✅ (2026-11-26/28)
**Objetivo:** Comparar binarios stock (`libeagle_md_up.so`, `dji_sys`) entre versiones y entender `UFIE` / `PRAK`.

**Estado:** Completado en `docs/temas/OTA_ROOTFS_COMPARISON.md` — las 4 versiones reconstruyen a ext4 (2,029–2,032 entradas); `libeagle_md_up.so` byte-idéntico (SHA `ADBEDA97...`); `bin/dji_sys` varía por versión; `start_dji_camera.sh` aparece desde 1300.

**Preparación del entorno (2026-11-26).** Herramientas de extracción instaladas y verificadas desde Paseo con una imagen sintética. Ver [Herramientas OTA en Paseo](docs/temas/HERRAMIENTAS_OTA_PASEO.md).

**Entregable:**
- Carpeta `REA-QWEN/work/ota_rootfs/<version>/` con archivos extraídos.
- `docs/temas/OTA_ROOTFS_COMPARISON.md` (diferencias vs `01.00.1600` baseline).

**Evidencia fuente:** `captures/dji-originalfirm-install2/mitm-bodies/` (archivos `gbtloc` 1400, `vhyaja` 1300, `v7nk0w` 1000, `ftyv52` 0900).

**Criterio de "hecho":** Los 4 rootfs descomprimidos, `libeagle_md_up.so` comparado, y diferencias documentadas.

---

## Fase 3 — Acceso Vivo y Extracción de Datos 🔴 (Requiere Hardware)

Depende de: Fase 2 (para no repetir errores) + autorización explícita del usuario.

### 3.1 Verificación de Estado Físico + ADB (P0.3 / Fase F)
**Objetivo:** Confirmar si las gafas responden a `toolya.exe adb --yes` y si `/blackbox/system/the third-party framework/` sobrevivió.

**Entregable:** Snapshot post-mod en `snapshots/post-mod-<fecha>/` + actualización de `docs/01_ESTADO_ACTUAL.md`.

**Restricción (2026-12-04, confirmada por Felipe):** con the third-party framework instalado la composición USB no expone ADB de forma persistente. **Resuelto parcialmente (2026-12-04):** se obtuvo ADB **transitorio** vía `toolya` `cmd_id 0x64` y se **congeló el watchdog** (`SIGSTOP pluginloaderd`) para estabilizarlo → **dump COMPLETO con the third-party framework** (3.9 GB, 5344 archivos, `captures/full-dump-20261204-160932/`). Ver `docs/temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`. El snapshot post-mod ya existe de facto en ese dump. **ADB persistente al reboot ✅ CONFIRMADO en hardware** (cold-test 2026-12-04, Paso 9: ADB arriba sin toolya, `sys.usb.config`=`…,acm,adb`, sin reversión; ver `docs/temas/ADB_PERSISTENCIA_GOGGLES3.md` y `RE_WATCHDOG_BOOT_PERSISTENCIA.md`). **Objetivo #1 cerrado.**

### 3.2 Prueba Viva del WebSocket `DJIService.exe` (P1.1)
**Objetivo:** Validar `get_file_list` / `download_file_list` contra el servicio local.

**Entregable:** Respuestas JSON documentadas en `docs/05_PAYLOADS_Y_ARTEFACTOS.md` + script corregido si es necesario.

### 3.3 RPCs PLB1 + Captura de `the third-party framework-removal` (P2.2 / Fase U)
**Objetivo:** Invocar `device.adb.*` y `the third-party framework.remove.*` y capturar el flujo de desinstalación.

**Prerrequisito:** `capture-kit` parcheado (ver Fase 4).

**Criterio de "hecho" para Fase 3:** Estado físico documentado, ADB restaurado o explicado, y flujo de desinstalación capturado.

---

## Fase 4 — Ingeniería Inversa Profunda y Herramientas 🔴

Depende de: Fase 3 (para acceso dinámico) o puede ejecutarse en paralelo para partes estáticas.

### 4.1 RE de `libeagle_md_up.so` + `libthe third-party framework-native-installer.so` (P3.1)
**Objetivo:** Entender `cmac_wrap`, `ta_decrypt`, `the third-party framework_prepare_boot_security` y la VM/ofuscación.

**Avance (2026-11-26):** RE estático completado para el stack OTA:
- `libeagle_md_up.so` → `docs/temas/LIBEAGLE_MD_UP_RE.md` (agente/módulo, API 17 exports, 7 stubs, comandos, config gate).
- `libupgrade_upgrade.so` + `libupgrade_product.so` → `docs/temas/LIBUPGRADE_ENGINE_RE.md` (motor real: 406+135 exports, ejecución vía `popen_run_cmd_and_log`, verificación MD5/SHA1/CRC16/XML, A/B parallel, anti-rollback, capa producto batería/LED/FTP).
- `dji_sys` → `docs/temas/DJI_SYS_RE.md` (servicio de sistema: `PerformanceManagerService`/`android::perfmgr` = vector RCE `sys_perf`; GPS/DUSS + TEE; USB `libusb`; auth challenge-response `a100x`/ECC; `popen`/`system`; binario que varía entre versiones OTA).
- `libperfmgr.so` + `sys_perf_monitor` → `docs/temas/LIBPERFMGR_RCE.md` (implementación `HintManager`/`Node` con jsoncpp; `Node::Update` escribe a paths/fd; daemon con cgroups + `system()`; `commands.json` = tabla de dispatch inter-módulos).
- `libduml_rpc.so` / `libduml_dn.so` / `libduml_payload.so` → `docs/temas/LIBDUM_PROTOCOL_CORRELATION.md` (**✅ cierre 2026-11-28**): rpc = despacho/ACK sobre canales ICC (`dji_rpc_*`, `write_icc`); dn = registro/nodos (`dn_device_regist`); payload = negociación de canales FTP/IP/USB (`device_negotiate.c`). Correlacionado con `dumlv1_summary.json` (83,772 frames OUT, `0x00/0x2a` 82 MB) y endpoints `ep4`/`ep133`.

**Entregable:** `docs/temas/LIBTHIRD-PARTY_NATIVE_INSTALLER_RE.md` con mapa de funciones y lógica de TEE — 🔴 **pendiente (documento aún no creado)**.

**Nuevo (2026-12-04), 0 riesgo:** decompilar `liblog_util.so` (`log_init_encrypt_ctx`, `log_encrypt_fragment`) y `libamt_util.so` (`amt_get_derive_log_key`) de la baseline para confirmar el esquema LOGH de las gafas.

### 4.4 Cierres de Recuperación y ADB (Unidad A) — ✅ 2026-11-28
- `docs/temas/RECOVERY_INVENTORY.md`: qué se recupera de `baseline-20261124` (8 mounts + 26/26 raw, 7.29 GiB) vs qué falta (`/`, microSD, `normal`/`scp`/`tos` cifrados).
- `docs/temas/ADB_LOSS_DECISION.md`: línea temporal `session-04` (PC mata adb → companion libusb `ep4`/`ep133 n=-116` → sin handshake ADB); watchdog como `🟡` hipótesis; RPC `device.adb.*` y `usb_has_adb`/`wait_stock_usb`.

### 4.2 RE de `DJIService.exe` / `fs_usb.dll` (P1.2)
**Objetivo:** Hallar origen de `auth_key` CDN y protocolos `BULK-v1/v2`.

**Entorno (2026-11-28):** Ghidra 12.1.4 y ejecución por lotes verificados con una clase Java sintética. [Comandos y pruebas](docs/temas/GHIDRA_HARNESSES.md).

**Entregable:** Análisis Ghidra documentado + actualización de `docs/temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`.

### 4.3 Parche de `capture-kit` (P3.2) ✅ (2026-11-28)
**Objetivo:** Corregir `master.js` (Frida) y `mitm_addon.py` (query strings).

**Entregable:** `capture-kit/frida/master.js` y `capture-kit/mitm/mitm_addon.py` corregidos + tests de humo.

**Estado:** Aplicado (`875502e`).
- `master.js`: (1) `CreateFileW` ya no registra pipes (`\\.\pipe\`, `qt-*`) en `usbHandles` → elimina contaminación `WriteFile`; (2) `usb_control_msg` y `DeviceIoControl` con `dumpBuffer` dentro de `try/catch` (no crashea Frida). Verificado `node --check`.
- `mitm_addon.py`: `_safe_path_component` separa query del path y sanitiza `<>:"|?*` en nombres de archivo; `query` se registra en el JSONL. Verificado con tests (`/api/...?token=...` → `_api_v1_transfer`).
- **2026-12-04:** `DeviceIoControl` con índices de argumentos correctos (`args[1]` = IOCTL) y volcado según `lpBytesReturned`; hook `CloseHandle` añadido (limpia `usbHandles`). `run-the third-party framework-opera.ps1` con `-KeepAdb` y `-RemoveMitmCertOnExit`; `clean-failed-captures.ps1` mueve a `captures/_quarantine/` en lugar de borrar.
- **Pendiente:** filtro estricto `libusb0`; volcado de salida en `DeviceIoControl` solapado (`ERROR_IO_PENDING`).

---

## Fase 5 — Framework Propio y Reproducbilidad (Pilar 4) 🔴

Depende de: Fase 3 (ADB accesible) y Fase 4 (protocolos comprendidos).

> **Base ya disponible (2026-12-04):** el dump descifrado de las gafas trae lo que es, en la
> práctica, el **SDK/ABI de plugins de the third-party framework** — los ~30 headers `include/pluginloader/*.h`
> (`pluginloader.h`: `register_command`, struct de comando, flags `WEB/DESKTOP/PRIVILEGED`;
> `native_sources.h`; contrato USB `ffs.the third-party framework9`; `display_route.h`…), el formato de manifiesto
> `plugin.json`/`runtime.plan`, el empaquetado **opkg** y el mecanismo de enganche por
> **feature-contracts**. Esto des-arriesga 5.2/5.3. Arquitectura completa documentada en
> [`docs/temas/THIRD-PARTY_PLUGINS_ARQUITECTURA.md`](docs/temas/THIRD-PARTY_PLUGINS_ARQUITECTURA.md)
> (entender los plugins instalados = prerrequisito de esta fase, ✅ hecho). Pendiente para
> cerrar la fase: ~~RE del `preload`/shim~~ **✅ hecho** (mecanismo de inyección = LD_PRELOAD vía
> service-wrapper, [`docs/temas/RE_PRELOAD_SHIM_INYECCION.md`](docs/temas/RE_PRELOAD_SHIM_INYECCION.md)),
> ~~el dispatcher de `pluginloaderd` (§7.2)~~ **✅ hecho** (control.sock = NDJSON, ABI de comandos y
> gate reversados, [`docs/temas/RE_PLUGINLOADERD_DISPATCHER.md`](docs/temas/RE_PLUGINLOADERD_DISPATCHER.md)),
> ~~el gate de firma `pluginloader-elf-signature`~~ **✅ hecho** (resulta ser un comprobador de **ABI**,
> NO firma cripto, y **NO valida los `.so` de plugins** →
> [`docs/temas/RE_ELF_SIGNATURE_FIRMA.md`](docs/temas/RE_ELF_SIGNATURE_FIRMA.md): la inyección propia
> **no requiere firma**). **✅ Patrón mínimo de plugin disponible** (RE de un plugin real,
> [`docs/temas/RE_PLUGIN_FONT_ENGINE.md`](docs/temas/RE_PLUGIN_FONT_ENGINE.md): `plugin.json` + constructor
> `pluginloader_connect`/`register_command`/`dispatch` + hooks GOT), y **goggles-ui exporta una API
> de menú/OSD** (`the third-party framework_gui_native_menu_register_v1`, [`docs/temas/RE_PLUGIN_GOGGLES_UI.md`](docs/temas/RE_PLUGIN_GOGGLES_UI.md))
> para que un plugin propio aparezca en la UI de las gafas. **La cripto de instalación sellada
> (`VARTD001`/TEE, **P3.1**) NO es necesaria** para el framework propio (open-source, instalación por
> ADB con root, sin cifrado — ver [`docs/02_CONOCIMIENTO_CONFIRMADO.md`](docs/02_CONOCIMIENTO_CONFIRMADO.md)
> §6.1 "Mapa de cripto"), por lo que queda **fuera del camino crítico**. **✅ P4.3 (gancho de arranque)
> CERRADO (2026-12-04):** the third-party framework arranca vía `/vendor/default.prop` (`ro.boot.json=/vendor/lib64/the third-party framework-gui.json`)
> + `/system/etc/dji.json` con `self_lib` línea 657 + 2 `.so` + `chcon`, sin cifrado
> ([`docs/temas/RE_BOOT_HOOK_THIRD-PARTY.md`](docs/temas/RE_BOOT_HOOK_THIRD-PARTY.md)). Esto desbloquea tanto el
> **instalador unificado** (`framework/install/install-the third-party framework.ps1`, modos `ui` y `core` para unidad limpia,
> verificado offline) como el inyector independiente de the third-party framework (5.1).
>
> **Arquitectura elegida (Felipe, 2026-12-04): piggyback primero (5.0), independiente después (5.1).**

### 5.0 Validación "Hola Mundo" + Instalador Unificado 🟡 EN CURSO
> **Backlog + conceptos:** [`docs/temas/IDEAS_PLUGINS_PROPIOS.md`](docs/temas/IDEAS_PLUGINS_PROPIOS.md),
> [`docs/temas/CONCEPTOS_PLUGINS_THIRD-PARTY.md`](docs/temas/CONCEPTOS_PLUGINS_THIRD-PARTY.md),
> [`docs/temas/INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md`](docs/temas/INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md).
**Objetivo:** Cargar un `.so` propio por el **shim de the third-party framework** y validar el instalador unificado
(`framework/install/install-the third-party framework.ps1`, modos `ui` y `core` en gafas limpias).
**Estado:** `libthe third-party framework-helloworld.so` compilado (NDK r25c aarch64) en `framework/plugins/helloworld/build/`;
`framework/install/install-the third-party framework.ps1` completo y verificado offline (staging limpio 5.8 MB, sin secretos/logs,
`adb.conf=persistent=1`, `chcon`, progreso en vivo, rollback, driver `libusb`; confirmación `YES` en toda
corrida real + `-Yes` no interactivo, *fail-closed*). **Harness de build propio** en
[`framework/buildkit/`](framework/buildkit/README.md) (compila cualquier `framework/plugins/<name>` a `.so`
aarch64 con NDK r25c + runner de tests host; verificado con `helloworld`). **Siguiente:** prueba en
hardware en la 2ª G3 (primero `-DryRun`, con autorización explícita).

### 5.1 Herramienta de Inyección Propia (independiente de the third-party framework)
> Instalación propia y gancho de arranque en `/vendor` ya resueltos (`docs/temas/RE_BOOT_HOOK_THIRD-PARTY.md`,
> P4.3 ✅); resta construir un `.so` boot-hook propio mínimo (sin depender de los binarios de the third-party framework) y
> validar en hardware.
**Objetivo:** Script/herramienta para inyectar archivos/scripts en las gafas sin depender de the third-party framework ni de `the third-party framework-companion.exe`.

**Entregable:** `framework/inject/` con README y ejemplos reproducibles.

### 5.2 Sistema de Plugins Propios
**Objetivo:** Formato de paquete propio **abierto y sin cifrar** (manifiesto `plugin.json` + layout en
`lib/plugins/<id>/` + entrada en `run/preload/<svc>.list`) para instalar modificaciones. **Sin firma ni
sellado** (ver §6.1 "Mapa de cripto" en `02`).

**Entregable:** `framework/plugin-template/` + guía de desarrollo.

> **Estado al 2026-12-10 (2.ª G3, fw `01.00.1600` build `38460`).**

- ✅ **Vídeo analógico REAL en pantalla con cadena 100% propia:** VTX -> receptor Sparrow2 (hook propio, bringup fail-closed, perfil `za530_pro`) -> `s2_sdr_daemon` -> `sdr-canvas.bin` -> `analog-compositor` (`plane-punch`, NV12) -> pantalla con la UI DJI encima. [Procedimiento y resultados](docs/temas/ANALOG_RF_BRINGUP_G3_1600.md).
- ✅ **Compositor:** `plane-punch` (VIDEO0 order 0 + GRAPH0 perforado) validado en ARGB y NV12 (filas de 2048 B); acelerado (conversión por filas, inotify, fuente de prueba) con 0 descartes en gafas. [Bitácora](docs/temas/ANALOG_COMPOSITOR_G3.md), [60 fps](docs/temas/COMPOSITOR_60FPS_SOL.md).
- 🟡 **Calidad del analógico:** hoy ~8,6 cuadros/s, sin color y poco nítido (captura por ráfagas). El parche L1C2 de RX continuo está integrado pero no basta. **Fase 2 integrada (host verde, pendiente de gafas):** lector USB continuo (32 URB de 64 KiB, anillo 8 MiB), demodulación FM-S8 en el Cortex-M7 (hook G3 7 598 B) y CVBS desde FM en el daemon (`--transport fm`, vuelve a ráfagas ante fallo); en host 60 campos/s en color, 15,4 MB/s. [Bitácora y prueba en gafas](docs/temas/ANALOG_FASE2_FM_STREAMING.md), [RX continuo](docs/temas/RX_CONTINUO_L1C2_G3.md).
- ✅ **Referencia del framework de terceros observada en vivo** (solo lectura): lector USB continuo con 32 URB, decodificación en ARM64, `/dev/dji_c2d`, filas por `memfd`, arranque/salida del analógico por fases (salida sin reinicio), toma de controles stock (menú lateral y barra inferior). [Observación](docs/temas/THIRDPARTY_ANALOG_OBSERVE.md). Mapa de perfiles de radio por dron en [ANALOG_RF_BRINGUP_G3_1600](docs/temas/ANALOG_RF_BRINGUP_G3_1600.md).
- ✅ **Crash de primer arranque del panel RESUELTO:** guard `McTutorial` en el loader (singleton a cero antes de `init_core`); 3/3 primeros arranques limpios en gafas. [Bitácora](docs/temas/MCTUTORIAL_MITIGATION.md).
- ✅ **Panel — teclas y estado stock:** códigos EW del 5D mapeados (205–208 direcciones, 209 OK, 201 Back); `stock_closed_250` funcionando (presupuesto 2048 nodos + reintentos). [Bitácora](docs/temas/PANEL_SCAN_BUDGET_SOL.md).
- 🟡 **Panel — menú lateral nativo:** ✅ v0.2.1 validado en gafas (abre solo con interfaz limpia, menús direccionales, mapa físico del 5D). 🟡 v0.2.2 clic stock y 🟡 v0.3 (barra Plugins/Settings/Info, cascada, interruptor nativo, ajustes A/B) listos en host (28/28), pendientes en gafas. Siguiente: ocultar avisos de DJI por filtro, sonidos de DJI, perfiles de color. [Bitácora](docs/temas/CONTROL_PANEL_V03.md).
- 🟡 **Analógico — calidad:** FM-S8 en el M7 no llega a tiempo real ([FM_S8_M7_RATE](docs/temas/FM_S8_M7_RATE.md)); el framework de terceros discrimina en el firmware del módem ([FMS1_PRODUCER_RE](docs/temas/FMS1_PRODUCER_RE.md)). Rumbo: RAW zero-copy + discriminación en el A53 con hilos RT ([ANALOG_RAW_A53](docs/temas/ANALOG_RAW_A53.md), en curso).
- 🟡 **Selector "WTF-G3 Analog"** (Status -> Switch) publica `menu.cmd` (validado); pendiente el flujo completo menú -> daemon -> vídeo. [Bitácora](docs/temas/ANALOG_CLICK_ACTION_SOL.md).
- Idea futura (usuario, 10 dic): **menú circular tipo torta** como aspecto alternativo del panel (sectores por dirección del 5D, centro = OK), dibujado por nosotros en la capa de la GUI (vía validada por el compositor en modo `gui`); tras cerrar la apertura con interfaz limpia del menú actual.
- Pendientes de diseño: barra inferior en modo analógico (Band/Channel/Aspect/Record) reutilizando la barra stock; salida del analógico sin reinicio; escalado con `dji_c2d` y filas por memoria compartida.

### 5.3 Guía de Desarrollo para la Comunidad
**Objetivo:** Documentar cómo crear e instalar plugins (abiertos, sin firma).

**Entregable:** `docs/GUIA_DESARROLLADOR.md`.

**Criterio de "hecho":** Un plugin de ejemplo (p. ej., un script de diagnóstico) instalado y ejecutado desde la herramienta propia.

---

## Aportes a OpenDJI — episodio externo ⛔ CERRADO / ✅ internalizado (2026-12-07→08)

Entre el 2026-12-07 y el 08 se intentó contribuir hallazgos *clean-room* de G3 al proyecto
open-source **OpenDJI** (`LAP87/OpenDJI`) en 6 PR (`#3 #6 #7 #8 #9 #12`). **LAP87 cerró los 6**
por su política de procedencia (`CONTRIBUTING.md`: no acepta material derivado de firmware
propietario decompilado ni referencias al producto comercial the third-party framework). **Nada se mergeó ni se
filtró** upstream. **Decisión (Felipe, 2026-12-08): no publicar fork ni repo; mantener todo
interno en `visualRea`** (un solo repo, para evitar un takedown) y tomar de OpenDJI solo lo
**MIT y útil** con atribución. Fuente autoritativa y detalle:
[`docs/temas/OPENDJI_ECOSISTEMA_G3_APORTES.md`](docs/temas/OPENDJI_ECOSISTEMA_G3_APORTES.md) §Paso 14.

**Valor conservado para la Fase 5:** el **Frente 3** produjo, auditado y host-verified (clean-room,
sin secretos, **nada probado en gafas**), un **loader de arranque propio para G3** que carga un `.so`
vía `ro.boot.json`/`self_lib` del `libduml_frwk.so` stock —sin `LD_PRELOAD` ni deadlock bionic— más
un instalador/reversor `g3_boot_json_install.py` (fail-closed por `ro.product.device`+build,
`--dry-run`/`--revert`). Es directamente aprovechable para **§5.1 (inyección propia independiente de
the third-party framework)**. Bitácora [`docs/temas/OPENDJI_FRENTE3_BOOT_JSON.md`](docs/temas/OPENDJI_FRENTE3_BOOT_JSON.md);
runbook de hardware [`docs/temas/OPENDJI_FRENTE3_PRUEBA_HARDWARE.md`](docs/temas/OPENDJI_FRENTE3_PRUEBA_HARDWARE.md).

---

## Fase 6 — Abstracciones Futuras (Pilar 5) 🔴

Depende de: Fase 5 (framework estable).

### 6.1 Abstracción de Protocolos
**Objetivo:** Extraer `DUML`, `PLB1` y `IM*H` en librerías reutilizables (Python/TypeScript) no acopladas a Goggles 3.

### 6.2 Documentación de Extensibilidad
**Objetivo:** Documentar qué cambiar para soportar otros dispositivos DJI (p. ej., VR, drones con firmware similar).

### 6.3 (Extensión parkeada) Interoperabilidad RF: ¿enlace O4 en gafas antiguas (V2)?
**Idea de Felipe (aparcada).** Nota de factibilidad en [`docs/temas/EXTENSION_O4_V2.md`](docs/temas/EXTENSION_O4_V2.md):
el enlace O4 no vive en the third-party framework sino en el firmware stock / SoC de banda base (pista: módem `sparrow2`/`za530`/pigeon);
la compatibilidad la fija la **generación de radio**; O4→V2 es compat *hacia adelante* (techo de hardware probable).
Target distinto y mayor (RF/DSP); retomar solo tras cerrar Fase 5.

**Entregable:** `docs/EXTENSIBILIDAD.md` + librerías en `framework/lib/`.

---

## Antes de publicar el repositorio (checklist de limpieza)

Auditoría del 2026-12-10: el código propio (loader, mods `control-panel`/`analog-compositor`/
`panel-keydiag`, `framework/sdr`) **no reutiliza identificadores, formatos ni nombres del
framework de terceros**. Solo usa símbolos de DJI y de Embedded Wizard (`Du*`, `Mx*`, `Ew*`).
Lo que hay que retirar o reescribir al publicar:

- [ ] `framework/plugins/helloworld/`: prueba de concepto **para** el framework de
      terceros. Usa su API (`pluginloader_*`, `the third-party framework_gui_*`, ids `the third-party framework-*`). Hay que
      excluirla.
- [ ] `framework/install/*the third-party framework*` y `Build-InstallerBundle.ps1`: instalador y
      desinstalador **del** framework de terceros (de una fase anterior). Hay que
      excluirlos.
- [ ] `framework/mods/mods/menu-inject/menu-inject.conf` y `test_contract.py`: comentarios
      de procedencia que lo nombran. Hay que pasarlos a "el framework de terceros".
- [ ] `docs/`: "the third-party framework" → "el framework de terceros", y retirar los volcados de sus
      configuraciones (ver memoria del proyecto `prepublicacion-scrub-the third-party framework`).
- [ ] Renombrar `wtfg3_*` → `wtfg3_` en una sola pasada.
- [ ] Limpiar del historial los secretos y IDs (keyvault local `secrets/`).

## Mapa de Dependencias Críticas

```
Fase 0 ✅
  └── Fase 1 (Git/Docs) ✅
        ├── Fase 2 (Disco: JS ✅ + OTA ✅) — sin hardware
        │     └── Fase 4 (RE profundo + parches)
        │           └── Fase 5 (Framework)
        │                 └── Fase 6 (Futuro)
        └── Fase 3 (Vivo: ADB + WS + the third-party framework) — requiere hardware
              └── Fase 5 (Framework necesita ADB)
```

**Regla:** Fase 2 puede avanzar sin gafas conectadas. Fase 3 y 5 requieren hardware y autorización. Fase 4 puede avanzar parcialmente en disco (estático) pero necesita acceso dinámico para completar.
