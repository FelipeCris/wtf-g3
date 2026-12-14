# V2_UI_PANEL — goggles-ui v2 (0.3.193): menú, OSD, ajustes, fuentes y control-panel

> **Frente `v2-ui-panel` de la Fase 1** (análisis estático, **sin tocar gafas**) del plan
> [`V2_ANALISIS_PLAN.md`](V2_ANALISIS_PLAN.md) §2. Rigor: `✅` confirmado (con ruta) ·
> `🟡` hipótesis/parcial · `❌` descartado.
>
> **Fuente de verdad:** volcado limpio `captures/clean-v2-20261212/` (ignorado; manifiesto
> [`clean-v2-20261212.manifest.txt`](clean-v2-20261212.manifest.txt)). `framework-V2` se usa solo
> como contraste. **v1 = contraste, no molde** (plan §0): la v1 de referencia es goggles-ui
> **0.3.192** del volcado `captures/full-dump-20261204-160932/` (RE en
> `RE_PLUGIN_GOGGLES_UI.md`).
>
> Abreviaturas de rutas: `C/` = `captures/clean-v2-20261212/tree/` (= `/blackbox/system/the third-party framework`),
> `V1/` = `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/`,
> `F/` = `captures/framework-V2/blackbox/system/the third-party framework/`. Salidas intermedias (listas de símbolos y
> cadenas) en `captures/v2-ui-panel-scratch/` (ignorado).

## 0. Resumen (se actualiza en cada paso)

- `✅` **goggles-ui v2 = 0.3.193**: un parche incremental sobre 0.3.192 (v1). Manifiesto de comandos,
  contrato ABI, `NEEDED`, assets del tema nativo y `external-display.vsrg` son **idénticos**. Solo
  cambia el `.so` (+14 136 B). Lo nuevo es la **redirección del botón REC nativo hacia el DVR
  analógico** (`the third-party framework_gui_record_button_v1`, familia `rg_*`) y la **instrumentación/caché de apertura
  de menús** (`nsg_open_*`, `sp_stock_cold/warm_*`). §1–§2.
- `✅` **Ajustes de UI en disco = registros VFR** definidos por la cabecera pública
  `C/include/pluginloader/storage_record.h`. La suma de control **sí es CRC-32** (corrige el 🟡 de
  `THIRDPARTY_UI_OBSERVE.md`). §3.
- `✅` Los tres archivos de ajustes de nuestra unidad son **copia exacta** de los del tercero (los
  siembra nuestro instalador) y **no se han reescrito nunca** en nuestra unidad. §3.4.
- `✅` **REC con analógico:** goggles-ui engancha en la GOT tres imports de grabación de
  `dji_glasses`. Por defecto (sin `*.analog.reckey`) desvía el REC al DVR de analog-video
  (`av_dvr_request_v1`) y DJI no lo recibe. §4.1.
- `✅` font-engine se integra **por comandos** (`*.ui.*`) y sustituye el grupo de ajustes OSD stock;
  sus 9× `setting.set rc=-1` son una carrera de arranque (`setting_unavailable`). §4.3–§4.4.
- `✅` `OSD startup read stage=-5` en nuestra unidad = falta `run/gui-adopted` (misma causa que el
  `bulk.token` del frente system). §4.5. `🟡` Primer arranque con 5 relanzamientos del GUI. §4.6.
- `✅` Nuestro control-panel y goggles-ui usan **el mismo slot GOT** `EwBspGetKeyCommand`; el nuestro
  es fail-closed y se desactivaría solo si conviven. §5.
- Pendientes separados en "ya respondido" y "necesita captura nueva": §6.

## 1. Identidad del binario y del paquete `✅`

| | v1 (0.3.192) | v2 (0.3.193) |
|---|---|---|
| `libgoggles_ui.so` | `V1/lib/core/components/goggles-ui/` | `C/lib/core/components/goggles-ui/` |
| sha256 | `1fde2bb62e23a1b7dde054fc50def0933dab378a48aaa4cb0cef59af8f1fa52d` | `9864ae5af6cc45f47645f6becfe24d45977266b9392f77cd7ab1ec96ce86c0a0` |
| tamaño | 660 856 B | 674 992 B |
| símbolos (`llvm-nm`) | 1 555 | 1 622 |
| exports dinámicos definidos | 12 | 13 (+`the third-party framework_gui_record_button_v1`) |
| `NEEDED` | `libpluginloader.so`, `libdl.so`, `libc.so` | idéntico |

- `✅` `plugin.json`: el único cambio es `"version"`. Los 50 comandos `goggles-ui.*` son idénticos y
  están en el mismo orden (`diff` de la lista = vacío). `runtime.plan`: solo cambia `version=`.
  `type=preload`, `service=dji-glasses`, `order=50`, `kind=system`, `visibility=advanced`.
- `✅` Contrato ABI `C/share/feature-contracts/zv902/goggles-ui.conf` (`PLFC1`) **idéntico** a v1:
  firma de prólogo `CoreRoot_InvalidateArea`, relocations `EwBeginUpdate/EwEndUpdate/EwFillRectangle/
  EwBspGetKeyCommand/XObject__Done` y exports `DuDrawer*`/`MxBindableMenuController__Done` de
  `libew_gls.so`/`libewplatform_unity.so`. **La v2 sigue secuestrando el motor Embedded Wizard
  stock con los mismos puntos de anclaje que v1.**
- `✅` Assets idénticos v1→v2 (sha256): los 6 `native-theme/*.vsrb`, `background_disconnect.jpg` y
  `external-display.vsrg`.
- `✅` Cabeceras públicas `include/pluginloader/`: idénticas v1→v2 salvo **una nueva**,
  `bench_phase_label.h` (pinta una etiqueta `P<nn>.<n>ms` en una zona de 184×44 px de un lienzo NV12;
  "Isolated bench build only"). Es instrumentación de banco, **no** UI de producto.
- `✅` **Runtime:** `C/../cv2/proc/978.maps` (`dji_glasses`) mapea `libgoggles_ui.so` desde
  `/blackbox/system/the third-party framework/lib/core/components/goggles-ui/`, igual que el plan §3b.

## 2. Qué añade 0.3.193 (diff de símbolos y cadenas)

Método: `llvm-nm`, `llvm-nm -D --defined-only` y `llvm-strings -n 6` (NDK r25c) sobre ambos `.so`;
`diff`/`comm` en `captures/v2-ui-panel-scratch/{all,dyn,str}{1,2}.txt`.

### 2.1 Redirección del botón REC nativo ("record guard") `✅` (existencia) · `🟡` (semántica)
- Export nuevo `the third-party framework_gui_record_button_v1`.
- Estado nuevo `rg_*`: `rg_key_hook/rg_key_original`, `rg_event_hook/rg_event_original`,
  `rg_toggle_hook/rg_toggle_original` (tres ganchos con su original guardado), `rg_mode_gui`,
  `rg_mode_next`, `rg_presented`, `rg_redirect_ready`, `rg_stock_queries`, `rg_stop_requests/
  _seen/_sent`, `rg_custom_requests/_accepted/_refused/_done`, `rg_dvr_request`, `rg_no_card`,
  `rg_wake/_ready`, `rg_lock`, `rg_state.0-9`; y `nso_local_dvr_owner`, `lrs_request`,
  `recompute_stock_ui_state`. Usa semáforos (`sem_init/sem_post/sem_timedwait`, nuevos imports).
- Cadenas nuevas: `av_dvr_request_v1` (símbolo de analog-video que goggles-ui resuelve),
  `gls_handle_record_capture_event`, `gls_handle_record_capture_toggle`,
  `handle_record_capture_key_event` (funciones stock de DJI que engancha),
  `dji.analog.reckey` / `persist.sys.analog.reckey` (propiedades), y el log
  `stock record guard: key=%s gui-event=%s gui-toggle=%s`.
- El JSON de estado añade un bloque `"record_guard":{mode,hooks,analog,plugin_live,presented,
  stock_consulted,stock_queries,button_owned,redirect_ready,passed,passed_unknown,dropped,
  dropped_unknown,dropped_repeat,stock_stops,stock_stops_sent,custom_toggles,own_toggles,
  custom_accepted,custom_refused}` al bloque `custom_dvr` (que ya existía en v1).
- `🟡` Lectura: con el analógico vivo, goggles-ui intercepta las tres vías del REC stock
  (tecla, evento GUI y toggle GUI), decide si pasa a DJI o se desvía, y pide al DVR analógico
  (`av_dvr_request_v1`) que grabe. Las propiedades `*.analog.reckey` parecen elegir el modo. Se
  verifica decompilando (§4, pendiente).
- Lado analog-video (exports `av_dvr_request_v1`, `av_dvr_ui_v1`, OSD del DVR): ya documentado por el
  frente DVR en [`V2_DVR_ANALISIS.md`](V2_DVR_ANALISIS.md) §3.

### 2.2 Apertura de menús: métricas y caché de filas stock `✅` (existencia)
- `nsg_open_metric.0-8`, `nsg_menu_open_rows_ready_at`, `nsg_open_folded`, `nsg_open_lock`,
  `nsg_build.depth`, `nsg_choice_allocations`, `nsg_choice_buffers`; desaparecen `nsg_create_rows` y
  `nsg_swap_group`. El JSON de estado añade `menu_open_{arms,rows,samples,unarmed,expired,last_ms,
  max_ms,mean_ms,warm,cold}` y `menu_choice_{buffers,bytes}`.
- `sp_stock_cold_{builds,last,opens,reasons,row,row_field}`, `sp_stock_options_copied`,
  `sp_stock_warm_opens`: la página de ajustes stock se distingue entre apertura **en frío**
  (reconstruir filas) y **en caliente** (reusar).
- `🟡` Es optimización y telemetría de la latencia de apertura del menú nativo inyectado, no una
  superficie nueva.
- `nrd_shown_allowed`, `__CortexA53843419_*` (veneers de erratum del enlazador; sin semántica).

## 3. Ajustes de UI en disco: registros VFR `✅`

### 3.1 Formato (cabecera pública `C/include/pluginloader/storage_record.h`)
- Archivo = **2 ranuras** de `stride` = tamaño/2 (aquí 4096 B; múltiplo de `f_frsize`). Cabecera de
  32 B por ranura: `u32 magic` = `VFR1` (`0x31524656`), `u32 schema` (tipo de 4 caracteres),
  `u64 sequence`, `u32 length`, `u32 checksum`, `u32 stride`, `u32 reserved` (=0). El payload
  empieza en +32 (máx. 256 KiB).
- **Checksum** = CRC-32 reflejado (poli `0xEDB88320`, init `0xFFFFFFFF`, xorout `0xFFFFFFFF`) sobre
  la **cabecera con `checksum=0`** seguida del payload. Es decir, `zlib.crc32(cabecera0 + payload)`.
  Verificado en las 5 ranuras válidas de los archivos de §3.2 (`python -I`, `zlib`).
  **Corrige** `THIRDPARTY_UI_OBSERVE.md` ("no es CRC32… algoritmo propio", 🟡) → ❌ esa conclusión.
- Gana la ranura válida con `sequence` mayor. Escritura: payload → `fdatasync` → cabecera →
  `fdatasync` en la ranura **inactiva** (si falla, queda la última válida). Dos ranuras válidas con
  la misma secuencia = `EBADMSG`.
- **Permisos exigidos por el código:** lectura (`vfr_load_at`) requiere archivo regular,
  `nlink==1`, propietario = euid y `mode & 0022 == 0`. Escritura (`vfr_save_at`/`vfr_file`) requiere
  además `mode & 0077 == 0`, o sea **0600**, y crea `<nombre>.lock` (0600) para serializar. Si el
  archivo no existe o es texto heredado, lo migra vía `<nombre>.fixed-new` + `renameat`.
  Explica el fallo "handler failed (-1)" con 0644 (validado en v1, `SESION_GAFAS_20261204.md`
  Paso 30) y los `etc/*.conf.lock` del tercero (§3.3).
- `✅` La cabecera ya estaba en v1 (sin diferencias en `include/`): el formato **no** es novedad de v2.

### 3.2 Los tres archivos de goggles-ui
Estado en `C/etc/`, 8192 B, `0600 root:root`, `u:object_r:system_data_file:s0` según
`cv2/meta/ls-RZ.txt:31,32,40`.

| Archivo | schema | Ranura 0 (seq) | Ranura 1 (seq) | Activa |
|---|---|---|---|---|
| `goggles-ui-audio.conf` | `VSA1` | 3: `mute_ui=0 mute_warnings=0 mute_all=0 the third-party framework_navigation=1` | 2: `mute_ui=1 …` | 0 |
| `goggles-ui-warnings.conf` | `VSW1` | 1: `camera_calibration=0 otg_indicator=0` | vacía | 0 |
| `ui-design.json` | `VSD1` | 1: JSON con `"active":0,"revision":1` | 2: JSON con `"active":1,"revision":2` | 1 |

- `ui-design.json` (activo, `schema:4`): `has_custom:0`, `base:0`, `icons:0`, `rounding:8`,
  `highlight:#FFCC00`, `background:#17191A`, `selection:#000000`, `text:#FFFFFF`,
  `secondary:#A2A3A3`, `icon_color:#FFFFFF`, `enabled:#00EE8B`, `background_opacity:242`,
  `selection_opacity:179`. Entre ranuras solo cambian `active` y `revision`.
- `C/etc/native-ui-theme.json` (376 B, **JSON plano**, `0644`, `ls-RZ.txt:35`) es otro tema: `panel`,
  `header`, `accent`, `row`, `focus`, `active`, `text`, `muted`, `warning`, `error` en `#RRGGBBAA`,
  más `drawer_width:620`, `padding:24`, `row_height:50`, `row_gap:12`, `font_body:26`,
  `font_title:32`. `🟡` Por sus campos (`drawer_width`) corresponde al **cajón/menú propio de
  the third-party framework** (widgets `nw_api`), mientras `ui-design.json` tematiza el **menú nativo DJI**; se confirma
  en §4.
- `C/var/state/font-engine.conf`: misma familia (`VFC1`, seq 1, `font=Default\nnight=0`, 0600).

### 3.3 Diferencia con el tercero (unidad de framework-V2)
- `✅` sha256 de `ui-design.json`, `goggles-ui-audio.conf`, `goggles-ui-warnings.conf`,
  `native-ui-theme.json` y `var/state/font-engine.conf`: **idénticos** entre `C/` y `F/`.
- `✅` `F/etc/` tiene `goggles-ui-audio.conf.lock`, `goggles-ui-warnings.conf.lock` y
  `ui-design.json.lock` (0 B); `C/etc/` **no**. Son los `.lock` que crea `vfr_save_at` (§3.1).

### 3.4 Interpretación
- `✅` Nuestro instalador siembra los tres archivos desde el volcado de origen
  (`framework/install/install-the third-party framework.ps1:1244-1246` y `:1428-1430`, `chmod 0600`). Por eso son
  idénticos al tercero y su historial de secuencias (p. ej. el `mute_ui` 1→0 del audio) **es del
  tercero**, no nuestro.
- `✅` Sin `.lock` y con mtime de paquete (`2023-11-14`) en `ls-RZ.txt`, **goggles-ui no ha guardado
  ningún ajuste en nuestra unidad** desde la instalación. `🟡` Para la Fase 2: cambiar un ajuste
  desde el menú debe crear el `.lock` y subir la secuencia; si no ocurre, el guardado falla.

## 4. Decompilación dirigida

Ghidra 12 headless (`scripts/Invoke-GhidraHeadless.cmd` + `DecompileFunctions.java`, proyecto
`REA-QWEN/work/ghidra-projects/v2-ui/gui193`, log `decomp1.log`, `DECOMPILE_OK`; ambos ignorados) y
`llvm-objdump -d` (`captures/v2-ui-panel-scratch/dis2.txt`). Direcciones = vaddr del `.so` v2
(en Ghidra, +0x100000).

### 4.1 Record guard: el REC nativo en modo analógico `✅`
**Instalación** (`installer_thread @0x1e32c`, tramo `0x1f294–0x1f464`): tres parches de la **GOT del
ejecutable principal** con `pluginloader_hook_main_got`:

| Import de `dji_glasses` | Gancho | Original guardado | Clase de evento |
|---|---|---|---|
| `handle_record_capture_key_event` | `rg_key_hook @0x510c8` | `rg_key_original` | 1/2/3 según el argumento (1→1, 2→2, resto→3) |
| `gls_handle_record_capture_event` | `rg_event_hook @0x5112c` | `rg_event_original` | 4 |
| `gls_handle_record_capture_toggle` | `rg_toggle_hook @0x51180` | `rg_toggle_original` | 5 |

- `✅` Los tres son `UND` en la tabla dinámica de `cv2/dji_glasses` (sha256 `79a38d1c…a426`;
  entradas 362, 364 y 436 de `llvm-readelf --dyn-syms`) y están definidos en el stock
  `/system/lib64/libapp_util.so` (`full-dump-20261204-160932/system/lib64/`). Log de instalación:
  `stock record guard: key=%s gui-event=%s gui-toggle=%s` con `ready`/`failed` por gancho.
- Cada gancho llama a `rg_handle(clase)`; si devuelve 0, sigue al original de DJI. Si devuelve
  algo distinto de 0, **se traga el evento**.

**Decisión** (`rg_handle @0x511d4`):
- **Modo** = propiedad `dji.analog.reckey`, o si no existe, `persist.sys.analog.reckey`. Un dígito
  `0`–`3`; un valor mal formado vale 1; **sin propiedad = 3** (por defecto).
- **"Analógico activo"** = `*g_av_live_hint != 0` (bandera viva de analog-video) **o**
  `rg_presented == 1`.
- Modo 0, o analógico inactivo → **pasa a DJI** (contador `rg_state.2`).
- Analógico activo:
  - Solo las clases 1, 4 y 6 (máscara `0x52`) se consideran pulsaciones. Las demás (2, 3, 5: otras
    fases de tecla y el toggle) se **descartan** para que DJI no las vea.
  - **Modo 3 (defecto):** si `rg_redirect_ready`, pide grabación **al DVR analógico**
    (`rg_custom_requests++`, `sem_post(rg_wake)`); si no, descarta. **Nunca** llega al grabador DJI.
  - **Modos 1 y 2:** consulta el grabador stock (`lrs_status`; válido si tiene menos de 2000 ms).
    Si DJI está grabando (estado 2–4) → **solicitud de parada del REC stock**
    (`rg_stop_requests++`). Si no graba: el modo 2 desvía al DVR analógico (si está listo) y el
    modo 1 descarta.
  - **Antirrebote de 700 ms** entre peticiones aceptadas (las repeticiones → `rg_state.6`).
- `🟡` Correspondencia de `rg_state.2–9` con el JSON `record_guard`: por orden,
  `passed, passed_unknown, dropped, dropped_unknown, dropped_repeat, stock_stops, custom_toggles,
  own_toggles` (sin verificar campo a campo).

**Ejecución** (`nrd_dvr_thread @0x6e470`, hilo **`the third-party framework-ui-dvr`**): bucle cada 500 ms o al
despertar por `rg_wake`.
- Resuelve en analog-video, con `dlopen(".../analog-video/libanalog_video.so", 6)` = `RTLD_NOW|
  RTLD_NOLOAD` (**solo si ya está cargado** en `dji_glasses`; no lo carga), `av_dvr_ui_v1`
  (sondeo del estado del DVR: estructura v1 de `0x110` B; detecta `"no-storage"` → `rg_no_card`) y
  `av_dvr_request_v1` (→ `rg_redirect_ready = 1`).
- Por cada petición pendiente llama `av_dvr_request_v1(1, -1)`. Si devuelve > 0 cuenta
  `rg_custom_accepted`; si no, `rg_custom_refused`.
- **Export** `the third-party framework_gui_record_button_v1 @0x1cf44` = `rg_mode_gui ∈ {2,3} && rg_hooks &&
  rg_redirect_ready && nrd_installed && nrd_ready`. Es la pregunta que analog-video hace a
  goggles-ui: "¿el botón REC nativo es mío?" (`record_button_owned` en `V2_DVR_ANALISIS.md` §3).

**Grabador stock** (`local_recording_native_resolve @0x6e894`, ya presente en v1): resuelve
`RecordManager::{mInstance,getInitState,getGogglesRecordID,getCurrentGlassLocalRecordState,
startRecord,stopRecord}` y `media_recorder_{start,stop,get_param}`, **fail-closed por sha256** de
las bibliotecas stock:
`libapp_util.so` `afe182d6…6d92`, `libMediaRecorderClient.so` `aca1f989…d722`,
`libMediaRecorderServer.so` `71f1e5c7…ead7`; además `RecordManager::mInstance` debe estar en
`0x3866e0`. `✅` Los tres hashes coinciden con `full-dump-20261204-160932/system/lib64/` (fw
build 38460): el grabador nativo solo se controla en ese firmware exacto.

**Consecuencias para nosotros:**
- `✅` En v2, con el analógico vivo y sin propiedad, **el REC de las gafas graba el analógico** y DJI
  no recibe la pulsación. Explica por qué en v2 el REC "funciona" con analógico.
- `🟡` `setprop persist.sys.analog.reckey 0` devolvería el REC a DJI (diagnóstico de Fase 2 sin
  tocar código).
- Nuestro control-panel no engancha estos imports: no hay conflicto de GOT (§5).

### 4.2 Superficies de UI: sin cambios en v2 `✅`
- Las cadenas visibles del `.so` (etiquetas de menú, avisos, descripciones de comandos; filtro
  `^[A-Z]…` sobre `llvm-strings`) son **idénticas** entre 0.3.192 y 0.3.193 (`diff` vacío de
  `captures/v2-ui-panel-scratch/lab{1,2}`). v2 no añade páginas, filas ni textos. Siguen las
  superficies de v1 (contraste: `RE_PLUGIN_GOGGLES_UI.md` §4–§5): panel lateral derecho de the third-party framework
  ("Open the right-side the third-party framework command panel"), páginas `Settings`/`Design`/`Plugins`, ajustes de
  sonido (`DJI menu sounds`, `DJI warning sounds`, `the third-party framework menu sounds`, `Mute all sounds`), avisos
  (`Hide camera calibration warning`, `Hide OTG mode indicator`) y los bloqueos con el analógico
  (`Plugins (stop Analog first)`, `Stop Analog to manage plugins`, `PRESS BACK FOR ANALOG`,
  `RESTORING MODEM…`).
- Ganchos de instalación del `.so` v2 en nuestra unidad, sacados de `C/var/log/goggles-ui.log`:
  `hook installation complete: 22/17 (secondary guards optional)` en los 7 arranques del log. Es el
  mismo recuento sano que en v1, y el record guard sale `ready` en
  las tres vías.
- Ajustes de sonido y avisos: `hook_gs_buzzer_warning @0x391a4` descarta la llamada al buzzer DJI
  si `g_mute_all_sounds` o `g_mute_warnings` (y la cuenta en `g_sounds_suppressed`). Son los valores
  de `goggles-ui-audio.conf` (§3.2).

### 4.3 Fuentes: goggles-ui pinta, font-engine provee `✅`
- goggles-ui **no** trae fuentes propias. Usa las fuentes EW stock (`DuFontOSDFontSize26/32`,
  `DuFontPlainFontSize22…64`) mediante `nw_set_font @0x35f10`: hilo GUI, nodo `nw_api` de tipo 3,
  índice de fuente 0–7 y `ViewsText_OnSetFont`. El tamaño lo marcan `font_body:26` y
  `font_title:32` de `native-ui-theme.json` (§3.2).
- font-engine (0.5.43, `depends.plugins: ["goggles-ui"]`, `C/share/plugins/font-engine/plugin.json`)
  expone su página de ajustes **por comandos** (`font-engine.ui.{describe,model,options,preview,
  event}`). goggles-ui la pinta de forma genérica (`sp_*`: `sp_registry_command`, `sp_model_parse`,
  `sp_event_rpc`). En `libfont_engine.so` el descriptor apunta a
  `"preview_command":"font-engine.ui.preview","target":"stock.osd.settings","mode":"replace-group"`:
  **sustituye el grupo de ajustes OSD stock de DJI** dentro del menú nativo.
- Las previsualizaciones viajan por `preview-%u.slot` (`include/pluginloader/preview_slots.h`: 8
  ranuras de 4 096 + 512×768×4 B = 1 576 960 B, token = SHA-256 de los píxeles, que verifica la UI,
  `0600`). El tercero tiene las 8 en `F/var/cache/font-engine/previews/`; **nuestra unidad no tiene
  `var/cache/font-engine/`** (`ls-RZ.txt:617-638`: solo `resource-io/{objects,slots}` vacíos). La
  cabecera indica que solo las crea la instalación o migración ("Called only at installation/
  migration"). `🟡` En nuestra unidad, la vista previa de fuentes en Settings probablemente salga
  "No preview available". El frente v2-plugins debe decidir si el instalador las provisiona (§6).

### 4.4 `extensions.setting.set`: los 9 `rc=-1` de font-engine `✅` (mecanismo) · `🟡` (causa exacta)
- font-engine llama a `goggles-ui.extensions.setting.set` con
  `{"session":"%s","setting":"osd.resolution","value":"%s","request":"%s"}` (cadena en
  `libfont_engine.so`) para que goggles-ui cambie el ajuste **stock** de resolución OSD al elegir
  perfil o fuente (`dji_setting_updated` en su estado).
- goggles-ui lo atiende en `nse_set_command @0x83058` (decomp2). Está registrado aunque **no** figura
  en `plugin.json`, igual que en v1 (`RE_PLUGIN_GOGGLES_UI.md:212`). Rechaza con
  `"reason":"setting_unavailable"` si `nse_group_available == 0` o `nse_setting_available == 0`, es
  decir, mientras goggles-ui todavía no ha capturado el grupo/ajuste stock correspondiente, y con
  `"busy"` si hay otra transacción en curso.
- Evidencia de tiempos (`C/var/log/events.ndjson`): en el arranque de pid 979, font-engine carga a
  t₀+10 s y los 9 fallos llegan entre t₀+17 y t₀+19 s, seguidos. En el **arranque siguiente**
  (pid 978, el del volcado) **no hay ninguno**. En el tercero hay 1 (`F/var/log/events.ndjson:39`,
  t₀+706 s).
- `🟡` Lectura: es una **carrera de arranque**, no un ajuste ausente. font-engine reintenta antes de
  que goggles-ui tenga el grupo stock disponible. El primer arranque de nuestra unidad además fue
  anómalo (§4.6). Las fuentes funcionan igual (8/8 hooks).

### 4.5 "OSD startup read": depende de `run/gui-adopted` `✅`
- `osd_boot_read @0x81d2c` (llamada solo desde `sharing_worker @0x81884`) lee
  `/blackbox/system/the third-party framework/run/gui-adopted`. Exige archivo regular, propietario euid, sin escritura de
  grupo u otros, y contenido exacto `<boot_id>\n<pid>\n` del proceso actual. Si no vale →
  `stage=-5`. Con él válido, resuelve la compartición y lee el ajuste stock `0x35`
  (`saved`/`current`).
- Nuestra unidad: `OSD startup read stage=-5 saved=-1 current=-1` en todos los arranques del log.
  `cv2/run/` **no** contiene `gui-adopted` (`run-ls-RZ.txt`: 0 coincidencias).
- v2 de referencia (`captures/v2-ref-working-20261211/goggles-ui.log`): `stage=-5` al cargar y
  ~15 s después `stage=0 saved=1 current=1`, en cada arranque.
- `✅` Encaja con el frente v2-system-adb-boot (plan §6): sin `etc/bulk.token`,
  `pluginloader-gui-boot` sale tras `usb-ready` y **no escribe `run/gui-adopted`**.
  Consecuencia UI: en nuestra v2 goggles-ui **no restaura en el arranque el estado OSD/compartición
  stock** que guarda la referencia. Se arregla con el mismo cambio (generar `bulk.token`); no hace
  falta tocar goggles-ui.

### 4.6 Primer arranque de nuestra v2: GUI relanzada 5 veces `✅` (hecho) · `🟡` (causa)
- `C/var/log/boot-shim.log`: arranque `boot=9f1cacd7…` (según `analog-session.log`) con
  `entered pid=979` → `adopted` → `completion adopted=1 status=256` → `startup failed` (t=26,6 s), y
  luego **`entered pid=2868, 3326, 3729, 4130, 4489`** cada ~14 s, cada uno solo hasta
  `early UI hooks ready` (sin `adopted`). `goggles-ui.log` muestra los mismos 5 `goggles UI loaded`.
  `gui-boot.log.1` acaba en `preparing for original GUI 4489 … phase=capture-ready`. El arranque
  siguiente (`boot=a7ef6e29…`, pid 978, el del volcado) tiene una sola entrada.
- El tercero (`F/var/log/boot-shim.log`): 3 arranques, cada uno con una entrada y
  `completion … status=0`, **sin relanzamientos**.
- `🟡` Hipótesis: el proceso GUI (`dji_glasses`) murió y lo relanzaron cinco veces en el primer
  arranque tras la instalación. Hay dos candidatos: (a) la secuencia de `gui-boot` fallida
  (`status=256`, frente system); (b) el crash de `McTutorialState` del primer arranque
  (`captures/tombstone_panel_firstboot_20261210_extracto.txt`, `MCTUTORIAL_CRASH_RE.md`). v2 registra
  `gui-boot: tutorial fresh-allocation default armed=1` en cada entrada, que parece su mitigación
  (cadena fuera de `tree/`: estará en `/vendor/lib64/libthe third-party framework-gui-boot-*.so`, frente system).
  **Sin tombstones en el volcado no se puede decidir** → Fase 2 (§6 del plan).

## 5. Relación con nuestro control-panel analógico

- `✅` **Nuestros mods no están cargados en la v2 limpia**: `cv2/proc/978.maps` no mapea nada de
  `wtfg3`/`/data/local/tmp` (solo pluginloader+shim, goggles-ui, analog-video, font-engine y el
  `libthe third-party framework-gui-boot-*.so` de `/vendor`). Hoy no conviven en nuestra unidad.
- `✅` **Mismo punto de enganche de teclas.** goggles-ui instala su "get-key-command guard" en el
  slot GOT `libew_gls.so:EwBspGetKeyCommand` (`installer_thread`, decomp2 l.507-539) y **encadena**
  con lo que encuentre (guarda el contenido previo del slot como original). Nuestro panel parchea
  ese mismo slot (`framework/mods/ew_panel_ew.c:776`, `wtfg3_install_hooks`). Además exige que el
  slot contenga la export stock (`dlsym`). Si no, registra
  `slots: va=… holds …, expected stock …` y **no se instala** (fail-closed, `ew_panel_ew.c:797-800`).
- `🟡` Consecuencia en estático: si conviven, goggles-ui (preload `order=50`, se carga antes que
  nuestro loader) se queda el slot y **nuestro panel se desactiva solo**, sin romper a goggles-ui.
  Si nuestro loader llegara antes, goggles-ui encadenaría con nuestro gancho. Para coexistir habría
  que **encadenar con el contenido del slot** en vez de exigir el stock.
- `✅` **Ajustes persistentes:** el formato propio del panel (`wtfg3cpst`, Adler-32, 2×64 B;
  `CONTROL_PANEL_V03.md` §4.2) **no** colisiona con VFR (otra ruta, `/data/local/tmp/wtfg3/`, y otra
  magia). Si en algún momento queremos que nuestras opciones aparezcan en el menú de v2, el contrato
  ya existe: `storage_record.h` (§3.1) + páginas por comandos `*.ui.*` (§4.3).
- `✅` **REC con analógico:** en v2 lo resuelve goggles-ui con el record guard (§4.1). Nuestro
  `analog-compositor` no toca esos imports, así que no hay colisión. Si queremos replicar la
  función, los tres imports de `dji_glasses` y el antirrebote de 700 ms son el modelo.
- `✅` **Gesto de apertura:** nuestro panel abre con EW `207` (izquierda) con la interfaz limpia
  (`CONTROL_PANEL_V03.md` §4.1). El panel de the third-party framework es "right-side"; su tecla no se verificó en este
  frente (`🟡`, contraste v1 `CONTROL_PANEL_RE.md`). Con ambos cargados, el guard de goggles-ui ve
  la tecla primero.

## 6. Ya respondido vs. necesita captura nueva

Evidencia previa revisada (plan §3c): `captures/v2-ref-working-20261211/goggles-ui.log`,
`captures/framework-V2/.../var/log/{goggles-ui.log,events.ndjson,boot-shim.log}`,
`captures/tombstone_panel_firstboot_20261210_extracto.txt` y v1 `full-dump-20261204-160932/`.

### 6.1 Ya respondido con evidencia existente (no capturar otra vez)
- Qué cambia goggles-ui v1→v2: record guard + métricas de apertura; sin superficies nuevas (§1–§2,
  §4.2).
- Cómo funciona el REC con analógico y quién lo decide (§4.1); que en nuestra unidad los ganchos
  están `ready` (`C/var/log/goggles-ui.log`).
- Formato, CRC y permisos de los ajustes UI (§3). Que nuestros archivos son los del tercero y no se
  han reescrito (§3.3–§3.4).
- Los 9× `setting.set rc=-1`: mecanismo y que solo ocurren en un arranque (§4.4).
- `OSD startup stage=-5`: causa = falta `run/gui-adopted` = `bulk.token` (§4.5).
- Coexistencia con nuestro control-panel: mismo slot GOT y comportamiento fail-closed (§5).

### 6.2 Necesita captura nueva (Fase 2), en orden de valor
1. **Tombstones y logcat del primer arranque tras instalar** (`/data/tombstones/*`, `logcat -b crash`)
   para explicar los 5 relanzamientos del GUI (§4.6). Requiere reinstalar o reproducir un primer
   arranque. Coordinar con v2-system.
2. **JSON de `goggles-ui.status`** (o `nc`/`pluginloaderd` a `goggles-ui.status`) con el analógico vivo:
   bloques `record_guard` y `custom_dvr` (confirma la correspondencia `rg_state.N` ↔ campos, §4.1) y
   `menu_open_*`.
3. **Prueba REC con analógico** con `getprop dji.analog.reckey persist.sys.analog.reckey` antes, y
   `run/analog-dvr.status` antes y después: verificar modo 3 = REC → DVR analógico. Opcional:
   `setprop dji.analog.reckey 0` y comprobar que vuelve a DJI.
4. **Guardar un ajuste UI** (p. ej. Settings → sonido): comprobar que aparece `etc/<archivo>.lock` y
   que la secuencia VFR sube (si no, el guardado falla en nuestra unidad, §3.4). Lectura con el
   parser de §3.1.
5. **Settings → Font preview**: ver si muestra vista previa o "No preview available" sin
   `var/cache/font-engine/previews/` (§4.3).
6. Tras generar `bulk.token`, confirmar en `goggles-ui.log` el paso a `OSD startup read stage=0`
   (§4.5).

## 7. Herramientas y reproducibilidad
- Parser VFR de §3.1: unas líneas de `python -I` con `struct`+`zlib` (cabecera `<4s4sQIIII`,
  `crc32(cabecera_con_checksum_0 + payload)`). No se versiona como script porque `storage_record.h`
  ya es la referencia.
- Decompilación: `REA-QWEN/work/ghidra-projects/v2-ui/{decomp1,decomp2}.log` (ignorado). Se repite
  con `-process libgoggles_ui.so -noanalysis` y los nombres de función citados.

## Commits
| Hash | Asunto |
|---|---|
| `3dca1b4` | docs(v2-ui): bitácora v2-ui-panel; diff 0.3.192→0.3.193 y formato VFR de ajustes |
| `4d68f94` | docs(v2-ui): record guard decompilado (REC nativo -> DVR analógico) |
| `1e3242f` | docs(v2-ui): superficies, fuentes, extensions.setting.set, OSD startup y control-panel |
| (este) | docs(v2-ui): ya-respondido vs Fase 2; publica hallazgos cruzados en plan §6 |
