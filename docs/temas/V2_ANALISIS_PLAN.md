# V2 — Plan de análisis coordinado (índice compartido)

> **Backbone de la investigación multi‑chat del framework V2.** Lo lee cada chat Paseo antes de
> empezar. Principio anti‑túnel: **una sola base de captura alimenta a todos los frentes**; cada chat
> minería la MISMA base y **publica aquí** (§6) lo que toque a otros frentes. Coordinador: sesión main.
> Regla de certeza: ✅ Confirmado · 🟡 Hipótesis/Parcial · ❌ Descartado.

## 0. Premisa (corrección de Felipe, 2026-12-11)
**Todo el RE profundo previo fue de v1.** v2 **funciona distinto** y apenas lo conocemos. Los chats
**caracterizan v2 desde cero en sus propios términos**; v1 es solo **contraste** ("aquí v2 diverge"),
NO molde. No asumir que un subsistema de v2 se parece a su equivalente v1 (incluye el DSP).

## 1. Fases
- **Fase 0 (coordinador, sin gafas, EN CURSO):** caracterización compartida del volcado `framework-V2`
  (este doc, §3–§4). Para que ningún chat re‑descubra la estructura básica de v2.
- **Fase 0.5 (HW — instalar v2 BIEN en gafas limpias):** ✅ **CERRADA (2026-12-11).** v2 instalada
  en limpio con el modelo disabled/on-demand y reinicio por sysrq; el analógico funciona en pantalla.
  Bundle `wtfosG3v2-full.zip` y desinstalador universal validados en hardware (interversión v1/v2;
  DJI Assistant reconoce y actualiza). Ver `SESION_ADB_FRAMEWORK_V2_20261211.md` §14 y
  `WTFOSG3V2_BUNDLE.md`. Receta original en §5.
- **Fase 1 (chats, estática):** cada frente profundiza sobre el **volcado limpio** `clean-v2-20261212`
  (§3b; fuente de verdad desde 2026-12-12). `framework-V2` queda solo como contraste del instalador oficial.
- **Fase 2 (HW — captura viva única):** una sola sesión en la v2 funcionando que capture TODO a la vez
  (§7), diseñada con lo que la Fase 1 deje pendiente. No repetir pruebas.

## 2. Frentes → chats Paseo (cada uno con bitácora `docs/temas/V2_<frente>.md`)
| Chat | Alcance | Modelo |
|---|---|---|
| **v2-plugins** | provisioning (disabled/on‑demand), pluginloaderd, opkg/receipts, diff v1→v2, instalador limpio (§5) | Opus 5.5 high |
| **v2-analog-dsp** | arquitectura analógica de v2 desde cero; ¿DSP distinto?; sealed blob; gate receiver‑transaction; modem load | Opus 5.5 high |
| **v2-ui-panel** | goggles‑ui v2 (0.3.193), menú/OSD/fuentes; relación con nuestro control‑panel | Sonnet 5.5 |
| **v2-system-adb-boot** | boot hook, preload/shim, watchdog/ADB, security/unlock, crypto/install en v2 | Opus 5.5 high |

## 3. Caracterización v2 (Fase 0 — seed)
- **Fuente:** `captures/framework-V2/` (volcado FS completo de una unidad v2 que **funciona**, 5.4 GB,
  ignorado). Árbol the third-party framework: `captures/framework-V2/blackbox/system/the third-party framework/`.
- **Paquetes/versiones (opkg status):** core 0.3.243, standard 0.3.243, goggles‑ui **0.3.193**,
  analog‑video **0.3.122**, font‑engine **0.5.43**, log‑tcp 0.1.11, bulk 0.2.22.
- **Binarios de plugin (v2 vs v1 dump 2026‑12‑04):** `libanalog_loader.so` 3.593.256 (v1 3.568.616,
  **+24 KB**), `libanalog_video.so` 3.145.768 (v1 3.023.424, **+122 KB**), `libfont_engine.so` 222.408.
  Blob sellado ChaCha20: mismo offset/tamaño (0xc000 / 1.769.472 B) pero **contenido distinto** — la
  capa ChaCha20 impide saber en estático si el DSP subyacente cambió (🟡, lo resuelve v2‑analog‑dsp con
  volcado descifrado en Fase 2).

## 3b. Volcado limpio — fuente de verdad de Fase 1 (2026-12-12)
- **Por qué (Felipe, 2026-12-12):** la unidad del tercero trae cifrado/estado ajeno que mete ruido; en
  nuestra unidad limpia con **nuestra** v2 no hay bloqueos de watchdog ni dependencias.
- **Fuente:** `captures/clean-v2-20261212/` (ignorado). `tree/` = `/blackbox/system/the third-party framework` (386 archivos,
  `run/` tmpfs excluido del tar); `cv2/run/` = instantánea de `run/` (status, `dvr-enc/venc.json`, listas
  de preload, `service-descriptor.conf`); `cv2/proc/` = cmdline+maps de `dji_glasses` (978),
  `pluginloaderd` (2097) y `the third-party framework-analog-host --serve` (3037); `cv2/meta/` = ps, mount, SELinux, uname,
  `ls -lRZ` (contextos), sha256; `cv2/dji_glasses` = binario `/system/bin`.
- **Manifiesto en git:** `docs/temas/clean-v2-20261212.manifest.txt` (tamaño+sha256+ruta).
  ✅ 386/386 hashes del PC coinciden con los calculados en las gafas.
- **Captura con el sistema vivo:** root, SELinux Permissive, build 38460, sin congelar daemons; el
  analógico estaba funcionando durante el volcado.
- ✅ **Diff por hash contra `framework-V2` (sin `run/`):** 374/386 **idénticos bit a bit**, incluidos
  todos los `bin/`, `sbin/`, `lib/`, `libexec/`, `share/` e `include/`. Por eso el análisis estático de
  código ya hecho sobre `framework-V2` **sigue siendo válido**. Lo que cambia es solo el estado:
  - 11 distintos: 10 logs de `var/log/` + `etc/plugins/analog-video.state`.
  - 1 solo en el limpio: `etc/adb.conf` (ADB persistente propio).
  - 45 solo en el tercero: `var/cache/` (18: previsualizaciones de font-engine, slots de resource-io),
    `var/install/` (13: 4 `.the third-party frameworkbundle` archivados, 7 receipts, `status.json`, `install.lock`),
    5 locks de `var/state/font-engine*`, 3 `etc/*.lock`, `var/lib/font-engine/.lock`,
    `var/recovery/pc-link-install(.lock)`, `var/log/sealed-install.log`, `etc/bulk.token`,
    `var/security/device.id`.
- ✅ Nuestra v2 funciona **sin** `var/install/` (archivos, receipts, status) ni `var/recovery/`: son
  artefactos del instalador oficial (pc-link), no estado necesario. Sirven como contraste de cómo
  instala el oficial (frente v2-plugins), no como molde.
- ✅ **Runtime (maps):** `dji_glasses` mapea goggles-ui + pluginloader(+shim) + analog-video +
  font-engine; `pluginloaderd` no mapea ningún `.so` de the third-party framework (servicio de comandos);
  `the third-party framework-analog-host --serve` mapea libpluginloader + libanalog_loader + libanalog_video.

## 3c. Mapa de evidencia ya extraída (2026-12-12) — usarla antes de pedir capturas nuevas
El volcado limpio (§3b) es la base del **árbol de archivos**, pero no reemplaza las pruebas y
extracciones previas. Todo vive en `captures/` (ignorado). Cada frente revisa las suyas **antes** de
anotar algo como pendiente de Fase 2. Descripciones verificadas listando la carpeta; 🟡 = inferido
del nombre, confirmar al abrirla.

| Evidencia (`captures/…`) | Qué contiene | Frente | Doc que la explica |
|---|---|---|---|
| `clean-v2-20261212/` | árbol the third-party framework + `run/` + maps + meta de **nuestra** v2 | todos | §3b |
| `framework-V2/` | FS completo de la unidad del tercero (v2) | todos (contraste) | §3, `framework-v2.manifest.txt` |
| `full-dump-20261204-160932/` | FS completo con v1 | todos (contraste v1) | `dump-full-20261204.manifest.txt` |
| `v2-ref-working-20261211/` | logs (`analog-session`, `goggles-ui`), inventario de rutas y SHA256 de la v2 de referencia | plugins, ui-panel | `SESION_ADB_FRAMEWORK_V2_20261211.md` |
| `v2-analog-live-20261211/` | maps + ps + árbol the third-party framework con el analógico del tercero **en vivo** | analog-dsp | `v2-analog-live.manifest.txt` |
| `v2-live-snaps-20261211-221756/` | `live.log` de instantáneas en vivo | analog-dsp | `SESION_ADB_FRAMEWORK_V2_20261211.md` |
| `v2-dvr-20261211/` | 2 grabaciones DVR sin procesar, SEI extraído, frames, traza | analog-dsp | `V2_DVR_ANALISIS.md`, `v2-dvr.manifest.txt` |
| `thirdparty-modem-imgs-20241211/` | `ap/cp/dsp/l1c.img` que carga el tercero + SHA256SUMS | analog-dsp | `ALT_MODEM_BRINGUP.md` |
| `sparrow2-plain-{alt,stock}-*/` | imágenes del modem en claro (ap/cp/dsp/l1c) + log UART del LK | analog-dsp | `LK_BYPASS_PATCH.md`, `LK_VERIFY_BYPASS.md` |
| `dsp-plain-*-predsp/`, `dsp-plain-oracle/` | `dsp_plain.bin` por perfil (stock, alt, wa140, wa233, wa520, wa521, wm1695) | analog-dsp | `HANDOFF_DSP_RE.md`, `DSP_ISA_RE.md` |
| `recon-coarse-stock-*/`, `recon-diag*/`, `recon-predsp-stock/` | barridos de reconocimiento (`.tsv`) | analog-dsp | `V2_RECON.md`, `SEALED_OBJECT_RE.md` |
| `enter-frozen-*/`, `enter-adb-*/` | logs de toolya al entrar por ADB a la unidad del tercero | system-adb-boot | `SESION_ADB_FRAMEWORK_V2_20261211.md` |
| `adb-the third-party framework-*`, `adb-race-*`, `adb-persist-*`, `coldtest-*`, `initoverride-*`, `diag*`, `setpersist-*`, `free-persist-*`, `apply-persistent-*`, `devaccess-*` | pruebas de persistencia de ADB y carrera con el watchdog (v1, 2026-12-04) | system-adb-boot | `ADB_PERSISTENCIA_GOGGLES3.md`, `RE_WATCHDOG_BOOT_PERSISTENCIA.md` |
| `the third-party framework-opera-20261203-05/` | app de PC instalando: frida, mitm, procmon, pcap USB | system-adb-boot, plugins | `RE_INSTALADOR_SELLADO.md` 🟡 |
| `session-2026112*`, `session-20261130-*`, `dji-originalfirm-install*/` | sesiones frida y capturas de instalación de firmware stock 🟡 | system-adb-boot | `06_INVENTARIO_FUENTES.md` §2.3 |
| `tombstone_panel_firstboot_20261210_extracto.txt` | tombstone del primer arranque de nuestro panel | ui-panel | — |
| `ghidra-v2-*/`, `v2-analog-dsp/`, `v2-ui-panel-scratch/` | proyectos Ghidra y trabajo de cada frente | su frente | bitácora del frente |

- `v2-live-vs-frozen-20261211-215949/` está **vacía**: esa comparación quedó solo en la bitácora de sesión.

## 4. Divergencias v1→v2 confirmadas (hasta ahora)
- ✅ Plugin analógico v2 es build nuevo y mayor (loader/video/sealed distintos).
- ✅ Modelo de provisioning de features = **disabled/on‑demand** (ver §5), no `enabled/preload`.
  ⚠️ *Corrección v2-plugins (H1/H10):* **no es divergencia v1→v2** — v1 ya era on-demand; el
  `enabled/preload` venía de nuestro motor. Diff v1→v2 real: versiones de paquete, 7 binarios y
  `pluginloader-boot` (difiere la precarga si hay enlace de vídeo vivo). Ver `V2_PLUGINS.md` H10.
- 🟡 Todo lo demás (boot hook, watchdog, UI, crypto) **sin caracterizar en v2** — pertenece a los chats.

## 5. Receta de instalación v2 (Fase 0.5) — por qué falló y cómo hacerlo bien
De la unidad v2 que funciona (`framework-V2/.../the third-party framework/var/state/`):
- `var/state/enabled/` contiene **solo** `bulk`, `goggles-ui`, `log-tcp` (plugins de **sistema**).
  **NO** meter `analog-video` ni `font-engine` en `enabled/` (eso da un toggle visible pero **inerte**).
- *Features* aprovisionados aparte: `var/state/runtime/{analog-video,font-engine}` (+`.lock`),
  `var/state/font-engine-active/*`, `var/state/font-engine-metadata/*`, `var/state/font-engine.conf`.
- `etc/plugins/analog-video.state` = **8192 B** (seed AVSTATE); `etc/plugins/analog-video.s2.lock` en
  **modo 0600, size 0** (en el volcado sale 0644 por pérdida de modos de `adb pull`; **fijar 0600 en vivo**).
- ✅ **La instalación v2 en sí funciona** (sobre-instalación válida, sin clean install):
  `install-the third-party framework-v2.ps1 -IncludeAnalog -IncludeFontEngine -Yes` empuja binarios v2 + perms
  correctos (`.s2.lock` 0600, `resource-io` 0700). font-engine confirmado funcional (8/8 hooks);
  `.so` de analógico cargado. El motor **sí** empuja binarios/perms bajo los `-Include*`; core-only
  **no** instala los features. Fuente: `SESION_ADB_FRAMEWORK_V2_20261211.md` §6.
- ✅ **Provisión on-demand ya implementada en el wrapper** (2026-12-11): el motor deja los features
  en `enabled/preload` (modelo v1); `install-the third-party framework-v2.ps1` ahora, tras el motor, los **convierte a
  disabled/on-demand** (quita `var/state/enabled/<feature>`, restaura seed `var/state/runtime/<feature>`
  8192 B + `.lock` 0600 root:root desde el dump) y reinicia. `-NoOnDemand` deja el modelo del motor
  para comparar. Verificado sin hardware: sintaxis + parseo de args + plan `-DryRun` contra el dump.
- ✅ **Modos VERIFICADOS en la unidad v2 en vivo** (2026-12-11, `stat`/`ls -Z` con `pluginloaderd`
  congelado para sostener ADB): `var/state/runtime/{analog-video,font-engine}` y sus `.lock` =
  **0600 root:root**, contexto **`u:object_r:system_data_file:s0`**; dir `var/state/runtime` (y
  `enabled`, `font-engine-active/metadata`, `var/cache/resource-io`) = **0700 root:root**;
  `var/state/enabled/{analog-video,font-engine}` **AUSENTES** (confirma on-demand). El post-paso ya
  replica esto (0600 archivos + 0700 dir + `chcon system_data_file:s0`).
- ⚠️ **v1 ≠ v2 en modos:** `etc/plugins/analog-video.state` en la v2 real = **0644** (el motor v1 lo
  fuerza a 0600); los dirs `var/state/*` en v2 = **0700** (la manta `chmod -R go=rX` del motor los
  dejaría 0755). No asumir el esquema de v1. [[plugins-disabled-ondemand-vs-enabled-preload]]
- ✅ **Vivo vs congelado (idle) = idénticos** (2026-12-11): 4 instantáneas con el loader vivo
  (`State:S`) dan el mismo md5/mtime en `runtime/*`, `.state`, `font-engine.conf`, `run/*.status`
  que lo leído con el loader congelado; `SIGSTOP` no altera bytes ⇒ las lecturas en frozen son
  válidas. Lo exclusivo del estado vivo (telemetría, IQ, `admit_live`) está en memoria compartida y
  solo con sesión analógica activa. Método de captura en v2 (ADB se cierra solo, un daemon lanzado
  por `adb shell` muere con la conexión): **una instantánea corta por ventana** de `toolya adb --yes`.
  Evidencia local: `captures/v2-live-snaps-20261211-221756/live.log`.
  [[v2-adb-captura-ventana-vivo-vs-congelado]]
- ✅ **Receta limpia consolidada (v2-plugins, 2026-12-12, sobre `clean-v2-20261212`):**
  `V2_PLUGINS.md` **H11**. Nuestra copy-install reproduce todo lo que hacen los `postinst` de opkg
  (H8) **salvo uno**: `etc/bulk.token` lo genera `pluginloader-bulk.postinst`, no el binario; en la
  limpia falta ⇒ `run/bulk.status` = `token-error` y el broker USB bulk no arranca (vídeo/OSD/menú
  sin afectar). Paso a añadir: generar el token **en el dispositivo** (24 B urandom→base64, 0600).
  `var/install/*` y `var/recovery/pc-link-install` del oficial solo se usan durante una transacción
  opkg o en la desinstalación (opcional) ⇒ no hacen falta (H7). Dirs `var/state/*` en **0755**
  funcionan en la limpia (solo `runtime/` 0700); el 0700 del tercero no es requisito (H6).
- 🟡 **Por verificar en vivo (Fase 0.5):** que, tras quitar el marcador preload, los features sigan
  disparándose por la vía nativa (font-engine por el sistema de fuentes; analog por selección de
  fuente). Es el único salto no verificado del cambio.
- 🟡 **No confundir** `analog-video runtime result=-1` con fallo de instalación: es el **gate del
  receiver** (`admit_live` exige telemetría viva del host analógico; el VRX está integrado, falta que
  el host arranque y publique — `start rejected before receiver transaction`). **Diagnóstico del
  arranque del host = frente `v2-analog-dsp`, NO instalación.** Memorias
  [[analog-gate-receiver-transaction]], [[plugins-disabled-ondemand-vs-enabled-preload]]. Detalle:
  `SESION_ADB_FRAMEWORK_V2_20261211.md` §6–§8/§10/§13.

## 6. Tablero de hallazgos cruzados (cada chat publica aquí lo que toque a otros)
_(los chats añaden: «[v2-analog-dsp] el loader v2 referencia X que afecta a v2-system», etc.)_
- **[v2-plugins → v2-system-adb-boot]** ✅ `libexec/pluginloader-boot` es el único script del core que
  cambia v1→v2: nueva `aircraft_link_live()` — si el servicio stock tiene hilos `WL_strm_to_vdec`/
  `WL_prot_recv_ta`, **no** lo reinicia para inyectar la precarga (`start` + log *"serving a live
  link; deferring preload restart"*); la inyección queda para el próximo arranque sin enlace.
  `V2_PLUGINS.md` H10.
- **[v2-plugins → v2-system-adb-boot]** ✅ `etc/boot-entry` = `gui-v1` hace que `core.postinst` **no**
  cree `bootstrap/bin/boot_handoff.sh` ni `boot.d/50-pluginloader.sh`; el arranque va por la
  entrada `gui-v1`. H8.
- **[v2-plugins → todos]** ✅ En la limpia **`pluginloader-bulk` no corre** (`token-error`, falta
  `etc/bulk.token`) y 🟡 **`pluginloader-log-tcp` tampoco aparece en `ps`**. Cualquier herramienta o
  captura de Fase 2 que dependa del broker USB bulk/PLB1 o del puerto 9077 fallará hasta generar el
  token. H5/H9.
- **[v2-plugins → v2-ui-panel]** 🟡 `var/log/events.ndjson` limpio: 9× `font-engine`
  *"goggles-ui.extensions.setting.set failed rc=-1"* (categoría RESOURCE) entre *"font engine waiting
  for goggles UI"* y la carga; en el tercero solo 1×. Las fuentes funcionan (8/8 hooks). Ver si es
  carrera de arranque o un setting que falta en la limpia.
- **[v2-system-adb-boot → v2-plugins, todos]** ✅ Cierra el 🟡 de log-tcp y añade un efecto en ADB: sin
  `bulk.token`, `module-manager start bulk` falla y `pluginloader-gui-boot` (`set -eu`) **sale tras
  `usb-ready`**: no arranca `log-tcp`, no escribe `run/gui-adopted` y el **watchdog ADB no se arma**.
  Al generar el token en el instalador, el watchdog empezará a actuar: ADB persistente sigue bien
  (`adb.conf`), pero una entrada temporal por toolya se cerrará sola, como en la unidad del tercero.
  `V2_SYSTEM_ADB_BOOT.md` §3.
- **[v2-system-adb-boot → todos]** ✅ `pluginloaderd` v2 = v1 en código (solo cambia la cadena de
  versión). `pluginloader-gui-boot`, `the third-party framework-device-access`, upgrade-guard, removal y `/vendor` son
  idénticos. El arranque activo es `gui-v1`, y `pluginloader-boot` (safe-mode, boot-attempts) es el
  camino retirado. §1–§2.
- **[v2-system-adb-boot → Fase 2]** ✅ El flag `/dev/.the third-party framework_adb_authorized` exige **uid 0**, modo sin
  bits de grupo ni otros y 42 B. Que en el tercero "el flag válido no baste" se debe a una **carrera**:
  la restauración ya está en vuelo y no vuelve a leer el flag. No hay validación oculta. §2.
- **[v2-ui-panel → v2-plugins]** ✅ Respuesta a los 9× `setting.set failed rc=-1`: font-engine pide a
  goggles-ui cambiar el ajuste stock `osd.resolution` y `nse_set_command` responde
  `setting_unavailable`/`busy` mientras no tiene capturado el grupo OSD stock. Los 9 caen seguidos en
  el **primer** arranque (pid 979) y **0** en el siguiente (pid 978): carrera de arranque, no un ajuste
  ausente. `V2_UI_PANEL.md` §4.4.
- **[v2-ui-panel → v2-plugins]** 🟡 Nuestra unidad no tiene `var/cache/font-engine/previews/` (el tercero
  tiene 8 `preview-N.slot` de 1 576 960 B, 0600). Según `preview_slots.h` solo se crean al instalar o
  migrar. Decidir si el instalador las provisiona (vacías, `vps_provision`). Si no, la vista previa de
  fuentes puede no aparecer. §4.3.
- **[v2-ui-panel → v2-system-adb-boot]** ✅ Otro efecto de que falte `run/gui-adopted`: goggles-ui hace
  `OSD startup read stage=-5` en todos nuestros arranques (la referencia pasa a `stage=0 saved=1` a los
  ~15 s), así que no restaura el estado OSD/compartición stock al arrancar. Se arregla con el mismo
  `bulk.token`. §4.5.
- **[v2-ui-panel → v2-system-adb-boot]** 🟡 En el primer arranque de nuestra v2 (`boot=9f1cacd7…`),
  `boot-shim.log` muestra `startup failed` y después **5 relanzamientos del GUI** cada ~14 s
  (pids 2868→4489, solo hasta `early UI hooks ready`). El tercero no tiene ninguno. Causa abierta:
  ¿la secuencia de `gui-boot` fallida o el crash de McTutorial del primer arranque? (v2 registra
  `tutorial fresh-allocation default armed=1`). Hacen falta tombstones. §4.6.
- **[v2-ui-panel → v2-analog-dsp / DVR]** ✅ El REC nativo con analógico lo desvía goggles-ui: GOT
  hooks sobre `handle_record_capture_key_event` y `gls_handle_record_capture_{event,toggle}` de
  `dji_glasses`; modo por `dji.analog.reckey`/`persist.sys.analog.reckey` (sin propiedad = 3 =
  siempre al DVR analógico); llama `av_dvr_request_v1(1,-1)` desde el hilo `the third-party framework-ui-dvr`. §4.1.
- **[v2-ui-panel → todos]** ✅ El formato VFR de ajustes (`storage_record.h`) usa **CRC-32** sobre la
  cabecera con `checksum=0` más el payload. Escribir exige 0600 y crea `<nombre>.lock`. §3.1.
- **[v2-analog-dsp → sealed-object / todos]** ✅ El loader analógico (idéntico v1/v2, byte a byte)
  incrusta **13 hashes SHA-256** (allowlist): 4 = imágenes stock `za530_pro/{ap,cp,dsp,l1c}.img`
  (verify-stock), 4 = conjunto reconstruido que coincide con `captures/thirdparty-modem-imgs-20241211/`
  (`native image reconstruction`/`private reconstructed image hash`), 5 sin identificar. La suma de las
  4 del tercero (**1 753 536 B**) ≈ blob sellado (**1 767 992 B**) ⇒ el blob reconstruye el conjunto
  **ap/cp/dsp/l1c completo**, no solo el DSP. Precisa la pregunta abierta de `SEALED_OBJECT_RE.md`.
  `V2_ANALOG_DSP.md` H4/H5.
- **[v2-analog-dsp → Fase 2]** ✅ Cadena RF→vídeo confirmada en **nuestra v2 limpia** (llega sola a
  `run-video`): `receiver transaction accepted` → loader `preflight/quiet-preflight/load-candidate/
  check-candidate` (reconstrucción+verificación, 4–5,5 s c/u) → `start/run-video`. Datos del módem por
  `the third-party framework-analog-host --reader --interface 7 --endpoint 0x88` (bulk IN). No RE de la ISA del DSP (regla).
  `V2_ANALOG_DSP.md` H6/H7.
- **[v2-analog-dsp → v2-plugins (cierre)]** ✅ El `.s2.lock` en el volcado sale **0644** por pérdida de
  modos del pull; el gate S2 del loader exige **exactamente 0600** en vivo (ya sabido). El instalador
  limpio debe fijarlo. `V2_ANALOG_DSP.md` H6.

## 7. Manifiesto de captura viva única (Fase 2 — diseño preliminar)
Una sola sesión en la v2 funcionando, capturando TODO a la vez (herramientas ya existentes):
`Observe-ThirdPartyAnalog` (procesos/libs/IPC/estado) + `Watch-AnalogSession` + `Watch-ModemCommands`
+ `Trace-ThirdPartyAnalog` (frida RO) + logcat/dmesg completos + `var/log/*` + volcado DSP descifrado
(`sparrow2_lk_dump` + bypass) + USB (`Capture-UsbMon`) + `Observe-ThirdPartyUi` + `s2_iq_probe`.
Se afina con lo que la Fase 1 deje pendiente, para no repetir pruebas.

## 8. Activos existentes que REUSAR (regla: no reinventar — recordatorio de Felipe)
Todo esto ya está hecho y documentado; cada chat **parte de aquí**, no reconstruye:
- **Conexión / ADB / watchdog / persistencia:** `temas/ADB_PERSISTENCIA_GOGGLES3.md`,
  `temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md`, `temas/ADB_LOSS_DECISION.md`,
  `temas/CAPTURE_KIT_SCRIPTS_BITACORA.md`; scripts `capture-kit/` (`enter-adb-frozen.ps1`,
  `set-goggles-driver.ps1`, `dump-goggles.ps1`, `dump-all-frozen.ps1`, `free-and-persist.ps1`),
  `framework/install/Test-LoaderOnHardware.ps1` (enable-adb/permissive). Felipe conecta/desconecta
  ([[felipe-desconecta-gafas]]); `su` no invocable (ya uid0); comillas dobles rompen `adb shell`.
- **Instaladores / limpieza / stock:** `framework/install/install-the third-party framework.ps1` (v1, modos ui/core),
  `install-the third-party framework-v2.ps1` (v2), `uninstall-the third-party framework.ps1`, `capture-kit/clean-goggles.ps1`,
  `temas/REINSTALAR_FIRMWARE_DJI_STOCK.md` (DJI Assistant, [[dji-assistant-firmware-safe-stock]]),
  `temas/INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md`.
- **Captura / traza / análisis (todas reutilizables):** `framework/sdr/` →
  `Observe-ThirdPartyAnalog.ps1`, `Watch-AnalogSession.ps1`, `Watch-ModemCommands.ps1`,
  `Trace-ThirdPartyAnalog.ps1`+`frida_trace_analog.py`, `Measure-ThirdPartyAnalogRate.ps1`,
  `Capture-UsbMon.ps1`, `sparrow2_lk_dump.py`, `oracle_sweep.ps1`, `s2_iq_probe.py`, `lk_*.py`,
  `Invoke-AltModemBringup.ps1`; `framework/install/Observe-ThirdPartyUi.ps1`. Catálogo USB/DUML:
  `05_PAYLOADS_Y_ARTEFACTOS.md`, `temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`.
- **Conocimiento v1 (CONTRASTE, no molde):** `THIRD-PARTY_PLUGINS_ARQUITECTURA.md`, `RE_PLUGIN_ANALOG_VIDEO.md`,
  `RE_PLUGIN_GOGGLES_UI.md`, `RE_PLUGIN_FONT_ENGINE.md`, `RE_PLUGINLOADERD_DISPATCHER.md`,
  `RE_BOOT_HOOK_THIRD-PARTY.md`, `RE_PRELOAD_SHIM_INYECCION.md`, `RE_ELF_SIGNATURE_FIRMA.md`,
  `RE_INSTALADOR_SELLADO.md`, `THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md`. Y el DSP ya resuelto en v1:
  `ALT_MODEM_BRINGUP.md`, `DSP_ISA_RE.md`, `LK_BYPASS_PATCH.md`, `HANDOFF_DSP_RE.md`.
- Mapa completo de todo: `docs/INDEX.md`.

## Commits
| Hash | Asunto |
|---|---|
| `ba1976a` | docs(v2): plan de análisis coordinado + caracterización Fase 0 + receta de instalación 0.5 |
| (este) | docs(v2): §8 activos existentes a reusar (conexión/ADB, instaladores, captura, RE v1) |
