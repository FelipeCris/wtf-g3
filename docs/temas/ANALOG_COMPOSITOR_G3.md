# Compositor del canvas analógico para G3 (fw 01.00.1600)

Rama `feature/analog-compositor-g3`. Objetivo: que `sdr-canvas.bin` se vea en el
display de la DJI Goggles 3 (`e3t_zv902`, build `38460`) mientras existe
`/data/local/tmp/wtfg3/analog-on`, y que la UI stock vuelva cuando se retira.
Solo G3; no se modifica código compartido con N3.

Evidencia de firmware (solo lectura): `captures/full-dump-20261204-160932/`
(en adelante `dump/`). Herramientas: `llvm-readelf`, `llvm-nm` y
`llvm-objdump` del NDK r25c.

## Paso 1 — Qué del material N3 aplica a G3

### Formato del canvas (productor: `framework/sdr/s2_sdr_daemon.c`)

- ✅ Cabecera de 16 `u32` (64 B): `magic`=`0x5244534f` ("OSDR"), `w`=640,
  `h`=360, `seq`, `mode` (0 digital, 1 analógico, 2 escaneo), `freq_mhz`,
  `signal_db`, `ant_sel`, `hsync_score`, `reserved[7]`. Píxeles ARGB8888
  `0xAARRGGBB`, 640×360. Tamaño total 921 664 B
  (`s2_sdr_daemon.c`, `struct sdr_canvas_hdr` y `g_canvas`).
- ✅ Escritura atómica: `sdr-canvas.bin.tmp` y `rename` (`write_file_atomic`).
  Un lector que abre el archivo ve siempre un frame completo.
- ✅ El canvas solo se actualiza en modo analógico (`cur_mode == 1`) o tras
  `set-mode digital`/`search`. Con `analog-on` presente y sin `set-mode analog`
  el archivo puede quedar viejo o no existir. El compositor necesita un
  criterio de frescura.
- ✅ La barra HUD usa alfa `0xd0`; el resto del canvas es opaco.

### Ruta de display de la UI en G3

- ✅ `dji_glasses` no enlaza ningún `libOmx*`; enlaza `libduml_hal.so` y
  `libew_gls.so` (`llvm-readelf -d dump/system/bin/dji_glasses`).
- ✅ La GUI EW publica por `EwBspDisplayCommitBuffer`
  (`libewplatform_unity.so`), que importa `compositor_*`
  (`liblw_compositor_wrapper.so` → `liblw_compositor.so`). Este último importa
  `EwAddons::DisplayEngine::displayFrame` y `EwAddons::C2dEngine::doComposing*`
  (`libdisp_eng.so`, `libc2d_eng.so`). Composición por c2d antes del plano.
- ✅ Importan `duss_hal_display_push_frame` en `dump/system/lib64`:
  `libdisp_eng.so`, `libOmxDispSink.so`, `libOmxLiveDispSink.so`,
  `libOmxLcdcWBSource.so` y `libOmxPanoVideoSink.so` (`llvm-nm -D -u`).
- ✅ `dump/system/etc/gui/zv90x_gui_disp.json`: GUI 1920×1080,
  `DUSS_PIXFMT_ARGB8_I32`, `DUSS_DISP_PLANE_GRAP0`, `blending_order` 2,
  alfa por píxel. `zv90x_ar_disp.json`: capa AR en `GRAP1`, orden 1.
- ✅ Los sinks OMX los referencian `media-launch-1.0` y
  `libMediaServerCommon.so` (búsqueda de cadenas). `VIDEO0` lo usa otro
  proceso, no `dji_glasses`.

### Diferencias N3 vs G3

| Pieza N3 | Mecanismo | G3 fw1600 | Veredicto |
| --- | --- | --- | --- |
| `display-hook` | Exporta `duss_hal_display_push_frame` y depende de `LD_PRELOAD` para interponerse | El loader G3 entra por `self_lib` con `dlopen` (`framework/mods/loader/loader.c`, cabecera). Un `.so` cargado con `dlopen` no interpone símbolos ya resueltos. En G3 el llamador es `libdisp_eng.so`, detrás del compositor c2d | ❌ No aplica |
| `sdr-view` | Busca mapeos dmabuf de 1920×1080×4 y copia el canvas ×2 por CPU. Depende del `repush` de `display-hook` | La GUI G3 se compone con c2d en `liblw_compositor.so`. Escribir en buffers EW compite con el redibujado y no hay `repush` | ❌ No aplica (decisión de diseño, sin prueba en HW) |
| `sdr-view`, semántica | Se pausa mientras existe `analog-on` | En el contrato vigente `analog-on` significa "WTF-G3 Analog seleccionado" y debe mostrar el canvas | ❌ Semántica opuesta |
| `sdr-view`, entrada | `/dev/input/event0` y `event3`, teclas 1 y 158 | `zv902_gui_input.json` declara dispositivos por nombre: `gpio_keys`, `omc_keys`, `wheel_keys`, `ext_touch`, `ext_key`. `LinuxKey` 158, 28, 103, 108, 105, 106 | 🟡 Las rutas `eventN` no están verificadas en G3; se usa el nombre |
| Resolución | 1920×1080 ARGB | 1920×1080 ARGB (`zv90x_gui_disp.json`) | ✅ Igual |
| `dji_vop_display.{c,h}` | Backend ioctl directo a `/dev/dji_display` y `/dev/ion` | Escrito desde la RE de G3 1600 (`REA-QWEN/work/duss_display_plane_re.md`) | ✅ Aplica; ver verificación propia abajo |

### Verificación propia del ABI ioctl en `libduml_hal.so` 1600

`dump/system/lib64/libduml_hal.so`, SHA-256 `a0eae435…3dfa1f`, GNU Build ID
`444eb131dc95f2d66da2092fb5b49c3b`.

- ✅ Los 13 números de petición que usa el backend aparecen como
  `mov w1,#lo` + `movk w1,#0xc420,lsl #16` en sus envoltorios
  `ioctl_disp_*`:

  | Petición | VA del `mov` | Envoltorio |
  | --- | --- | --- |
  | `0xc4204400` INIT | `0x77b7c` | `ioctl_disp_init` |
  | `0xc4204401` CLOSE | `0x77ccc` | `ioctl_disp_close` |
  | `0xc4204403` GET_FEATURE | `0x77e10` | `ioctl_disp_get_feature` |
  | `0xc4204410` VOP_INIT | `0x784e8` | `ioctl_disp_vop_open` |
  | `0xc4204411` VOP_CLOSE | `0x78880` | `ioctl_disp_vop_close` |
  | `0xc4204415` GET_VSYNC | `0x79858` | `ioctl_disp_vop_get_vsync` |
  | `0xc4204462` PUSH_FRAME | `0x79f58` | `ioctl_disp_vop_push_frame` |
  | `0xc4204463` POP_FRAME | `0x7a070` | `ioctl_disp_vop_pop_frame` |
  | `0xc4204460` ACQUIRE | `0x7a420` | `ioctl_disp_vop_aquire_plane` |
  | `0xc4204461` RELEASE | `0x7a68c` | `ioctl_disp_vop_release_plane` |
  | `0xc4204472` SET_CROP | `0x7adf0` | `ioctl_disp_plane_crop_set` |
  | `0xc4204473` SET_BLENDING | `0x7af10` | `ioctl_disp_plane_blending_set` |
  | `0xc4204476` SET_SCALE | `0x7b0c8` | `ioctl_disp_vop_plane_scale_set` |

- ✅ `ioctl_disp_plane_blending_set` (`0x7ae80`): con base del buffer en
  `sp+136`, escribe `vop` en `+0x00`, `plane` en `+0x10`, `enable` en `+0x18`,
  `glb_alpha_en` en `+0x1c`, `glb_alpha` en `+0x20`, `alg` en `+0x24`,
  `order` en `+0x28` y `voffset` en `+0x34`. Coincide con
  `dji_disp_set_blending_t`.
- ✅ `ioctl_disp_vop_push_frame` (`0x79ac8`): base en `sp+168`. `frame_id` va
  a `+0x18`, ancho y alto a `+0x38`, timestamp a `+0x40`, número de planos a
  `+0x48`, formato KAPI a `+0x8c`, cookie (puntero del frame) a `+0x90` y
  handle compartido a `+0x98`. Coincide con `dji_disp_push_frame_t`.
- ✅ ION: `ion_custom_get_phys_addr` (`0x33858`) usa la orden
  `0xc018490a` dentro de `ION_IOC_CUSTOM` `0xc0104906`.
  `ion_custom_export_share_handle` (`0x33918`) usa `0xc0104906 + 6` =
  `0xc010490c`. Coincide con las constantes del backend.
- 🟡 Sin verificar en HW: comportamiento del kernel con un segundo cliente
  en el mismo proceso (`DISP_INIT`/`DISP_CLOSE` y `VOP_INIT`/`VOP_CLOSE` por
  fd), disponibilidad de `VIDEO0` sin enlace digital y si los planos `OSD`
  tienen escalador.

### GNU Build IDs 1600 de referencia

| Biblioteca | Build ID | Uso |
| --- | --- | --- |
| `libduml_hal.so` | `444eb131dc95f2d66da2092fb5b49c3b` | ABI ioctl verificado; gate del mod |
| `libdisp_eng.so` | `3bcbbf26b01a84d0202b0c8871b002f7` | Solo referencia |
| `liblw_compositor.so` | `d2e5c10dbe0969f5d1f73274078e0172` | Solo referencia |
| `libew_gls.so` | `54323da7526004b9e5c3d75d172539e5` | Gate de `analog-source` |
| `libewrte_gfx_soft.11.00.so` | `f1662405458f0826d78484cade290068` | Gate de `analog-source` |

El rootfs 1400 local (`REA-QWEN/work/ota_rootfs/01.00.1400/system_libs`) no
contiene `libduml_hal.so`. El mod admite solo 1600.

## Paso 2 — Diseño elegido: mod nuevo `analog-compositor` con plano VOP propio

Se crea `framework/mods/mods/analog-compositor/` (`mod_analog_compositor.so`)
en lugar de adaptar `display-hook` o `sdr-view`. Razones:

- Las dos piezas N3 dependen de mecanismos que G3 no ofrece en `dji_glasses`
  (interposición por `LD_PRELOAD` y `repush` sobre buffers de la GUI). Una
  ruta G3 dentro de esos mods compartiría poco código y obligaría a tocar
  archivos usados por N3.
- El backend `framework/sdr/dji_vop_display.{c,h}` ya habla el ABI del kernel
  verificado para G3 1600. El mod lo compila **sin cambios**. No se modifica
  ningún archivo compartido, así que la ruta N3 queda idéntica.
- Un plano propio no toca los buffers ni el compositor c2d de la GUI. Mostrar
  u ocultar el canvas es habilitar o deshabilitar el *blending* de ese plano.
  Al liberarlo, la VOP vuelve a componer solo los planos stock.

Funcionamiento:

- El mod corre dentro de `dji_glasses`, cargado por el loader `self_lib`.
  Abre sus propios fd a `/dev/dji_display` y `/dev/ion`. Nunca adquiere
  `GRAPH0`/`GRAPH1` ni llama a `timing`/`port_enable`.
- **Gate (falla cerrado):** flag `analog-compositor-on`; proceso
  `dji_glasses`; `ro.product.device=e3t_zv902` y
  `ro.build.version.incremental=38460`; `libduml_hal.so` mapeada una sola vez
  con Build ID `444eb131…9c3b`; y, en su texto mapeado, los 13 pares
  `mov`/`movk` de la tabla del paso 1. Si algo falla, registra la causa y
  devuelve `-1` sin crear hilos.
- **Hilo de trabajo:** cada 100 ms en reposo y cada `frame_ms` (33 ms) con
  `analog-on` presente. Decide la vista con `ac_decide`:
  - `off`: sin `analog-on`, o sin flag. Libera el plano (`release=close`,
    predeterminado) o solo lo oculta (`release=hide`).
  - `canvas`: canvas válido y con antigüedad ≤ `stale_ms` (3 s). Lo empuja
    solo cuando cambia `seq`.
  - `placeholder`: `analog-on` presente sin canvas fresco. Fondo oscuro, marco
    y barra cian (paleta del daemon).
  - `peek`: una pulsación en `gpio_keys`, `omc_keys`, `wheel_keys`, `ext_key`
    o `ext_touch` oculta el plano `peek_ms` (8 s) para usar la UI stock.
    Lectura no exclusiva: la GUI recibe la misma tecla. **Opt-in** (`peek=on`,
    por defecto apagado). Ver "Paso 4": leer `/dev/input` dentro de
    `dji_glasses` desestabiliza el host; por eso `peek` no se activa solo y la
    entrada solo se abre con `analog-on` presente.
- **Plano:** pide `VIDEO0` y cae a `OSD0..3` (`dji_vop_open`). Formato
  ARGB8888 opaco (alfa global 255). Con escalador, 640×360 → 1920×1080 (o
  1440×1080 en `x=240` con `aspect=4:3`). Sin escalador, reabre el mismo
  plano a 1920×1080 y escala ×3 por CPU (exacto: 640·3=1920, 360·3=1080).
- **Orden Z predeterminado 3**, por encima de `GRAPH0` (2) y `GRAPH1` (1).
  Debajo de la GUI (`order=0`, como el vídeo stock) el canvas quedaría oculto
  si la GUI o la capa AR pintan opaco sin enlace digital, y eso no está
  verificado. El *peek* y el retorno a stock compensan que el plano tape la
  UI. Se puede cambiar con `order=` sin recompilar.
- **`analog-on` de un arranque anterior:** el archivo vive en `/data`. Se
  ignora el `analog-on` existente al iniciar el hilo hasta que cambie su
  inodo o su `mtime`. El daemon lo abre con `O_TRUNC`, lo que actualiza
  `mtime`. Así un reinicio sin daemon no tapa la UI.
- **Configuración opcional** `/data/local/tmp/wtfg3/analog-compositor.conf`.
  Se lee cada vez que aparece `analog-on`. Claves: `order=0..8`,
  `plane=auto|video0|osd0..osd3`, `aspect=16:9|4:3`, `peek=on|off` (por
  defecto `off`), `peek_ms=0..60000`, `release=close|hide`,
  `stale_ms=100..600000`, `frame_ms=10..1000`. Una línea inválida conserva el
  valor previo y se cuenta en `rejected=`.

## Paso 3 — Implementación

| Archivo | Contenido |
| --- | --- |
| `framework/mods/mods/analog-compositor/analog_compositor_core.h` | Lógica pura: formato y validación del canvas, configuración, decisión de vista, marca de arranque, nombres de entrada, escalado ×3, placeholder, parser de Build ID y codificación `mov`/`movk` |
| `framework/mods/mods/analog-compositor/analog_compositor_gate.h` | Build ID de `libduml_hal.so` 1600 y tabla de 13 sondas (VA, petición) |
| `framework/mods/mods/analog-compositor/analog_compositor_engine.h` | Ciclo de vida del plano sobre `dji_vop_display` (abrir, ocultar, empujar, liberar, reintento cada 2 s) |
| `framework/mods/mods/analog-compositor/analog_compositor.c` | Pegamento del dispositivo: gate, hilo, lectura del canvas por inodo y `mtime`, entrada evdev perezosa y opt-in (Paso 4), log |
| `framework/mods/mods/analog-compositor/test_analog_compositor.c` | Pruebas host con kernel simulado |
| `framework/mods/mods/analog-compositor/build.sh`, `test_host.sh`, `mod.json` | Build NDK, pruebas, manifiesto (`"default": false`) |
| `framework/mods/mods/analog-compositor/make_test_canvas.py` | Genera un `sdr-canvas.bin` sintético (barras de color) para probar sin RF |

## Verificación

- ✅ `sh framework/mods/mods/analog-compositor/test_host.sh` en WSL
  (gcc 15.2, ASan y UBSan): **269 comprobaciones, 0 fallos**. También pasa
  con MinGW gcc 16.2 (`SANITIZERS=`). Cubre:
  - validación del canvas (921 664 B) y del parser de configuración;
  - matriz de decisión y regla de `analog-on` previo al arranque;
  - escalado ×3 con *stride* con relleno;
  - Build ID (coincide, difiere, truncado, duplicado), codificación de las
    sondas contra los bytes de `llvm-objdump` y una sonda por cada petición
    del backend;
  - motor contra el kernel simulado:
    - ruta con escalador: oculto antes del primer frame, orden 3, alfa 255;
    - push solo con `seq` nuevo; *peek* sin liberar;
    - liberación completa: `RELEASE`, `VOP_CLOSE` y `DISP_CLOSE`, sin fd,
      ION ni `mmap` pendientes;
    - ruta sin escalador: `VIDEO0` ocupado → `OSD0` 1920×1080 con píxeles
      ×3 en el buffer ION;
    - fallo de apertura con reintento a los 2 s;
    - `release=hide`, y plano/orden/aspecto desde la configuración;
    - nunca emite `timing`/`port_enable` ni toca `GRAPH0`/`GRAPH1`.
- ✅ Ruta N3 intacta: `git diff main` no muestra cambios en `framework/sdr`,
  `display-hook`, `sdr-view`, `api.h` ni `loader`. Siguen pasando
  `test_dji_vop_display` (140/0), `display-hook` (OK) y `sdr-view` (PASS).
- ✅ Build: `NDK_CC=…/aarch64-linux-android28-clang.cmd sh build.sh` (NDK
  r25c, API 28, `-Wall -Wextra -Werror`) sin avisos. `llvm-readelf`: ELF64
  AArch64 `DYN`, `NEEDED` `libdl.so` y `libc.so`, `FLAGS_1` `NOW NODELETE`.
  Único símbolo exportado: `wtfg3_mod_entry` (`FUNC GLOBAL DEFAULT`). El
  backend VOP queda oculto. Artefacto local ignorado
  `framework/mods/build/mod_analog_compositor.so`, 38 040 B, SHA-256
  `9ad1890020edf18cd67326a0a9a04036bbeca268ac01a4cae017253ba0557797`.
- ✅ `make_test_canvas.py` genera 921 664 B con `magic` `0x5244534f`,
  640×360 y el `seq` pedido.

## Paso 4 — Corrección del crash en reposo (etapa A en HW, 2026-12-09)

### Síntoma (evidencia de HW, G3 fw1600 build 38460)

- 🟡→❌ Con el gate superado y **sin `analog-on`**, `dji_glasses` entra en
  **bucle de crash**. `analog-compositor.log` (dos arranques) llega hasta
  `ready` y `input: watching /dev/input/event0..3 (gpio_keys/ext_touch/ext_key/omc_keys)`
  y **no registra nada más** (ni `analog-on: present`, ni `view:`, ni
  `plane:`): la ruta de plano/canvas nunca se ejecutó. `loader.log`:
  `mod loaded: analog-compositor` → `crash-guard: unclean previous boot,
  crashes=1` → `=2` → … El host aparece como `Z [dji_glasses]` (zombie).
  `analog-source` y `panel-keydiag`, en el mismo arranque Enforcing, no
  crashearon.

### Causa (✅ con evidencia, ❌ ruta descartada)

- La **única** interacción externa que el worker hacía en reposo, aparte de
  dormir, era **abrir y leer los nodos evdev stock** `/dev/input/event0..3`
  desde dentro de `dji_glasses`. El resto del bucle en reposo solo toca
  archivos propios en `/data/local/tmp/wtfg3` (`access`/`stat`) y no abre ni
  display ni EW (`ac_engine_apply(OFF)` es no-op con el plano cerrado). El
  crash ocurría "unos segundos" después de abrir los eventos, coincidiendo
  con la llegada de eventos de entrada durante el arranque de la UI.
- Los tres mods en-proceso estables **no abren `/dev/input`**:
  - `input-guard` interpone `EwBspKeyEventProcess`/`EwBspTouchEventProcess`
    en `libew_gls.so` y documenta que **`EVIOCGRAB` está denegado por
    SELinux** (`framework/mods/mods/input-guard/input_guard.c:1-20`;
    `docs/temas/ANALG3N_ANALISIS_GEMINI.md:159`).
  - `panel-keydiag` lee teclas por el hook EW `EwGuiRun`
    (`framework/mods/ew_panel_ew.h`), no por evdev.
  - La entrada stock la gestiona el `InputAgent` de `libewplatform_unity.so`,
    que **vigila `/dev/input` con inotify** y abre/cierra los `eventN`
    dinámicamente (`docs/temas/OPENDJI_FRENTE4_FIRMWARE_HW.md:195`;
    exports `InputAgent::*` en `libewplatform_unity.so`).
- `❌ Descartado:` SELinux no es la causa (los `open` de evdev tuvieron éxito
  y quedaron registrados; `dji_glasses` ya es lector legítimo de esos nodos).
  `❌ Descartado:` el hilo worker en sí (su patrón es el de `analog-source`,
  estable) y cualquier operación de display/EW en reposo (no se ejecuta
  ninguna con el plano cerrado).
- `🟡 Hipótesis:` leer los nodos evdev stock desde dentro de `dji_glasses`,
  mientras el `InputAgent` los gestiona por inotify, desestabiliza su ruta de
  entrada. Es la única interacción en reposo exclusiva de este mod y la que
  los mods estables evitan deliberadamente; el mecanismo exacto en el kernel
  no es demostrable sin el dispositivo.

### Cambio (fail-safe por defecto)

- El *peek* (ocultar con una pulsación) pasa a ser **opt-in** por
  configuración `peek=on`; por defecto `off`. Con `peek=off` el mod **no abre
  `/dev/input` nunca**.
- La entrada se abre **perezosamente** solo cuando `analog-on` está presente
  **y** `peek=on` y `peek_ms>0` (`ac_input_wanted`), y se cierra cuando
  `analog-on` desaparece. En reposo (etapa A) el worker solo hace
  `access`/`stat`/`usleep` sobre archivos propios; no abre `/dev/input` ni el
  display.
- Log nuevo: `ready: waiting for analog-on (idle touches no /dev/input, no
  display)`; al activar el *peek*, `peek: enabled; opening /dev/input (opt-in,
  unverified on G3)` y `input: released N device(s)` al cerrar.
- Pruebas host: **277 comprobaciones, 0 fallos** (WSL, ASan/UBSan). Nuevas:
  `peek` por defecto apagado, parser `peek=on|off` y `ac_input_wanted`
  (verdadero solo con `peek` + `peek_ms>0` + `analog-on`). Build NDK r25c
  limpio con `-Werror`; único export `wtfg3_mod_entry`. Artefacto local
  ignorado `framework/mods/build/mod_analog_compositor.so`, 38 504 B, SHA-256
  `356f0065bb0459d425f3cff6d869e19299230620ad295587583d9c77b82d3c30`.
- `🟡` El *peek* por evdev queda sin verificar en G3. Si se confirma que leer
  evdev dentro de `dji_glasses` no sirve, la vía correcta es el hook EW
  (`ew_panel_ew.h`), ya probado estable por `panel-keydiag`.

## Paso 5 — Etapa B en HW: `dji_vop_open` devuelve EINVAL (2026-12-09)

### Síntoma (evidencia de HW, G3 fw1600 build 38460)

- ✅ Etapa A validada: un solo `start`, cero crashes, reposo sin `/dev/input`
  ni display. Con `touch analog-on`, `dji_glasses` **no** se cae
  (`boot marked clean after 30s`, UI intacta). El fail-safe funciona.
- ❌ El plano no abre. `analog-compositor.log`: `analog-on: present`,
  `conf: defaults order=3 plane=-1 … peek=off …`, `view: off -> placeholder`
  y, en bucle, `plane: open failed rc=-22 plane=-1 order=3 failures=1..30;
  retry in 2000 ms`; `stats: … frames=0 errors=0 opens=0`.

### Qué se descartó offline (✅ con evidencia de `libduml_hal.so` 1600)

Comparé el contenido de cada petición del backend con el que arma el HAL
stock (`llvm-objdump` sobre `dump/system/lib64/libduml_hal.so`):

- ✅ `DISP_INIT` (`ioctl_disp_init`, `0x77b14`): `memset` del buffer de
  `0x420` B y `ioctl(fd, 0xc4204400, sp+136)` sin escribir ningún campo. El
  backend también envía el buffer a cero. **Coincide.**
- ✅ `VOP_INIT` (`ioctl_disp_vop_open`, `0x781f0`): `0x784d8 and w8,w22,#1`,
  `0x784dc str w19,[sp,#8]` (vop, `sxtb` del 1.er argumento, en `+0x00`),
  `0x784e0 str w8,[sp,#32]` (bit 0 del 2.º argumento en `+0x18`),
  `0x784f0 add x2,sp,#8`. El backend pone `vop_id=0` en `+0x00` y `mode=0`
  en `+0x18`. **Coincide.**
- ✅ `ACQUIRE` (`ioctl_disp_vop_aquire_plane`, `0x7a1e8`): `0x7a204 mov
  w20,w1`, `0x7a230 mov w19,w2`, `memset`, `0x7a354 str w20,[sp,#8]` (vop en
  `+0x00`), `0x7a358 str w21,[sp,#24]` (plano, `sxtb` del 2.º argumento, en
  `+0x10`), `0x7a428 add x2,sp,#8`. El kernel recibe un **id de plano
  concreto**. La traducción tipo→plano (OSD/VIDEO/GRAPH/…, `type < 7` en
  `0x7feb4`) ocurre antes, en `display_aquire_plane` (`0x7fe70`, capa
  eagle). El backend envía el plano concreto en `+0x10`. **Coincide.**
- Conclusión: el EINVAL no viene de un número de ioctl ni de la forma de
  estas tres peticiones. En `dji_vop_open`, `-22` solo puede salir de
  `DISP_INIT`, `VOP_INIT`, `ACQUIRE`, la reserva ION, `SET_SCALE` o
  `SET_BLENDING` (`GET_FEATURE` no es fatal). El log agregado no permitía
  saber cuál.

### Hipótesis abiertas (🟡, se resuelven con el diagnóstico nuevo)

- **H1:** el kernel rechaza con EINVAL (no EBUSY) que un segundo cliente
  adquiera `VIDEO0`, y los `OSD` no aparecen en el bitmap de `GET_FEATURE` o
  también se rechazan. `last_err` queda en `-22`.
- **H2:** se adquiere un plano sin escalador mientras `GET_FEATURE` no da
  datos. El código anterior **asumía escalador** en ese caso (`pcaps =
  DJI_VOP_CAP_SCALE`) y enviaba `SET_SCALE`, que el plano rechaza.
- **H3:** `SET_BLENDING` rechaza el orden Z 3 (por ejemplo, orden ya usado o
  fuera de rango para ese plano).
- **H4:** la reserva ION (`heap 0xff04`, `align 0x400`) falla para este
  cliente.
- Ninguna se puede confirmar sin el dispositivo: el driver de
  `/dev/dji_display` es kernel y no está en el volcado.

### Cambio

- **Diagnóstico por paso (`framework/sdr/dji_vop_display.{c,h}`):**
  `dji_vop_cfg_t` gana un callback opcional
  `diag(user, step, detail, rc)`. `dji_vop_open` informa `open_ion`/
  `open_disp` (si fallan), `disp_init`, `get_feature` (detalle = bitmap de
  planos en decimal, o `-1` si falla), `vop_init`, **cada** `acquire`
  (detalle = id de plano), `ion_alloc` (si falla), `set_scale` y
  `set_blending` (detalle = orden Z). Con `NULL` (valor por defecto) es un
  no-op.
- **Sondeo tolerante opt-in (`cfg.tolerant_probe`, 0 por defecto):** solo el
  compositor G3 lo pone a 1. Entonces:
  - `GET_FEATURE` caído → se asume **sin** escalador (no se envía
    `SET_SCALE`; el compositor escala ×3 por CPU) — cubre H2;
  - un `plane=` explícito se intenta aunque el bitmap no lo liste;
  - un plano sin bitmap de formatos se intenta con `ARGB8888` y decide el
    kernel;
  - `SET_SCALE` rechazado → degrada a sin escalador en vez de fallar la
    apertura — también cubre H2.
- **N3 idéntico:** con `tolerant_probe=0` y `diag=NULL` (lo que da
  `dji_vop_cfg_default` a `analog-video`, `dji_vop_probe` y demás) el
  código sigue exactamente la ruta anterior. Lo fija
  `test_dji_vop_display.c`: las **140** comprobaciones originales siguen
  verdes y se añaden 34 que comprueban, una a una, la ruta legacy frente a la
  tolerante (`GET_FEATURE` caído sigue enviando `SET_SCALE`; `SET_SCALE`
  rechazado sigue fallando la apertura con limpieza completa; plano
  explícito no listado sigue en `ENODEV`) y que `diag` no altera
  resultados. `dji_vop_probe` sigue enlazando freestanding sin símbolos
  indefinidos.
- **Compositor:** el engine activa `tolerant_probe` y vuelca el diagnóstico
  al log como `vop: <paso> detail=<n> rc=<rc>`, con un presupuesto de **30
  líneas por selección** (se rearma en cada `off -> placeholder|canvas`).
  Así cada prueba de `plane=` por `.conf` (`rm` + `touch analog-on`) deja un
  rastro limpio sin inundar el log.

### Verificación

- ✅ `test_dji_vop_display` (N3): **174/0** con ASan/UBSan y sin ellos.
- ✅ `test_analog_compositor`: **360/0** (WSL ASan/UBSan y MinGW). Casos
  nuevos: `SET_SCALE` rechazado → `VIDEO0` con escalado por CPU y
  `vop: set_scale detail=4 rc=-22`; `GET_FEATURE` caído → cero `SET_SCALE`;
  `plane=osd2` no listado → adquirido; `auto` con `VIDEO0` ocupado →
  `vop: acquire detail=4 rc=-16` y `open failed rc=-16`; presupuesto de
  diagnóstico acotado y rearmado.
- ✅ Build NDK r25c, API 28, `-Wall -Wextra -Werror`. `llvm-readelf`: ELF64
  AArch64 `DYN`, `FLAGS_1 NOW NODELETE`, único export `wtfg3_mod_entry`.
  Artefacto ignorado `framework/mods/build/mod_analog_compositor.so`,
  39 304 B, SHA-256
  `5042acf68c2d64c457b00def5594eb576549ba1863dec6ca5cea290d66b70911`.

### Resultado del barrido en HW (2026-12-09, 2ª G3 fw1600, coordinador)

Con `plane=auto` (conf por defecto `order=3`), log del diagnóstico por paso:

```text
vop: disp_init detail=-1 rc=0
vop: get_feature detail=240 rc=0        (bitmap 0b11110000: planos 4..7 presentes)
vop: vop_init detail=0 rc=0
vop: acquire detail=4 rc=0              (plano 4 adquirido)
vop: set_blending detail=3 rc=-22       (orden Z 3 rechazado)
plane: open failed rc=-22 plane=-1 order=3
```

- ✅ El kernel **sí** admite a este segundo cliente: `DISP_INIT`, `VOP_INIT` y `ACQUIRE` del plano 4 devuelven 0.
  **H1 descartada.**
- ✅ El EINVAL viene **solo** de `SET_BLENDING` con orden Z 3. **H3 confirmada.**
- ✅ Reproducible: misma secuencia en 4 de 4 intentos (dos selecciones de `analog-on`).
- ✅ **Cerrar nuestra instancia VOP no afecta a la GUI stock** (pendiente nº 1, ruta
  adquirir→cerrar): en cada intento el plano 4 se adquirió y luego se liberó
  (`RELEASE`/`VOP_CLOSE`/`DISP_CLOSE`) varias veces seguidas, y la UI siguió respondiendo con
  normalidad (confirmado por observación del usuario). 🟡 Falta confirmarlo tras haber mostrado
  el plano (blending activo) y con `release=close` después de un placeholder visible.
- 🟡 Siguiente: resolver el orden Z. En curso: fallback automático de orden en el compositor
  cuando `SET_BLENDING` rechaza el pedido (`GRAPH0` usa orden 2 y `GRAPH1` orden 1).

## Paso 6 — Resolución automática del orden Z (2026-12-09)

Rama `fix/analog-compositor-zorder` (desde `main` `a47488b`).

### Evidencia para la lista de órdenes

- ✅ HW (barrido del coordinador, arriba): `get_feature detail=240` = planos
  4..7 (`VIDEO0`, `GRAPH0`, `GRAPH1`, `WRB`); no hay planos `OSD` en la
  VOP 0 de G3. `acquire detail=4 rc=0` y `set_blending detail=3 rc=-22`.
  Como no aparece ninguna línea `set_scale`, el bitmap de capacidades del
  plano 4 no tiene el bit de escalador: se usa la ruta ×3 por CPU.
- ✅ `zv90x_gui_disp.json`: `GRAPH0` con `blending_order` 2.
  `zv90x_ar_disp.json`: `GRAPH1` con `blending_order` 1.
- ✅ El sink de vídeo stock pone `VIDEO0` en **orden 0**:
  `libOmxDispSink.so`, `DisplaySink::startVideo`, `0xd214`–`0xd23c`
  (`movi v0` + `str q0` a cero, `strh #257` en `+0` = enable y alfa global,
  `0xff` en `+4`, `strh wzr` en `+8` → `alg=0`, `order=0`) y llamada a
  `duss_hal_display_plane_blending_set` en `0xd260`.
- ✅ En espacio de usuario el HAL solo exige `order < 9`
  (`display_plane_blending_set`, `libduml_hal.so` `0x8133c ldrb w10,[x8,#9]`
  + `0x81340 cmp w10,#9`). El rechazo del 3 viene del **kernel**.
- 🟡 Inferencia: con 3 planos que mezclan (`WRB` es de escritura) el kernel
  admitiría órdenes 0..2, y 1 y 2 ya los usan `GRAPH1`/`GRAPH0`. Lo más
  probable es que solo se acepte 0, que queda **debajo** de la GUI.

### Cambio

- **Backend (`dji_vop_display.c`), solo con `tolerant_probe=1`:** si el
  kernel rechaza `SET_BLENDING`, `dji_vop_open` devuelve 0 con el plano
  adquirido y el *blending* apagado, y deja el error en `ctx.blending_rc`.
  La ruta legacy (N3) sigue fallando la apertura con limpieza completa.
- **Compositor:** con el orden pedido rechazado prueba, en este orden,
  `8, 7, 6, 5, 4` (por encima de la GUI, un `ioctl` barato cada uno por si el
  kernel admite más rango) y luego `0` (orden stock de `VIDEO0`, debajo de la
  GUI). Usa el primero con `rc=0` y lo registra como
  `plane: acquired … order=N (fallback from 3)`; cada intento sale como
  `vop: set_blending detail=N rc=…`.
  - **1 y 2 no se prueban solos:** pertenecen a `GRAPH1`/`GRAPH0` y un
    duplicado podría alterar la composición stock. Se pueden pedir a mano.
  - **`order=` explícito en el `.conf`:** se prueba solo ese orden, **sin
    fallback** (una prueba manual significa exactamente lo que pide). El log de
    configuración lo marca: `order=N(explicit)` frente a
    `order=3(auto-fallback)`.
  - **Ningún orden aceptado:** libera el plano, registra
    `plane: no Z-order accepted (tried 3,8,7,6,5,4,0)` y queda **inerte**
    hasta que `analog-on` se vuelva a crear. No reintenta.
  - **Otros fallos de apertura:** reintentos con espera creciente de 2, 4, 8,
    16 y 30 s; tras **6** intentos en la misma selección queda inerte
    (`giving up after 6 attempts`). Se rearma al retirar y volver a crear
    `analog-on`. Antes reintentaba cada 2 s sin límite.

### Verificación

- ✅ `test_dji_vop_display` (N3): **185/0** con ASan/UBSan. Las 140
  comprobaciones originales sin cambios; nuevas: `SET_BLENDING` rechazado en
  modo legacy sigue fallando la apertura con limpieza; en modo tolerante deja
  el plano con `blending_rc=-22` y admite otro orden con
  `dji_vop_set_blending`. `dji_vop_probe` sigue freestanding sin símbolos
  indefinidos.
- ✅ `test_analog_compositor`: **504/0** (WSL ASan/UBSan y MinGW). Casos
  nuevos con un mock como el HW (bitmap 240, `VIDEO0` sin escalador):
  - orden 3 rechazado y 0 aceptado → `order=0 (fallback from 3)`, nunca prueba
    1 ni 2, *peek* y retorno usan el orden 0;
  - 3, 8, 7, 6 rechazados → elige 5 antes de probar 4 y 0;
  - ninguno aceptado → plano liberado, inerte, cero `ioctl` aunque pasen
    minutos, rearme tras `off`;
  - `order=3` explícito → sin fallback aunque 0 valdría; `order=0`
    explícito → aceptado sin nota de fallback;
  - fallo genérico → esperas 2/4/8/16/30 s y abandono tras 6 intentos.
- ✅ Build NDK r25c, API 28, `-Werror`. `llvm-readelf`: ELF64 AArch64 `DYN`,
  `FLAGS_1 NOW NODELETE`, único export `wtfg3_mod_entry`. Artefacto ignorado
  `framework/mods/build/mod_analog_compositor.so`, 40 792 B, SHA-256
  `10671814ec9e994f5fcb533f0fc85c75c93618ae127446ba6414cdb54180cf00`.

### Prueba en gafas (etapa B con resolución automática)

1. En el PC, compilar (`build.sh`) y, en la consola de administrador,
   `Set-Alias adb <REPO_ROOT>\env\platform-tools\platform-tools\adb.exe`.
2. Borrar la configuración del barrido para usar el fallback automático:
   `adb shell rm -f /data/local/tmp/wtfg3/analog-compositor.conf`.
3. Preboot con el `.so` nuevo:

   ```powershell
   powershell -ExecutionPolicy Bypass -Command "& '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1' -Phase preboot -Mods '<REPO_ROOT>\framework\mods\build\mod_analog_compositor.so','<REPO_ROOT>\framework\mods\build\mod_analog_source.so' -Flags 'analog-compositor-on','analog-source-on'"
   ```

4. Reinicio físico. Fases `enable-adb` y `permissive` del harness.
5. `adb shell touch /data/local/tmp/wtfg3/analog-on` y **mirar la gafa**:
   placeholder (fondo oscuro, marco y barra cian) o la UI stock intacta si el
   orden aceptado queda debajo de una GUI opaca.
6. `-Phase verify`. Esperado en `analog-compositor.log`:

   ```text
   conf: defaults order=3(auto-fallback) plane=-1 …
   view: off -> placeholder
   vop: acquire detail=4 rc=0
   vop: set_blending detail=3 rc=-22
   vop: set_blending detail=8 rc=-22   … detail=4 rc=-22
   vop: set_blending detail=0 rc=0     (o el primer orden aceptado)
   plane: acquired VIDEO0 fmt=ARGB8888 scaler=0 upscale=1 order=0 (fallback from 3) dst=1920x1080@0,0
   ```

   y después `stats: view=placeholder frames=1 …`. Al terminar,
   `adb shell rm /data/local/tmp/wtfg3/analog-on` → `plane: released`.

Lectura del resultado:

| Resultado | Siguiente paso |
| --- | --- |
| `order=0 (fallback from 3)` y el placeholder se ve | Canvas debajo de la GUI, visible donde la GUI es transparente. Seguir con la etapa C (canvas estático) |
| `order=0 (fallback from 3)` y no se ve nada | La GUI (o la capa AR) es opaca en ese estado. Probar a mano `printf 'order=2\n'` (comparte orden con `GRAPH0`; observar si la UI stock se altera) y registrar |
| `order=N (fallback from 3)` con `N ≥ 4` | El kernel admite más rango: el canvas queda sobre la GUI |
| `plane: no Z-order accepted (tried 3,8,7,6,5,4,0)` | El kernel no acepta ningún orden automático en `VIDEO0`. Probar a mano `order=1` y `order=2` y registrar |

## Paso 7 — El plano 4 con orden 0 no se ve: causa y cambio de enfoque (2026-12-10)

Rama `fix/analog-compositor-visible` (desde `main` `e7a1406`).

### Síntoma (HW, coordinador)

- ✅ El fallback funcionó: `set_blending` 3 y 8..4 → `rc=-22`, 0 → `rc=0`;
  `plane: acquired VIDEO0 … scaler=0 upscale=1 order=0 (fallback from 3)`;
  `stats: view=placeholder frames=1 errors=0`. `dji_glasses` vivo, boot limpio.
- ❌ En la gafa **no aparece nada**.

### Causa (evidencia del firmware G3 fw1600)

- ✅ **Orden 0 = el fondo de la pila.** El kernel solo aceptó el 0 para el
  plano 4; `GRAPH0` (GUI EW) va en orden 2 (`zv90x_gui_disp.json`) y
  `GRAPH1` (capa AR) en orden 1 (`zv90x_ar_disp.json`). Nuestro plano queda
  **debajo** de ambos.
- ✅ **El vídeo FPV stock usa la misma posición y se ve solo porque la GUI es
  transparente encima.** El pipeline FPV principal (`latency_first_lvpipe.json`)
  termina en `OMX.dji.iv_renderer.yuv.extra_blending`, implementado en
  `libOmxLiveDispSink.so`. En `DisplaySink::init`:
  - `0x163e4`–`0x163f4`: en "Gfx Plane Mode" adquiere con
    `aquire_plane(inst, 6 = específico, &plane = 5)` → **`GRAPH0`**;
    si no, `0x16438` `aquire_plane(inst, 1 = VIDEO)` → **`VIDEO0`**;
  - `0x167ec`–`0x16800`: *blending* con alfa global `0xff` y `strh wzr` en
    `+8/+9` → **orden 0**.
  - También `DisplaySink::startVideo` en `libOmxDispSink.so` (`0xd214`–`0xd23c`)
    pone `VIDEO0` en orden 0.
  - El vídeo stock no se pinta "encima" de la GUI: es la GUI la que deja
    huecos transparentes (alfa por píxel, `glb_alpha_enable=false`).
- 🟡 **Inferencia:** en reposo, sin aeronave, la GUI (o la capa AR) cubre la
  pantalla con píxeles opacos, así que un plano en orden 0 queda tapado. No se
  puede medir sin el dispositivo, pero es coherente con todo lo anterior y con
  que el kernel rechace órdenes por encima del 2.
- ❌ **Descartado como causa principal:** formato (ARGB8888, alfa global 255,
  aceptado por el kernel), destino (`1920x1080@0,0`), `PUSH_FRAME` (`frames=1
  errors=0`). Empujar un solo frame es lo mismo que hace el placeholder en
  host; no cambia que el plano esté debajo.

### Cómo lo resuelven los demás (de `REVISION_REPOS_EXTERNOS.md`)

- ✅ **Ninguno de los proyectos que muestran vídeo en G3 usa un plano VOP
  propio.** AnalG3N (G3 fw1600, probado en HW) y OpenDJI interponen
  `duss_hal_display_push_frame` y **escriben dentro del frame ARGB de la GUI
  justo antes de que se empuje a `GRAPH0`**. AnalG3N resuelve el buffer
  desde `*(frame + 0x20)` (el `mem_buf` del frame). Lo cargan con
  `LD_PRELOAD`; nosotros entramos por `self_lib` (`dlopen`), así que la
  interposición por símbolo no sirve.

### Decisión

Cambiar de enfoque: **dibujar el canvas dentro del frame que la GUI empuja a
`GRAPH0`** (orden 2, el más alto disponible), en vez de un plano propio
debajo. Es la vía probada en G3 por la comunidad y no compite con la GUI por
un orden Z. Se implementa sin `LD_PRELOAD`, con el mismo primitivo RELRO+CAS
de `analog-source`, parcheando un único slot GOT:

- ✅ `libdisp_eng.so` (Build ID `3bcbbf26b01a84d0202b0c8871b002f7`):
  `R_AARCH64_JUMP_SLOT duss_hal_display_push_frame` en `0x1ffc0`, dentro de
  `GNU_RELRO` (`0x1fc20`–`0x20000`), `BIND_NOW`.
- ✅ Llamada: `EwAddons::DisplayEngine::displayFrame` (`0x3ad4`–`0x3b30`)
  hace `push_frame(x0 = instancia, w1 = plano (byte), x2 = duss_frame_buffer*)`.
- ✅ `duss_frame_buffer` (RE archivada, confirmada en
  `ioctl_disp_vop_push_frame`): `+0x20 mem_buf`, `+0x28 pix_fmt`,
  `+0x38/+0x3c` ancho/alto, plano 0 `+0x40 stride`, `+0x44 offset`,
  `+0xb0 número de planos`. La GUI usa `DUSS_PIXFMT_ARGB8_I32` (20015).
- ✅ `duss_hal_mem_buf`: `+0x1c flags` (bit 4 = cacheado), `+0x28
  virt_addr`. `ion_mem_map2` (`0x30f9c`) devuelve `+0x28` si ya existe (mapeo
  idempotente). `duss_hal_mem_map(buf, void **out)` (`0x21c78`) y
  `duss_hal_mem_sync(buf, u32 flags)` (`0x21de0`) confirmados por
  desensamblado.

### Implementación (modo `gui`, ahora el predeterminado)

- **`analog_compositor_gui.h` (lógica pura, probada en host):** comprueba
  que el frame sea 1920×1080 `ARGB8_I32` de un plano, obtiene la dirección
  CPU desde `mem_buf+0x28` (o `duss_hal_mem_map` si falta), dibuja el canvas
  y, si el buffer es cacheado (`flags & 0x10`), lo limpia con
  `duss_hal_mem_sync(buf, 0x2)`. **Siempre** reenvía al `push_frame` stock.
  Solo toca el plano 5 (`GRAPH0`). Un triple búfer pasa los canvases del
  hilo de trabajo al hilo de la GUI sin bloqueos; el hook no registra, no
  reserva memoria y no bloquea, solo cuenta eventos.
- **`layout=window` (predeterminado):** canvas ×2 (1280×720) centrado en
  `(320,180)` con marco cian de 2 px; el resto de la GUI sigue visible.
  `layout=full`: ×3 a pantalla completa.
- **Instalación del hook (`analog_compositor.c`), sin `LD_PRELOAD`:** solo si
  `libdisp_eng.so` tiene el Build ID 1600, el slot `0x1ffc0` está en
  `GNU_RELRO`, apunta todavía al `push_frame` stock y su página es un mapeo
  `r--p`. `push_frame`, `mem_map` y `mem_sync` se toman del
  `libduml_hal.so` ya verificado y se comprueban en sus VA 1600 (`0x1fd3c`,
  `0x21c78`, `0x21de0`). Escritura con `mprotect` RW → CAS → RO, igual que
  `analog-source`. Se retira en la salida del mod.
- **Fail-safe:** sin `analog-on` el hook solo reenvía. Si algo del gate falla,
  el mod lo registra (`gui: …`), sigue cargado y `mode=plane` (el plano VOP
  propio) sigue disponible. El modo `gui` nunca abre `/dev/dji_display` ni
  `/dev/ion`.
- **Estadísticas cada 10 s:** pushes a `GRAPH0` (total y en los últimos
  10 s), frames dibujados y motivos de descarte (`skip_format`,
  `skip_unmapped`, `skip_nosync`; con el formato y tamaño del frame
  rechazado).
- **N3 sin cambios:** esta rama no toca código compartido (`git diff` vacío en
  `framework/sdr`, `display-hook`, `sdr-view`, `api.h` y `loader`).

### Verificación

- ✅ `test_analog_compositor`: **568/0** (WSL ASan/UBSan y MinGW). Casos
  nuevos: configuración `mode`/`layout`; validación del frame; geometría
  ventana/pantalla completa (sin tocar la GUI fuera del área y respetando el
  relleno del *stride*); triple búfer (el hilo de trabajo nunca escribe el slot
  que lee el hook); hook inactivo = paso directo sin tocar el frame; sin canvas
  publicado no dibuja; solo `GRAPH0`; formato incorrecto → descartado y
  registrado; buffer cacheado → `mem_sync(0x2)`; cacheado sin `sync` →
  descartado; sin `vaddr` → `mem_map` o descartado; frame `NULL` →
  reenviado; CAS del slot GOT solo con el valor esperado; constantes del gate.
- ✅ `test_dji_vop_display` (N3): **185/0** con ASan/UBSan.
- ✅ Build NDK r25c, API 28, `-Werror`. `llvm-readelf`: ELF64 AArch64 `DYN`,
  `FLAGS_1 NOW NODELETE`, único export `wtfg3_mod_entry`. Artefacto ignorado
  `framework/mods/build/mod_analog_compositor.so`, 48 624 B, SHA-256
  `cab85b526c8c439b956dfd47e3272d2f63951cb95d96cb41adc01f6683f2471c`.
- 🟡 Sin verificar en gafas: que la GUI empuje frames a `GRAPH0` con
  regularidad en reposo (si solo redibuja al haber cambios, el canvas se
  actualiza al ritmo de la GUI; lo mide `graph0_pushes`), que el frame sea
  el esperado (`1920×1080`, `ARGB8_I32`) y el coste de dibujar en el hilo de
  la GUI (≈3,7 MB por frame en ventana; 8,3 MB en `full`). El overlay también
  aparecería en el canal MDC de la GUI (`VIRTUAL_LIVEVIEW_GLS`).

### Prueba en gafas (la más corta)

1. En el PC: `build.sh` y, en la consola de administrador,
   `Set-Alias adb <REPO_ROOT>\env\platform-tools\platform-tools\adb.exe`.
2. Configuración por defecto (`mode=gui`, `layout=window`):
   `adb shell rm -f /data/local/tmp/wtfg3/analog-compositor.conf`.
3. Preboot con el `.so` nuevo (mismo comando del Paso 6) y **reinicio físico**.
4. Fases `enable-adb` y `permissive`. Después
   `adb shell touch /data/local/tmp/wtfg3/analog-on` y **mirar la gafa**:
   ventana oscura de 1280×720 centrada, con marco cian y una barra cian, por
   encima de la GUI. Si no aparece, **pulsar un botón del 5D** (la GUI
   redibuja y empuja un frame) y volver a mirar.
5. `adb shell rm /data/local/tmp/wtfg3/analog-on`: la ventana desaparece en
   el siguiente frame de la GUI. Luego `-Phase verify`.

Log esperado (`analog-compositor.log`):

```text
gate: build-id verified libduml_hal.so
gate: 13 ioctl request words verified in libduml_hal.so
gate: build-id verified libdisp_eng.so
gui: push_frame hook install done; relro RO restored
gui: push_frame hook installed (libdisp_eng.so GOT 0x1ffc0); pass-through until analog-on
ready: waiting for analog-on (idle: no /dev/input, no display; gui hook pass-through)
analog-on: present
conf: defaults mode=gui layout=window …
view: off -> placeholder (gui)
stats: mode=gui view=placeholder graph0_pushes=N (+n) draws=M (+m) skip_format=0 skip_unmapped=0 skip_nosync=0 seq=0
view: placeholder -> off (gui)
```

| Resultado | Lectura y siguiente paso |
| --- | --- |
| Ventana visible, `draws` crece | ✅ Vía validada. Siguiente: etapa C (canvas estático) y `layout=full` |
| `graph0_pushes … (+0)` en reposo y la ventana solo aparece al pulsar | La GUI solo empuja al cambiar. Siguiente: forzar el redibujado periódico de la GUI mientras `analog-on` esté presente |
| `draws` 0 y `gui: GRAPH0 frame not drawable fmt=… W×H` | El frame de la GUI no es el esperado; registrar el formato y el tamaño |
| `skip_unmapped` crece | El frame no tiene dirección CPU y `mem_map` no la dio |
| `gui: overlay unavailable …` al iniciar | Una línea `gui:` anterior dice qué comprobación del gate falló |
| La GUI se congela o el boot queda sucio | `adb shell rm /data/local/tmp/wtfg3/analog-compositor-on` (el hook queda en paso directo) o `DISABLED` del loader; guardar `loader.log` |

## Paso 8 — Modo `plane-punch`: perforar el fondo de `GRAPH0` para mostrar `VIDEO0` (2026-12-10)

Ramas `fix/analog-compositor-punch` y `docs/analog-compositor-punch-close`
(desde `main` `5f0e9ae`).

### Causa y evidencia (`docs/temas/THIRDPARTY_DRAW_PATH_RE.md`)

- ✅ **Por qué `VIDEO0` en `order = 0` queda oculto:** en G3 fw `01.00.1600`, el
  kernel acepta `VIDEO0` (`plane_id = 4`) en `order = 0`, estrictamente por
  debajo de `GRAPH0` (`plane_id = 5`, `order = 2`, ARGB8888 con alfa por
  píxel). Sin enlace digital, Embedded Wizard dibuja un fondo de desconexión
  opaco de 1920×1080 (`DuBackgroundBackgroundImage`, en `*(CoreRoot + 0x1338)`
  con su `ViewsImage` embebido en `+0xa8`) que tapa el 100 % de `VIDEO0`.
- ✅ **Cómo lo vuelve visible el framework de terceros:** el análisis estático
  de solo lectura (`docs/temas/THIRDPARTY_DRAW_PATH_RE.md`) confirma que
  `the third-party framework-analog-host` también usa `VIDEO0` en `order = 0` con formato **NV12**
  (`duss_fmt = 2` → `kapi_fmt = 2`), y que `libgoggles_ui.so` hace visible ese
  plano **perforando `GRAPH0`** desde el hilo GUI de Embedded Wizard: pone el
  `ViewsImage` de `DuBackgroundBackgroundImage` a alfa 0 mediante
  `ViewsImage_OnSetAlphaBlended(img, 0)` y `ViewsImage_OnSetColor(img, 0x00000000)`,
  y restaura color y alfa al salir. Así `VIDEO0` aparece a pantalla completa
  mientras menús y OSD stock siguen visibles encima en `GRAPH0`.
- ✅ **Offsets y símbolos verificados en `dump/system/lib64/libew_gls.so` (fw
  `01.00.1600`, build `38460`, Build ID `54323da7526004b9e5c3d75d172539e5`):**
  - `ViewsImage_OnSetColor` (`VA 0x789fd4`): escribe el color ARGB en
    `[img + 0x78]`.
  - `ViewsImage_OnSetAlphaBlended` (`VA 0x788ec8`): toca el bit 1
    (`CoreViewStateAlphaBlended`) en `[img + 0x40]`.
  - VMTs de la aplicación: `__vmt_ZV902Application` (`0x6c90d10`) y
    `__vmt_DuFPVApplication` (`0x6c6e438`).
  - Fondo de desconexión: `*(CoreRoot + 0x1338)`, `ViewsImage` en `+0xa8`.

### Decisión

- Añadir **`mode=plane-punch`** como tercer modo *clean-room* (opt-in por
  `.conf`) para comparar en gafas con `mode=gui` (Paso 7), **sin tocar** el
  comportamiento de `mode=gui` (que sigue siendo el predeterminado) ni de
  `mode=plane`.
- Añadir **`fmt=auto|argb|nv12`** en `.conf`: `auto` selecciona **NV12** solo
  en `mode=plane-punch` (como el framework de terceros) y mantiene **ARGB8888**
  intacto en `mode=plane`.
- Reutilizar el motor `VIDEO0` existente (`analog_compositor_engine.h`) junto
  con el hook de `push_frame` ya instalado en el hilo GUI (`analog_compositor.c`)
  para aplicar y retirar el punzón en `GRAPH0`.
- **Alcance solo G3; ruta N3 sin cambios:** `framework/sdr/dji_vop_display.{c,h}`
  no se modifica (`git diff origin/main -- framework/sdr` vacío). `"default"` en
  `mod.json` permanece en `false`.

### Implementación

- **`analog_compositor_punch.h` (lógica pura, probada en host):** localiza
  `CoreRoot` escaneando el segmento escribible de `libew_gls.so` en busca del
  singleton de la aplicación (validado por su VMT), alcanza
  `*(CoreRoot + 0x1338) + 0xa8` y aplica/restaura el punzón con punteros a
  setters inyectables (guarda color/alfa previos, aplica `set_alpha(img, 0)` +
  `set_color(img, 0x00000000)`, restaura en orden inverso color → alfa,
  idempotente).
- **`analog_compositor_engine.h`:** opción `want_nv12` (`false` por defecto).
  En NV12 abre `VIDEO0` con `DJI_VOP_KAPI_NV12`; sin escalador HW escala ×3 el
  canvas a un scratch ARGB 1920×1080 y deja que `dji_vop_push_argb` lo
  convierta a NV12 en el ring. `mode=plane` queda en ARGB sin cambios.
- **`analog_compositor_core.h`:** añade `mode=plane-punch`, `fmt=auto|argb|nv12`
  y `ac_want_nv12()`.
- **`analog_compositor_gate.h` y `analog_compositor.c`:** gate de `libew_gls.so`
  por Build ID (`54323da7…39e5`) y VAs exactas de los dos setters; bounds del
  segmento escribible `PT_LOAD|PF_W`; pipe de sondeo de legibilidad tolerante a
  fallos; localización de `CoreRoot` en el hilo GUI con reintentos acotados
  (`AC_PUNCH_LOCATE_MAX = 240`); el worker solicita abrir el hueco solo cuando
  la vista es `canvas` o `placeholder`, lo cierra al retirar `analog-on` y
  espera de forma acotada su restauración en `ac_exit` antes de retirar el hook.
- **`mod.json`:** actualizado para documentar `mode=gui|plane|plane-punch`,
  `fmt=auto|argb|nv12` y el gate de `libew_gls.so` (`"default": false`).
- **Fail-safe:** si el gate de `libew_gls.so`, los símbolos, el segmento o la
  localización fallan, no se perfora `GRAPH0`, se registra (`punch: …`) y
  `plane-punch` se comporta como `mode=plane` (plano debajo de la GUI). Si el
  hueco llegó a abrirse, el fondo se restaura siempre al retirar `analog-on` y
  en la salida del mod.

### Verificación

- ✅ `sh framework/mods/mods/analog-compositor/test_host.sh` en WSL (gcc 15.2.0,
  ASan y UBSan): **620 comprobaciones, 0 fallos**.
- ✅ `CC=gcc SANITIZERS= sh framework/mods/mods/analog-compositor/test_host.sh`
  en MinGW (MSYS2 UCRT64 gcc 16.2.0): **620 comprobaciones, 0 fallos**. Casos
  nuevos de `plane-punch`: conf `mode`/`fmt` y `ac_want_nv12`; motor NV12 en
  `VIDEO0` sin escalador (`fmt=NV12`, luma escrita) preservando `mode=plane` en
  ARGB; `ac_punch_apply` (guardado, alfa 0 + color 0, restauración inversa,
  idempotencia, contadores, no-op sin `img`); `ac_punch_locate` (VMT
  correcto/incorrecto, `bg` nulo, fuera de bounds, segmento vacío).
- ✅ Ruta N3 idéntica: `git diff origin/main -- framework/sdr` y
  `git diff main -- framework/sdr` vacíos (`dji_vop_display.{c,h}` sin tocar).
  `test_dji_vop_display` en WSL (ASan/UBSan): **185 comprobaciones, 0 fallos**
  (`ALL PASS`).
- ✅ Build NDK r25c (`aarch64-linux-android28-clang.cmd`, API 28,
  `-Wall -Wextra -Werror`, `sh framework/mods/mods/analog-compositor/build.sh`):
  limpio sin avisos. `llvm-readelf -h -d --dyn-syms`: ELF64 AArch64 `DYN`,
  `NEEDED` `libdl.so` y `libc.so`, `FLAGS` `BIND_NOW`, `FLAGS_1` `NOW NODELETE`,
  único símbolo exportado `wtfg3_mod_entry` (`FUNC GLOBAL DEFAULT`). Artefacto
  ignorado `framework/mods/build/mod_analog_compositor.so`, **53 032 B**,
  SHA-256 `e809b0dd3d3126ca20c382e5041cbdb69b32fa0de486a8439ee915ff4a823bf1`.
- 🟡 Sin probar en gafas: localización en vivo de `CoreRoot` en `libew_gls.so`,
  efecto visual de `VIDEO0` NV12 (y alternativa `fmt=argb`) bajo `GRAPH0`
  perforado, y restauración del fondo al retirar `analog-on`.

### Prueba corta en gafas (modo `plane-punch`)

> Secuencia histórica del Paso 8. Para la versión que toma la raíz del contexto
> GUI, ver [la prueba del Paso 9](#prueba-corta-en-gafas--paso-9).

1. En el PC, compilar (`sh framework/mods/mods/analog-compositor/build.sh` con
   NDK r25c) y, en la consola de administrador,
   `Set-Alias adb <REPO_ROOT>\env\platform-tools\platform-tools\adb.exe`.
2. Elegir `mode=plane-punch` (por defecto `fmt=auto` → NV12):

   ```sh
   adb shell "printf 'mode=plane-punch\n' > /data/local/tmp/wtfg3/analog-compositor.conf"
   ```

3. Ejecutar `-Phase preboot` del harness con el `mod_analog_compositor.so` nuevo
   (+ `mod_analog_source.so` opcional) y hacer **reinicio físico**; después
   fases `enable-adb` y `permissive`.
4. Activar y mirar la gafa:

   ```sh
   adb shell touch /data/local/tmp/wtfg3/analog-on
   ```

   Esperado: el placeholder/canvas se ve a pantalla completa (`VIDEO0` en
   `order=0` bajo una GUI con el fondo perforado), manteniendo menús y OSD stock
   visibles encima.
5. Desactivar y comprobar restauración:

   ```sh
   adb shell rm /data/local/tmp/wtfg3/analog-on
   ```

   Esperado: el fondo stock de la GUI vuelve y el plano `VIDEO0` se libera.
   Después ejecutar `-Phase verify`.

Logs esperados en `/data/local/tmp/wtfg3/analog-compositor.log`:

```text
gate: build-id verified libew_gls.so
punch: EW setters resolved; GRAPH0 seg 0x…..0x…; CoreRoot located on first use
punch: open GRAPH0 hole (view=placeholder)
stats: mode=plane-punch view=placeholder fmt=nv12 frames=N errors=0 order=0 punch_img=yes punches=1 restores=0 locate_tries=K
punch: close GRAPH0 hole (view=off)
plane: released …
```

*(Nota de log: en `ac_load_conf`, la línea `conf:` muestra `mode=gui` cuando la
conf es `mode=plane-punch`; comprobar el modo y formato efectivos en la línea
`stats: mode=plane-punch … fmt=nv12|argb`.)*

| Resultado | Lectura y siguiente paso |
| --- | --- |
| Pantalla completa visible con menús/OSD encima, `punch_img=yes`, fondo vuelve al retirar `analog-on` | ✅ Vía `plane-punch` validada; comparar fluidez/latencia con `mode=gui` y pasar a etapa C (canvas estático) |
| El fondo de `GRAPH0` desaparece pero `VIDEO0` sale negro con `fmt=nv12` | Probar `printf 'mode=plane-punch\nfmt=argb\n' > /data/local/tmp/wtfg3/analog-compositor.conf` y repetir `rm`/`touch analog-on` |
| `punch_img=no` en `stats:` | La localización de `CoreRoot` no cuajó; revisar `locate_tries`, valorar subir `AC_PUNCH_LOCATE_MAX` o revisar el segmento escaneado en `libew_gls.so` |
| `punch: …` de fallo en init | Gate de `libew_gls.so` o símbolos fallido; el mod queda en comportamiento `mode=plane` sin perforar `GRAPH0` |

## Pendiente de validar en gafas (🟡)

0. **Etapa B (Pasos 7 y 8):** probar en gafas **`mode=gui`** (Paso 7: ventana
   sobre `GRAPH0` y ritmo de `graph0_pushes` en reposo) y **`mode=plane-punch`**
   (Paso 8: `VIDEO0` NV12/ARGB en `order=0` bajo `GRAPH0` perforado, localización
   en vivo de `CoreRoot` y restauración del fondo al salir). El plano propio sin
   perforar (`mode=plane`, Paso 6) sigue tapado por `GRAPH0` en `order=0`.
1. Que un segundo cliente del mismo proceso pueda hacer `DISP_INIT` y
   `VOP_INIT` en su propio fd, y que `VOP_CLOSE`/`DISP_CLOSE` al liberar no
   afecten a la GUI stock. Si la afectan, usar `release=hide`.
2. Qué plano se obtiene sin enlace digital (`VIDEO0` o `OSDn`) y si tiene
   escalador. Lo dice la línea `plane: acquired …`.
3. Con el orden que acepte el kernel (probablemente 0, debajo de la GUI),
   en qué estados de la GUI se ve el canvas; y si `order=2` explícito lo
   muestra sin alterar la UI stock.
4. El *peek* opt-in (`peek=on`): si abrir `/dev/input` con `analog-on`
   presente es estable y si oculta el plano. Si no lo es, migrar el *peek* al
   hook EW (`ew_panel_ew.h`).
5. Carga de CPU de la ruta ×3 si el plano no tiene escalador.
6. Flujo completo con `s2_sdr_daemon` en G3: clic → `menu.cmd` → `analog-on`
   → placeholder → canvas fresco tras `set-mode analog …`.

## Secuencia de prueba en gafas (para el humano)

Requisitos: G3 fw `01.00.1600`, loader `self_lib` operativo y el harness
`framework/install/Test-LoaderOnHardware.ps1` (consola de administrador,
rutas absolutas). Compilar antes en el PC:

```sh
NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
  sh framework/mods/mods/analog-compositor/build.sh
python framework/mods/mods/analog-compositor/make_test_canvas.py framework/mods/build/test-canvas.bin
```

### A. Gate y reposo

Con `-File`, PowerShell pasa `a,b` como una sola cadena. Para dos mods y dos
flags, usar `-Command`:

```powershell
powershell -ExecutionPolicy Bypass -Command "& '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1' -Phase preboot -Mods '<REPO_ROOT>\framework\mods\build\mod_analog_compositor.so','<REPO_ROOT>\framework\mods\build\mod_analog_source.so' -Flags 'analog-compositor-on','analog-source-on'"
# reinicio físico
powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase verify
```

Esperado en `/data/local/tmp/wtfg3/analog-compositor.log`:

```text
init: analog-compositor 0.1.0 pid=N
gate: build-id verified libduml_hal.so
gate: 13 ioctl request words verified in libduml_hal.so
ready: waiting for analog-on (idle touches no /dev/input, no display)
```

No debe aparecer ninguna línea `input:` (en reposo no se abre `/dev/input`).
La UI debe verse y funcionar igual que en stock. `loader.log` debe mostrar un
solo `start` y ningún crash. Esta etapa es la que regresó (crash loop) antes
del arreglo del Paso 4.

### B. Placeholder, *peek* y retorno a stock (sin daemon)

Con ADB activo y SELinux en Permissive (fases `enable-adb` y `permissive`):

```sh
adb shell touch /data/local/tmp/wtfg3/analog-on
```

- Esperado: `analog-on: present`, `conf: defaults order=3 … peek=off …`,
  `view: off -> placeholder` y
  `plane: acquired VIDEO0|OSDn fmt=ARGB8888 scaler=… upscale=… order=3 dst=…`.
  La pantalla muestra el fondo oscuro con marco y barra cian sobre la UI.
  Con la configuración por defecto no se abre `/dev/input`.
- *Peek* (opt-in, separado): antes de crear `analog-on`, escribir
  `echo peek=on > /data/local/tmp/wtfg3/analog-compositor.conf`. Al crear
  `analog-on` debe aparecer `peek: enabled; opening /dev/input …` e
  `input: watching …`. Pulsar un botón: `peek: key press …` y
  `view: placeholder -> peek`; la UI stock se ve unos 8 s. Al retirar
  `analog-on`, `input: released N device(s)`. Si esta etapa desestabiliza el
  host, dejar `peek=off` y migrar el *peek* al hook EW.

```sh
adb shell rm /data/local/tmp/wtfg3/analog-on
```

- Esperado: `analog-on: absent`, `view: placeholder -> off` y
  `plane: released (analog off) pushed=N errors=0`. La UI stock se ve y
  responde con normalidad.

### C. Canvas estático

```sh
adb shell "echo stale_ms=600000 > /data/local/tmp/wtfg3/analog-compositor.conf"
adb push <REPO_ROOT>\framework\mods\build\test-canvas.bin /data/local/tmp/wtfg3/sdr-canvas.bin
adb shell touch /data/local/tmp/wtfg3/sdr-canvas.bin /data/local/tmp/wtfg3/analog-on
```

- Esperado: `view: off -> canvas`. Ocho barras verticales a pantalla completa,
  borde blanco y damero en la esquina superior izquierda. El damero confirma
  la orientación; el borde confirma que el escalado cubre el panel.
- Retirar con `adb shell rm /data/local/tmp/wtfg3/analog-on`. Esperado:
  `plane: released`.

### D. Extremo a extremo (cuando `s2_sdr_daemon` corra en G3)

Status → Switch → "WTF-G3 Analog" → Confirm. `analog-source.log` registra
`ipc: menu.cmd published command=analog`. El daemon crea `analog-on`. El
compositor muestra el placeholder hasta que `set-mode analog band R ch N
freq F` en `analog.cmd` produce canvas fresco (`view: placeholder -> canvas`).
Para volver: pulsar un botón (*peek*), abrir Status → Switch y confirmar una
aeronave stock. Esperado `command=close`, `analog-on` eliminado y
`plane: released`.

### E. Barrido de planos (etapa B, sin recompilar)

> **`adb` no está en el PATH de la consola de administrador.** Antes de copiar los
> comandos de esta sección, ejecutar una vez en esa ventana de PowerShell:
> `Set-Alias adb <REPO_ROOT>\env\platform-tools\platform-tools\adb.exe`
> (es el mismo `adb` que usa `Test-LoaderOnHardware.ps1`; el alias dura lo que dure la ventana).

Requisito: empujar el `.so` de esta rama (fase `push-mods` del harness con
`-Mods …\mod_analog_compositor.so -Flags analog-compositor-on`) y reiniciar
físicamente; después, ADB activo y SELinux en Permissive (fases `enable-adb` y
`permissive`). Cada prueba escribe la configuración, **retira y vuelve a crear**
`analog-on` (eso relee el `.conf` y rearma el diagnóstico), espera 3 s, vuelca
las líneas relevantes y vuelve a stock:

```sh
adb shell "printf 'plane=auto\n' > /data/local/tmp/wtfg3/analog-compositor.conf"
adb shell "rm -f /data/local/tmp/wtfg3/analog-on; sleep 1; touch /data/local/tmp/wtfg3/analog-on; sleep 3; grep -E 'conf:|vop:|plane:|view:' /data/local/tmp/wtfg3/analog-compositor.log | tail -30; rm -f /data/local/tmp/wtfg3/analog-on"
```

Valores a probar, en este orden (tokens exactos del parser; una clave por
línea):

1. `plane=auto` — lee el bitmap de `GET_FEATURE` y el `rc` de cada `acquire`.
2. `plane=video0`
3. `plane=osd0`, luego `plane=osd1`, `plane=osd2`, `plane=osd3`.
4. Con el primer plano cuyo `acquire` dé `rc=0`, si `set_blending` falla:
   `printf 'plane=<ese>\norder=0\n'`, después `order=1`, `order=2`, `order=4`
   … `order=8`.
5. Si aparece `plane: acquired …` pero no se ve nada: mismo plano con
   `order=4` … `order=8` y, al final, `order=0`.

Secuencia esperada en un arranque sano (ejemplo con `VIDEO0`):

```text
analog-on: present
conf: file order=3 plane=4 aspect=16:9 peek=off …
view: off -> placeholder
vop: disp_init detail=-1 rc=0
vop: get_feature detail=127 rc=0          (127 = 0x7f: OSD0..3, VIDEO0, GRAPH0, GRAPH1)
vop: vop_init detail=0 rc=0
vop: acquire detail=4 rc=0
vop: set_scale detail=4 rc=0              (o rc=-22 y luego upscale=1)
vop: set_blending detail=3 rc=0
plane: acquired VIDEO0 fmt=ARGB8888 scaler=1 upscale=0 order=3 dst=1920x1080@0,0
```

Cómo leer cada línea (`rc` es `-errno` del kernel):

| Línea | Significado | Siguiente paso |
| --- | --- | --- |
| `vop: open_disp detail=-1 rc=-13` | EACCES: SELinux | Repetir en Permissive |
| `vop: disp_init … rc=-22` | El kernel rechaza un 2.º `DISP_INIT` en el proceso | Registrar; requiere cambio de código (reutilizar el estado del HAL) |
| `vop: vop_init detail=0 rc=-22` | El kernel rechaza un 2.º `VOP_INIT` de la VOP 0 | Registrar; requiere cambio de código |
| `vop: get_feature detail=-1 rc<0` | Enumeración no disponible | Esperado tolerable: sigue sin escalador (×3 por CPU) |
| `vop: get_feature detail=N rc=0` | `N` en decimal = bitmap de planos (16 = solo `VIDEO0`; 112 = `VIDEO0`+`GRAPH0`+`GRAPH1`; 127 = todos) | Probar los planos listados y luego los no listados con `plane=` |
| `vop: acquire detail=P rc=-16` | EBUSY: el plano `P` lo tiene otro cliente (p. ej. `VIDEO0` del media server) | Probar otro plano |
| `vop: acquire detail=P rc=-22` | EINVAL: el kernel no deja a este cliente usar el plano `P` (H1) | Probar otro plano |
| `vop: acquire detail=P rc=0` | Plano adquirido | Mirar `set_scale` y `set_blending` |
| `vop: ion_alloc detail=i rc<0` | Falla la reserva ION (H4) | Registrar |
| `vop: set_scale detail=P rc=-22` | El plano no escala (H2); ahora degrada a ×3 por CPU | Esperar `plane: acquired … upscale=1` |
| `vop: set_blending detail=O rc=-22` | Orden Z `O` rechazado (H3) | Desde el Paso 6 el compositor prueba otros órdenes solo; si hay `order=` explícito, barrerlo a mano |
| `plane: acquired … order=N (fallback from 3)` | Orden `N` aceptado automáticamente | Ver tabla del Paso 6 |
| `plane: no Z-order accepted (tried …)` | Ningún orden aceptado; inerte | `rm` + `touch analog-on` tras cambiar `order=` |
| `giving up after 6 attempts` | Fallo de apertura persistente; inerte | Leer las líneas `vop:` previas; `rm` + `touch analog-on` para reintentar |
| `plane: acquired …` y nada visible | Plano bien, problema de orden Z o de capas | Paso 5 |
| `plane: open failed rc=…` sin líneas `vop:` | Diagnóstico agotado (30 líneas) en esta selección | `rm` + `touch analog-on` para rearmarlo |

### Diagnóstico y reversión

| Síntoma o línea | Acción |
| --- | --- |
| `gate: … mismatch` o `disabled: …` | Firmware distinto de 1600 o flag ausente. El mod queda inactivo (esperado fuera de 1600) |
| `plane: open failed rc=-22` (EINVAL) | Ver la tabla de la sección E: la línea `vop:` con `rc=-22` indica el paso |
| `plane: open failed rc=-16` (EBUSY) | Planos ocupados. Probar `plane=osd1` u otro plano en la configuración |
| Plano adquirido pero nada visible | Probar `order=4`…`8` y, después, `order=0` |
| La UI falla tras `plane: released` | Usar `release=hide` y registrar el caso |
| Apagado inmediato | `adb shell rm /data/local/tmp/wtfg3/analog-compositor-on`. El plano se libera en ≤ 100 ms. `DISABLED` es el interruptor del loader |

`Clear-State` del harness borra logs e IPC, pero no
`analog-compositor.conf`. Para volver a los valores predeterminados, borrarlo
a mano.

## Commits

Rama `feature/analog-compositor-g3` (integrada en `main`, merge `3a88f5e`):

| Hash | Asunto |
| --- | --- |
| `6e748e5` | `docs(analog-compositor): record N3 vs G3 display evidence` |
| `99463d3` | `test(analog-compositor): core logic and plane engine with host tests` |
| `fea2b98` | `feat(analog-compositor): G3 mod that shows the analog canvas on a VOP plane` |
| `e6e08d3` | `fix(analog-compositor): ignore an analog-on left from a previous boot` |
| `9576f20` | `docs(analog-compositor): design, verification and goggles test sequence` |
| `e56dc0b` | `fix(analog-compositor): rate-limit plane open retry logs` |

Rama `fix/analog-compositor-crash` (desde `main` `1c807bc`; Paso 4):

| Hash | Asunto |
| --- | --- |
| `6320445` | `fix(analog-compositor): do not touch /dev/input at idle (stage-A crash)` |

Rama `fix/analog-compositor-plane` (desde `main` `321de1f`; Paso 5):

| Hash | Asunto |
| --- | --- |
| `468a1da` | `feat(vop): opt-in tolerant plane probe and per-step diagnostics` |
| `de5e14c` | `feat(analog-compositor): log each VOP open step and probe planes tolerantly` |
| `7693be6` | `feat(vop): report set_blending in the per-step diagnostics` |
| `f04d639` | `docs(analog-compositor): stage-B EINVAL analysis and plane sweep for HW` |

Rama `fix/analog-compositor-zorder` (desde `main` `a47488b`; Paso 6):

| Hash | Asunto |
| --- | --- |
| `ab25e07` | `feat(vop): tolerant open keeps the plane when SET_BLENDING is rejected` |
| `53dc689` | `feat(analog-compositor): resolve the Z-order and stop retrying forever` |
| `4cdd729` | `docs(analog-compositor): Z-order fallback (Paso 6) and goggles test` |

Rama `fix/analog-compositor-visible` (desde `main` `e7a1406`; Paso 7):

| Hash | Asunto |
| --- | --- |
| `6884ec7` | `docs(analog-compositor): why the order-0 plane is invisible (Paso 7)` |
| `8f53f94` | `test(analog-compositor): gui-mode drawing logic with host tests` |
| `0364097` | `feat(analog-compositor): gui mode draws the canvas into the GRAPH0 frame` |
| `850b9bc` | `test(analog-compositor): pin the gui-mode gate constants` |
| `31e8f71` | `docs(analog-compositor): gui mode, verification and short goggles test` |

Ramas `fix/analog-compositor-punch` y `docs/analog-compositor-punch-close`
(desde `main` `5f0e9ae`; Paso 8):

| Hash | Asunto |
| --- | --- |
| `4e5a3e2` | `feat(vop): engine NV12 path for VIDEO0 (plane-punch), ARGB unchanged` |
| `f6e8063` | `feat(analog-compositor): plane-punch mode holes GRAPH0 so VIDEO0 shows` |
| `b52c6e3` | `docs(handoff): modo plane-punch del compositor -- estado y pendientes` |
| `a1185a1` | `docs(analog-compositor): document mode=plane-punch and fmt in mod.json` |
| *(este commit)* | `docs(analog-compositor): Paso 8 plane-punch, verification and goggles test` |

## Paso 8 — resultado en gafas (10 de diciembre, 2.ª G3 fw1600)

Prueba corta de `mode=plane-punch` (`fmt=auto` → NV12), solo `analog-compositor` activo.

- ✅ Gates (`libduml_hal`, `libdisp_eng`, `libew_gls`), hook `push_frame` instalado y
  `punch: EW setters resolved; GRAPH0 seg 0x…ecad0..0x…ae040`. `conf: file mode=plane-punch`.
- ✅ `plane: acquired VIDEO0 fmt=NV12 scaler=0 upscale=1 order=0 (fallback from 3)`,
  `frames=1 errors=0`. Al retirar `analog-on`: `plane: released`, `punch: close GRAPH0 hole`.
  `crash-guard: boot marked clean after 30s`; sin crashes.
- ❌ **`punch_img=no punches=0 locate_tries=6→18`:** `CoreRoot` no se localizó escaneando el
  segmento escribible de `libew_gls.so`; el fondo no se perforó y `VIDEO0` (order 0) quedó
  oculto bajo `GRAPH0`. **En pantalla no cambió nada** (confirmado por el usuario).
- ❌ **La UI se volvió más lenta** con `analog-on`: cada intento de localización recorre
  ~1,8 MB en el hilo GUI con una sonda de legibilidad (syscall) por candidato.
- 🟡 **Causa probable:** el puntero a la aplicación no vive en el segmento de `libew_gls`
  (el framework de terceros lee la raíz de una global propia, `nw_root`, ver
  `THIRDPARTY_DRAW_PATH_RE.md`). **Corrección propuesta:** tomar `CoreRoot` del contexto GUI
  como hace `ew_panel_ew.c` (`wtfg3_current_root()`, primer campo del contexto de
  `EwBspKeyEventProcess`; validado en HW por `panel-keydiag`: `root=CoreRoot`), O(1) y sin
  escaneo; validar la VMT de aplicación antes de usar `+0x1338`.

## Paso 9 — Tomar `CoreRoot` del contexto GUI (10 de diciembre)

- ❌ El barrido de `libew_gls.so` queda descartado por el resultado en gafas del Paso 8.
- ✅ `llvm-readelf` sobre el ELF 38460 de `captures/full-dump-20261204-160932/system/lib64/libew_gls.so`
  confirmó el Build ID `54323da7526004b9e5c3d75d172539e5` y el `JUMP_SLOT`
  `0x6cdff38` de `EwBspKeyEventProcess` (`0x968300`). `EwGuiRun` pasa `x19`
  como primer argumento en `0x9689fc`, y lo vuelve a pasar a
  `EwBspTouchEventProcess` (`0x968410`, slot `0x6cdff40`) en `0x968a14`.
  `wtfg3_current_root()` en `framework/mods/ew_panel_ew.c` y el marcador
  `root=CoreRoot` de `panel-keydiag` respaldan el primer campo de ese contexto.
- ✅ `analog_compositor.c` instala el hook BSP desde el worker al seleccionar
  `plane-punch` por primera vez. Comprueba el Build ID, la dirección del
  símbolo, RELRO y el valor stock del slot. Reutiliza la escritura GOT del
  compositor. Si el panel ocupa el slot de teclas, el compositor usa el de
  touch, cuyo quinto argumento confirma el ELF local en `0x968428`. Se replica
  la lectura de `context+0` porque `ew_panel_ew.c` instala también la observación
  de teclas y los recorridos del panel. Si los dos slots están ocupados, el
  plano queda bajo `GRAPH0` con el fondo stock.
- ✅ `analog_compositor_punch.h` acepta `__vmt_ZV902Application` o
  `__vmt_DuFPVApplication` antes de leer `+0x1338`, y comprueba
  `__vmt_DuBackgroundBackgroundImage` (`0x6c1e0c8`) antes de usar `+0xa8`,
  de acuerdo con `DuBackgroundBackgroundImage__Init` en `0x79d688`–`0x79d6a0`.
  Son cuatro lecturas de puntero como máximo por intento, con un límite de
  64 pasadas BSP por cambio de solicitud. Se eliminaron el barrido y el pipe
  de sondeo. Con la solicitud satisfecha, el hook BSP solo comprueba el estado
  y llama al original.
- ✅ El worker solicita perforar cuando el plano muestra un frame. Cada apertura
  guarda color y alfa, y al cerrar la siguiente pasada con la misma imagen
  validada los restaura en orden inverso. El compositor usa la dirección guardada
  solo como identidad. Si el contexto desaparece o cambia, omite la restauración
  hasta volver a obtener esa imagen dentro del presupuesto. `ac_exit()` espera
  hasta 200 ms antes de retirar el hook y registra si la restauración queda
  sin confirmar. `mode=gui`, `mode=plane` y el `default: false` del mod conservan
  su configuración.

### Verificación del Paso 9

- ✅ `test_host.sh` en WSL con ASan/UBSan y MinGW con `SANITIZERS=`. **632/0**
  en cada entorno. Casos de ambas VMT de aplicación, VMT de raíz errónea,
  raíz nula, contexto ausente, fondo nulo o de clase incorrecta, reintentos
  acotados, idempotencia y restauración. Una raíz válida en el segundo campo
  del contexto se ignora. La prueba de VMT errónea usa un objeto que solo
  tiene espacio para su VMT.
- ✅ `test_dji_vop_display` en WSL con ASan/UBSan. **185/0**. Diff vacío para
  `framework/sdr/`, `ew_panel_ew.{c,h}` y `mod.json` respecto a `3fd6f20`.
- ✅ `build.sh` con NDK r25c, API 28 y `-Werror`. `llvm-readelf --dyn-syms`
  confirma `wtfg3_mod_entry` como único export. ELF64 AArch64, `NOW NODELETE`.
  Artefacto ignorado `framework/mods/build/mod_analog_compositor.so`, 54 496 B,
  SHA-256 `95573f90a66949194b45af943ac63b423644b644fe6a19b68dce6329f86fdbf9`.
- 🟡 Pendiente en G3 `38460` el arranque con este binario, la raíz efectiva en
  la GUI, la visibilidad del plano bajo `GRAPH0`, la fluidez, la restauración
  y la convivencia con el panel mediante el slot de touch.

### Prueba corta en gafas — Paso 9

En PowerShell como administrador, desde el worktree de la rama y con el `.so`
del Paso 9 compilado. Para la primera prueba, usar el compositor solo y dejar
el daemon detenido para observar el placeholder.

```powershell
$test = '.\framework\install\Test-LoaderOnHardware.ps1'
$mod = (Resolve-Path '.\framework\mods\build\mod_analog_compositor.so').Path
$loader = (Resolve-Path '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so').Path
$adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
& $test -Phase preboot -Loader $loader -Mods $mod -Flags analog-compositor-on
```

Reiniciar las gafas **físicamente** y comprobar que la UI stock responde.
Luego ejecutar las fases y seleccionar el modo. Mantener `analog-on` al menos
11 segundos para que se emita `stats:`. Mover el 5D para evaluar la fluidez y
comprobar que se ven el placeholder de pantalla completa y los elementos stock
por encima.

```powershell
& $test -Phase enable-adb
& $test -Phase permissive
& $adb shell "printf 'mode=plane-punch\nfmt=auto\n' > /data/local/tmp/wtfg3/analog-compositor.conf"
& $adb shell touch /data/local/tmp/wtfg3/analog-on
```

Retirar la selección y comprobar que reaparece el fondo stock. `verify` vuelca
el log del compositor y el estado del loader.

```powershell
& $adb shell rm /data/local/tmp/wtfg3/analog-on
& $test -Phase verify
```

Esperado en `analog-compositor.log`, además de una UI fluida y un arranque limpio.

```text
gate: build-id verified libew_gls.so
punch: EW setters resolved; GUI context via EwBspKeyEventProcess
plane: acquired VIDEO0 fmt=NV12 ... order=0 ...
stats: mode=plane-punch view=placeholder fmt=nv12 frames=1 errors=0 order=0 punch_img=yes punches=1 restores=0 locate_tries=1
plane: released ...
punch: background restored restores=1
```

`locate_tries` puede ser mayor que 1 si el fondo tarda en estar listo. Si llega
a 64 con `punch_img=no`, conservar el log de la selección. Si `punch_img=yes`
y el plano se ve negro, repetir con `fmt=argb` para aislar el formato. En una
segunda prueba con el panel activo, esperar `EwBspKeyEventProcess slot occupied`
y `GUI context via EwBspTouchEventProcess`, y comprobar que las teclas siguen
funcionando.

### Commits

| Hash | Asunto |
| --- | --- |
| `fbecd3c` | `docs(analog-compositor): registrar evidencia del contexto GUI` |
| `6b86ec1` | `fix(analog-compositor): tomar CoreRoot del contexto GUI` |
| *(este commit)* | `docs(analog-compositor): verificar localizacion y preparar prueba en gafas` |

## Paso 9 — resultado en gafas (10 de diciembre, 2.ª G3 fw1600, registrado por el coordinador)

`mode=plane-punch`, `fmt=auto` (→ NV12), solo `analog-compositor`, tras revert + preboot.

- ✅ **Primer arranque limpio** (`mods loaded: 1`, `boot marked clean after 30s`, sin crashes).
  El slot de `EwBspKeyEventProcess` se instala al activar `analog-on`
  (`punch: EwBspKeyEventProcess done; relro RO restored`), no al arrancar.
- ✅ **CoreRoot desde el contexto GUI:** `punch: EW setters resolved; GUI context via
  EwBspKeyEventProcess`; `punch_img=yes punches=1 locate_tries=1`.
- ✅ **Perforación visible:** el usuario vio el **fondo de la GUI desaparecer con los menús DJI
  encima**. Al retirar `analog-on`: `punch: close GRAPH0 hole`, `background restored restores=1`.
- ❌ **El plano `VIDEO0` (NV12, order 0) se ve negro**, no el placeholder: `plane: acquired
  VIDEO0 fmt=NV12 scaler=0 upscale=1 order=0`, `frames=1 errors=0` (un solo frame empujado).
- Siguiente: repetir con `fmt=argb` (sin reinicio; la conf se relee al activar `analog-on`).

### Paso 9 — `fmt=argb`: ✅ VALIDADO EN GAFAS (10 de diciembre)

Sin reinicio, `analog-compositor.conf` = `mode=plane-punch` + `fmt=argb`, y `analog-on` de nuevo.

- ✅ `plane: acquired VIDEO0 fmt=ARGB8888 scaler=0 upscale=1 order=0 (fallback from 3)
  dst=1920x1080@0,0`; `stats: mode=plane-punch fmt=argb frames=2 errors=0 punch_img=yes
  punches=2 restores=1`; al retirar: `punch: background restored restores=2`.
- ✅ **Confirmado por el usuario:** el placeholder (recuadro y línea) **ocupa toda la pantalla
  como fondo** y la **interfaz DJI se ve encima y fluida**; al retirar `analog-on` todo vuelve
  a la normalidad. Es la misma integración que el framework de terceros (fondo sustituido,
  menús/OSD stock encima), sin dibujar en el hilo GUI.
- ❌/🟡 **NV12 sale negro** en el mismo camino (mismo plano y orden). Pendiente: revisar la
  conversión/empuje NV12 (`dji_vop_push_argb` → ring NV12) antes de usarlo para vídeo real.
- **Decisión:** `fmt=auto` pasa a **ARGB en todos los modos** (`ac_want_nv12()` solo devuelve
  NV12 con `fmt=nv12` explícito); test y `mod.json` actualizados. Build NDK limpio (único
  export `wtfg3_mod_entry`), `test_analog_compositor` 632/0.

## Etapa 1 — canvas en vivo sin RF (10 de diciembre, 2.ª G3 fw1600)

`make_test_anim.py` genera 40 cuadros `sdr-canvas.bin` (barras que se desplazan, cuadrado que
rebota, barra de progreso); `anim_loop.sh` los reproduce en las gafas reemplazando
`sdr-canvas.bin` (cp + mv, `sleep 0.1`). Compositor en `mode=plane-punch` (`fmt=auto` → ARGB).

- ✅ **Canvas en vivo en pantalla:** `view: off -> canvas`, `plane: acquired VIDEO0
  fmt=ARGB8888 … order=0`, `punch_img=yes`; `stats` cada 10 s con `frames=50, 101, 150 … 351`
  y `plane: released (analog off) pushed=370 errors=0`; fondo restaurado al retirar
  `analog-on`. El usuario vio la animación a pantalla completa con la UI encima.
- 🟡 **Ritmo:** el compositor empujó **~5 cuadros/s** (≈50 por intervalo de 10 s), todos sin
  error; el usuario percibió ~2 fps. Hipótesis: el límite es el productor de prueba (copia de
  ~900 KB por cuadro + espera de 0,1 s en el almacenamiento de las gafas), no el compositor.
  `anim_loop.sh` acepta ahora `DELAY` (0 = sin espera) y escribe `anim/loop.stats`
  (`frames`, `seconds`) para comparar productor y consumidor en la siguiente prueba.

### Etapa 1 — prueba de velocidad (10 de diciembre)

`anim_loop.sh 0` (sin espera), ARGB, `mode=plane-punch`, compositor de `main` previo al merge NV12.

- ✅ Productor: `anim/loop.stats` → `frames=617 seconds=45 delay=0` (**~13,7 cuadros/s**).
- ✅ Consumidor: `stats … frames=79, 165, 254` cada 10 s y `pushed=258 errors=0` (**~8,6 cuadros/s**).
- ✅ **El compositor es ahora el límite** (recibe ~14/s, muestra ~9/s, descarta el resto). El
  usuario lo vio más fluido que con `sleep 0.1` (estimó ~20 fps a ojo).
- 🟡 Causa probable: sin escalador (`scaler=0 upscale=1`), cada cuadro se amplía ×3 por CPU
  (640×360 → 1920×1080 ARGB, ~8 MB) escribiendo en el ring ION *uncached*. Objetivo para vídeo
  analógico: ≥25–30 cuadros/s. Pendiente: instrumentar tiempos por fase (lectura, ampliación,
  envío) y optimizar (copias por fila, ION con caché + sincronización, NV12).

### NV12 con filas de 2048 bytes — ✅ VALIDADO EN GAFAS (10 de diciembre)

Binario de `4e3b180` (arreglo del Sol, `docs/temas/NV12_VIDEO0_SOL.md`), `mode=plane-punch` +
`fmt=nv12`, tras revert + preboot + reinicio físico.

- ✅ **Se ve:** el usuario vio el placeholder y la animación (más fluida que con ARGB).
- ✅ Descriptor: `nv12: submit plane=4 fmt=2 1920x1080 planes=2 bytes=3317760 cached=0`,
  `Y stride=2048 off=0 rows=1080`, `UV stride=2048 off=2211840 rows=540`.
- ✅ **Color correcto:** muestras de la animación `Y=235 U=128 V=128` (borde blanco) y
  `Y=181 U=128 V=128` (barra gris 0xC0C0C0) = BT.601 rango limitado esperado.
- ✅ `/proc/display/status`: VOP 0 `1920x1080@100`; `plane 4 - video: order 0` (nuestro),
  `plane 5 - gfx0: order 2` (GUI), `plane 6 - gfx1: order 1`, `plane 7 - wrb`.
- ✅ **Ritmo:** `frames=124` en los primeros 10 s y `pushed=224 errors=0` → **~12,4 cuadros/s**
  frente a ~8,6 con ARGB; con un productor de ~14/s, el límite pasa a estar cerca del productor.
- **Decisión:** `fmt=auto` vuelve a ser **NV12 en `plane-punch`** (ARGB en `plane`); test y
  `mod.json` actualizados; build NDK limpio (único export `wtfg3_mod_entry`), host 645/0.
- La rama `perf/analog-compositor-60fps` añade fuente sintética, estadísticas por fase y
  optimización NV12 para apuntar a 60 cuadros/s. [Mediciones host y prueba pendiente en gafas](COMPOSITOR_60FPS_SOL.md).
