# Panel de control G3 v0.3 — barra de iconos, paneles en cascada, toggles y ajustes persistentes

> **Fecha:** 2026-12-10 · **Objetivo:** `e3t_zv902` (DJI Goggles 3), fw `01.00.1600` build `38460`
> (y `01.00.1400` build `32055` solo por gate; offsets citados son de 38460).
> **Rama:** `worktree-agent-a27fde8c8a9c8aab0` (worktree desde `main` `18bdf3c`) · **Tipo:** RE estática + implementación (sin hardware).
> **Certeza:** `✅ Confirmado` (ruta/símbolo/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

Bitácora propia de este frente. Parte de `control-panel` v0.2.2 (`CONTROL_PANEL_NATIVE_MENU.md`,
`CONTROL_PANEL_KEY_SOUND.md`) y de la observación del menú de referencia
(`THIRDPARTY_UI_OBSERVE.md`). El framework de terceros solo es referencia de comportamiento: no se
copian código, binarios, iconos, textos ni formatos.

## 0. Objetivo

1. Barra vertical de iconos en el borde derecho: **Plugins**, **Settings**, **Info** (iconos stock
   de `libew_gls.so`).
2. Paneles en cascada hacia la izquierda con una pila de profundidad fija: izquierda/centro entra,
   derecha/Back vuelve; en la barra, derecha/Back cierra todo.
3. Filas con el interruptor nativo del menú stock de DJI (clase, vmt y setters por RE).
4. Ajustes persistentes propios y atómicos (`/data/local/tmp/wtfg3/control-panel.settings`, dos
   ranuras A/B con secuencia y suma de control).
5. Contenido real: `Panel sounds`, banderas de arranque de mods conocidos, información de solo lectura.
6. Sin cambios en la señal de foco, apertura/cierre direccional, escaneo de cajones,
   `mctutorial_guard.h` ni el clic. Fail-closed: si una clase nueva no resuelve, vuelve la lista v0.2.2.

## 1. Fuentes

| Evidencia | Ruta (solo lectura, fuera de git) |
| --- | --- |
| `libew_gls.so` stock 38460 (Build ID `54323da7526004b9e5c3d75d172539e5`) | `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` |
| Loader (líneas `mod loaded:`) | `framework/mods/loader/loader.c` |

Herramientas: NDK r25c (`llvm-nm`, `llvm-objdump`, `llvm-readelf`). Salidas de desensamblado en `%TEMP%`.

## 2. Bitácora

- ✅ Bitácora abierta; lectura de `AGENTS.md`, `HANDOFF.md`, `INDEX.md` y las tres bitácoras previas.
- ✅ RE del interruptor nativo y de las filas de texto (§3).
- ✅ Decisión: el grupo modal pasa a ocupar **todo el ancho de la raíz** (antes 620 px), porque EW
  recorta los hijos a los límites del grupo y la cascada necesita sitio a la izquierda de la barra.
  La barra queda en el mismo sitio (`x = ancho−340 .. ancho−115`) y el deslizamiento dura lo mismo
  (~190 ms) con cualquier ancho.
- ✅ Decisión: los ajustes y las banderas se escriben en un hilo propio; el hilo GUI solo anota la
  petición y lee instantáneas con `trylock` (§4.3).
- ❌ Fallo de diseño corregido en tests: el primer parser de `loader.log` contaba hasta el final del
  archivo y mezclaba la sesión siguiente; ahora corta en el siguiente `=== wtfg3-mods loader start`.
- ❌ Fallo corregido en tests: el primer guardado creaba un archivo de 64 B (solo la ranura A); ahora
  el archivo se dimensiona a 128 B en el primer guardado (la ranura B queda a cero, inválida).

## 3. RE estática (38460): componentes nativos

Procedencia: `llvm-nm -D`, `llvm-readelf -r` y `llvm-objdump -d` sobre el `libew_gls.so` stock. No se
usó el framework de terceros para esta parte.

### 3.1 Interruptor nativo: `DuThemedControlsSwitchMenuItem` ✅

- ✅ **Es el interruptor de los menús stock de DJI.** `DuThemedControlsMenuItemProvider_NewItem @ 0x7cda34`
  es la fábrica de filas del tema DJI: un `switch` sobre el tipo de fila (`cmp w1,#32`, tabla de saltos
  en `0x1333d20`, decodificada leyendo los 33 `int32` relativos). El **tipo 2** salta a `0x7cdb8c` con
  `x0 = [GOT 0x6cb3678] = __vmt_DuThemedControlsSwitchMenuItem` (`R_AARCH64_GLOB_DAT`), que pasa a
  `EwNewObjectIndirect` y luego a `MxBindableMenuItemProvider_applyParam`. El tipo 0 crea
  `DuThemedControlsLabelMenuItem` (GOT `0x6cb3680`) y el tipo 4 `DuThemedControlsSubMenuMenuItem`
  (GOT `0x6cb3690`).
- ✅ **Herencia** (`vmt+16`, relocaciones `R_AARCH64_ABS64`):
  `__vmt_DuThemedControlsSwitchMenuItem @ 0x6c2b518` → `__vmt_MxBindableSwitchMenuItem @ 0x6b40008` →
  `__vmt_MxBindableMenuItem @ 0x6b3f7e8`. El interruptor embebido es
  `__vmt_MxBindableSwitch @ 0x6b407d8` → `__vmt_TemplatesToggleButton @ 0x6c72b28` → `__vmt_CoreGroup`.
- ✅ **Layout.** `MxBindableSwitchMenuItem__Init @ 0x770ad0` llama `MxBindableMenuItem__Init` y luego
  `MxBindableSwitch__Init(item+2256, item, 0)`, `AccessibilitySwitchNode__Init(item+2800, …)` y
  `CoreGroup__Add(item, item+2256)`. `DuThemedControlsSwitchMenuItem__Init @ 0x7cdc00` toma las medidas
  del tema (`MxThemeTheme__GetRect` 1011 fila, 1010 fondo, 1012 texto), el texto en `+1720` y el
  bitmap del interruptor con `MxBindableSwitch_OnSetBitmap(item+2256, EwLoadResource(DuImageMenuSwitch
  @ 0x6c4cde0, ResourcesBitmap))` (GOT `0x6cb22a0`).
- ✅ **Estado on/off.** `MxBindableSwitch_OnSetActive @ 0x772fe0`: `(switch, bool)`; si cambia escribe el
  byte `switch+537` y llama `CoreGroup_InvalidateViewState`. `MxBindableSwitch_UpdateViewState @ 0x772eec`
  elige el fotograma de la imagen interna (`switch+384`) según `+537` y el bit `0x10` del estado
  (on: 1/3, off: 0/2). `MxBindableSwitch_onOutlet @ 0x772f60` solo copia a `+537` el valor del outlet
  (`XRef` en `switch+168`, es decir `item+2424`) cuando hay outlet.
- ✅ **Ruta stock con datos (no usada).** `MxBindableSwitchMenuItem_InitializeWithData @ 0x77112c`
  hace `EwCastObject(data[+32], __vmt_MxBindableMenuItemBoolValue)` **sin comprobar NULL** (GOT
  `0x6cb0580`) y pasa su `XRef` (`+32`) por `vmt[+472]` → `MxBindableSwitchMenuItem_OnSetValueRef @ 0x771298`
  → `MxBindableSwitch_OnSetOutlet @ 0x7712f4` (`EwAttachRefObserver`). `MxBindableSwitchMenuItem_onActivate
  @ 0x770da8` invierte el valor con `EwOnGetBool`/`EwOnSetBool` sobre ese `XRef`.
- ✅ **Decisión.** Sin data source ni `XRef`: el mod crea la fila con `EwNewObjectIndirect`, pone el texto
  con `MxBindableMenuItem_OnSetCaption @ 0x7705ec` (`EwCompString` + `ViewsText__OnSetString(item+1720)`,
  idempotente), `MxBindableMenuItem_OnSetMxEnabled @ 0x770990`, y fija el estado con
  `MxBindableSwitch_OnSetActive(item+2256, on)`. El outlet queda nulo, así que ni `onOutlet` ni
  `onActivate` hacen nada; el 5D lo sigue consumiendo nuestro hook. Huella en tiempo de ejecución:
  `EwCastObject(item+2256, __vmt_MxBindableSwitch) == item+2256` y, tras el setter, el byte `+537` debe
  valer lo pedido. Estado visual de fila: `DuThemedControlsSwitchMenuItem_UpdateViewState @ 0x7cddec`
  (`MxBindableMenuItem_UpdateViewState @ 0x770540` + color del texto), con los mismos `0x60/0x40` de v0.2.2.

### 3.2 Filas de texto y submenú ✅

- ✅ `DuThemedControlsLabelMenuItem` (`@ 0x6c2b700` → `MxBindableLabelMenuItem @ 0x6b40200` →
  `MxBindableMenuItem`): texto en `+1720` (tema 1012) y etiqueta de valor `MxBindableAutoScrollLabel` en
  `+2256` (vacía sin outlet). Se usa para filas de solo lectura, notas y entradas de submenú.
- ✅ `DuThemedControlsSubMenuMenuItem` (tipo 4) dibuja una flecha fija `DuImageEnterBitmap @ 0x6c4ccf0`
  (GOT `0x6cb3708`) pensada para los menús stock que se abren hacia la derecha. 🟡 No se decodificó el
  bitmap. **Decisión:** las filas con submenú son `LabelMenuItem` con el indicador de texto `<` al
  principio, que apunta hacia donde se abre la cascada.
- ✅ Contenedor de cada panel: `DuThemedControlsLevel2Menu` (el de la barra, ya validado en gafas). Las
  filas se colocan con su **tamaño natural** (el que deja su `__Init` con el rect 1011 del tema), leído
  con `CoreRectView_GetExtent` en tiempo de ejecución. 🟡 El fondo del `Level2Menu` con otro tamaño se
  confirma en gafas.

## 4. Implementación ✅ (host y NDK; 🟡 pendiente en gafas)

Archivos en `framework/mods/mods/control-panel/`: `control_panel.c` (vistas EW), `control_panel_runtime.{c,h}`
(pila y teclas, sin EW), `panel_content.{c,h}` (contenido, sin EW ni E/S), `panel_io.{c,h}` (hilo de E/S),
`settings_store.{c,h}` (almacén A/B), `test_control_panel.c`, `build.sh`, `test_host.sh`, `mod.json`
(v`0.3.0`, `default:false`). **Sin cambios** en `framework/mods/ew_panel_ew.{c,h}` (señal de foco, escaneo
de cajones, diferido, slots), `key_sound.{c,h}` ni `framework/mods/loader/mctutorial_guard.h`.
`framework/install/Test-LoaderOnHardware.ps1`: `revert` borra también `*.settings`.

### 4.1 Barra, cascada y pila

- **Barra (nivel 0).** La misma construcción validada de v0.2.2 (`Level2Menu` + 3 `IconTextMenuItem` +
  `RegularFocusRing`) con las entradas **Plugins** (`DuImageMoreIcon`), **Settings** (`DuImageSettingsIcon`)
  e **Info** (`DuImageStatusIcon`), recursos stock de `libew_gls.so`.
- **Paneles (niveles 1 y 2).** Cada uno es otro `DuThemedControlsLevel2Menu` con su `RegularFocusRing`,
  añadido al grupo a la izquierda del nivel anterior: `derecha = izquierda_anterior − 12`,
  `ancho = ancho_fila + 13`, `arriba = 90`, `alto = 44 + filas × alto_fila`. El tamaño de fila es el natural
  del tema (leído con `CoreRectView_GetExtent` de la primera fila tras su `__Init`), acotado a
  240–640 × 48–176 px (por defecto 520 × 96 si no es legible). Si no cabe (`izquierda < 0`), no se entra.
- **Pila** (`struct wtfg3_panel.level[WTF-G3_NAV_DEPTH]`, `WTF-G3_NAV_DEPTH = 3`): `{menú, selección}` por nivel y
  `depth` = niveles en pantalla. Teclas con el panel abierto (mapa físico confirmado):

  | EW | Botón | Efecto |
  | --- | --- | --- |
  | 206 / 205 | arriba / abajo | mueve la selección del nivel superior (con tope) |
  | 207 | izquierda | entra en el submenú de la fila (`<`); en otras filas, nada |
  | 209 | centro | entra si la fila tiene submenú; si no, la activa (interruptor o registro) |
  | 208 / 201 | derecha / Back | vuelve un nivel; desde la barra cierra el panel |

  Con el panel cerrado, solo `207` con la interfaz limpia lo abre (sin cambios). Al límite de profundidad
  o si la construcción falla, la fila es inerte y la pila no cambia. Cada nivel conserva su selección al
  volver. La selección de todos los niveles se reafirma en cada pasada del hilo GUI.
- **Fail-closed.** Las clases nuevas (`__vmt_DuThemedControlsSwitchMenuItem`, `__vmt_DuThemedControlsLabelMenuItem`,
  `__vmt_MxBindableSwitch`, `MxBindableMenuItem_OnSetCaption`, `MxBindableSwitch_OnSetActive`,
  `DuThemedControls{Switch,Label}MenuItem_UpdateViewState`) son opcionales: si falta una, el log dice
  `bind: cascade unavailable (<símbolo> unresolved), simple v0.2.2 list` y la barra se comporta como la
  lista v0.2.2 (izquierda se traga, centro registra). En tiempo de ejecución, cualquier pieza nula, un
  cast fallido, un interruptor cuyo byte `+537` no queda como se pidió, o falta de sitio quitan el panel
  a medio construir (`panel enter failed: …`) y la barra sigue usable.

### 4.2 Almacén de ajustes (formato propio)

Archivo `/data/local/tmp/wtfg3/control-panel.settings` (0600, 128 B): ranura A en `+0` y B en `+64`.

| Offset | Tamaño | Campo |
| --- | --- | --- |
| `+0` | 8 | magia ASCII `wtfg3cpst` |
| `+8` | 2 | layout `1` (LE) |
| `+10` | 2 | longitud de la carga (`4`) |
| `+12` | 4 | secuencia (LE, da la vuelta) |
| `+16` | 4 | Adler-32 (RFC 1950) de `[0, 20+longitud)` con este campo a cero |
| `+20` | 4 | carga v1: `[0]` `panel_sounds` (0/1), `[1..3]` a cero |
| `+24..+63` | 40 | cero |

- **Lectura** (arranque, hilo de init): una ranura vale si coinciden magia, layout, longitud, suma, valores
  y cola a cero. Gana la de secuencia más nueva según `(int32_t)(a − b) > 0` (aritmética serial: `0` es más
  nueva que `0xFFFFFFFF`); empate → A. Ninguna válida, archivo ausente o ilegible → valores por defecto
  (`panel_sounds = on`).
- **Escritura** (hilo de E/S): la ranura que **no** tiene el valor vigente, con `secuencia + 1`, `pwrite` +
  `fsync`; un archivo nuevo se dimensiona a 128 B. Un corte a mitad solo daña esa ranura: su suma falla y
  gana la otra, con el valor anterior. Sin `rename` ni journal.
- Procedencia: la idea de dos ranuras con secuencia se observó en el framework de terceros
  (`THIRDPARTY_UI_OBSERVE.md`); formato, magia, suma y nombres son propios (no `VFR1` ni sus tipos).

### 4.3 Contenido real y E/S fuera del hilo GUI

- **Settings → `Panel sounds`** (interruptor, por defecto on): apaga nuestro clic (`key_sound`) en las
  teclas que consume el panel; el log dice `key sound: ew=<k> edge=<e> muted (Panel sounds off)`. El valor
  se lee antes de procesar la tecla: la pulsación que lo apaga aún suena, la que lo enciende no. Las teclas
  que van a stock suenan siempre por la ruta stock.
- **Plugins** → una fila `< <mod>` por mod con bandera de arranque propia: `analog-compositor`,
  `analog-source`, `menu-inject` y `panel-keydiag` (cada uno comprueba `<dir>/<id>-on` en su `init`).
  `control-panel` no aparece: no puede apagarse a sí mismo. Su detalle: interruptor **Start at boot**
  (crea o borra `/data/local/tmp/wtfg3/<id>-on`), **Running now: yes/no/unknown** (línea
  `mod loaded: <id> v…` de la sesión actual en `loader.log`) y **Applies after reboot**. `panel-keydiag`
  añade **On: hides this panel** (los dos mods se excluyen en su `init`).
- **Info** (solo lectura): `Panel v0.3.0`, `Firmware build <ro.build.version.incremental>`,
  `Mods loaded: <n>` (líneas `mod loaded:` desde la última `=== wtfg3-mods loader start, pid <nuestro pid>`)
  y `McTutorial guard: armed|not needed|opted out|not run|skipped|unknown` (línea `mctutorial-guard:`).
- **Hilo de E/S** (`panel_io.c`): arranca tras `wtfg3_ew_panel_start` (con el worker del log ya activo).
  El hilo GUI solo anota la petición bajo un mutex que el hilo de E/S nunca mantiene durante la E/S
  (último valor de ajustes, último deseo por bandera, un refresco) y consulta la instantánea con
  `pthread_mutex_trylock`, así que nunca espera al disco. Cada lote termina con una instantánea nueva
  (banderas + `loader.log`, cola de 64 KiB). Cada apertura de la barra pide un refresco. Sin hilo, los
  interruptores se rechazan (`panel switch refused: … (io worker unavailable)`).

## 5. Verificación host ✅

WSL, `cc` 15.2: `sh framework/mods/mods/control-panel/test_host.sh` → **28/28 PASS** (antes 23); con
`SANITIZE=1` (ASan+UBSan) → **28/28 PASS**. Grupos nuevos o rehechos:

- `panel stack`: con operaciones simuladas, izquierda y centro entran, el límite es 3 niveles (sin cuarto
  `push` ni activación), un `push` fallido deja la pila igual, derecha/Back sacan un nivel conservando la
  selección y desde la barra cierran.
- `A/B store`: Adler-32 de referencia (`"Wikipedia"` → `0x11E60398`); cada corrupción de un byte invalida
  la ranura; valor de carga fuera de rango con suma correcta → inválido; gana la más nueva; vuelta de
  secuencia en los dos sentidos; empate → A; ranura nueva rota → gana la anterior; archivo corto, basura o
  ausente → por defecto; en disco: A/B/A con secuencias 1/2/3, modo 0600 y 128 B, escritura rota en B
  conserva A, el siguiente guardado repara B, vuelta `0xFFFFFFFF → 0` en disco, ruta no escribible no
  altera el estado.
- `content`: tabla sin `control-panel`, banderas `<id>-on`; parser de `loader.log` (sesión por pid, corta en
  la siguiente, ignora `init rc=-1` y `mods loaded: N`, formato LD_PRELOAD, guard abreviado); textos de
  todas las filas con estado desconocido/sí/no.
- `stock native bar` y `v0.2.2 list fallback`: los grupos de v0.2.2 con el grupo a ancho completo, la
  barra en el mismo sitio y, sin las clases nuevas, el comportamiento v0.2.2 (izquierda tragada, centro
  registra).
- `key sound`: sin cambios en la huella; ahora además entra y sale de un panel (cada pulsación consumida
  suena una vez).
- `cascade`: barra → Plugins → detalle a la izquierda (posiciones `1580`, `995..1568`, `410..983` con filas
  de 560 × 100), filas `SwitchMenuItem`/`LabelMenuItem` con texto, tamaño y estado correctos; interruptores
  rechazados sin hilo de E/S; con hilo, la bandera `analog-source-on` se borra y se vuelve a crear en un
  directorio temporal real; `panel-keydiag` avisa; `Panel sounds` guarda A seq 1, B seq 2, A seq 3 y
  silencia el clic; Info muestra versión, build, `Mods loaded: 2` y `armed`; entradas fallidas (cast del
  interruptor, byte `+537` que no casa, texto, menú, anillo, fila) no dejan objetos vivos; tamaños de fila
  fuera de rango se acotan; raíz estrecha → `no room on the left`.
- `persistence`: una sesión nueva lee `panel_sounds=off` (A, seq 3); un archivo corrupto da los valores por
  defecto y el siguiente guardado escribe A seq 1.

## 6. Build NDK r25c ✅

`aarch64-linux-android28-clang`, `-Wall -Wextra -Werror` (`build.sh`):

| Mod | Tamaño | Exports dinámicos | `NEEDED` | `GLIBC_*` |
| --- | --- | --- | --- | --- |
| `mod_control_panel.so` | 77 096 B (antes 57 112) | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |

SHA-256 (build local, fuera de git): `e09662577cf497fc6a2fd6f1f9a8dedd47a2d2f999a9d5e802a9a5343f4d1325`.
En el código compilado, la fila de interruptor hace `add xN, item, #2256` y, tras `MxBindableSwitch_OnSetActive`,
`ldrb w8, [xN, #537]` (comprobación del byte).

## 7. Prueba en gafas (para Felipe) — 🟡 no ejecutada aquí

Unidad: 2.ª G3 (`e3t_zv902`, fw `01.00.1600`, build `38460`), con el volumen de las gafas audible. Desde
`<REPO_ROOT>` **después de integrar esta rama en `main`**. "Reinicio físico" = mantener pulsado el botón de
encendido hasta que se apaguen y volver a encenderlas (`adb reboot` no sirve).

1. **Compilar** (Git Bash, en `<REPO_ROOT>`):
   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
     sh framework/mods/mods/control-panel/build.sh
   ```
   Resultado: `framework\mods\build\mod_control_panel.so`. Hace falta también
   `framework\mods\build\libwtfg3_loader.so` (el loader de `main` con el guard McTutorial, como en las
   pruebas anteriores).
2. **PowerShell como Administrador:**
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
   $adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   ```
3. **Unidad limpia.** Gafas por USB y encendidas: `& $test -Phase revert`, reinicio físico.
4. **ADB + Permissive y comprobación:**
   ```powershell
   & $test -Phase permissive
   & $test -Phase status
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   Seguir solo con `e3t_zv902`, `38460` y `uid=0`, y si no aparecen `*-open` ni `control-panel.settings`.
5. **Desplegar** loader + mod con la bandera `control-panel-on`:
   ```powershell
   & $test -Phase preboot -Loader '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so' -Mods '<REPO_ROOT>\framework\mods\build\mod_control_panel.so' -Flags 'control-panel-on'
   ```
6. **Reinicio físico** y esperar a la vista FPV con todos los menús cerrados.
7. **Escenarios** (anotar lo que se ve):
   1. **Barra.** 5D izquierda: entra por la derecha la barra con tres iconos y textos: **Plugins** (tres
      puntos), **Settings** (engranaje), **Info** (estado); la primera con marco de foco. Arriba/abajo mueve
      el marco; cada pulsación hace el clic de DJI.
   2. **Settings.** Con el marco en Settings, 5D izquierda (o centro): a la izquierda de la barra aparece un
      panel con la fila **Panel sounds** y un **interruptor nativo de DJI encendido**. Pulsar centro: el
      interruptor se apaga (esa pulsación aún suena). Pulsar arriba/abajo: el panel ya no suena; fuera del
      panel el 5D stock sigue sonando. **Dejarlo apagado.** 5D derecha: el panel se cierra y queda la barra.
   3. **Plugins.** En Plugins, izquierda: panel con cuatro filas `< analog-compositor`, `< analog-source`,
      `< menu-inject`, `< panel-keydiag`. Izquierda sobre `< analog-compositor`: otro panel más a la
      izquierda con **Start at boot** (interruptor apagado), **Running now: no** y **Applies after reboot**.
      Pulsar centro: el interruptor se enciende. Izquierda sobre el interruptor no hace nada. Derecha vuelve
      a la lista; Back vuelve a la barra. **No encender `panel-keydiag`** (su detalle dice
      `On: hides this panel`: el panel no arrancaría en el siguiente inicio; se recupera con `revert`).
   4. **Info.** En Info, izquierda: `Panel v0.3.0`, `Firmware build 38460`, `Mods loaded: 1` y
      `McTutorial guard: armed`. Centro sobre una fila no cambia nada. Derecha vuelve; derecha otra vez cierra.
   5. **Regla direccional (sin cambios).** Con la interfaz limpia, 5D derecha abre el menú izquierdo de DJI;
      con él abierto, 5D izquierda lo cierra y **nuestro panel no aparece**. Nunca hay dos menús a la vez.
   6. **Persistencia.** Reinicio físico. Abrir la barra (izquierda): sin clic en el panel (Panel sounds
      sigue apagado). Settings → **Panel sounds apagado**. Plugins → `< analog-compositor` → **Start at boot
      encendido** y **Running now: no** (el mod no está instalado: el deseado y el real difieren, es lo
      esperado). Volver a encender Panel sounds: el panel vuelve a sonar.
8. **Recoger logs:**
   ```powershell
   & $test -Phase verify
   & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
   & $adb shell ls -l /data/local/tmp/wtfg3/
   ```
   `ls` debe mostrar `control-panel.settings` (128 B) y `analog-compositor-on`. Líneas esperadas
   (`<…>` variable; el orden depende de los escenarios):
   ```text
   I start: control-panel v0.3.0 pid=<pid>
   I flag: /data/local/tmp/wtfg3/control-panel-on present
   I settings: /data/local/tmp/wtfg3/control-panel.settings absent, defaults (panel_sounds=on)   (1.er arranque)
   I target: G3 build 38460 supported
   I bind: cascade classes verified (SwitchMenuItem, LabelMenuItem, MxBindableSwitch)
   I key sound: ready (stock MxAudioSoundEffect_Play root+0xde0 from DuFPVApplication_DriveKeyboardHitting+0x84)
   I bind: mod EW symbols verified
   I ready: G3 EW bindings verified
   I io: worker running (settings /data/local/tmp/wtfg3/control-panel.settings)
   I stock focus: clean (DuOSDView (base))
   I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing), cascade on
   I panel enter: depth=1 menu=Settings rows=1 row=<w>x<h> x=<izq>..<der>                     (7.2)
   I settings: Panel sounds -> off (saving)
   I settings: saved slot A seq=1 panel_sounds=off
   I key sound: ew=205 edge=1 muted (Panel sounds off)
   I panel back: depth=1 menu=Settings
   I panel enter: depth=1 menu=Plugins rows=4 row=<w>x<h> x=<izq>..<der>                      (7.3)
   I panel enter: depth=2 menu=analog-compositor rows=3 row=<w>x<h> x=<izq>..<der>
   I plugins: analog-compositor start at boot -> on (saving, applies after reboot)
   I plugins: analog-compositor start flag created (/data/local/tmp/wtfg3/analog-compositor-on), applies after reboot
   I panel enter: depth=1 menu=Info rows=4 ...                                                (7.4)
   I panel select: menu=Info row=<i> label=<texto> (read-only)
   I panel open refused: stock overlay (menu layer (DJI menus)), key left to stock            (7.5)
   I settings: loaded slot A seq=1 panel_sounds=off                                           (7.6, tras reiniciar)
   I settings: saved slot B seq=2 panel_sounds=on                                             (7.6)
   ```
   Cómo leerlas:
   - `bind: cascade unavailable (<símbolo> unresolved), simple v0.2.2 list`: una clase nueva no casa; la barra
     funciona como v0.2.2 (izquierda no entra). Enviar el log.
   - `panel enter failed: depth=<d> menu=<m> (<motivo>)`: no se pudo construir ese panel (`switch row`,
     `text row`, `menu`, `no room on the left`); la barra sigue usable. Enviar el log y anotar lo visto.
   - `settings: save failed (errno <n>)` o `plugins: … failed (errno <n>)`: el directorio no es escribible
     (SELinux/permisos). Enviar el log.
   - `panel switch refused: … (io worker unavailable)` con `io: worker unavailable`: no arrancó el hilo de E/S.
   - Las `x=` de `panel enter` dicen dónde quedó cada panel (debe empezar en `x ≥ 0`).
9. **Revertir** y reinicio físico:
   ```powershell
   & $test -Phase revert
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   No debe quedar ningún `*-on`, `*-open` ni `control-panel.settings`.

Pendiente 🟡 tras la prueba: aspecto de los `Level2Menu` de otro tamaño, tamaño natural real de las filas
(lo registra `panel enter: … row=<w>x<h>`), dibujo del interruptor sin datos enlazados, la etiqueta de
valor vacía de `LabelMenuItem`, el carácter `<` en la fuente del tema y que la cascada quepa en pantalla
(las `x=` del log). Build `32055` sin verificar (las clases nuevas son opcionales: sin ellas, lista v0.2.2).

## 8. Resultado en gafas (2026-12-10, coordinador)

Prueba de Felipe en la G3 de pruebas (fw1600 38460), con tres arranques seguidos. Log en la salida de
`-Phase verify` (`control-panel.log` y `loader.log`).

- ✅ **Barra, cascada e interruptor nativo funcionan:**
  - `panel attached: ... cascade on`;
  - `panel enter: depth=1 menu=Settings|Plugins|Info` y `depth=2 menu=analog-compositor|panel-keydiag`;
  - `row=640x106`, con la cascada en `x=915..1568` (nivel 1) y `x=250..903` (nivel 2), dentro de los
    1 920 px: **cabe en pantalla**.
- ✅ **Ajustes persistentes:** se guardó `slot A seq=1/3/5` y `slot B seq=2/4`, y al arrancar cargó
  `loaded slot A seq=3` y después `seq=5` con `panel_sounds=off`.
- ✅ **Clic:** `played` con Panel sounds activado y `muted` con Panel sounds desactivado.
- ✅ **Plugins:** `analog-compositor start flag created`. La bandera no tiene efecto porque ese mod no
  está instalado; es lo esperado.
- ✅ **Regla direccional:** `panel open refused: stock overlay (menu layer (DJI menus))`.
- ❌ **Caída dentro del escaneo de cajones (arranque B, pid 980):** en el siguiente arranque aparece
  `crash-guard: unclean previous boot, crashes=1` y la traza `stage=scan`. En v0.3 el árbol crece hasta
  1 280 nodos con la cascada abierta, y el escaneo llega al límite de 3 ms muchas veces
  (`scan time-limit after 3000–4592 us`).
- ❌ **Tras la caída, el panel queda inutilizable (arranque C, pid 979):** el modo seguro apagó el
  escaneo (`fail-safe: drawer scan disabled`). La apertura sigue exigiendo
  `wtfg3_ew_panel_stock_state() == WTF-G3_STOCK_CLOSED_250`, y ese valor solo lo escribe el escaneo.
  Resultado: en todo el arranque no hay ni `panel attached` ni `key sound ew=207`. Felipe: "ya no
  apareció la interfaz nuestra". La señal de foco sí funcionaba en ese arranque (`clean`,
  `menu layer`, `dialog layer`, `DuDrawerContainer`).
- **Arreglo pendiente:** que la apertura dependa solo de la señal de foco, que ya cubre menús, cajones y
  diálogos, y que el escaneo no pueda tirar `dji_glasses` ni bloquear el panel. Encargado a un agente; ver
  la bitácora del arreglo.
- **v0.3.1 (host y NDK; 🟡 pendiente en gafas):** la apertura depende del foco (`UNKNOWN` del escaneo ya
  no bloquea, solo `OPEN` observado veta) y el escaneo de cajones pasa a ser un diagnóstico opcional,
  apagado por defecto (`control-panel-scan-on`), que nunca corre con el panel abierto.
  [`CONTROL_PANEL_V031_FIX.md`](CONTROL_PANEL_V031_FIX.md), con la prueba en gafas y el modo seguro
  forzado.

## Commits

| Hash | Asunto |
| --- | --- |
| `343f058` | `docs(panel-v03): abrir bitacora de control-panel v0.3` |
| `b9b31ae` | `docs(panel-v03): RE del interruptor nativo (DuThemedControlsSwitchMenuItem) y filas de texto` |
| `69b7fb8` | `wip(control-panel): almacen A/B, modelo de contenido y worker de E/S (v0.3)` |
| `8bcc004` | `wip(control-panel): pila de paneles en cascada, interruptor nativo y ajustes en el mod (v0.3)` |
| `e7d6b82` | `feat(control-panel): v0.3 barra de iconos, paneles en cascada, interruptor nativo y ajustes A/B` |
| `3e86ac7` | `fix(install): revert borra tambien los ajustes del panel (*.settings)` |
| `c1c096a` | `docs(panel-v03): diseno, cifras host/NDK y prueba en gafas` |
| `6baa10a` | `docs(index): enlazar la bitacora de control-panel v0.3 y estado en HANDOFF` |
| _(este)_ | `docs(panel-v03): tabla de commits` |
