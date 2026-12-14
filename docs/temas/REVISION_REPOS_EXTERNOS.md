# Revisión de repositorios externos de la comunidad (G3/N3)

> **Inicio:** 2026-12-09 · **Ramas:** `docs/revision-repos-externos` (1.ª pasada) y
> `docs/revision-repos-externos-2` (2.ª pasada, 2026-12-10) · **Modo:** solo lectura hacia
> fuera (API pública sin sesión, sin issues/PR/estrellas/forks), sin descargas de binarios ni
> firmware, sin ejecutar nada descargado. El código externo se trata como **no confiable** y
> **no se copia** a nuestro árbol.
> **Convención:** `✅ Confirmado` (con ruta/commit) · `🟡 Hipótesis/Parcial` · `❌ Descartado/nada`.
> Las verificaciones estáticas propias se hicieron contra el dump G3 fw1600
> (`captures/full-dump-20261204-160932/system/lib64/`, `libew_gls.so` Build ID
> `54323da7526004b9e5c3d75d172539e5`).

## Estado

✅ **Segunda pasada completada (2026-12-10).** 1.ª pasada: OpenDJI, AnalG3N, analoG3, E420Z. 2.ª pasada: `fpv-wtf` (organización completa, 33 repos), `LeZed97/OpenG3` y búsqueda abierta en GitHub y Codeberg (18 repositorios adicionales evaluados). Quedan solo pendientes acotados (HTTP 429 en el buscador API de Codeberg y repos retirados en 404).

## Bitácora

### Paso 1 — Línea base interna (qué conocíamos y desde qué commit)

- ✅ **OpenDJI:** vendorizado en `framework/` desde `LAP87/OpenDJI@c140dbf`
  ([`OPENDJI_MIT_REUSE.md`](OPENDJI_MIT_REUSE.md), `framework/mods/PROVENANCE.md`). Clon local
  solo-lectura en `REA-QWEN/work/ext/OpenDJI` (`FETCH_HEAD` = `c140dbf`).
- ✅ **AnalG3N:** analizado en [`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md) @ `d5e3ef1`
  (2026-12-09, v9.1).
- ✅ **analoG3:** clon local `REA-QWEN/work/ext/analoG3` @ `d9a7fea`; solo `README.md` +
  `wtfosG3-analog.zip` ([`APORTE_OPENDJI_PLAN.md`](APORTE_OPENDJI_PLAN.md) §0).
- ✅ **E420Z:** conocido de forma indirecta por las notas de OpenDJI
  (`framework/vendor/opendji/findings/mods-and-ui/ecosystem-comparison.md`) y los README de
  `framework/mods/mods/{menu-inject,display-hook,input-guard}`. Nunca se revisó el repo directamente.
- ✅ **fpv-wtf/wtfos:** solo menciones de contexto (`APORTE_OPENDJI_PLAN.md`, `REPOSITORIO.md`).

### Paso 2 — Método de consulta

- ✅ API pública sin autenticar de GitHub (límite de 60 peticiones por hora) y de Codeberg (Gitea),
  con un *User-Agent* genérico. Lectura de archivos de **texto** (código fuente y `.md`) por la
  URL *raw* en un commit fijo. Nunca se pidieron `.so`, `.bin`, `.zip` ni `.img`.
- ✅ Guion auxiliar y textos descargados en `REA-QWEN/work/ext-review/` (carpeta ignorada; no se
  versiona: es material de terceros).

### Paso 3 — Estado de cada fuente (lo nuevo respecto a lo documentado)

#### OpenDJI — `https://github.com/LAP87/OpenDJI`

- **Licencia:** MIT (`Copyright (c) 2026 LAP87`). Reutilizable con atribución
  (ver [`OPENDJI_MIT_REUSE.md`](OPENDJI_MIT_REUSE.md)).
- **Último commit visto:** `61f3ecc` — *"fix(sdr): truthful capture length, watchdog bw
  restore, slot-watch, PAL calibration test (#19)"*, 2026-12-09 22:24 UTC. 255★, 65 forks.
- **Nuestra base vendorizada:** `c140dbf` (2026-12-07). El upstream está **12 commits por
  delante**; todos esos 12 commits son nuevos para nosotros.
- **Novedades respecto a `c140dbf` (✅ listadas por la API de comparación):**
  - `findings/sdr/sparrow2-container-encryption.md` y `sparrow2-firmware-map.md`: esquema
    **TBIE / IM\*H v2** (AES-128-CTR, nonce 0, auto-verificable offline por `plain_cksum` +
    SHA-256). Confirma y amplía lo que ya documentamos en
    [`PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](PROTOCOLOS_Y_FORMATOS_BINARIOS.md).
  - `findings/sdr/analog-receive-cycle.md`, `antenna-paths-and-combos.md`,
    `cpu-budget-and-fast-path.md`: ciclo de recepción de ~`507 ms` (duty ~1/3) medido en su
    propia G3 fw1400, control de ganancia, presupuesto de CPU por hilo y rutas de antena.
  - `mods/` creció a ~30 mods y un **plano de control `wtfg3-mods`** (`mods/host/wtfg3_ctl.py`,
    1416 LOC; `mods/device/wtfg3_agent.sh`; `mods/manifest.toml`): `pc-display`,
    `overlay-panel`, `compositor-hook`, `hdvt-channel`, `wms-bitrate`, `capture`,
    `buzzer-mute`, `background`, `sounds`, etc.
  - `findings/firmware/analog-cpu-re.md` + `findings/mods-and-ui/display-compositor-and-ui.md`:
    RE del stack de display EW/compositor y del túnel OMX PC→gafas.
  - `CONTRIBUTING.md`, `.github/workflows/test.yml` (CI de tests host en PRs).
- **PRs/issues recientes relevantes:**
  - **PR #6–#12 (nuestros aportes) → cerrados sin merge** por LAP87 (coincide con
    [`OPENDJI_ECOSISTEMA_G3_APORTES.md`](OPENDJI_ECOSISTEMA_G3_APORTES.md) §Paso 14).
  - **PR #15 (0x796935, AnalG3N) → cerrado sin merge**: "real-time v8.0 Analog FPV, native
    Switch Aircraft hook, `/vendor/wtfg3` persistence". El mecanismo de persistencia por parche
    `DT_NEEDED` de `gps.default.so` quedó documentado por LAP87 en
    `findings/root-and-security/g3-root-and-comparison.md` como *viable on G3, not implemented*.
  - **PR #18, #19 (merged):** `fm_cvbs` CPU fast path, PAL/NTSC manual, sticky video,
    watchdog bandwidth restore, slot-watch.
  - **PR #21 (abierto, aduewel):** preflight de variante Sparrow2 (`--variant`, `--stage-dir`)
    por el issue #17 de un usuario G3 fw1400 (tamaño de `ap.img` difiere + `su` niega
    `/data/local/tmp`).
  - **Issue #20 (abierto):** petición de "allow 3rd party apps".
  - **Issue #16 (abierto):** "ADB connexion failed".

#### AnalG3N — `https://codeberg.org/yi5/AnalG3N`

- **Licencia:** ⚠️ **cambió a GPL-3.0-or-later** en el commit `2365b05` (2026-12-09 22:23),
  conservando el aviso MIT de OpenDJI en `LICENSE.MIT`/`mods/LICENSE`. Nuestro análisis previo
  ([`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md)) lo citaba como MIT: **a partir de
  `2365b05` el código nuevo del fork y los archivos de OpenDJI que modificó son GPL-3.0**; solo
  los archivos de OpenDJI intactos siguen MIT. Esto **endurece** las condiciones de reutilización
  (ver recomendaciones).
- **Último commit visto:** `2365b05` (relicencia), 2026-12-09 22:23. El contenido técnico de v9.1
  es `0df2675` (mismo día, 22:13). 2★.
- **Snapshot que ya teníamos:** `d5e3ef1` (v9.1 "Dual-MRC + SYNC4"). **Nuevo desde entonces**
  (`d5e3ef1..2365b05`, 3 commits): `0df2675` **HUD Analog 1080p nativo** (SDF, fusionado L1 en
  `mod_sdr_view.so`, batería viva de `libew_gls.so`, menú de personalización, **page-flip por
  hardware `wtfg3_display_hook_push_flip`**, DVR a `/mnt/media_rw/sdcard0/DCIM/AnalG3N`); `18442b1`
  (MRC 3:2 10.24M, deinterlace 4 modos, barra superior ocultable); `2365b05` (relicencia GPL).
- **Issue #1 (abierto, 2026-12-10):** en G3 fw1600 al alternar el menú en modo analógico, la
  pantalla parpadea entre analógico y DJI y acaba crasheando a digital. **Mismo síntoma de
  parpadeo/crash que vimos nosotros** en el panel (`CONTROL_PANEL_IMPL_SOL.md`) y en la 1ª prueba
  del `analog-compositor` — señal de que la convivencia overlay↔UI stock es frágil también en su
  enfoque.

#### analoG3 — `https://codeberg.org/joyktizzar3/analoG3`

- **Estado:** 🟡 **No disponible por API ni por web** (`/joyktizzar3/analoG3` da 404; el usuario
  `/joyktizzar3` existe, 200). Repo retirado o hecho privado desde que lo clonamos.
- **Lo que teníamos (clon local `REA-QWEN/work/ext/analoG3` @ `d9a7fea`):** solo `README.md`
  ("Wtfos was free and open source guys") + `wtfosG3-analog.zip` (18.6 MB). Es un **copy-install
  del framework de terceros** (binarios del mod comercial), **no** código fuente. Sin novedad
  técnica utilizable; licencia no declarada en el repo.

#### E420Z — `https://github.com/E420Z/DJI-GOGGLE-N3-ADB-ROOT-SHELL-APP`

- **Licencia:** **AGPL-3.0** (relicenciado desde ~MIT el 2026-12-04, `f78de15`), con `NOTICE` de
  atribución a `natartos`/`toolya`. **Solo-referencia** para nosotros (AGPL es copyleft fuerte;
  no vendorizar sin publicar el derivado bajo AGPL).
- **Último commit visto:** `818de4d` — *"docs: 00/89 trusted-source pivot and factory-gated radio
  console"*, 2026-12-05 00:29 UTC. 33★, 7 forks. Único repo público de `E420Z`.
- **Es la primera revisión directa del repo** (antes solo lo conocíamos por las notas de OpenDJI).
  Objetivo declarado: **Goggles N3, fw 0900** (no G3). Contenido relevante:
  - **`docs/OVERLAY-SDK.md` + `sdk/`**: SDK de overlay en pantalla (el patrón que OpenDJI
    reimplementó MIT): escanear `/proc/self/maps` por los dmabuf `1920×1080×4`, componer una
    ventana y **nunca suprimir el frame** (interponer `duss_hal_display_push_frame`); backup/
    restore de píxeles; muteo de entrada EW hookeando `EwBspKeyEventProcess`/`TouchEventProcess`.
  - **`docs/UI-INTERNALS.md`**: mapa de símbolos del `libew_gls.so` **stock de N3 0900**
    (`DuMenuEntranceMenuEntranceLayer_popUpMainMenu`, `DuMenuItemsEntryActions_*`,
    `MxMenuDefinition*`), mapa de teclas físicas (5D: event3 103/108/105/106; event0 28/158) y
    tres rutas para añadir una fila al menú stock. **Offsets de N3, no de G3** (no reutilizables
    directamente, pero el método sí).
  - **`docs/VIDEO-OUT.md`**: las gafas ya codifican 1080p50 H.264 por hardware
    (`OMX.dji.video_encoder.avc.vc8000e`); rutas A (tap del canal `app_liveview`), B
    (`omx_recordtest`) y **C (sink UVC `OMX.dji.video_writer.uvc` → webcam USB)**. ✅ Verifiqué
    que esos componentes **también existen en nuestra G3 fw1600** (`app_liveview_pipe.json`,
    `libOmxUvcSink.so`, `libMediaServerCommon.so` en `captures/full-dump-20261204-160932`).
  - **`docs/SPARROW2.md`, `RADIO-PROBE.md`, `exploit/`, `app/tools/probe_*`**: RE y sondas del
    módem Sparrow2 por DUML en N3 (RX-only), `dji_blackbox` 19/31 RCE → ADB root.
  - Issues: #7 "FW 1100 report", #3 (cerrado) "Root shell no liga en fw 1300" → su RCE es
    **específico de N3 fw0900** y no cubre G3.

#### fpv-wtf/wtfos — `https://github.com/fpv-wtf/wtfos`

- 🟡 **No revisado en profundidad esta pasada** (presupuesto de peticiones API). Por lo que consta
  en nuestros docs y en el README de OpenDJI, wtfos es el gestor de paquetes (opkg) para gafas DJI
  **antiguas (O3/analógicas previas)** y no hay indicio de soporte Goggles 3/N3. Pendiente de una
  pasada de confirmación (ver "fuentes no revisadas").

### Paso 4 — Verificación estática propia contra G3 fw1600

Para no dar por buenos los offsets ajenos, contrasté los símbolos clave contra nuestro dump
(`captures/full-dump-20261204-160932/system/lib64/`):

- ✅ `libew_gls.so` Build ID `54323da7526004b9e5c3d75d172539e5` (coincide con el gate de
  `ANALOG_COMPOSITOR_G3.md`).
- ✅ **Switch Aircraft (enfoque de AnalG3N) existe en 1600:** `__vmt_DuStatusMenuUavSwitchItemMenuDataSource`
  en `0x6c94ec0` (idéntico al `SA_VMT_ELF_VADDR` que AnalG3N declara para 1400), y las GOT
  `R_AARCH64_GLOB_DAT` a `DuStatusMenuUavSwitchDataSource_OnGetToSetUavType` en `0x6cc0a38` y
  `OnSetToSetUavType` en `0x6cc0a40` — **exactamente** los deltas que usa su `switch_aircraft.c`.
  Es decir, su parche de "Switch Aircraft" portaría a 1600 sin recalcular offsets.
- ✅ **Muteo de entrada (input-guard) viable en 1600:** `EwBspKeyEventProcess` (`0x968300`),
  `EwBspTouchEventProcess` (`0x968410`) definidos, y sus `R_AARCH64_JUMP_SLOT` presentes
  (`EwBspGetKeyCommand`/`GetTouchEvent` también).
- ✅ **`duss_hal_display_push_frame`** importado por `libdisp_eng.so` (JUMP_SLOT) y por los sinks
  OMX — confirma la ruta de interposición que usan E420Z/OpenDJI/AnalG3N.
- ✅ **`DuDrawerContainer`** presente (`_Init`/`findDrawer`/`OnCursorKey`…), el contenedor que
  nuestro `panel-keydiag` no encontraba. Los tres proyectos **evitan** el drawer: dibujan su propia
  superficie y leen evdev directo.
- ✅ **Bug `McTutorial` de AnalG3N confirmable en 1600:** `_ZN10McTutorial7Manager15runStateMachineEv`
  y `init` existen en `libapp_util.so` (Build ID `5b81dfd3…`). AnalG3N cera `self+0x38` antes de
  `init()` para evitar un SIGSEGV por campo sin inicializar cuando se precargan mods. Pista directa
  para el crash del primer arranque de nuestro `panel-keydiag`/loader.
- ✅ **Compositor:** `liblw_compositor_wrapper.so` exporta `compositor_register_postprocess_callback`
  / `compositor_resume` / `compositor_init` (lo que usa el `compositor-hook` de OpenDJI, que en su
  HW devolvió `resume()=-1`).
- ✅ **Salida de vídeo OMX presente en 1600:** `OMX.dji.video_writer.uvc` (`libOmxUvcSink.so`),
  `vc8000e`, `zv900_app_liveview_chn`, `video_reader.lcdc`.

### Paso 5 — Tabla de hallazgos cruzada con nuestros problemas abiertos

Leyenda: ✅ resuelto allí · 🟡 parcial/pista · ❌ nada. Procedencia entre paréntesis.

| Problema abierto | OpenDJI `61f3ecc` (MIT) | AnalG3N `2365b05` (GPL-3.0) | E420Z `818de4d` (AGPL, N3) | analoG3 | wtfos |
| --- | --- | --- | --- | --- | --- |
| **1. Overlay de vídeo propio en G3** (nuestro VOP plane da `rc=-22`) | 🟡 **NO usan plano VOP propio**: interponen `duss_hal_display_push_frame` y escriben en el dmabuf EW stock + `wtfg3_display_hook_repush` (`mods/mods/display-hook`, `sdr-view`). Alternativa: release-fork + sink OMX `extra_blending` (`pc-display`), `compositor_resume()` dio −1 en su HW | ✅ **Ruta probada en G3 fw1600**: `mod_display_hook.so` + **double-buffer `wtfg3_display_hook_push_flip`** sobre las 2 superficies EW; HUD 1080p nativo; genlock OLED 100 Hz (`duss_hal_display_timing_set_sync` 0x770/0x78d/0x775). **No** abre plano VOP | 🟡 patrón original del overlay dmabuf (`OVERLAY-SDK.md`), N3; y ruta UVC/`extra_blending` para vídeo | ❌ | 🟡 Solo referencia histórica: `msp-osd` (`ef9d906`, GPL) documentó `duml_hal.h` (32 b Pigeon) y `display_close(dev,&inst)` |
| **2. Panel/menú propio en la UI EW** (teclas, `DuDrawerContainer`, foco/modal) | 🟡 `menu-inject` añade fila "WTF-G3" vía slots `MxBindableAbstractMenu` (GOT N3 0900); `input-guard` mutea EW | ✅ **Evita el drawer**: `mod_analog_menu.so` dibuja su cascada full-screen y lee evdev directo (event0 28/158, event3 108/103/105/106, event2 ext_key); `mod_switch_aircraft.so` añade "Analog FPV" al menú stock **Switch Aircraft** con offsets que ✅ verifiqué en 1600; usa XString EW estáticas (`0x4557…`) para no crashear `VerifyString` | ✅ mapa EW stock + teclas 5D y 3 rutas de fila de menú (N3 0900) | ❌ | ❌ `menu_hook.c` usa XML/`libmmscore.so` (Pigeon); no aplica a EW de G3 |
| **3. Pipeline analógico G3** (Sparrow2, daemon, diversidad/MRC, NTSC/PAL, fuente) | ✅ ciclo RX ~507 ms, control de ganancia, rutas de antena, CPU budget, TBIE/IM\*H (`findings/sdr/*`); daemon multi-ruta con diversidad | ✅ el stack más maduro: MRC dual-antena en M7, RX continuo (parche L1C2), SHARERAM G3 `0x73278000`, FM-S8, deinterlace PAL/NTSC, TBC 4-strip (ver `ANALG3N_ANALISIS_GEMINI.md`) | 🟡 sondas Sparrow2 DUML RX-only (N3) | ❌ | ❌ Sin soporte G3/N3 ni Sparrow2 (`wtfos` `f25c750`) |
| **4. Loader/carga de mods** (`ro.boot.json`/`self_lib`, crash-guard, instalación/reversión) | ✅ `mods/loader/loader.c` con crash-guard (5 arranques sucios → `DISABLED`) — es **nuestra misma base**; añade `mods.available`/`mods.list` para la UI | ✅ **Enfoque distinto y probado en HW**: parche 18 B `DT_NEEDED` de `gps.default.so` → `b.so` en `dji_sys` → `wtfg3_boot.sh` relanza `dji_glasses` con `LD_PRELOAD` real + watchdog; evita el reinicio 5× del `self_lib` | 🟡 `natartos`/`n3mods` LD_PRELOAD (N3) | ❌ | 🟡 Patrones MIT: `unsetenv("LD_PRELOAD")` (`wtfos-modloader` `dc5c423`) y bypass físico por botón (`wtfos-init.sh`) |
| **5. Hallazgos de firmware G3 (offsets/Build IDs/símbolos) que ahorren RE** | ✅ `gps.default.so` `.dynstr` `libandroid_net.so`→`/vendor/wtfg3/b.so` (18 B, byte-exacto en 1400); ADB idle-drop = `otg_state` sysfs + auto power-off `ac103_disable_shutdown`; 51 ioctls `/dev/dji_display`; `vc8000e`/UVC | ✅ offsets `UavSwitch` GOT 1400 (✅ valen en 1600), timing OLED VOP enums, bug `McTutorial +0x38`, SHARERAM G3 | ✅ símbolos `libew_gls.so` N3 0900 (método, no offsets G3) | ❌ | ❌ Solo Pigeon (`wm150`/`wm170`) |

## Recomendaciones priorizadas

> Licencias: OpenDJI = **MIT** (reutilizable con atribución, ver
> [`OPENDJI_MIT_REUSE.md`](OPENDJI_MIT_REUSE.md)). AnalG3N = **GPL-3.0** desde `2365b05` →
> **no vendorizar su código** en nuestro árbol salvo que aceptemos GPL en ese módulo; usar **solo
> como referencia / reimplementación clean-room**. E420Z = **AGPL-3.0** → **solo referencia**.
> analoG3 = copy-install del framework de terceros, descartado.

1. **Overlay G3 por interposición de `duss_hal_display_push_frame`, no por plano VOP
   (prioridad ALTA).** Nuestro `analog-compositor` falla con `rc=-22` al abrir un plano VOP; **los
   tres proyectos que muestran vídeo en G3 lo evitan**: escriben en el dmabuf ARGB de EW y
   re-empujan el frame interponiendo `duss_hal_display_push_frame` (verificado importable en 1600).
   AnalG3N además tiene **page-flip hardware doble-buffer** sobre las 2 superficies EW, que da vídeo
   sin tearing y es lo que v9.1 usa en G3 fw1600. **Adoptar como reimplementación clean-room** el
   patrón (no el código GPL/AGPL): la *técnica* (interponer el push + blit en dmabuf) es un hecho de
   RE del firmware stock, documentado también por OpenDJI (MIT). Alternativa de mayor alcance: el
   **sink OMX `extra_blending`/UVC** (presente en 1600) para apropiarse del plano de vídeo entero.

2. **Panel/menú propio: abandonar el `DuDrawerContainer` y leer evdev directo (prioridad ALTA).**
   Nuestro `panel-keydiag` no encuentra el drawer y crashea. AnalG3N resuelve el mismo problema
   **sin tocar el drawer**: dibuja su superficie y lee `/dev/input/event0/2/3` directamente, muteando
   la entrada EW con un hook PLT de `EwBspKeyEventProcess`/`TouchEventProcess` (✅ ambos símbolos y
   sus JUMP_SLOT verificados en 1600). Reimplementar clean-room este patrón. Teclas G3 confirmadas:
   event0 28=OK/158=BACK; event3 108=UP/103=DOWN/105=RIGHT/106=LEFT; **event2/event3 se crean
   varios segundos tras el arranque de `dji_glasses`** (explica logs vacíos al inicio). Para una fila
   nativa en el menú stock, el patrón "Switch Aircraft" de AnalG3N es el más limpio y **sus offsets
   GOT valen tal cual en nuestro 1600**.

3. **Arreglar el crash del primer arranque con la pista `McTutorial` (prioridad ALTA, barata).**
   AnalG3N cera `McTutorial::Manager self+0x38` antes de `init()` para evitar un SIGSEGV por campo
   sin inicializar cuando se precargan mods (churn de jemalloc). El símbolo existe en nuestro
   `libapp_util.so` 1600. Investigar si el crash de nuestro `loader.c`/`panel-keydiag` en el primer
   arranque es el mismo; si lo es, el fix es trivial y clean-room (hecho de RE del stock).

4. **Evaluar el loader `DT_NEEDED`/`gps.default.so` como alternativa al `self_lib`
   (prioridad MEDIA).** Nuestro `ro.boot.json`+`self_lib` reinicia `dji_glasses` 5× en HW
   (`SESION_HW_LOADER_20261209.md`). AnalG3N usa un parche byte-exacto de 18 B en el `DT_NEEDED` de
   `gps.default.so` (cargado una vez por arranque dentro de `dji_sys`, contexto `dji_services`) → su
   `b.so` → relanzamiento de `dji_glasses` con `LD_PRELOAD` real. OpenDJI confirma el mecanismo en
   G3 fw1400 (MIT, `g3-root-and-comparison.md`) como *viable, reversible in-place, no implementado*.
   Es **invasivo** (modifica un binario stock) frente a nuestro enfoque no destructivo, así que
   documentarlo como **opción B** con backup+MD5+revert, no como reemplazo.

5. **Traer novedades MIT de OpenDJI post-`c140dbf` a nuestra vendorización (prioridad MEDIA).**
   Actualizar el snapshot de `framework/vendor/opendji/` desde `c140dbf` a `61f3ecc` para incorporar
   (con atribución MIT): `findings/sdr/{sparrow2-container-encryption,analog-receive-cycle,
   antenna-paths-and-combos,cpu-budget-and-fast-path}.md`, el `compositor-hook` y el patrón del
   `wtfg3_ctl` control plane. Respetar la regla de alcance por dispositivo (no tocar N3). El código C
   nuevo es MIT y reutilizable; marcar procedencia en `PROVENANCE.md`.

6. **Quick-wins de firmware G3 ya verificados (prioridad BAJA-MEDIA):** (a) el **ADB idle-drop** no
   es del watchdog de the third-party framework sino un `echo > /sys/class/typec_usb_0/typec_usb/otg_state` disparado por
   inactividad GUI, y hay auto-power-off por RTC con opt-out `/data/sysmode/ac103_disable_shutdown`
   (OpenDJI `n3-root-and-persistence.md`, resuelto en G3 fw1400) — contrastar con
   [`ADB_PERSISTENCIA_GOGGLES3.md`](ADB_PERSISTENCIA_GOGGLES3.md); (b) ruta **UVC / tap liveview**
   para sacar 1080p por USB sin re-encode, con componentes ✅ presentes en 1600 — encaja con
   [`IDEAS_PLUGINS_PROPIOS.md`](IDEAS_PLUGINS_PROPIOS.md).

## Segunda pasada

> **Fecha:** 2026-12-10 · **Rama:** `docs/revision-repos-externos-2` · **Método:** consultas de solo
> lectura a la API pública sin sesión de GitHub (`/orgs/`, `/repos/`, `/commits`, `/git/trees/`,
> `/search/repositories`, `/search/issues`) y Codeberg (`/api/v1/repos/`, `/api/v1/users/`), más
> lectura de archivos de texto (`.md`, `.c`, `.h`, `.S`, `.json`, `.sh`) vía `raw.githubusercontent.com`
> en commits fijos. Sin descargas de binarios, imágenes ni firmware; sin copiar código externo al árbol.

### Paso 6 — Organización `fpv-wtf` (`wtfos` y repositorios hermanos)

Se listaron los **33 repositorios públicos** de la organización `https://github.com/fpv-wtf` y se
revisaron las issues de `fpv-wtf/wtfos` relativas a Goggles 3 / N3.

#### `fpv-wtf/wtfos` — `https://github.com/fpv-wtf/wtfos`

- **Licencia:** MIT (`LICENSE`).
- **Último commit visto:** `f25c750` — *"Update README.md"*, 2025-04-13. 341★.
- **Soporte G3/N3:** ❌ **Confirmado inexistente.** `README.md` §*Newer Devices* declara explícitamente:
  *"There are currently no plans to support the O4 Air Unit, Goggles 2, Goggles Integra or Goggles 3"*.
  Solo soporta la familia legada `pigeon` (`pigeon_wm150*`, `pigeon_wm170_gls`: Goggles V1/V2, Air Unit,
  Caddx Vista; Android API 23, `armeabi-v7a`). En issues de `fpv-wtf/wtfos` no hay trabajo sobre G3 ni
  N3 (la única solicitud de generación posterior es `#45` *"Add support for Goggles 2"*, abierta desde
  2022-12-05).
- **Qué aporta (solo patrones arquitectónicos, MIT):**
  - ✅ **Bypass físico en arranque (`wtfos-init.sh`):** mantener pulsado el botón *bind* al arrancar
    (3 pitidos de confirmación) omite la carga de mods y arranca stock — patrón de recuperación limpio
    sin PC.
  - ✅ **Arquitectura opkg + `dinit`:** relevante solo como antecedente histórico; nuestra arquitectura
    en G3 ya prescinde de `opkg` y no usa partición `/system` clonada por loopmount (dm-verity modo 2
    en G3).

#### Otros repositorios de la organización `fpv-wtf`

- **`fpv-wtf/wtfos-modloader`** — `https://github.com/fpv-wtf/wtfos-modloader` · **Licencia:** MIT ·
  **Último commit visto:** `dc5c423` (*"Add Section: system to o3 ipk control file"*, 2024-12-01, 8★).
  - ✅ **Patrón reutilizable (MIT):** `modloader_final/jni/modloader_final.c` (10 líneas) se añade al
    final de `LD_PRELOAD` y ejecuta `unsetenv("LD_PRELOAD")` en su constructor para que los subprocesos
    lanzados por `dji_glasses` no hereden los `.so` de UI.
  - ❌ `menu_hook/jni/menu_hook.c` parchea `/system/gui/xml/racing_top_menu.xml` e intercepta
    `libmmscore.so` (`GlassRacingTopMenu::onMenuInput`); **no aplica a G3**, cuya UI es Embedded Wizard
    (`libew_gls.so`) y cuyo `/system` tiene dm-verity.
- **`fpv-wtf/msp-osd`** — `https://github.com/fpv-wtf/msp-osd` · **Licencia:** GPL-3.0 ·
  **Último commit visto:** `ef9d906` (2024-11-28, 266★).
  - ✅ **Referencia histórica del HAL de display:** su cabecera `jni/hw/duml_hal.h` (32 bits, Pigeon)
    documentó los nombres de `libduml_hal.so` (incluida la firma de dos argumentos
    `duss_hal_display_close(dev, &inst)`) que proyectos G3 modernos (como `hambats/g3ar`) cotejaron al
    portar a 64 bits. No tiene soporte G3/N3 ni analógico.
- **`fpv-wtf/wtfos-configurator`** (`https://github.com/fpv-wtf/wtfos-configurator`, AGPL-3.0, rama
  `master` en `a4581a2`, 2024-05-21, 43★; pushes recientes de 2026-12-07 en ramas/previews del sitio) y
  **`fpv-wtf/opkg-repo`** (`https://github.com/fpv-wtf/opkg-repo`, GPL-3.0, `0dd110e`, 2026-09-27,
  mantenimiento CI, 22★): ❌ sin soporte G3/N3.
- Resto de la organización (`margerine`, `butter`, `voc-poc`, `dji-moonlight-shim`, `ar-firmware-tools`,
  `buildroot-libre-artosyn`, etc.): ❌ exclusivos de Pigeon V1/V2/AU/Vista o SoC Artosyn; nada sobre
  G3/N3 ni Sparrow2.

### Paso 7 — `LeZed97/OpenG3` (y redirección `yi5/OpenG3` en Codeberg)

#### `LeZed97/OpenG3` — `https://github.com/LeZed97/OpenG3`

- **Licencia:** **AGPL-3.0-or-later** (`LICENSE`, `NOTICE`). Copyleft fuerte → **solo referencia /
  reimplementación clean-room**; no copiar código a nuestro árbol.
- **Último commit visto:** `d2660cd` — *"OpenG3 0.1.0"*, 2026-12-08. 55★.
- **Corrección respecto a la primera pasada:** AnalG3N lo citaba como "suite de PC/OBS", pero en realidad
  es una **plataforma completa de mods persistentes para DJI Goggles 3 fw `01.00.1600`** (escrita en
  Rust para Windows y C/NDK r27c para las gafas), que además incluye LiveView y Studio para OBS
  (`openg3.exe` + `openg3-bridge.exe`).
- **Nota de desambiguación (Codeberg):** la URL `https://codeberg.org/yi5/OpenG3` aparece en resultados
  de búsqueda pero la API de Codeberg (`/api/v1/repos/yi5/OpenG3`) **redirige a `yi5/AnalG3N`** (fue
  su nombre anterior antes de renombrarse; el usuario `yi5` solo tiene un repo público en Codeberg).
- **Qué aporta (✅ confirmado en el código fuente y docs del commit `d2660cd`):**
  - ✅ **Menú nativo `Settings › Mods` en Embedded Wizard sin `DuDrawerContainer`**
    (`goggles/mods/control/mod.c`): engancha `DefineMenu` (slot 11 del VMT) en todas las subclases de
    `UavMenuTree` para colgar un submenú `Level3` (`ID_MODS = 0x7B00`, fuera del rango stock `0..0x131`)
    bajo el ítem `id=2` (*Settings*), e intercepta `DuMenuItemsItemCollection_MenuItemDataByEnum` (slot
    11) devolviendo los constructores stock (`SubMenu3`, `Selector5`) con VMTs clonados de
    `MxBindableMenuItemSelectorDataSource`. Incluye guarda en RAM (`/tmp/openg3_menu_guard`, desactiva
    hooks tras 2 arranques que mueran antes de 90 s).
  - ✅ **Overlay nativo dentro de EW sin pisar los menús** (`goggles/mods/theme/overlay.c`): crea un
    `Graphics::Canvas` (`GraphicsCanvas_OnSetFrameSize`/`Update`, `EwLockBitmap`) y un `Views::Image`
    (`ViewsImage_OnSetBitmap`, `EwLockObject` contra el GC de EW) como hijo de `CoreRoot` insertado
    justo detrás del primer hijo `MxLayer::Layer` (la capa de diálogos de menú). Así el overlay se ve
    sobre vídeo/OSD/fondo y los menús stock quedan por encima. Corre en el hilo GUI desde
    `CoreRoot__DoesNeedUpdate` (~50 fps; soporta cámara RealView vía `MdcSource` o ventana PC en I420).
  - ✅ **Persistencia en arranque bajo SELinux Enforcing** (`goggles/gpshook/openg3_gps_ctor.S`,
    `docs/PROVISIONING.md`): inyecta un constructor freestanding AArch64 (`DT_INIT`, 90 líneas asm con
    doble `clone` + `execve("/system/bin/sh", ..., "/vendor/openg3/openg3_boot.sh")`) en la copia local
    de `/vendor/lib64/gps.default.so` del usuario (flujo `adb pull` → verificación SHA-256 1600 → parche
    local → `adb push` con backup), ejecutado al cargar `dji_sys` en `dji_services`. Relanza
    `dji_glasses` con `LD_PRELOAD=openg3_loader.so:mods...` y contador de fallos (5 crashes → stock).
    *Caveat:* modifica un binario stock en `/vendor/lib64` (requiere backup y restauración en uninstall).
  - ✅ **Tap de vídeo sin recodificar y PC Mirroring 100 Hz** (`goggles/mods/studio/tap.c`,
    `goggles/mods/sim/receiver.c`, `docs/ARCHITECTURE.md`): captura del stream H.264/H.265 nativo del
    dron (renumeración de cabeceras de slice H.265 para decodificadores estándar) por túnel `adb forward`
    + `toybox nc` (**215 Mbit/s** medidos frente a 47 Mbit/s con `adb exec-out`); PC Mirroring hasta
    100 fps por decodificador hardware y cambio de timing de panel usando solo timings listados en el
    device tree (`60_0000HZ_2`; un timing no listado deja el panel en blanco hasta reiniciar).
  - ✅ **Modo USB-C PC OTG por software** (`goggles/mods/control/mod.c`): llama al wrapper de
    `libapp_util.so` que envía DUML `0x06/0x3a` al M7 (setting 45) y permite datos + carga por cable
    USB-C ↔ USB-C.
  - ❌ **Analógico (`docs/ANALOG.md`):** pausado hasta enero de 2027 y limitado explícitamente a
    *display-only* (capturadora USB en PC → `sim_receiver`); declara fuera de alcance cualquier trabajo
    sobre la radio interna Sparrow2.

### Paso 8 — Búsqueda abierta en GitHub y Codeberg (ecosistema G3/N3)

Se ejecutaron búsquedas en GitHub (`"DJI Goggles 3"`, `"Goggles N3"`, `"sparrow2 dji"` y búsquedas web
complementarias) y consultas en Codeberg. En GitHub emergió un ecosistema activo de finales de 2026 con
hallazgos directamente aplicables a nuestros cinco frentes abiertos.

#### `hambats/g3ar` — `https://github.com/hambats/g3ar`

- **Licencia:** **MIT** (`LICENSE`). Reutilizable con atribución (solo código propio del repo; no incluye
  bibliotecas DJI).
- **Último commit visto:** `fafe9e5` — *"Preserve AR Home Point while g3ar owns plane 6 (03/44 + orig..."*,
  2026-12-09. 31★.
- **Qué aporta (✅ hallazgo de alto impacto; corrige la conclusión de la 1.ª pasada sobre planos VOP):**
  - ✅ **Abre y dibuja en el plano VOP propio `plane 6` (`GRAP1`) en G3 fw1300/1600 a ~100 fps** sin
    detener `dji_glasses` ni `dji_media_server`, con alfa por píxel (entre el vídeo NV12 en plano 4,
    Z=0, y la UI/OSD DJI en plano 5, Z=2) y capturado en el DVR interno (`g3ar/README.md`,
    `g3ar/src/g3ar_probe.c`, `g3ar/src/g3ar.c`, `g3ar/src/g3hal.h`).
  - ✅ **Causa raíz clave para nuestro `rc=-22`:** el plano 6 pertenece por defecto a `dji_arhome`.
    `g3ar/src/g3ar.sh` lo detiene **antes** (`runcon u:r:init:s0 /system/bin/setprop ctl.stop
    dji_arhome`, truco que además evita la negativa del AVC de usuarios de `init` a `setprop`), y luego
    abre el plano mediante `libduml_hal.so` (`duss_hal_initialize`,
    `duss_hal_device_open("/dev/dji_display", ...)`, `duss_hal_display_open(dev, &inst, 0)`,
    `duss_hal_display_aquire_plane(inst, 6, &plane)` pasando `int8_t plane = 6` como entrada/salida,
    `duss_hal_display_plane_blending_set` con struct `duss_disp_plane_blending_t` empaquetado de 20 B) y
    asigna buffers ION mediante `libduml_fb.so` (`fb_mem_init`, `fb_mem_alloc_with_info` con
    `G3_PIXFMT_BGRA = 20015`, struct de `0x330` B y handle ION en `+0x20`).
  - ✅ **Trampa crítica documentada (`g3ar_probe.c:120`):** `duss_hal_display_close` requiere dos
    argumentos `(dev, &inst)`; la firma de un argumento crashea el proceso.
  - ✅ **Entrada 5D segura (`g3ar/src/g3ar_keys.c`):** escanea `/dev/input/event*` cada 2 s, usa
    `EVIOCGRAB` **solo** mientras el menú propio está abierto (el kernel libera el grab si el proceso
    muere) y confirma que el 5D de G3 invierte izquierda/derecha (`left=106 KEY_RIGHT`, `right=105
    KEY_LEFT`, `up=103`, `down=108`, `ok=28`, `back=158`).
  - ✅ **Tap de telemetría DUSS y captura (`g3arhook.c`, `g3cap.c`):** envuelve `recvfrom` en
    `dji_glasses` para copiar tramas `0xDEAD1221` (`03/43` FC OSD, `03/44` Home, `04/05` cuaternión de
    gimbal) a un socket abstracto; `g3cap.c` lee el writeback (plano 7) vía `/proc/display/testcmd`
    (~7 fps).

#### `tinkerglass-org/tinkerglass` — `https://github.com/tinkerglass-org/tinkerglass`

- **Licencia:** **AGPL-3.0-or-later** (`LICENSE`, `NOTICE`; basado en `toolya` y `natartos`). Copyleft
  fuerte → **solo referencia / reimplementación clean-room**.
- **Último commit visto:** `78f7773` — *"Merge pull request #87 from stv0g/feat/mod-proxy"*,
  2026-12-10. 76★. (Repo hermano: `tinkerglass-org/eyepiece-pc`, AGPL-3.0, 5★).
- **Qué aporta (✅ plataforma completa validada en G3 fw `01.00.1600`, build `10.00.67.17`):**
  - ✅ **Persistencia en arranque SIN modificar ningún binario stock (`device/runtime/tgd/boot.c`,
    `contract/firmware.json`, `docs/architecture.md`):** aprovecha el flujo stock
    `start_dji_system.sh → start_upgrade_test.sh -r → upgrade_test load_cmd → system()`, que ejecuta una
    línea guardada en `/cache/upgrade_test/` (`upgrade_info` + `UP_INFO_BLK_UP_TEST_SAVED_CMD`) como
    root (`u:r:start_dji_system:s0`). El payload ejecuta `/system/bin/setprop ctl.loadrc
    /vendor/tinkerglass/boot.rc; /system/bin/setprop <prop> 1`, haciendo que `init` parsee `boot.rc` en
    RAM y arranque `tgd` en `u:r:dji_services:s0`. Como `upgrade_test` borra los archivos al consumirlos
    y `tgd boot` los re-planta tras arrancar, un arranque fallido se autodesarma (límite de 2 intentos
    sin alcanzar estado saludable a los 35 s).
  - ✅ **Inyección de menú EW en *More* (`device/core/menu/RE_MENU.md`, `menu.c`):** interpone
    `MxBindableAbstractMenu_Reload`, filtra `*(void**)self == __vmt_DuThemedControlsMoreMenu`, clona
    plantilla de 256 B desde `self[73]` (`+0x248`), parchea `[4]`/`[5]`/`[16]`/`[17]`/`[18]=31`, llama a
    `MxBindableAbstractMenu_AddItemFromData`, `CoreVerticalList_OnSetNoOfItems(self, 0)` y
    `MxBindableAbstractMenu_Postreload` (resuelto por nombre, sin depender de índice de vtable).
    **Advertencia crítica:** no exportar `EwSignal` (interponerlo por PLT provoca SIGSEGV tras 30–40 s).
  - ✅ **Overlay, lease GUI y UI rica fuera de proceso (`device/core/display/display.c`,
    `docs/architecture.md`):** detour atómico de una sola instrucción `B` ARM64 (4 B) sobre
    `duss_hal_display_push_frame`; lease mediante `flock` (`run/display/gui_hide`) para ajustar el alfa
    global del plano GUI (0–255) y ocultar el fondo por opacidad (nunca visibilidad, que rompe el foco de
    teclado); las apps complejas (`core.settings`) corren en un proceso propio aislado y dibujan a un
    buffer compartido BGRA (`run/display/popup`), que `core.display` actualiza por rectángulos sucios en
    un `Views::Image` del árbol raíz desde el hilo GUI (`EwProcessSignals`).
  - ✅ **SELinux, almacenamiento y datos de firmware G3 (`contract/firmware.json`, `docs/architecture.md`):**
    direcciones físicas de `selinux_state` `["0x17b6648", "0x17e6888"]` (`+1` enforce, firmas
    `0x01000100`/`0x01000000`) vía `/dev/mem`; explica por qué usar `/data/<mod>` con etiqueta
    `system_data_file` (`dji_services` no puede escribir `/data/local/tmp` en enforcing y `init`
    re-etiqueta `/data/vendor/*` en algunas unidades 1600); obtiene batería del log `DUSS7F` de `dji_sys`
    (no existe `/sys/class/power_supply`); modo USB propio con FunctionFS + MS OS descriptors (WinUSB
    automático en Windows sin Zadig).

#### `morrob955/OpenGoggles` — `https://github.com/morrob955/OpenGoggles`

- **Licencia:** **MIT** (`LICENSE`, `THIRD-PARTY.md`; incluye `app/libusb0.dll` LGPL-2.1).
- **Último commit visto:** `42fcb01` — *"OpenGoggles: one-click persistent root + analog FPV + menu..."*,
  2026-12-09. 59★.
- **Qué aporta:**
  - ✅ **Implementación MIT del disparador `/cache/upgrade_test` en G3 fw1600 (`app/persist.sh`):**
    reproduce el mismo mecanismo de persistencia que `tinkerglass`, pero en shell limpio bajo licencia
    MIT: invoca `/system/bin/sh /cache/upgrade_test/persist.sh # upgrade_test` (el prefijo `sh` evita el
    bloqueo SELinux de `exec` sobre `cache_file`), cambia SELinux a permissive con guarda
    (`busybox devmem 0x17B6648 32` == `0x01000100` → `0x17B6649 8 0x00`), re-arma el disparador tras 8 s
    en subshell huérfana, relanza `dji_glasses` con `LD_PRELOAD` (fallback a stock tras 10 s) y ejecuta
    el bring-up del módem Sparrow2 en el propio dispositivo (`analog_bundle/bringup_on.sh`).
  - 🟡 **Limitación de transparencia:** la carpeta `analog_bundle/` distribuye binarios precompilados
    (`mod_opengoggles.so`, `s2_ap_hook.bin`, `s2_sdr_daemon`, etc., derivados de OpenDJI MIT según
    `THIRD-PARTY.md`) sin incluir el código fuente C de su menú ni de su hook M7. No se descargan ni
    usan esos binarios; el valor auditable está en los scripts texto MIT (`app/persist.sh`,
    `analog_bundle/bringup_on.sh`).

#### `mojavemesa-lgtm/fuck-the third-party framework` — `https://github.com/mojavemesa-lgtm/fuck-the third-party framework`

- **Licencia:** **GPL-3.0-or-later** (`LICENSE`, `CREDITS.md`; archivos derivados de `triversity` en
  GPL-3.0-only). Solo referencia / reimplementación clean-room.
- **Último commit visto:** `8bcb9b7` — *"Standards v1/v2/v2.1, continuous-ring add-on (fix35), slow-s..."*,
  2026-12-09. 45★.
- **Qué aporta (✅ avances medidos de Sparrow2 SDR en G3 fw `01.00.1600`):**
  - ✅ **Neutralización del "tercio muerto" (L1C2 mute-lock):** parche de 5 palabras Thumb-2 en RAM de
    L1C2 (idea originada en AnalG3N, aplicada solo tras verificar coincidencia 5/5 con stock 1600 en
    `sim/patches/04-ap-bringup-l1c2-mutelock.patch`), reduciendo las ventanas de captura vacías de 51.8 %
    a **0 %** sin cambio en temperatura reportada.
  - ✅ **Corrección de bloqueos de captura ("settle gap"):** espera de hasta 2 ms al re-armar la captura
    (`sim/patches/03-m7pick-settle-gap-stall-fix.patch`) → **0 stalls en 40–47 min** (frente a 8 en 20
    min).
  - ✅ **Anillo continuo + demodulación FM en el M7 (`m7pick-cs` + `fix35`):** alcanza **~34.2–34.6
    campos/s NTSC en color** (probado con transmisor de barras ESP32-S3; aún no validado con cámara FPV
    real ni en pantalla interna de las gafas). Documenta además un fenómeno de *"slow start"* (~1 de cada
    3 arranques) mitigado por reintento automático (`tools/slowstart_guard.sh`), y mejora el *colour
    killer* de OpenDJI comparando burst contra ruido medido (`decoder/colour-fix.patch`).

#### `AndriiShramko/shramko-analog-fpv-link` — `https://github.com/AndriiShramko/shramko-analog-fpv-link`

- **Licencia:** **AGPL-3.0** (`LICENSE`, datos de captura I/Q en `demod/data/` bajo CC BY 4.0). Solo
  referencia.
- **Último commit visto:** `57032ff` — *"docs: night 12-10 display route study, journal, mute-lock an..."*,
  2026-12-09. 18★.
- **Qué aporta (✅ arquitectura de baja latencia verificada en G3 fw `01.00.1400` con cámara PAL real):**
  - ✅ **Display directo a plano 4 (`VIDEO0`, front-buffer, `docs/latency/DISPLAY-ROUTE.md`,
    `docs/STATUS.md`):** escribe líneas decodificadas desde memoria compartida directamente al
    front-buffer de `VIDEO0` (`p50 0.035 ms`, `p99 < 0.5 ms`, sin *frame store*; *beam racing* viable
    porque el panel escanea de arriba a abajo en 9.705 ms a 100.079 Hz). `dji_glasses` se reserva como
    capa delgada solo para fijar el modo 100 Hz y evitar el apagado por sensor de proximidad.
  - ✅ **Streaming SDR de 1 ms + verificación crítica del ecosistema (`docs/latency/ECOSYSTEM-VERDICT.md`,
    `docs/journal/2026-12-10-goggles3-night.md`):** cobertura temporal medida de **90.4–90.8 %** con
    núcleo de fase en ITCM a 31.4 ciclos/muestra (registros `ABS8` escritos por trozos); confirma el
    L1C2 mute-lock en 1400 junto al flag `ARM2` (0 % de piso muerto en 6951 registros); identifica el
    patrón *herringbone* como sobrecarga de carriles RX; advierte que `0x200c0000` en M7 no es RAM real
    (DTCM = 640 KiB, probar siempre con escritura/lectura).

#### `AndriiShramko/shramko-goggles-link` — `https://github.com/AndriiShramko/shramko-goggles-link`

- **Licencia:** **AGPL-3.0** (`LICENSE`). Solo referencia.
- **Último commit visto:** `4c45d00` — *"Merge pull request #239 from AndriiShramko/credits-222"*,
  2026-12-09. 152★.
- **Qué aporta:**
  - ✅ **Requisitos exactos del decodificador H.264 hardware de G3 (`docs/ARCHITECTURE.md`):** 1080p exacto
    (el plano de vídeo no escala), 100 fps constantes, `num_ref_frames=1`, 1 slice por fotograma, Annex-B
    y **`frame_num` de 4 bits en SPS (0–15)** (sin eso el decodificador acusa *gaps*). Transmite
    head-tracking a 100 Hz hacia OpenTrack (UDP 4242) sobre `eyepiece`/`natartos`.
  - ✅ Amplia documentación de investigación sobre **Goggles N3** (`docs/research/n3/`: políticas de
    autorización, servicios stock, matriz de versiones, IPC de UI y red USB).

#### `Cloud-121/DJI-Googles-3-RE-ANALOG` — `https://github.com/Cloud-121/DJI-Googles-3-RE-ANALOG`

- **Licencia:** **Sin licencia declarada** (todos los derechos reservados por defecto → solo referencia de
  hechos técnicos).
- **Último commit visto:** `d9ab9a1` — *"progress"*, 2026-12-08. 4★.
- **Qué aporta (✅ verificación en vivo sobre G3 fw `01.00.1600`, build `38460`):**
  - ✅ Decodificación NTSC en vivo (B6 5828.5 MHz con OSD de cámara) mostrada en la superficie UI de
    `dji_glasses` en G3 1600 (`README.md`).
  - ✅ **Neutralización del idle-search gate en 1600:** parche pre-boot de 2 palabras en `deferred_300d0`
    (`0x710300E8`/`0x710300EC`) más byte de retención en `0x71251165`/`0x71251185`, eliminando las
    ventanas muertas de ~525 ms.
  - ✅ **Diferencia de perfiles Sparrow2 en 1600 (`wm1695` vs `za530_pro`):** documenta que el hook
    estándar apunta a `za530_pro` (`omc_init` en `0x898`), mientras unidades con perfil activo `wm1695`
    lo tienen en `0x890` y desplazamientos distintos en RXDFE (`findings/sdr/g3-wm1695-1600-port.md`).
    Documenta además el chip Wi-Fi Unisoc SC2355 (firmware en claro sin firma) como vía alternativa de
    captura I/Q (`wifi_chip/IQ_CAPTURE_PATH.md`).

#### `ggurov/dji-goggles3-display-unit` — `https://github.com/ggurov/dji-goggles3-display-unit`

- **Licencia:** **Sin licencia declarada** (solo referencia).
- **Último commit visto:** `26b6ea1` — *"docs: an O3 Air Unit on USB — blackbox file service, silent..."*,
  2026-11-28. 23★.
- **Qué aporta (✅ excelente referencia de firmware G3 y descifrado de logs):**
  - ✅ **Root retail y símbolos del kernel (`RETAIL_ROOT.md`, `retail_root/kallsyms_from_dump.py`):**
    confirma `selinux_state` físico `0x17b6648` (`+1` enforce), documenta cómo reconstruir `kallsyms`
    desde `/dev/mem` (cuando `/proc/kallsyms` está vacío) y señala que el AVC en espacio de usuario de
    `init` permanece enforcing (motivo por el que `setprop` desde `su` sigue fallando).
  - ✅ **Cadena de arranque Sparrow2 (`MODEM_LOAD_CHAIN.md`):** detalla `2ca3:0040` → LK `18d1:d00d` →
    `2ca3:1020`, ubicación de la clave `TBIE` en ROM/OTP del módem, puerta *fail-open* de `fastboot` si
    no se flashea `modem-pub_key`, `anti_version=0`, y un aviso operativo importante: **`dd conv=notrunc`
    no hace nada en silencio en G3**.
  - ✅ **Descifrado de logs `LOGH` (`log_export/LOG_ENCRYPTION.md`, `log_export/logutil_decrypt/`):**
    confirma el método para descifrar `.enc` invocando `log_decrypt_fragment` de `liblog_util.so` desde
    un harness NDK en el propio dispositivo (directamente aplicable a nuestro pendiente `P0.2b`).

#### Otros repositorios encontrados en GitHub y estado de Codeberg

- **`grom-labs/natartos`** (`https://github.com/grom-labs/natartos`, AGPL-3.0, `82f1a7d`, 2026-11-15,
  19★) y **`grom-labs/toolya`** (`https://github.com/grom-labs/toolya`, AGPL-3.0, `62ad6ab`, 2026-11-17,
  46★): base original del ADB root (`07/64`) y del modelo de loader `LD_PRELOAD` + menú *More* del que
  deriva `tinkerglass`. `natartos` es solo por sesión (sin persistencia); añade `dm_noverity` temporal
  sobre `/vendor` (ioctl a device-mapper; nunca sobre `/system`).
- **`suhocki/dji-goggles3-pc-display`** (`https://github.com/suhocki/dji-goggles3-pc-display`, **MIT** en
  scripts/código propio, `e8afdfc`, 2026-11-21, 6★): emisor macOS 100 fps (8–12 ms) hacia Eyepiece;
  corrobora el requisito de `frame_num` de 4 bits y 1 slice del decodificador H.264 de G3.
- **`juliensnz/goggles3-analog`** (`https://github.com/juliensnz/goggles3-analog`, AGPL-3.0, `45129c3`,
  2026-11-30, 7★) y **`juliensnz/overlap-goggles`** (`https://github.com/juliensnz/overlap-goggles`,
  AGPL-3.0, `875d659`, 2026-12-07, 0★): el primero logra analógico a 60 fps (~47 ms loop test dithered)
  con dongle Wi-Fi RTL8822B (`kepyur`) + Mac → puente PC Display de `tinkerglass`; el segundo demuestra
  widgets transparentes en el plano gráfico intermedio (H.264 color+alfa doble ancho) y pruebas 3D
  estéreo (`2560×720`) en G3 fw1600.
- **`ArmasF31/dji-goggles-n3-pc-stream`** (`https://github.com/ArmasF31/dji-goggles-n3-pc-stream`,
  **MIT**, `987f7a1`, 2026-12-09, 5★): streaming 1080p60 PC→Goggles N3 (`zv300`, fw `01.00.09.00`) vía
  RNDIS + OMX `vc8000d → extra_blending` sobre OpenDJI MIT; lectura de batería por DUML `0x59 0x0d/0x1a`.
  Solo N3.
- **`nomfpv/g3-technical-reference`** (`https://github.com/nomfpv/g3-technical-reference`, **MIT**,
  `1727f9b`, 2026-12-07, 0★): notas técnicas y utilidades C MIT sobre formatos de píxel, PIP, framing y
  ABI de plugins G3; el propio README señala que la colección no fue probada en gafas físicas durante su
  preparación (🟡 tratar como hipótesis hasta contrastar).
- **`wdunn001/dji-goggles3-device-reference`** (`https://github.com/wdunn001/dji-goggles3-device-reference`,
  sin licencia, `3b913bb`, 2026-11-26, 6★): referencia de dispositivo G3, herramientas DUML en interfaz 4,
  extracción de `kallsyms` desde `/dev/mem` y reinicio a DUML vía `sysrq`.
- **`Rhys-liuliu/dji-goggles-o3-compat`** (`https://github.com/Rhys-liuliu/dji-goggles-o3-compat`,
  **MIT**, `919496a`, 2026-11-15, 0★): análisis comparativo de contenedores `IM*H`/ext4 entre G3 (`ZV90`)
  y N3 (`ZV30`, `UFIE`) más análisis estático de `libwlm.so` (477 funciones; compatibilidad por tabla
  numérica `device_type`).
- **`Zeyphers/Rosiv-analog-rx`** (`https://github.com/Zeyphers/Rosiv-analog-rx`, sin licencia, `d7208c5`,
  2026-12-06, 6★): investigación analógica detenida en el cifrado de Sparrow2; registra el comando
  `[LOCAL_CMD][capture][RX] 0x8018` en consola 1600 y mantiene un inventario actualizado del ecosistema.
- **`Twotoz/GxVRX`** (`https://github.com/Twotoz/GxVRX`, sin licencia, `d75dd43`, 2026-12-04, 10★): root
  ADB en Goggles 2 (V01.05); Goggles 3 figura explícitamente como *"Not started"* (❌ nada aún para G3).
- **`SlayMedia/OpenDJI`** (`https://github.com/SlayMedia/OpenDJI`, **MIT**, `main` en `c140dbf`,
  2026-12-07, 1★): fork de OpenDJI acreditado por `mojavemesa-lgtm/fuck-the third-party framework` por la demodulación FM en
  el chip de radio (su rama `main` coincide con `c140dbf`; el trabajo añadido está fuera de `main`).
- **`MacieGx/OpenDJI-analog-chooser`** (`https://github.com/MacieGx/OpenDJI-analog-chooser`): ❌ **No
  disponible (HTTP 404)** el 2026-12-10; referenciado por otros proyectos por trabajo de recon en G3
  fw1600.
- **Codeberg (`https://codeberg.org`):** 🟡 el buscador público (`/api/v1/repos/search`) devolvió
  **HTTP 429** (*high influx of requests*) durante esta pasada. Las consultas directas a API de
  repositorios/usuarios sí funcionaron (HTTP 200): se confirmó que `yi5/OpenG3` redirige a `yi5/AnalG3N`
  (único repo público de `yi5`) y que `joyktizzar3/analoG3` continúa en 404. Las búsquedas web en el
  dominio `codeberg.org` no arrojaron otros repositorios públicos relevantes sobre G3/N3.

### Paso 9 — Tabla de hallazgos (fuentes nuevas de la segunda pasada)

Leyenda: ✅ confirmado (con ruta o commit concreto) · 🟡 parcial/hipótesis · ❌ nada aplicable.

| Problema abierto | `hambats/g3ar` `fafe9e5` (MIT) | `tinkerglass` `78f7773` (AGPL-3.0) | `LeZed97/OpenG3` `d2660cd` (AGPL-3.0) | `OpenGoggles` `42fcb01` (MIT) | `fuck-the third-party framework` `8bcb9b7` (GPL) / `shramko-analog` `57032ff` (AGPL) | `ggurov` `26b6ea1` / `Cloud-121` `d9ab9a1` (sin lic.) |
| --- | --- | --- | --- | --- | --- | --- |
| **1. Overlay / vídeo propio en G3** (plano VOP `rc=-22`) | ✅ **Abre plano VOP 6 (`GRAP1`, Z=1, 100 fps, DVR)** en G3 1600 parando `dji_arhome` antes (`g3ar/src/g3ar.sh`, `g3ar_probe.c`, `g3hal.h`, `libduml_hal.so`+`libduml_fb.so`, `display_close(dev,&inst)`) | ✅ Detour atómico 4 B en `push_frame` + lease `flock` alfa GUI (`device/core/display/display.c`) + popup IPC `Views::Image` por rectángulos sucios en `EwProcessSignals` | ✅ Overlay nativo `Views::Image`+`Graphics::Canvas` en `CoreRoot` detrás de `MxLayer::Layer` (`goggles/mods/theme/overlay.c`) + PC Mirroring 100 Hz (`goggles/mods/sim/receiver.c`) | 🟡 Usa `mod_display_hook.so`/`mod_sdr_view.so` precompilados de OpenDJI (sin C en el repo) | ✅ `shramko-analog` escribe filas directo al front-buffer de **plano 4 (`VIDEO0`)** (`p50 0.035 ms`, `docs/latency/DISPLAY-ROUTE.md`); `fuck-the third-party framework` aún solo the third-party framework PC | 🟡 `Cloud-121` muestra canvas NTSC en `dji_glasses` 1600 vía `sdr-view` (`README.md`) |
| **2. Panel/menú propio en la UI EW** | ✅ Menú propio en plano 6 + `g3ar/src/g3ar_keys.c` (evdev con `EVIOCGRAB` solo al abrir; confirma 5D L/R invertido `left=106`/`right=105`) | ✅ Inyección en *More* vía `MxBindableAbstractMenu_Reload` sobre `__vmt_DuThemedControlsMoreMenu` + `Postreload` por nombre (`device/core/menu/RE_MENU.md`); aviso **no exportar `EwSignal`**; apps ricas en proceso separado (`core.settings`) | ✅ Página nativa *Settings › Mods* vía `UavMenuTree::DefineMenu` (slot 11) + `DuMenuItemsItemCollection_MenuItemDataByEnum` + VMTs clonados (`goggles/mods/control/mod.c`) | 🟡 Menú en pestañas (hold BACK), pero `mod_opengoggles.so` viene precompilado sin fuente C | ❌ `shramko-analog` pospone menú; `fuck-the third-party framework` sin menú en gafas | 🟡 `Cloud-121` reporta `analog-select` (Switch Aircraft) compilado sin probar en HW (`README.md`) |
| **3. Pipeline analógico (Sparrow2 SDR)** | ❌ Sin analógico (usa feed digital + telemetría DUSS `03/43`, `03/44`, `04/05`) | ❌ Sin analógico interno (el puente `pcdisplay` sirve a `juliensnz/goggles3-analog` con dongle externo) | ❌ Explícitamente fuera de alcance radio (`docs/ANALOG.md`: solo capturadora USB en PC) | ✅ Bring-up on-device 1600 (`analog_bundle/bringup_on.sh`); 🟡 `s2_ap_hook.bin` sin fuente C | ✅ `fuck-the third-party framework`: L1C2 mute-lock 5/5 (0 % ventanas vacías), settle-gap (0 stalls en 47 min), `m7pick-cs`+`fix35` **34.6 campos/s NTSC color**; `shramko-analog`: 1 ms continuo (90.6 % cobertura, ITCM 31.4 ciclos/muestra, PAL real en 1400) | ✅ `Cloud-121`: neutraliza idle-search en 1600 (`deferred_300d0` + hold byte) y mapea perfil `wm1695` vs `za530_pro` (`README.md`); `ggurov`: `MODEM_LOAD_CHAIN.md` |
| **4. Loader y persistencia de mods** | 🟡 Solo sesión (`g3ar.sh`: `runcon u:r:init:s0 setprop ctl.stop`, relanza `dji_glasses` en `dji_services` con `oom_score_adj -1000`) | ✅ **Persistencia sin parchear binarios stock:** `/cache/upgrade_test` → `setprop ctl.loadrc /vendor/tinkerglass/boot.rc` (`device/runtime/tgd/boot.c`), watchdog 35 s / 2 fallos, estado en `/data/tinkerglass` (`system_data_file`) | ✅ Persistencia en Enforcing vía constructor `DT_INIT` inyectado en `gps.default.so` (`goggles/gpshook/openg3_gps_ctor.S`), flujo extract→SHA-256→patch→push (`docs/PROVISIONING.md`), `openg3_loader.c` | ✅ **Persistencia MIT sin parchear binarios stock:** `/cache/upgrade_test/persist.sh` + `devmem` SELinux + re-arm 8 s + fallback stock 10 s (`app/persist.sh`) | ❌ Solo sesión volátil (`swap_daemon.sh`, `tools/`) | 🟡 `ggurov` tiene `dji_donor_hygiene.rc` (solo unidades de ingeniería sin verity) |
| **5. Datos de firmware G3 (offsets, Build IDs, símbolos)** | ✅ Layout `g3hal.h` (64 b, `G3_PIXFMT_BGRA=20015`, FB `0x330` B, ION `+0x20`), tabla de planos VOP 0 (4/5/6/7), bus DUSS `03/43`, `03/44`, `04/05`, `test_buzzer` | ✅ `contract/firmware.json`: `selinux_state` `0x17b6648`/`0x17e6888` (`+1`, firma `0x01000100`), build `10.00.67.17`, batería en log `DUSS7F`, relabel `/data/vendor` en 1600, FunctionFS MS OS bit 4 | ✅ Offsets EW 1600 (`GraphicsCanvas` `+0x28/+0x30/+0x34/+0x38`), `otg_switch` DUML `0x06/0x3a` (setting 45), `60_0000HZ_2`, `toybox nc` 215 Mbit/s, H.265 renumeración | ✅ Confirma `devmem 0x17B6648 32` == `0x01000100` en G3 1600 build `38460` (`app/persist.sh`) | ✅ `shramko-goggles-link`: H.264 4-bit `frame_num` y 1 slice; `shramko-analog`: DTCM M7 = 640 KiB (`0x200c0000` inválido); `fuck-the third-party framework`: 5 palabras L1C2 1600 | ✅ `ggurov`: `kallsyms_from_dump.py` (`/dev/mem`), descifrado `LOGH` vía `liblog_util.so` (`logutil_decrypt`), aviso `dd conv=notrunc` falla en silencio; `Cloud-121`: `wm1695` `omc_init` `0x890` |

### Paso 10 — Recomendaciones priorizadas actualizadas (tras segunda pasada)

> **Criterio de licencias:**
> - **Reutilizable con atribución (MIT):** `LAP87/OpenDJI`, `hambats/g3ar`, `morrob955/OpenGoggles`
>   (solo scripts de texto; **no** sus binarios precompilados), `fpv-wtf/wtfos` y `wtfos-modloader`,
>   `suhocki/dji-goggles3-pc-display` (scripts), `ArmasF31/dji-goggles-n3-pc-stream`,
>   `Rhys-liuliu/dji-goggles-o3-compat`, `nomfpv/g3-technical-reference` (previa verificación).
> - **Solo referencia / reimplementación desde cero (*clean-room*):** `tinkerglass-org/tinkerglass`
>   (AGPL-3.0), `LeZed97/OpenG3` (AGPL-3.0), `AndriiShramko/*` (AGPL-3.0), `grom-labs/*` (AGPL-3.0),
>   `juliensnz/*` (AGPL-3.0), `E420Z/*` (AGPL-3.0), `yi5/AnalG3N` (GPL-3.0 desde `2365b05`),
>   `mojavemesa-lgtm/fuck-the third-party framework` (GPL-3.0), `fpv-wtf/msp-osd` (GPL-3.0).
> - **Solo referencia de hechos técnicos (sin licencia declarada):** `ggurov/dji-goggles3-display-unit`,
>   `Cloud-121/DJI-Googles-3-RE-ANALOG`, `wdunn001/dji-goggles3-device-reference`,
>   `Zeyphers/Rosiv-analog-rx`, `Twotoz/GxVRX`.

1. **Overlay / vídeo propio en G3 — probar plano VOP 6 liberando `dji_arhome` antes de descartar nuestro
   compositor (prioridad CRÍTICA · reutilizar con atribución MIT / adaptar).**
   - ✅ **Confirmado en `hambats/g3ar` (`fafe9e5`, MIT):** el plano VOP 6 (`GRAP1`, Z=1, 1920×1080 BGRA
     con alfa por píxel, ~100 fps, visible en DVR) funciona en G3 fw1600 sin tocar `dji_glasses` si se
     detiene `dji_arhome` previamente (`runcon u:r:init:s0 /system/bin/setprop ctl.stop dji_arhome`) y
     se adquiere mediante `libduml_hal.so` (`duss_hal_display_aquire_plane(inst, 6, &plane)`) +
     `libduml_fb.so` (`fb_mem_alloc_with_info`, `G3_PIXFMT_BGRA=20015`, struct `0x330` B), cerrando con
     `duss_hal_display_close(dev, &inst)`.
   - 🟡 **Hipótesis para nuestro `analog-compositor` (`rc=-22`):** el rechazo en la etapa B puede deberse
     a que `dji_arhome` seguía poseyendo el plano 6 o a una diferencia entre nuestro ioctl directo y el
     envoltorio `libduml_hal.so`/`libduml_fb.so`. Como `g3ar` es **MIT**, podemos contrastar y reutilizar
     con atribución sus declaraciones de `g3hal.h` y su secuencia de apertura en nuestra próxima prueba de
     hardware.
   - **Alternativas de referencia (AGPL, reimplementar desde cero si se requieren):** plano 4 (`VIDEO0`,
     front-buffer fila a fila) de `shramko-analog-fpv-link` para mínima latencia analógica; o
     `Views::Image` en `CoreRoot` detrás de `MxLayer::Layer` (`LeZed97/OpenG3`) / popup BGRA por IPC
     (`tinkerglass`) para widgets de UI que respeten los menús stock.

2. **Panel/menú propio en la UI EW — abandonar `DuDrawerContainer` y elegir entre menú nativo EW
   (reimplementar desde cero) o app/plano aislado con evdev (reutilizar patrón MIT) (prioridad ALTA).**
   - ✅ **Confirmado:** ningún proyecto funcional de G3 (`tinkerglass`, `OpenG3`, `AnalG3N`, `g3ar`)
     depende de `DuDrawerContainer`.
   - **Opción A — Menú nativo en EW (reimplementar desde cero; referencia AGPL):**
     - Entrada en *More* vía `MxBindableAbstractMenu_Reload` sobre `__vmt_DuThemedControlsMoreMenu` y
       `MxBindableAbstractMenu_Postreload` resuelto por nombre (`tinkerglass/device/core/menu/RE_MENU.md`).
       **Regla dura:** nunca exportar `EwSignal` (causa SIGSEGV a los 30–40 s).
     - O página *Settings › Mods* vía `UavMenuTree::DefineMenu` + `DuMenuItemsItemCollection_MenuItemDataByEnum`
       (`LeZed97/OpenG3/goggles/mods/control/mod.c`).
   - **Opción B — Panel aislado fuera de `dji_glasses` (reutilizar con atribución MIT + reimplementar):**
     ejecutar la UI rica en su propio proceso dibujando en plano 6 (o en un popup BGRA compartido) y leer
     `/dev/input/event*` con `EVIOCGRAB` solo mientras el panel esté abierto (`hambats/g3ar/g3ar/src/g3ar_keys.c`,
     MIT, que además confirma la inversión L/R del 5D en G3: `left=106`, `right=105`). Esto elimina el
     riesgo de tumbar `dji_glasses`.

3. **Loader y persistencia en arranque — adoptar el mecanismo no destructivo `/cache/upgrade_test`
   (prioridad ALTA · reimplementar desde cero / reutilizar patrón MIT).**
   - ✅ **Confirmado por dos proyectos independientes en G3 fw1600:** tanto `tinkerglass` (AGPL,
     `boot.c`) como `morrob955/OpenGoggles` (**MIT**, `app/persist.sh`) persisten en arranque mediante
     `/cache/upgrade_test/` (`upgrade_info` + `UP_INFO_BLK_UP_TEST_SAVED_CMD`) sin tocar `/system`,
     `/vendor/default.prop` ni `gps.default.so`.
   - **Acción recomendada:** reimplementar desde cero la variante `upgrade_test` → `setprop ctl.loadrc
     /vendor/<propio>/boot.rc` (referencia del mecanismo stock en `tinkerglass`) o adaptar con atribución
     MIT el patrón shell de `OpenGoggles/app/persist.sh` (sin sus binarios), combinándolo con:
     - `unsetenv("LD_PRELOAD")` al final de la cadena (`fpv-wtf/wtfos-modloader/modloader_final/jni/modloader_final.c`,
       **MIT**, reutilizable con atribución);
     - estado en `/data/<propio>` con etiqueta `system_data_file` (evitando `/data/local/tmp` y
       `/data/vendor/*`, referencia `tinkerglass/docs/architecture.md`);
     - bypass de seguridad al arrancar (botón físico como en `wtfos` MIT o contador de 2 fallos antes de
       35 s).
   - Mantener `DT_INIT` (`OpenG3`, AGPL) y `DT_NEEDED` (`AnalG3N`, GPL) en `gps.default.so` únicamente
     como referencias de respaldo, ya que parchean un binario stock.

4. **Pipeline analógico (Sparrow2 SDR) — reimplementar desde cero sobre nuestra base MIT de OpenDJI
   usando las mejoras de 1600 solo como referencia (prioridad MEDIA-ALTA).**
   - Las mejoras clave descubiertas (`fuck-the third-party framework` GPL, `AnalG3N` GPL, `shramko-analog-fpv-link` AGPL,
     `Cloud-121` sin licencia) **no son MIT**; y `OpenGoggles` (MIT) no incluye las fuentes C de su hook
     M7. Por tanto, **no copiar código**: usarlas solo como referencia técnica para reimplementar
     *clean-room* sobre nuestro árbol MIT de OpenDJI:
     1. neutralización del ciclo idle-search de ~507 ms (verificación 5/5 de palabras stock en RAM antes
        de escribir y restauración limpia);
     2. *settle-gap* (~2 ms al re-armar captura) para eliminar cuelgues tras varios minutos;
     3. detección y reintento del fenómeno de *"slow start"* + métricas honestas (*listening share* y
        *locked fields/s*);
     4. compatibilidad explícita entre perfiles `za530_pro` y `wm1695` en fw1600 (`Cloud-121`).

5. **Datos de firmware G3 y utilidades transversales (prioridad MEDIA · solo referencia salvo MIT):**
   - **Solo referencia (sin licencia):** aplicar el método de `ggurov/dji-goggles3-display-unit`
     (`log_export/LOG_ENCRYPTION.md` + `logutil_decrypt/`) para nuestro pendiente `P0.2b` (descifrado
     `LOGH` vía `liblog_util.so`), `kallsyms_from_dump.py` para símbolos de kernel vía `/dev/mem`, y
     añadir a nuestras notas operativas que `dd conv=notrunc` falla en silencio en G3.
   - **Solo referencia (AGPL):** `selinux_state` `0x17b6648`/`0x17e6888` (`tinkerglass`),
     `runcon u:r:init:s0 setprop` (`g3ar` MIT), H.264 4-bit `frame_num` / 1 slice (`shramko-goggles-link`
     AGPL y `suhocki` MIT), modo USB-C PC OTG vía DUML `0x06/0x3a` y túnel `adb forward` + `toybox nc` a
     215 Mbit/s (`LeZed97/OpenG3`).
   - **Reutilizar con atribución (MIT, previa verificación):** scripts Python `IM*H`/ext4 de
     `Rhys-liuliu/dji-goggles-o3-compat`; utilidades C de `nomfpv/g3-technical-reference` solo después de
     validar cada afirmación contra nuestro dump G3 fw1600.

## Fuentes no revisadas / pendientes

- **Buscador público de Codeberg (`/api/v1/repos/search`):** 🟡 devolvió HTTP 429 (*high influx of
  requests*) el 2026-12-10; las consultas directas a repos/usuarios y las búsquedas web sobre
  `codeberg.org` no mostraron otros repos G3/N3 aparte de `yi5/AnalG3N`, pero queda pendiente repetir
  una búsqueda API directa en Codeberg cuando baje la carga.
- **`analoG3` (`codeberg.org/joyktizzar3/analoG3`) y `MacieGx/OpenDJI-analog-chooser`
  (`github.com/MacieGx/OpenDJI-analog-chooser`):** ❌ no disponibles (HTTP 404). De `analoG3` solo queda
  nuestro clon local sin código fuente propio.
- **Ramas secundarias de `SlayMedia/OpenDJI`:** 🟡 en `main` (`c140dbf`) no aparecen los commits de
  demodulación FM en chip acreditados por `mojavemesa-lgtm/fuck-the third-party framework`; pendiente listar ramas/PRs si se
  aborda esa línea en el futuro.
- **Fuentes C ausentes de `morrob955/OpenGoggles/analog_bundle/`:** 🟡 el repo MIT incluye solo binarios
  precompilados para `mod_opengoggles.so` y `s2_ap_hook.bin` (no descargados ni analizados por política
  de no descargar binarios externos).
- **Verificación en hardware propio:** 🟡 las hipótesis derivadas de esta pasada (en especial detener
  `dji_arhome` antes de abrir el plano VOP 6 en nuestro `analog-compositor`, el disparador
  `/cache/upgrade_test` + `ctl.loadrc`, y la confirmación de `McTutorial +0x38`) siguen pendientes de
  prueba en nuestra 2.ª G3 fw1600.

## Commits

| Hash | Asunto |
| --- | --- |
| `6eda228` | docs(revision): abrir bitacora de revision de repos externos |
| `b3f2bc8` | docs(revision): estado por fuente, verificacion en 1600, tabla y recomendaciones |
| `45c2c43` | docs(revision): segunda pasada — fpv-wtf/wtfos y LeZed97/OpenG3 |
| `93d36ad` | docs(revision): segunda pasada — busqueda abierta GitHub y Codeberg |
| `b2fb6d5` | docs(revision): segunda pasada — tabla de hallazgos, recomendaciones y pendientes |
