# Panel de control G3 — menú lateral derecho con componentes de menú stock

> **Fecha:** 2026-12-10 · **Objetivo:** `e3t_zv902` (DJI Goggles 3), fw `01.00.1600` build `38460`
> (y `01.00.1400` build `32055` solo por gate; offsets citados son de 38460).
> **Rama:** `worktree-agent-a9066d558c28a962a` (worktree desde `main`) · **Tipo:** RE estática + implementación (sin hardware).
> **Certeza:** `✅ Confirmado` (ruta/símbolo/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

Bitácora propia de este frente. No edita `CONTROL_PANEL_VISIBLE.md` ni `CONTROL_PANEL_IMPL_SOL.md`.

## 0. Objetivo

Sustituir el contenido actual del `control-panel` (un `CoreGroup` modal con
`ViewsRectangle` + `ViewsBorder` + `ViewsText`) por un **menú vertical nativo** construido con las
clases de menú de Embedded Wizard/DJI del `libew_gls.so` stock, para que el panel tenga el aspecto
(filas icono+texto, anillo de foco amarillo) y la navegación 5D de los menús de DJI.

Requisitos: abre desde el borde derecho (EW `208` o flag `control-panel-open`), 2–3 entradas,
arriba/abajo navega, OK solo registra en el log, Back cierra y devuelve el foco a la UI stock.
Gate por Build ID, verificación de símbolos, `default:false`, sin trabajo pesado en el hilo GUI,
sin tocar `mctutorial_guard.h` ni romper `panel-keydiag`.

## 1. Fuentes

| Evidencia | Ruta (solo lectura) |
| --- | --- |
| `libew_gls.so` stock 38460 (Build ID `54323da7526004b9e5c3d75d172539e5`) | `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` |
| Framework de terceros (procedencia: conocimiento, no se copia código) | `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/lib/core/components/goggles-ui/libgoggles_ui.so` |
| Mapa de teclas EW | `captures/full-dump-20261204-160932/system/etc/gui/zv902_gui_input.json` |
| RE previas | `RE_PLUGIN_GOGGLES_UI.md`, `SUBMENU_INJECTION_RE.md`, `THIRDPARTY_ANALOG_INSERTION_RE.md`, `THIRDPARTY_ANALOG_OBSERVE.md`, `CONTROL_PANEL_VISIBLE.md`, `CONTROL_PANEL_RE.md` |

Herramientas: NDK r25c (`llvm-nm`, `llvm-objdump`, `llvm-readelf`) y Ghidra headless del repo.

## 2. Bitácora

- ✅ Mapa de teclas EW (`zv902_gui_input.json`, `key_mapping`): `158→201` (Back), `28→209` (OK/Enter),
  `103→205` (arriba), `108→206` (abajo), `106→207`, `105→208` (la apertura del panel).
- ✅ El framework de terceros importa por nombre (`.dynstr`/`.strtab` de `libgoggles_ui.so`)
  `__vmt_DuThemedControlsLevel2Menu`, `__vmt_DuThemedControlsIconTextMenuItem`,
  `__vmt_MxMenuDefinitionabstractMenuDataSource`, `MxMenuDefinitionabstractMenuDataSource_{AppendItem,RemoveAll,Size,At}`,
  `__vmt_MxBindableMenuItemData`, `__vmt_MxBindableMenuItemActionValue`, `MxBindableMenu_{SelectMenuItem,OnSetFocus}`,
  `__vmt_DuThemedControlsRegularFocusRing`; funciones propias `native_stock_menu_bind @ 0x641ac`,
  `native_stock_menu_sync @ 0x5cd2c`, `native_stock_unique_child @ 0x64688` y la familia `nsg_*`
  (cadena `"stock settings group refreshed: %u"`).

## 3. RE estática — patrón stock elegido

### 3.1 Cómo construye el tercero su menú lateral derecho `✅`

Procedencia: decompilación Ghidra headless (proyecto `REA-QWEN/work/ghidra-projects/gogglesui`,
salida local `REA-QWEN/work/cpnm/tp_decomp1.txt`, no versionada) de `native_stock_menu_sync @ 0x5cd2c`
y `native_stock_menu_bind @ 0x641ac` de `libgoggles_ui.so`. Solo se extrae el **patrón de uso de
la API stock**; el código propio se escribe desde cero.

- `native_stock_menu_bind` resuelve por `dlsym` y comprueba con `dladdr` que cada clase viva en
  la imagen EW: `__vmt_DuThemedControlsLevel2Menu`, `__vmt_DuThemedControlsIconTextMenuItem`,
  `__vmt_DuThemedControlsRegularFocusRing`, `__vmt_MxBindableMenuItemActionValue`, `EwNullRef`,
  `MxMenuDefinitionItemCollection_data`, `DuThemedControlsIconTextMenuItem_{InitializeWithData,UpdateViewState}`,
  `MxBindableMenuItem_OnSetMxEnabled`, `MxBindableMenuItem__OnSetCaption`, `CoreGroup_OnSetEmbedded`,
  `CoreGroup__AddBehind`, `CoreGroup_FindNextView`, `EwCastObject`, entre otros.
- La barra derecha (3 entradas) **no** usa data source ni `Reload`: en `native_stock_menu_sync`
  (rama de creación, `0x5cd2c+…`, Ghidra `0x15xxxx`) crea un `DuThemedControlsLevel2Menu`
  (`EwNewObjectIndirect`), lo añade a su propio `CoreGroup` y, por cada entrada:
  `EwNewObjectIndirect(__vmt_DuThemedControlsIconTextMenuItem)` → `CoreGroup_Add(menu,item,0)` →
  `CoreGroup_OnSetEmbedded(item,0)` → `EwLoadResource(DuImage*,__vmt_ResourcesBitmap)` →
  `EwNewObjectIndirect(__vmt_MxBindableMenuItemActionValue)` →
  `MxMenuDefinitionItemCollection_data(NULL, "", 0, bitmap, &EwNullRef, &EwNullRef, value)` →
  `DuThemedControlsIconTextMenuItem_InitializeWithData(item,data)` → `MxBindableMenuItem_OnSetMxEnabled(item,1)`.
  Iconos (`.rodata 0x14c40`, offsets relativos): `DuImageMoreIcon`, `DuImageSettingsIcon`, `DuImageStatusIcon`.
  Luego crea un `DuThemedControlsRegularFocusRing` y lo inserta detrás de la primera fila (`CoreGroup__AddBehind`).
- En cada sincronización: menú en `(x−340, 90)–(x−115, 640)` con `x = ancho_pantalla + max(0, drawer−slide)`;
  filas en `(0, 22+176·i)–(212, 174+176·i)`; caption por `MxBindableMenuItem__OnSetCaption`;
  estado visual **forzado** con `DuThemedControlsIconTextMenuItem_UpdateViewState(item, 0x60)` para la
  fila seleccionada y `0x40` para el resto; el anillo de foco toma los bounds de la fila seleccionada.
  La selección y las teclas las lleva su propio hook de teclas, no el foco nativo de EW.

### 3.2 ABI stock confirmada por desensamblado (`libew_gls.so` 38460) `✅`

| Símbolo | vaddr | ABI / efecto observado |
| --- | --- | --- |
| `__vmt_DuThemedControlsLevel2Menu` | `0x6c2da28` (568 B) | Menú temático L2; `__Init @ 0x7cebb0` llama `DuThemedControlsMenu__Init` y coloca sus vistas internas con `MxThemeTheme__GetRect` (auto-objetos de tema). |
| `__vmt_DuThemedControlsIconTextMenuItem` | `0x6c2de98` | Fila icono+texto; ancestro `__vmt_MxBindableSubMenuMenuItem` (reloc `0x6c2dea8`). Texto embebido en `+1720` (`ViewsText`), icono embebido en `+2256` (`ViewsImage`). |
| `__vmt_DuThemedControlsRegularFocusRing` | `0x6c2aec8` | Anillo de foco temático (`__Init @ 0x7d4988`: `MxFocusFocusRing__Init`, proxies de borde/fondo con `EwLoadResource`). |
| `__vmt_MxBindableMenuItemActionValue` | `0x6b3fee0` | Valor de acción; slot de acción en `+32/+40` (`MxBindableMenuItemActionValue_OnSetAction @ 0x770034`). |
| `MxMenuDefinitionItemCollection_data` | `0x7ad848` | `(self, XString title, int32 type, bitmap, const XRef *enabled, const XRef *visible, value)` → nuevo `MxBindableMenuItemData` (GOT `0x6cae288`): `+128` título (`EwShareString`), `+144` tipo, `+40` bitmap, `+80` y `+56` copias de los `XRef` (solo lectura), `+32` = `EwCastObject(value, MxBindableAbstractMenuItemValue)`. `self` solo se usa en el `EwTrace` de error → `NULL` válido. |
| `DuThemedControlsIconTextMenuItem_InitializeWithData` | `0x7cf304` | `MxBindableSubMenuMenuItem_InitializeWithData(item,data)` + `ViewsImage_OnSetBitmap(item+2256, data[+40])`. |
| `MxBindableSubMenuMenuItem_InitializeWithData` | `0x772c60` | caption vía `vmt[+432]` (= `MxBindableMenuItem_OnSetCaption @ 0x7705ec` → `ViewsText__OnSetString(item+1720)`), outlets enable/visible, y **`EwCastObject(data[+32], __vmt_MxBindableMenuItemActionValue)` sin comprobar NULL** (GOT `0x6cae300`) → el valor **debe** ser un `MxBindableMenuItemActionValue`. |
| `DuThemedControlsIconTextMenuItem_UpdateViewState` | `0x7cf28c` | `MxBindableMenuItem_UpdateViewState` + si habilitado (`[+2249]`): bit `0x20` → icono frame 1 y texto `0xff00ccff` (RGBA: amarillo DJI); si no → frame 0 y texto blanco; deshabilitado → frame 2 y gris `0xff737373`. |
| `MxBindableMenuItem_UpdateViewState` | `0x770540` | Base `CoreGroup_UpdateViewState`; sin bit `0x40` oculta el borde de `+1408`; guarda `[+2249]=MxEnabled`, `[+2250]=bit 0x20`. |
| `MxBindableMenuItem_OnSetMxEnabled` | `0x770990` | `(item, bool)` → `[+2248]`, `CoreGroup_InvalidateViewState`. |
| `CoreGroup_OnSetEmbedded` | `0x7211e0` | `(view, bool)` → `vmt[+152]` (cambio de estado) con la bandera `0x400`. |
| `MxBindableMenuItem_Activate` | `0x76f1c8` | Sonido + `EwSignal` del slot `OnActivate` (`+584/+592`). **No** se usa: OK solo registra. |
| `EwLoadResource` (runtime) | `0x11264` | `(resource, class)`; iconos `DuImageTransmissionIcon 0x6c4ca98`, `DuImageSettingsIcon 0x6c4cac0`, `DuImageStatusIcon 0x6c4ca48`. |
| `EwNullRef` (runtime) | `0x3a480` (R, 24 B) | `XRef` nulo para los outlets. |

### 3.3 Decisión `✅`

Patrón elegido: **`DuThemedControlsLevel2Menu` + filas `DuThemedControlsIconTextMenuItem` +
`DuThemedControlsRegularFocusRing`**, creados con `EwNewObjectIndirect` dentro de nuestro
`CoreGroup` modal ya existente (coordenadas locales), con el estado visual seleccionado/no
seleccionado aplicado por `UpdateViewState(0x60/0x40)` y el anillo movido a la fila activa.

- ❌ Data source + `Reload`/`PopUp` (`MxBindableAbstractMenu_PopUp @ 0x76d388`): ata el menú al
  `MxBindableMenuController` y a la pila de menús stock (borde izquierdo); el tercero tampoco lo usa
  para la barra derecha.
- ❌ Foco nativo de EW para navegar: dejar pasar 205/206/209 a EW activaría los manejadores de
  teclas internos del menú (`MxBindableMenu_onCursorKey @ 0x76f054`, `activateFocusedItem @ 0x76f168`)
  sobre un menú sin data source. Con el panel abierto, el hook consume las teclas del 5D.
- 🟡 EW puede recalcular el estado de una fila (`CoreGroup_InvalidateViewState`) y pisar el forzado;
  por eso el estado se reafirma en cada pasada del hilo GUI mientras el panel está abierto (mismo
  criterio que el tercero, que lo aplica en cada sincronización). Coste: 3 llamadas idempotentes.

## 4. Implementación `✅` (código y host; 🟡 HW pendiente)

Archivos: `framework/mods/mods/control-panel/{control_panel.c, control_panel_runtime.{c,h},
test_control_panel.c, mod.json}` (v`0.2.0`, `default:false`). **Sin cambios** en
`framework/mods/ew_panel_ew.{c,h}` (diferido de arranque, escaneo del drawer, slots y traza
compartidos con `panel-keydiag`) ni en `framework/mods/loader/mctutorial_guard.h`.

- **Gate y verificación de símbolos.** Sigue el gate de `wtfg3_ew_panel_start` (dispositivo
  `e3t_zv902`, incremental `38460`/`32055`, Build ID de las tres imágenes EW). `wtfg3_bind` resuelve
  con `wtfg3_ew_panel_symbol` (dlsym + comprobación de segmento R/RX) las 8 clases
  (`__vmt_CoreGroup`, `__vmt_DuThemedControlsLevel2Menu`, `__vmt_DuThemedControlsIconTextMenuItem`,
  `__vmt_DuThemedControlsRegularFocusRing`, `__vmt_MxBindableMenuItemActionValue`,
  `__vmt_ResourcesBitmap`, `__vmt_MxBindableMenu`, `__vmt_MxBindableMenuItem`), los 3 iconos
  `DuImage*`, `EwNullRef` (copiado a una `XRef` local) y 19 funciones. Si **cualquiera** falta, el
  mod no se activa (comportamiento stock).
- **Construcción** (hilo GUI, solo llamadas EW directas, una vez por apertura): el `CoreGroup`
  modal de siempre (620 px, entra desde el borde derecho, `CoreRoot_BeginModal`) ya no lleva
  fondo propio; dentro, en coordenadas locales:
  1. `DuThemedControlsLevel2Menu` en `{w−340, 90, w−115, 640}` (con la pantalla de 1920 px queda en
     `x=1580..1805`, la misma franja que el menú del tercero), comprobado con
     `EwCastObject(menu, __vmt_MxBindableMenu)`;
  2. `DuThemedControlsRegularFocusRing` añadido **antes** que las filas (queda detrás);
  3. 3 filas `DuThemedControlsIconTextMenuItem` en `{0, 22+176·i, 212, 174+176·i}`:
     `Analog`/`DuImageTransmissionIcon`, `Settings`/`DuImageSettingsIcon`, `Info`/`DuImageStatusIcon`;
     cada una con `CoreGroup_OnSetEmbedded(item,0)`, `EwLoadResource(icono, __vmt_ResourcesBitmap)`,
     `MxBindableMenuItemActionValue` nuevo, `MxMenuDefinitionItemCollection_data(NULL, caption, 0,
     bitmap, EwNullRef, EwNullRef, action)`, `DuThemedControlsIconTextMenuItem_InitializeWithData` y
     `MxBindableMenuItem_OnSetMxEnabled(item,1)`; comprobadas con `EwCastObject(item, __vmt_MxBindableMenuItem)`.
  Todo objeto creado se ancla con `EwLockObject` hasta acabar la construcción (lista `wtfg3_locks`,
  11 objetos) y se libera al final; las vistas quedan alcanzables por el grupo bloqueado, los
  `MxBindableMenuItemData` y valores de acción quedan como basura para el GC.
- ✅ **ABI de la llamada compilada** (NDK r25c, `llvm-objdump` de `mod_control_panel.so`): antes de
  invocar `MxMenuDefinitionItemCollection_data` el código pone `x0=xzr`, `w2=wzr` y `x4`/`x5` =
  punteros a copias en pila de la `XRef` (`sub x4, x29, #32`; `sub x5, x29, #64`), que es lo que
  lee el stock (`ldr q0,[x23]` / `[x22]`, solo lectura).
- **Fail-safe:** pantalla menor de 340×640 px, clase/objeto/recurso/cadena/dato nulo o cast fallido
  → se sueltan los anclajes, `wtfg3_destroy` cierra el modal, quita el grupo (y su subárbol) y el log
  dice `panel menu build failed, detached`. Nada parcial queda en pantalla.
- **Navegación (runtime, probado en host).** Con el panel adjunto, el hook de teclas consume el
  5D (EW 201, 205–209): `205`/`206` mueven la selección con tope en los extremos (sin vuelta),
  `209` registra `panel select: entry=<i> label=<texto> (log only)`, `201` inicia el cierre y
  `207`/`208` se tragan. Repeticiones y la liberación de cada pulsación consumida también se
  consumen (máscara `held`), aunque el panel ya se haya cerrado. Durante el cierre el 5D se traga
  sin efecto. Con el panel cerrado, solo `208` (tras `stock_closed_250`) se intercepta; el resto
  es stock. Otras teclas nunca se consumen.
- **Selección visible:** `wtfg3_select` pone el anillo en la fila activa y llama
  `DuThemedControlsIconTextMenuItem_UpdateViewState(fila, 0x60|0x40)`; el runtime lo reafirma en
  cada pasada del hilo GUI mientras el panel está adjunto (§3.3).
- **Cierre/foco:** sin cambios: `CoreRoot_EndModal` + `CoreGroup_Remove` + `EwUnlockObject`
  devuelven el foco a la UI stock; también al cambiar de raíz y en `EwDoneViewport`.

## 5. Verificación host `✅`

- WSL, `cc` 15.2: `sh framework/mods/mods/control-panel/test_host.sh` → **20/20 grupos PASS**
  (antes 19; el grupo de `control-panel` se divide en dos). `SANITIZE=1` (ASan+UBSan) → **20/20 PASS**.
- Grupos nuevos:
  - `PASS: stock native menu built in local coordinates, fail-safe on every missing piece` — 18
    símbolos obligatorios (cada ausencia desactiva el mod); 10 aperturas fallidas (falla la creación
    del menú, del anillo, de una fila o del valor de acción; cast de menú y de fila; icono; cadena;
    dato; raíz de 1280×600) sin objetos vivos, sin anclajes y con el foco stock; construcción
    limpia: geometría del menú y de las 3 filas, captions, iconos, `MxEnabled`, `Embedded=0`, solo el
    anclaje del grupo, y tras recolectar sobreviven exactamente 6 objetos (grupo, menú, anillo, filas).
  - `PASS: 5D navigation, OK log, Back, consumed releases, root change, force-open` — tope arriba/abajo,
    repeticiones sin movimiento, OK registra la entrada seleccionada, 207/208 tragados, 204/210 no,
    reafirmación del estado tras una alteración simulada, 5D tragado durante el cierre, liberaciones
    consumidas tras cerrar, cambio de raíz, reapertura en la primera entrada, teardown y apertura
    forzada por flag. Contadores: 15 adjuntos/15 desadjuntos, 5 aperturas registradas, 10 fallos registrados.
- El EW simulado **recolecta antes de cada asignación** (lo más estricto posible): verifica que
  todo lo que la construcción necesita está adjunto o anclado en ese momento.

## 6. Build NDK r25c `✅`

`aarch64-linux-android28-clang`, `-Wall -Wextra -Werror` (scripts `build.sh` de cada mod):

| Mod | Tamaño | Exports dinámicos | `NEEDED` | `GLIBC_*` |
| --- | --- | --- | --- | --- |
| `mod_control_panel.so` | 49 064 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |
| `mod_panel_keydiag.so` | 40 136 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |

Binarios fuera de git (`framework/mods/build/` está en `.gitignore`).

## 7. Prueba en gafas (para el humano) — 🟡 NO ejecutada aquí

Unidad: 2.ª G3 (`e3t_zv902`, fw `01.00.1600`, build `38460`). El loader de `main` ya incluye el
guard McTutorial (validado en gafas). **PowerShell como Administrador**, desde `<REPO_ROOT>`
(checkout principal, tras integrar esta rama). Usar una unidad revertida o limpia.

1. **Compilar el mod** (Git Bash o WSL, desde `<REPO_ROOT>`):
   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
     sh framework/mods/mods/control-panel/build.sh
   ```
   Resultado: `<REPO_ROOT>\framework\mods\build\mod_control_panel.so`. El harness exige también
   `<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so` (el loader de `main` con el guard McTutorial,
   compilado con el buildkit como en las pruebas anteriores); si no existe, `preboot` se detiene con
   `loader no encontrado`.
2. **Conectar las gafas por USB, encenderlas y abrir ADB + comprobar el estado:**
   ```powershell
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase enable-adb
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase status
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell getprop ro.build.version.incremental
   ```
   Continuar solo si sale `e3t_zv902`, `38460` y `uid=0`.
3. **Desplegar** loader + mod + flags (`control-panel-on` activa el mod; `control-panel-open` abre el
   panel una sola vez sin buscar el gesto; omítelo si quieres probar solo el 5D):
   ```powershell
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase preboot -Loader <REPO_ROOT>\framework\mods\build\libwtfg3_loader.so -Mods <REPO_ROOT>\framework\mods\build\mod_control_panel.so -Flags control-panel-on,control-panel-open
   ```
   No pongas a la vez `panel-keydiag-on` (el panel se desactiva si lo ve).
4. **Reiniciar físicamente** las gafas (mantener el botón de encendido, apagar, volver a encender)
   cuando el harness lo pida. Esperar a la vista FPV con todos los menús stock cerrados.
5. **Qué debe verse:**
   - Con `control-panel-open`: unos segundos tras el arranque (cuando el drawer stock lleva ≥250 ms
     cerrado) entra desde la derecha un **menú vertical con el aspecto de los menús DJI**: fondo
     temático, 3 filas con icono y texto — **Analog** (icono de transmisión), **Settings** (engranaje),
     **Info** (icono de estado) —, la primera con el **marco de foco** y el texto en **amarillo**. La
     UI stock queda a la izquierda.
   - Sin el flag: con los menús stock cerrados, pulsa el 5D hacia el lado que produce EW `208`.
   - **5D abajo/arriba**: el marco y el texto amarillo pasan de fila; en la última/primera no avanza más.
   - **OK (pulsar el 5D)**: no pasa nada visible (por ahora solo se registra en el log).
   - **Back**: el menú sale hacia la derecha y la UI stock vuelve a responder al 5D normalmente.
6. **Recoger logs** (reactiva ADB+permissive y vuelca logs, trazas y tombstones):
   ```powershell
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase verify
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell cat /data/local/tmp/wtfg3/control-panel.log
   ```
   Líneas esperadas (orden; `<ms>` variable):
   ```text
   I start: control-panel v0.2.0 pid=<pid>
   I flag: /data/local/tmp/wtfg3/control-panel-on present
   I force-open: /data/local/tmp/wtfg3/control-panel-open present
   I target: G3 build 38460 supported
   I bind: shared EW symbols verified
   I bind: mod EW symbols verified
   I bind: EwDoneViewport verified
   I slots: 3 installed (key, bsp, viewport), RELRO restored
   I ready: G3 EW bindings verified
   I gui: first EwBspKeyEventProcess pass root=CoreRoot
   I panel force-open: flag /data/local/tmp/wtfg3/control-panel-open
   I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing)
   I panel select: entry=1 label=Settings (log only)      (OK sobre "Settings")
   I panel detached                                        (Back)
   ```
   Fallos esperables y su significado: `bind: <símbolo> absent in libew_gls.so` +
   `disabled: required EW bindings absent` (un símbolo no casa: nada se adjunta);
   `panel menu build failed, detached` (falló la construcción: se quitó todo, UI stock intacta).
   Si el proceso se reinicia, guardar `control-panel.trace` y el tombstone que vuelca `verify`.
7. **Revertir** al terminar y reiniciar físicamente:
   ```powershell
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase revert
   ```

Pendiente 🟡: confirmar en gafas el aspecto (fondo del `Level2Menu` sin data source, anillo de
foco), que la reafirmación por pasada no produce parpadeo y la convivencia con la UI stock y el
compositor.

## Commits

| Hash | Asunto |
| --- | --- |
| `ab888e3` | `docs(panel-native-menu): abrir bitacora del menu lateral nativo` |
| `06fb0b0` | `docs(panel-native-menu): RE del patron de menu stock y ABI confirmada` |
| `6cdef0f` | `feat(control-panel): menu lateral derecho con clases de menu stock` |
| `3e57014` | `docs(panel-native-menu): implementacion, cifras host/NDK y prueba en gafas` |
| _(este)_ | `docs(panel-native-menu): tabla de commits y enlace en INDEX` |

## Resultado en gafas (10 dic, coordinador)

Revert -> preboot (loader de `main` con guard McTutorial + `mod_control_panel.so`, flags `control-panel-on` y `control-panel-open`) -> reinicio fisico -> verify.

- ✅ Arranque limpio: `loader start pid 979`, `mctutorial-guard: fresh-allocation armed`, `mod loaded: control-panel v0.2.0`, `boot marked clean after 30s`, sin crash.
- ✅ `panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing)`; navegacion y OK registrados (`panel select: entry=1 Settings`, `entry=0 Analog`, `entry=1 Settings`, `entry=2 Info`); Back -> `panel detached`; reapertura por gesto 3 veces mas.
- ❌ **Comportamiento a cambiar (observacion del usuario):** con nuestro panel abierto, el **menu original de la izquierda** no esta disponible. Causa: el panel es MODAL y consume las teclas del 5D mientras esta abierto. El framework de terceros, en cambio, **deja convivir** su menu derecho con el menu original izquierdo y con las barras superior e inferior de DJI.
- Siguiente: panel NO modal que aparezca junto al menu original (sin robarle teclas), con paso de foco izquierda/derecha entre ambos. Pendiente confirmar con el usuario la interaccion exacta del tercero.
- ❌ **Arriba/abajo invertidos** (observacion del usuario): la seleccion se mueve al reves del 5D. Hay que intercambiar el mapeo de EW 205/206 en la navegacion del panel.

### Corrección (10 dic, coordinador): menús direccionales y arriba/abajo

Modelo stock confirmado por el usuario: **nunca hay dos menús a la vez** y son direccionales. El menú original izquierdo abre con 5D derecha o centro y cierra con izquierda; el menú derecho del framework de terceros abre con 5D izquierda y cierra con derecha.

- ✅ `control_panel_runtime.c`: `WTF-G3_UP_KEY=206`, `WTF-G3_DOWN_KEY=205` (arriba/abajo corregidos); el 5D derecha (`207`) ahora **cierra** el panel igual que Back. La pulsación que cierra se consume, así que la siguiente derecha/centro va a stock y abre el menú izquierdo de DJI.
- ✅ Tests host actualizados (navegación con 206/205, cierre por 207 y siguiente 207/209 a stock): 20/20 normal y con `SANITIZE=1`. Build NDK con único export `wtfg3_mod_entry`.
- Pendiente: confirmar en gafas.

### Mapa FISICO del 5D confirmado en gafas (10 dic)

| EW | Boton fisico | Uso en el panel |
| --- | --- | --- |
| 205 | abajo | bajar seleccion |
| 206 | arriba | subir seleccion |
| 207 | **izquierda** | abrir nuestro panel derecho |
| 208 | **derecha** | cerrar nuestro panel; cerrado, va a stock y abre el menu izquierdo de DJI |
| 209 | centro | OK (cerrado: stock) |
| 201 | Back | cerrar |

- ❌ Antes se suponia 208 = izquierda (por la etiqueta Linux `KEY_LEFT` del mapeo); en gafas, el boton derecho (208) abria nuestro panel y el izquierdo no hacia nada. Corregido: `WTF-G3_OPEN_KEY=207`, `WTF-G3_RIGHT_KEY=208`; tests 20/20 normal y ASan.

## 9. Señal "hay un menú stock abierto" (10 dic, agente de este frente)

**Problema observado en gafas.** Con el menú principal izquierdo de DJI abierto, pulsar 5D izquierda
(`207`) abría nuestro panel en lugar de dejar que DJI cerrara el suyo. `stock_closed_250` solo ve los
cajones (`DuDrawerContainer`), y `wtfg3_create` solo rechaza un modal en `CoreRoot+176`. El menú
principal no es modal: se presenta como *diálogo* EW en una capa propia.

Rama: `worktree-agent-a45e242309f3788ce` (worktree desde `main`). RE estática con `llvm-objdump`,
`llvm-nm` y `llvm-readelf` (NDK r25c) sobre `captures/full-dump-20261204-160932/system/lib64/libew_gls.so`
(Build ID `54323da7526004b9e5c3d75d172539e5`, solo lectura). Las salidas de desensamblado quedan fuera
del repositorio, en `%TEMP%`.

### 9.1 RE estática (38460)

- ✅ **La raíz GUI es la aplicación FPV.** Las únicas subclases de `__vmt_CoreRoot` son
  `__vmt_DuFPVApplication @ 0x6c6e438` y `__vmt_ZV902Application @ 0x6c90d10`, que deriva de la anterior.
  La cadena de ancestros se lee en `vmt+16` (relocaciones `R_AARCH64_ABS64`).
- ✅ **Capas de `DuFPVApplication`** (objetos embebidos; los `__Init` se llaman en `DuFPVApplication__Init @ 0x8560fc`):

  | Offset en la raíz | Clase | Papel |
  | --- | --- | --- |
  | `+0x5bf8` | `DuOSDView` (`MxLayerLayer`) | capa base FPV/OSD |
  | `+0x1cae8` | `DuNotificationViewView` | notificaciones |
  | `+0x1dfb0` | `MxLayerLayer` | **capa de menús**: `MxBindableMenuController_OnSetOwner(gMenuController, raíz+0x1dfb0)` en `DuFPVApplication_subInit @ 0x859b08` |
  | `+0x1e2c8` | `DuMenuEntranceMenuEntranceLayer` | entrada por borde |
  | `+0x1f1d8` | `MxLayerLayer` | capa de diálogos (`MxDialogDialogController_OnSetOwner` en `0x859b2c`) |
  | `+0x1f4f0` | `DuDrawerContainer` (`MxLayerLayer`) | cajones arriba/abajo |
  | `+0x201b0` | `DuNotificationViewHintWindowView` | ventanas de aviso |
  | `+0x20600` | `DuGlobalDialogsGlobalDialogLayer` | diálogos globales |

- ✅ **Los menús son diálogos de la capa de menús, no modales.** `MxBindableMenuController_PopUp @ 0x777684`
  crea el menú y llama `CoreGroup__PresentDialog(controller.Owner [+32], menu, …)`. La pila de diálogos
  vive en `CoreGroup+128`, con el diálogo en `ctx+32` y el siguiente en `ctx+40`. Lo muestran
  `CoreGroup_FindCurrentDialog @ 0x721270` y `CoreGroup_PresentDialog @ 0x721c2c`. `CoreRoot+176` no
  interviene, y por eso `wtfg3_create` no lo veía.
- ✅ **El foco del 5D lo decide la aplicación por capas.** `MxLayerLayer.Active` es el byte `+785`
  (`MxLayerLayer_OnGetActive @ 0x95bf94`). `DuFPVApplication_addLayerActivityObservers @ 0x8589fc`
  observa `Active` de las capas `+0x5bf8`, `+0x1cae8`, `+0x1dfb0`, `+0x1f1d8`, `+0x201b0`, `+0x20600` y
  `+0x1f4f0`. Cada cambio dispara el slot `DuFPVApplication_updateFocus @ 0x8583fc` (GOT `0x6cb7fb0`).
  Esa función asigna `CoreGroup.Focus` de la raíz (`+152`, escrito por `CoreGroup_OnSetFocus @ 0x720f7c`)
  a la primera capa activa en este orden: diálogo global `+0x20600`, aviso `+0x201b0`, cajones `+0x1f4f0`,
  diálogos `+0x1f1d8`, **menús `+0x1dfb0`**, `DuOSDView +0x5bf8`. Si ninguna está activa, deja `NULL`.
- ✅ **El propio stock usa esta prueba como "interfaz limpia".** `DuFPVApplication_onCursorKey @ 0x8579b8`
  solo procesa la tecla si `raíz.Focus == raíz+0x5bf8` (`ldr x8,[x20,#152]` y `cmp` con `x20+23544`).
  En ese caso la reenvía a `DuDrawerContainer_OnCursorKey`.
  `DuFPVApplication_eventEnterMenu @ 0x858ca4` toma `Active` de la capa de menús (`+0x1e2c1`) como
  "menú visible".
- ✅ El despacho de teclas va de `DuFPVApplication_DispatchEvent @ 0x85860c` (manejadores de sistema en
  `+1200`) a `CoreRoot_DispatchEvent` y sigue la ruta de foco. Un diálogo de la capa de menús solo
  recibe el 5D si la raíz enfoca esa capa.
- ❌ **`MxBindablegMenuController.Active` (`+56`) descartado como señal.** `PopUp` lo pone a 1 y
  `onExit`/`DismissAllMenus` lo ponen a 0. Pero `MxBindableMenuController_AddMenuInGroup @ 0x777c08`
  también lo pone a 1, y lo llaman `DuOSDView_Init`, `DuOSDView_initFancyMode` y otras páginas en el
  arranque. Podría quedar a 1 de forma permanente, y entonces el panel no se abriría nunca.
- ❌ El `CoreRoot_BeginModal`/`EndModal` de nuestro panel no escribe `raíz+152`. Solo hace llamadas
  virtuales `vmt[+152]`, así que no interfiere con la señal.

### 9.2 Señal elegida

**Interfaz limpia ⇔ `raíz.Focus (+152) == raíz + 0x5bf8 (DuOSDView)`.** Es la misma condición que usa
`DuFPVApplication_onCursorKey`. La señal cubre el menú principal izquierdo, los submenús (misma capa),
los cajones, los diálogos, los avisos y los diálogos globales. Cuesta un `EwCastObject` de la raíz, dos
lecturas y una comparación, sin recorrer el árbol.

Lectura sin desreferenciar nada no verificado:
1. `EwCastObject(raíz, __vmt_DuFPVApplication) == raíz`. La raíz ya llega validada como `CoreRoot`.
2. La palabra en `raíz+0x5bf8` debe ser **exactamente** `__vmt_DuOSDView`, comparada como valor sin
   llamar a `EwCastObject`, y `Owner (+48)` de esa capa debe ser la raíz. Así se valida el layout en
   tiempo de ejecución.
3. `raíz+152`: si vale `raíz+0x5bf8`, el resultado es `BASE` (limpia). Cualquier otro valor, incluido
   `NULL`, es `OVERLAY`, y el foco no se desreferencia.
4. Si algo no casa (símbolo ausente, otra clase de raíz u otro layout), el resultado es `UNKNOWN`.

El panel **solo abre** con `207` (o con `control-panel-open`) si se cumplen `stock_closed_250`, `BASE`
y la ausencia de modal en `CoreRoot+176`. `OVERLAY` y `UNKNOWN` dejan la tecla a stock.

🟡 Pendiente en gafas: confirmar que con el menú izquierdo abierto el foco pasa a `raíz+0x1dfb0` (el
log lo dirá) y que con la interfaz limpia vale `raíz+0x5bf8`. 🟡 Build `32055` (1400): offsets sin
verificar porque no hay volcado. La validación en tiempo de ejecución (paso 2) devuelve `UNKNOWN` (no
abre) si el layout no casa.

### 9.3 Implementación ✅ (host y NDK; 🟡 pendiente en gafas)

- **Ruta compartida** (`framework/mods/ew_panel_ew.{c,h}`):
  - `wtfg3_ew_panel_focus_bind()` resuelve `__vmt_DuFPVApplication` y `__vmt_DuOSDView` con la
    verificación de segmento de siempre. Es opcional: solo la llama quien la necesita, así que
    `panel-keydiag` no cambia (ni su arranque ni sus logs).
  - `wtfg3_ew_panel_stock_focus(root, &focus)` devuelve `UNKNOWN`, `BASE` u `OVERLAY` según §9.2. No
    recorre el árbol ni desreferencia el foco. El layout se valida por valor: la palabra 0 de
    `raíz+0x5bf8` debe ser exactamente `__vmt_DuOSDView` (`0x6c3bb88`, el que `DuOSDView__Init @ 0x7dfeec`
    escribe en `[obj]` en `0x7e0640`) y `Owner` debe ser la raíz. Sin cambios en el escaneo de cajones,
    en el diferido de arranque, en los slots ni en `mctutorial_guard.h`.
- **Runtime** (`control_panel_runtime.{c,h}`): `wtfg3_panel_ops.stock_clear(root)` es una segunda puerta.
  Se consulta justo antes de abrir y solo tras `WTF-G3_STOCK_CLOSED_250`, tanto con `207` como con el
  force-open. Si devuelve `false`, la tecla **no se consume**: `207` va a stock y DJI cierra su menú. Su
  liberación y sus repeticiones también van a stock. La navegación con el panel abierto no cambia.
- **Mod** (`control_panel.c`, v`0.2.1`):
  - `wtfg3_bind` exige además `wtfg3_ew_panel_focus_bind()`; si falta, el mod no se activa (stock).
  - `wtfg3_stock_clear` abre solo con `BASE`.
  - En cada pasada, el frame registra **una línea por cambio** de foco: `stock focus: clean
    (DuOSDView (base))`, `stock focus: stock overlay (menu layer (DJI menus))`, `… (DuDrawerContainer)`,
    `… (none)`, `root+0x…` o `stock focus: unknown (unreadable)`. El coste por pasada es un cast y tres
    cargas.
  - Cada `207` rechazado registra `panel open refused: <tipo> (<capa>), key left to stock`. El
    force-open pendiente reintenta en silencio.
- ✅ Compilado (NDK, `llvm-objdump` de `wtfg3_ew_panel_stock_focus`): lee `[x20,#23544]` (=`0x5bf8`,
  comparado con la vmt), `[x20,#23592]` (Owner) y `[x20,#152]` (Focus). Ninguna otra lectura.

### 9.4 Verificación host ✅

WSL, `cc` 15.2: `sh framework/mods/mods/control-panel/test_host.sh` da **22/22 PASS** (antes 20/20), y
con `SANITIZE=1` (ASan+UBSan) también **22/22 PASS**. Grupos nuevos:

- `PASS: stock menu/popup open leaves 207 to stock, unreadable focus fails safe, clean UI opens`. Casos:
  - Con foco en la capa de menús, `207` (pulsación, repetición y liberación) y `205`/`209` van a
    stock, sin adjuntar nada ni crear objetos. Se registra un rechazo por pulsación y un cambio de foco
    por transición.
  - Con foco en cajones, diálogos, aviso, diálogo global o `NULL`, también se rechaza.
  - Con `UNKNOWN` no se abre.
  - El force-open espera a que la interfaz esté limpia, sin registrar nada mientras espera.
  - Con foco limpio pero el cajón en `CLOSED_WAIT`, no se abre.
  - Con la interfaz limpia, el panel abre (menú completo) y cierra con `208`.
  - Si falla `wtfg3_ew_panel_focus_bind`, `wtfg3_bind` falla.
- `PASS: stock focus reads DuOSDView as clean, any other layer as overlay, fails closed on layout`. Es
  la función real de `ew_panel_ew.c` sobre objetos falsos con vmt y ancestro en `+16`, como
  `EwCastObject`. Casos:
  - Sin resolver da `UNKNOWN` y registra `bind: __vmt_DuFPVApplication absent`.
  - La raíz `ZV902Application` (derivada) con foco en la base da `BASE`, con un solo cast.
  - Un foco en la capa de menús o `NULL` da `OVERLAY`.
  - Un foco `0x10` da `OVERLAY` sin desreferenciarlo (ASan limpio).
  - Una raíz `CoreRoot` simple, una base con una vmt derivada u otra clase, un `Owner` distinto o
    `wtfg3_cast` ausente dan `UNKNOWN`.

### 9.5 Build NDK r25c ✅

`aarch64-linux-android28-clang`, `-Wall -Wextra -Werror`:

| Mod | Tamaño | Exports dinámicos | `NEEDED` | `GLIBC_*` |
| --- | --- | --- | --- | --- |
| `mod_control_panel.so` | 52 584 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |
| `mod_panel_keydiag.so` | 41 064 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |

### 9.6 Harness ✅

`framework/install/Test-LoaderOnHardware.ps1`: `Clear-State` (que usan `preboot` y `reset`) y
`Phase-Revert` borran ahora `/data/local/tmp/wtfg3/*-open` además de `*-on`. Antes, un
`control-panel-open` olvidado reabría el panel en el siguiente arranque. `preboot` lo vuelve a crear
solo si va en `-Flags`, porque se borra antes de `Phase-PushMods`. El parser de PowerShell no da errores.

### 9.7 Prueba en gafas (para el humano) — 🟡 no ejecutada aquí

Unidad: 2.ª G3 (`e3t_zv902`, fw `01.00.1600`, build `38460`). La prueba se hace desde
`<REPO_ROOT>` **después de integrar esta rama en `main`**.

0. **Compilar** (Git Bash, en `<REPO_ROOT>`):
   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
     sh framework/mods/mods/control-panel/build.sh
   ```
   Hace falta también `framework\mods\build\libwtfg3_loader.so`, el loader de `main` con el guard
   McTutorial, igual que en las pruebas anteriores.
1. **Abrir PowerShell como Administrador** y preparar la sesión:
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
   $adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   ```
2. **Dejar la unidad limpia.** Conectar las gafas por USB y encenderlas.
   ```powershell
   & $test -Phase revert
   ```
   Reiniciarlas **físicamente**: mantener pulsado el botón de encendido hasta que se apaguen y volver a
   encenderlas. Así se elimina el `control-panel-open` que quedó de la prueba anterior.
3. **Comprobar la unidad:**
   ```powershell
   & $test -Phase status
   & $adb shell getprop ro.build.version.incremental
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   Continuar solo si salen `e3t_zv902`, `38460` y `uid=0`, y si **no** aparece `control-panel-open`.
4. **Desplegar** el loader y el mod con la bandera `control-panel-on`, **sin** `control-panel-open`:
   ```powershell
   & $test -Phase preboot -Loader '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so' -Mods '<REPO_ROOT>\framework\mods\build\mod_control_panel.so' -Flags 'control-panel-on'
   ```
5. **Reiniciar físicamente** y esperar a la vista FPV con todos los menús cerrados.
6. **Escenarios** (anotar qué se ve en cada uno):
   1. **Interfaz limpia.** Pulsa 5D **izquierda**: nuestro menú entra por la derecha. Pulsa 5D
      **derecha**: sale.
   2. **Menú de DJI abierto.** Pulsa 5D **derecha** (o centro): se abre el menú izquierdo de DJI.
      Pulsa 5D **izquierda**: debe cerrarse el menú de DJI, como en stock, y **nuestro panel no debe
      aparecer**. Repítelo dos veces. Repítelo también dentro de un submenú (entra en uno con
      centro/derecha; izquierda debe volver atrás o cerrar como siempre, nunca abrir nuestro panel).
   3. **Vuelta a limpio.** Con el menú de DJI ya cerrado, espera 1 s y pulsa **izquierda**: se abre
      nuestro panel. Ciérralo con **derecha**.
   4. **Cajón.** Abre un cajón con 5D **arriba** o **abajo**. Con el cajón abierto, pulsa
      **izquierda**: decide stock y nuestro panel no aparece. Cierra el cajón, espera 1 s y pulsa
      **izquierda**: se abre nuestro panel.
7. **Recoger logs:**
   ```powershell
   & $test -Phase verify
   & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
   ```
   Líneas esperadas (el orden depende de los escenarios):
   ```text
   I start: control-panel v0.2.1 pid=<pid>
   I bind: mod EW symbols verified
   I stock focus: clean (DuOSDView (base))
   I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing)   (6.1)
   I stock focus: stock overlay (menu layer (DJI menus))                                                (6.2, al abrir el menú de DJI)
   I panel open refused: stock overlay (menu layer (DJI menus)), key left to stock                       (6.2, izquierda)
   I stock focus: clean (DuOSDView (base))                                                              (6.2, al cerrarse)
   I stock focus: stock overlay (DuDrawerContainer)                                                     (6.4)
   ```
   Cómo leerlas:
   - `stock focus: unknown (unreadable)` de forma permanente indica que el layout no casa: el panel
     nunca abre (comportamiento stock). Hay que enviar el log.
   - `stock focus: clean` con el menú de DJI abierto refuta la hipótesis. Hay que enviar el log.
   - Un foco en `root+0x…` sin nombre es otra capa stock; hay que anotar qué estaba en pantalla.
8. **Opcional: force-open.** Repite los pasos 4 y 5 con `-Flags 'control-panel-on','control-panel-open'`.
   El panel debe abrirse una sola vez tras el arranque, y solo con la interfaz limpia. Si al arrancar
   está abierto un menú de DJI, espera a que se cierre.
9. **Revertir** y reiniciar físicamente:
   ```powershell
   & $test -Phase revert
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   Tras el revert no debe quedar ningún `*-on` ni `*-open`.

Pendiente 🟡 tras la prueba:
- Confirmar los offsets de foco en gafas.
- Decidir si el panel abierto debe cerrarse solo cuando aparezca un diálogo global de stock (por
  ejemplo, batería). Hoy el panel modal sigue abierto y solo se registra el cambio de foco.
- Build `32055` sin verificar.

### 9.8 Resultado en gafas ✅ (10 dic, coordinador)

Prueba de Felipe con `control-panel` v0.2.1 en la G3 de pruebas (fw1600, build 38460). Log
completo en la salida de `-Phase verify` (`/data/local/tmp/wtfg3/control-panel.log`).
**Funcionó en todos los escenarios.**

- ✅ La señal de foco sigue la interfaz real:
  - `clean (DuOSDView (base))` con la interfaz limpia;
  - `stock overlay (menu layer (DJI menus))` con el menú izquierdo de DJI;
  - `stock overlay (dialog layer)` con un diálogo;
  - `stock overlay (DuDrawerContainer)` con un cajón;
  - al arrancar, `stock overlay (none)` durante unos 500 ms, que pasa a `clean`.
- ✅ Hubo 7 `panel open refused: stock overlay (menu layer (DJI menus)), key left to stock`.
  Con el menú de DJI abierto, la izquierda va a DJI y lo cierra.
- ✅ Hubo 9 aperturas con la interfaz limpia, con su cierre, y la navegación
  Analog/Settings/Info funcionó.
- ✅ Sin cuelgues ni pantalla negra: `boot marked clean after 30s`, la traza quedó en
  `stage=idle` (148 teclas) y el guard de McTutorial estaba armado.
- 🟡 El escaneo de cajones sigue chocando a veces con el límite de 3 ms
  (`scan time-limit`, como mucho 2 de 3 seguidos). No llegó a desactivarse. Desde que
  existe la señal de foco ya no es crítico.
- 🟡 **Observación de Felipe:** con nuestro panel abierto **no suena el pitido del 5D**, y
  vuelve al cerrarlo. Es coherente con que el panel consume las teclas, de modo que stock
  no las procesa y no reproduce su sonido. El framework de terceros separa sus sonidos de
  los de DJI (ver la memoria del proyecto sobre los ajustes de goggles-ui). Pendiente:
  reproducir el clic nosotros mismos.

### Commits (§9)

| Hash | Asunto |
| --- | --- |
| `685f509` | `docs(panel-native-menu): RE de la senal de menu stock abierto (foco de DuFPVApplication)` |
| `65a517f` | `feat(control-panel): abrir solo con la UI stock limpia (foco en DuOSDView)` |
| `03f654e` | `fix(install): revert y clear-state borran las banderas de un solo uso (*-open)` |
| _(este)_ | `docs(panel-native-menu): implementacion, cifras host/NDK y prueba en gafas de la senal de foco` |
