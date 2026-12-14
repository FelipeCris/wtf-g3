# control-panel v0.3.1: apertura independiente del escaneo de cajones y escaneo que no puede tirar `dji_glasses`

> **Fecha:** 2026-12-10 · **Objetivo:** `e3t_zv902` (DJI Goggles 3), fw `01.00.1600` build `38460`
> (`01.00.1400` build `32055` solo por gate).
> **Rama:** `worktree-agent-a81535b8c8a03bde2` (worktree desde `main` `c032d22`) · **Tipo:** análisis de
> código + implementación + pruebas host (sin hardware).
> **Certeza:** `✅ Confirmado` (ruta/símbolo/línea) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

Bitácora propia de este frente. Parte del resultado en gafas de v0.3
([`CONTROL_PANEL_V03.md` §8](CONTROL_PANEL_V03.md#8-resultado-en-gafas-2026-12-10-coordinador)), de la
señal de foco ([`CONTROL_PANEL_NATIVE_MENU.md` §9](CONTROL_PANEL_NATIVE_MENU.md#9-señal-hay-un-menú-stock-abierto-10-dic-agente-de-este-frente))
y del presupuesto del recorrido ([`PANEL_SCAN_BUDGET_SOL.md`](PANEL_SCAN_BUDGET_SOL.md)).

## 0. Objetivo

1. La apertura (tecla `207` y `control-panel-open`) depende de la señal de foco: foco legible y limpio
   abre; foco ilegible no abre (fail-closed). El escaneo de cajones no puede impedir la apertura ni
   apagado, ni apagado por el modo seguro, ni sin resolver.
2. El escaneo de cajones no puede tirar `dji_glasses`: no se escanea con nuestro panel abierto y, si ya
   no aporta nada a la apertura, pasa a diagnóstico opcional, apagado por defecto.
3. Sin cambios en la señal de foco, la regla direccional, la cascada, los ajustes A/B, el clic ni
   `mctutorial_guard.h`.

## 1. Fuentes

| Evidencia | Ruta |
| --- | --- |
| Resultado en gafas de v0.3 (resumen del coordinador; el log crudo no está en el repositorio) | `docs/temas/CONTROL_PANEL_V03.md` §8 |
| Señal de foco validada en gafas | `docs/temas/CONTROL_PANEL_NATIVE_MENU.md` §9.8 |
| Recorrido, diferido, fail-safe por traza | `framework/mods/ew_panel_ew.c` |
| Traza (`*.trace`) y etapas | `framework/mods/ew_panel_log.{c,h}` |
| Puerta de apertura y pila | `framework/mods/mods/control-panel/control_panel_runtime.{c,h}` |
| Mod (foco, force-open, hooks) | `framework/mods/mods/control-panel/control_panel.c` |
| Crash-guard del loader (`crashes=`) | `framework/mods/loader/loader.c`, `loader_config.h` (`WTF-G3_SURVIVE_S 30`, `WTF-G3_CRASH_WINDOW_S 120`) |

## 2. Bitácora

- ✅ Lectura de `AGENTS.md`, `HANDOFF.md`, `INDEX.md`, `CONTROL_PANEL_V03.md` (§8),
  `CONTROL_PANEL_NATIVE_MENU.md` (§9) y `PANEL_SCAN_BUDGET_SOL.md`.
- ✅ Línea base host (WSL Ubuntu, `cc` 15.2, código de `main` `c032d22`): `test_host.sh` **28/28 PASS**.

### 2.1 Defecto 2 confirmado en el código: la apertura depende del escaneo ✅

- ✅ `wtfg3_ew_panel_start` (`ew_panel_ew.c`, rama de `wtfg3_trace_ended_in_hook`) pone
  `wtfg3_scan_enabled = false` si la traza anterior terminó en una etapa propia (`bsp`, `scan`, `census`,
  `frame`, `key`, `teardown`), y también si la traza no se puede abrir.
- ✅ Con el escaneo apagado, `wtfg3_sample` deja `info.result = WTF-G3_SCAN_OFF`, contenedor nulo y
  `wtfg3_stock_update(..., container = 0, ...)` devuelve `WTF-G3_STOCK_UNKNOWN` en cada pasada. Ese valor
  es el que reciben `hooks->key` (`wtfg3_key_hook`) y `wtfg3_ew_panel_stock_state()`.
- ✅ `wtfg3_panel_key` y `wtfg3_panel_open_forced` (`control_panel_runtime.c`) exigen
  `stock == WTF-G3_STOCK_CLOSED_250` antes de consultar `ops->stock_clear`. Con `UNKNOWN` permanente, ni
  `207` ni `control-panel-open` pueden abrir en todo el arranque, y la tecla no se consume (por eso
  no hay `key sound ew=207`). Coincide con el arranque C de §8: ni `panel attached` ni `key sound ew=207`,
  con `stock focus: clean` presente.
- ✅ Lo mismo ocurre sin modo seguro cuando el escaneo no resuelve: el diferido de arranque
  (32 pasadas y 1000 ms), cada corte por tiempo (`retry in 100/200 ms`), la suspensión tras 3 cortes
  seguidos y cualquier resultado distinto de `found` (p. ej. `budget-2048`, `duplicate`) dejan
  `UNKNOWN` y bloquean la apertura.

### 2.2 Defecto 1: causa probable de la caída en `stage=scan` 🟡

Qué dice la evidencia disponible:

- ✅ La traza es un archivo `MAP_SHARED` escrito solo por el hilo GUI. `stage=scan` dice que el **hilo
  GUI** estaba dentro de `wtfg3_sample` (recorrido o lecturas de distancia) en la última escritura que
  llegó al disco. No identifica el hilo que murió: en la caída de primer arranque el tombstone mostró
  el hilo `McTutorialState` con la traza en `stage=idle` (`PANEL_KEYDIAG_FIRSTBOOT_SOL.md`).
- ✅ `crashes=1` lo cuenta el crash-guard (`wtfg3_crash_guard_step`) cuando el `main` anterior no se marcó
  limpio (no llegó a los 30 s de `WTF-G3_SURVIVE_S`) y el arranque actual empieza dentro de 120 s. Implica
  que el proceso de B murió en sus primeros 30 s desde el inicio del loader, cuando los recorridos
  apenas llevaban segundos armados. 🟡 Un apagado físico en esa ventana produce el mismo
  `crashes=1`; §8 no registra tombstone ni `ew_wdg_anr` de esa muerte, así que no se puede
  distinguir un fallo de un corte.
- ✅ El censo con la cascada abierta subió a 1 280 nodos (1 073–1 155 sin panel) y el escaneo llegó al
  corte de 3 ms muchas veces (3 000–4 592 µs). Con una muestra cada 50 ms, el hilo GUI pasa hasta un
  ~9 % del tiempo dentro del recorrido mientras el panel está abierto, frente a ~2 % antes.

Qué se descarta o se confirma con el código:

- ❌ **Nodos de nuestra cascada a medio construir o destruir.** El recorrido y la construcción corren en
  el mismo hilo GUI y nunca se intercalan: en `wtfg3_bsp_hook` el escaneo (`wtfg3_sample_settled`) termina
  antes de `hooks->frame` (que hace `push`/`pop`/`destroy` vía `wtfg3_panel_tick`), y en `wtfg3_key_hook`
  termina antes de `hooks->key`. Cuando el recorrido empieza, cada nivel ya está completo o ya se quitó
  con `CoreGroup_Remove`.
- ❌ **Punteros obsoletos guardados por el escaneo.** Entre pasadas solo se guardan `wtfg3_sampled_root` y
  `wtfg3_observer.root/container` como `uintptr_t`, que se comparan y nunca se desreferencian. Cada
  recorrido parte de la raíz viva del contexto GUI.
- ✅ **Coste del recorrido.** `CoreGroup_GetViewAtIndex` (38460 `0x7224a8`) recorre la lista de hijos
  desde el primero en cada llamada (`group+96`, `view+32`), así que un grupo de k hijos cuesta O(k²)
  (`CONTROL_PANEL_IMPL_SOL.md`). El corte cooperativo solo se comprueba entre llamadas EW: una llamada
  en curso puede pasarse (el exceso medido llega a ~1,6 ms sobre los 3 ms).
- 🟡 **Causa probable (sin pila que la confirme):** el recorrido completo del árbol en cada muestra
  multiplica la exposición del hilo GUI a cualquier estado del árbol que no sea coherente en ese
  momento (un objeto EW liberado por otro camino, una lista de hijos que otro hilo de DJI toque fuera
  del bucle GUI), y la cascada abierta multiplica por 3–4 el tiempo dentro del recorrido. Las alternativas
  compatibles son una muerte en otro hilo que coincidió con el hilo GUI en `scan`, o un apagado en
  los primeros 30 s. Ninguna se puede confirmar sin tombstone.
- ✅ **Conclusión de diseño:** el arreglo no depende de cuál de las tres sea la causa. Si el escaneo no
  corre (apagado por defecto) o no corre con el panel abierto, la exposición desaparece; y si el modo
  seguro lo apaga, la apertura ya no depende de él.

### 2.3 Decisión 1: la puerta de apertura es el foco ✅

- ✅ **Decisión:** se **quita el requisito de `WTF-G3_STOCK_CLOSED_250`** y el estado de cajones pasa a
  ser un veto solo con evidencia positiva. En `control_panel_runtime.c` (`wtfg3_drawers_allow`):
  `UNKNOWN` (escaneo apagado, modo seguro, pausado, diferido o sin resolver) y `CLOSED_WAIT` **no
  bloquean**; solo `WTF-G3_STOCK_OPEN` (un recorrido que terminó a tiempo y vio una distancia ≠ 0)
  veta. La consulta al foco va primero, así que los rechazos por foco se siguen registrando
  (`panel open refused: …`) igual que en v0.2.1/v0.3.
- ✅ **Justificación con la evidencia de §8 y §9.8:**
  - La señal de foco ya cubre los cajones: con un cajón abierto el foco de la raíz pasa a
    `DuDrawerContainer` (`stock focus: stock overlay (DuDrawerContainer)`, validado en gafas en v0.2.1 y
    presente en el arranque C de v0.3 con el escaneo apagado). `DuFPVApplication_updateFocus` da el
    foco a los cajones antes que a la capa base (§9.1).
  - El mismo arranque C muestra que el foco funciona sin escaneo (`clean`, `menu layer`,
    `dialog layer`, `DuDrawerContainer`), y que exigir `CLOSED_250` deja el panel muerto todo el
    arranque.
  - Exigir un valor que solo produce un diagnóstico opcional convierte cualquier fallo del diagnóstico
    en un fallo de la función. El sentido fail-closed se mantiene donde importa: **foco ilegible
    (`UNKNOWN`) no abre** con ningún estado de cajones.
  - Se conserva el veto `OPEN` porque, si el diagnóstico está activo y vio un cajón abierto, abrir el
    panel encima no aporta nada y el coste de no abrir es una pulsación más.
- ✅ Cambio idéntico en `wtfg3_panel_open_forced` (`control-panel-open`).
- ✅ **Prueba de regresión:** bloque `v0.3.1 open gate` en `test_control_panel.c`: con `UNKNOWN` y foco
  limpio, `207` abre y la barra se construye; con `CLOSED_WAIT` también; con foco ilegible no abre
  con ningún estado (4 rechazos `unknown (unreadable)`); el force-open espera a un foco legible y abre
  una vez. ✅ Compilado contra el `control_panel_runtime.c` anterior, el test **falla** en la primera
  apertura con `UNKNOWN` (`test_control_panel.c:1445`), que es el defecto de §8. Con el arreglo,
  host WSL **29/29 PASS**.
- ✅ Casos previos adaptados: los que usaban `CLOSED_WAIT` como "no abre" (cambio de raíz, force-open,
  "drawers still gate") usan ahora `OPEN`.

### 2.4 Decisión 2: escaneo opcional, apagado por defecto y en pausa con el panel abierto ✅

- ✅ **Decisión:** en `control-panel` el escaneo de cajones (recorrido + censo) pasa a ser un
  **diagnóstico opcional, apagado por defecto**. Se activa con la bandera
  `/data/local/tmp/wtfg3/control-panel-scan-on` y, cuando está activo, **no corre mientras nuestro panel
  está adjunto** (barra, cascada y deslizamiento de cierre incluidos).
- ✅ **Justificación:**
  - Tras §2.3 el escaneo ya no aporta nada a la apertura: la señal de foco cubre cajones, menús,
    diálogos y avisos con un cast y tres lecturas por pasada, sin recorrer el árbol.
  - Sin escaneo desaparece la exposición que señala la traza (`stage=scan`) y el coste O(k²) por grupo
    en el hilo GUI, con o sin cascada, sea cual sea la causa exacta de §2.2.
  - Con el diagnóstico activo, la pausa evita el caso medido en §8 (1 280 nodos, cortes de 3–4,6 ms):
    el recorrido nunca visita nuestras vistas ni crece con la cascada. La pausa descarta la
    observación (`UNKNOWN`), que con §2.3 ya no bloquea la apertura.
  - `panel-keydiag` conserva el escaneo (su función es registrar `stock_closed_250` con cada tecla), sin
    cambios de comportamiento.
- ✅ **Mecanismo en el código compartido** (`ew_panel_ew.{c,h}`), sin tocar la señal de foco, el diferido,
  los cortes por tiempo, los slots ni `mctutorial_guard.h`:
  - `wtfg3_ew_panel_hooks.drawer_scan` (opt-in): `wtfg3_ew_panel_start` fija `wtfg3_scan_enabled` con ese valor
    **antes** del fail-safe de la traza, que solo puede apagarlo. Sin pedirlo: una línea
    `drawer: walks off (opt-in diagnostic not requested)` y ningún recorrido en toda la sesión.
  - `wtfg3_ew_panel_hooks.walks_paused` (opcional, hilo GUI): `wtfg3_sample_settled` lo consulta justo antes
    de cada recorrido; si devuelve `true`, no hay escaneo ni censo, la observación se borra
    (`UNKNOWN`) y se registra cada transición (`drawer: walks paused by the mod` / `drawer: walks resumed`).
  - `control-panel`: `walks_paused` devuelve `wtfg3_panel.group != NULL`; `drawer_scan` sale de la bandera.
    Línea de arranque: `drawer scan: <bandera> present|absent (diagnostic on, paused while the panel is
    attached|diagnostic off; open gate = stock focus)`.

## 3. Verificación host ✅

WSL Ubuntu, `cc` 15.2.0: `sh framework/mods/mods/control-panel/test_host.sh` → **32/32 PASS** (antes 28);
con `SANITIZE=1` (ASan+UBSan) → **32/32 PASS**. `test_panel_scan` enlaza ahora también
`control_panel_runtime.c` (`-I.` en `test_host.sh`). Grupos nuevos o ampliados:

- `test_control_panel.c` → `PASS: v0.3.1 open gate: …`: escaneo apagado/modo seguro/sin resolver
  (`UNKNOWN`) o `CLOSED_WAIT` con foco limpio **abre**; foco ilegible **no abre** con ningún estado;
  `OPEN` observado veta; el force-open espera un foco legible y abre una vez; `wtfg3_walks_paused()` es
  `true` con la barra, con un nivel de cascada y durante el cierre, y `false` tras soltar el grupo.
- `test_panel_scan.c` (código real de `ew_panel_ew.c` + runtime real del panel con vistas simuladas):
  - `PASS: drawer walks are opt-in; …`: sin `drawer_scan`, línea `walks off` y `wtfg3_scan_enabled = false`
    aunque la traza anterior esté limpia.
  - `PASS: v0.3.1 fail-safe turned the scan off; a clean focus still opens the panel, …`: **reproduce el
    defecto de §8 por los hooks reales**: traza previa `stage=scan` → `fail-safe: drawer scan disabled`
    → pasadas BSP asentadas → `207` llega por `wtfg3_key_hook` con `UNKNOWN`, se consume (`-1`) y el panel
    se adjunta; navegación en cascada y cierre; con foco ilegible la tecla va a stock (`0`). Cero
    llamadas al recorrido y a las distancias.
  - `PASS: v0.3.1 no drawer walk or census while the panel is attached, resumed after`: con el escaneo
    pedido, tras abrir no hay ni una llamada más a `CoreGroup_GetViewAtIndex` simulado, ni lecturas de
    distancia, ni censo (pasados 5 s) durante tres entradas/salidas de cascada; al cerrar se reanuda
    y vuelve a `CLOSED_250`. ✅ **Mutante:** con la pausa anulada (`wtfg3_pause_walks() && 0`) el test falla
    en `child_calls == walked`.
  - `test_start_failsafe` pide ahora los recorridos (`.drawer_scan = true`) para seguir cubriendo el
    fail-safe.

## 4. Build NDK r25c ✅

`aarch64-linux-android28-clang` (Clang 14.0.7, API 28), `-Wall -Wextra -Werror`, `build.sh` de cada mod.
`llvm-readelf -h -d --dyn-syms`:

| Mod | Tamaño | Exports dinámicos | `NEEDED` | `GLIBC_*` |
| --- | --- | --- | --- | --- |
| `mod_control_panel.so` (v0.3.1) | 77 768 B (v0.3: 77 096) | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |
| `mod_panel_keydiag.so` | 41 720 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |

`FLAGS BIND_NOW`, `FLAGS_1 NOW NODELETE`. SHA-256 (build local en `framework/mods/build/`, fuera de git):

| Artefacto | SHA-256 |
| --- | --- |
| `mod_control_panel.so` | `b718ac2b1c82bc0f4c0d2a1b3d826a37022ef5a2a2c7f5dc8c54958806d0140b` |
| `mod_panel_keydiag.so` | `acc0bbe17ff0e67f39418ad2beadcac2498787a5fe2b3215e42b25a049525b14` |

Cadenas presentes en `mod_control_panel.so`: `start: control-panel v0.3.1 pid=%d`,
`/data/local/tmp/wtfg3/control-panel-scan-on`, `drawer: walks off (opt-in diagnostic not requested)`.

## 5. Prueba en gafas (para Felipe) — 🟡 no ejecutada aquí

Unidad: 2.ª G3 (`e3t_zv902`, fw `01.00.1600`, build `38460`), con el volumen audible. Desde
`<REPO_ROOT>` **después de integrar esta rama en `main`**. Sintaxis PowerShell de todos los bloques
validada con el parser local (0 errores).

- **Reinicio físico** = mantener pulsado el botón de encendido hasta que se apaguen y volver a
  encenderlas (`adb reboot` no sirve).
- **Antes de cada reinicio físico, esperar al menos 40 s desde que aparece la vista FPV.** Así el
  loader marca el arranque como limpio (`boot marked clean after 30s`). Si se reinicia antes, el
  crash-guard lo cuenta como caída (`crashes=`), y con 5 seguidas desactiva los mods.
- **Modo seguro** = al arrancar, el mod lee la traza de la sesión anterior (`control-panel.trace`). Si
  terminó dentro de código propio (`stage=scan`, `bsp`, `key`…), apaga el escaneo para esa sesión. Es
  lo que dejó el panel muerto en v0.3.

1. **Compilar** (Git Bash, en `<REPO_ROOT>`):
   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
     sh framework/mods/mods/control-panel/build.sh
   sha256sum framework/mods/build/mod_control_panel.so
   ```
   Con el código de esta rama sale `b718ac2b…0140b` (77 768 B). Hace falta también
   `framework\mods\build\libwtfg3_loader.so` (el loader de `main` con el guard McTutorial, como en las
   pruebas anteriores).
2. **PowerShell como Administrador:**
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
   $adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   $out  = '<REPO_ROOT>\captures\panel-v031'
   New-Item -ItemType Directory -Force $out | Out-Null
   ```
   `$out` queda en `captures/`, que está ignorada por git.
3. **Unidad limpia.** Conectar las gafas por USB y encenderlas. Ejecutar `& $test -Phase revert`,
   hacer un reinicio físico y esperar a la vista FPV.
4. **ADB, Permissive y comprobación:**
   ```powershell
   & $test -Phase enable-adb
   & $test -Phase permissive
   & $test -Phase status
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   Seguir solo si salen `e3t_zv902`, `38460` y `uid=0`, y si no aparece ningún `*-on`, `*-open` ni
   `control-panel.settings`.

### Parte A: configuración por defecto (escaneo apagado)

5. **Desplegar** el loader y el mod con la bandera `control-panel-on`:
   ```powershell
   & $test -Phase preboot -Loader '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so' -Mods '<REPO_ROOT>\framework\mods\build\mod_control_panel.so' -Flags 'control-panel-on'
   ```
6. **Reinicio físico.** Esperar a la vista FPV con todos los menús cerrados.
7. **Escenarios A:**
   1. **Cascada varias veces.** Pulsar 5D izquierda: entra la barra (Plugins, Settings, Info) con el
      clic. Seguir este ciclo:
      - **Settings** → izquierda → panel `Panel sounds` → derecha vuelve a la barra.
      - **Plugins** → izquierda → `< analog-compositor` → izquierda → detalle (dos niveles) → Back →
        Back.
      - **Info** → izquierda → derecha.
      - Derecha cierra la barra.

      Repetir el ciclo completo **al menos 5 veces** seguidas, con pulsaciones rápidas. La UI debe
      seguir fluida, sin congelarse, sin pantalla negra y sin reinicio de la interfaz.
   2. **Regla direccional y cajones.** Con la interfaz limpia, 5D derecha abre el menú izquierdo de
      DJI. Con él abierto, 5D izquierda lo cierra y **nuestro panel no aparece**. Abrir un cajón con
      5D arriba o abajo; con el cajón abierto, 5D izquierda **no** abre nuestro panel. Cerrar el
      cajón, esperar 1 s y pulsar izquierda: el panel abre. Cerrarlo con derecha.
   3. **Reinicios seguidos.** Esperar 40 s desde la vista FPV y hacer un reinicio físico. Al volver,
      abrir el panel, entrar en Plugins → `< analog-compositor`, salir y cerrar. Repetirlo hasta
      completar **3 reinicios**, esperando siempre 40 s desde la vista FPV.
8. **Recoger A** antes de pasar a B (el siguiente `preboot` borra los `*.log`):
   ```powershell
   & $test -Phase verify
   & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
   & $adb pull /data/local/tmp/wtfg3/control-panel.log "$out\A-control-panel.log"
   & $adb pull /data/local/tmp/wtfg3/loader.log "$out\A-loader.log"
   ```
   Cada arranque añade una sesión al log (4 en total). Líneas esperadas en cada una (`<…>` variable):
   ```text
   I start: control-panel v0.3.1 pid=<pid>
   I flag: /data/local/tmp/wtfg3/control-panel-on present
   I drawer scan: /data/local/tmp/wtfg3/control-panel-scan-on absent (diagnostic off; open gate = stock focus)
   I target: G3 build 38460 supported
   I drawer: walks off (opt-in diagnostic not requested)
   I ready: G3 EW bindings verified
   I drawer: scan=off visited=0 depth=0 containers=0 dist=-1,-1,-1,-1 closed=0 us=0 changes_skipped=0
   I stock focus: clean (DuOSDView (base))
   I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing), cascade on
   I panel enter: depth=1 menu=Settings rows=1 row=640x106 x=915..1568
   I panel enter: depth=2 menu=analog-compositor rows=3 row=640x106 x=250..903
   I panel open refused: stock overlay (menu layer (DJI menus)), key left to stock      (7.2, menú DJI)
   I panel open refused: stock overlay (DuDrawerContainer), key left to stock           (7.2, cajón)
   ```
   **No deben aparecer** `drawer: scan=found`, `scan time-limit`, `drawer: census` ni `fail-safe`. En la
   salida de `verify` deben verse `boot marked clean after 30s` en cada arranque, ninguna línea
   `crash-guard: unclean previous boot`, la traza en `stage=idle` o `stock` (nunca `scan`) y ningún
   tombstone nuevo de `dji_glasses`.

### Parte B: forzar el modo seguro sin tirar las gafas

No se provoca ninguna caída. Antes del reinicio se escribe a mano una traza que dice que la sesión
anterior murió en `stage=scan`. Al arrancar, el mod la lee por la misma ruta que tras una caída real
(`wtfg3_trace_ended_in_hook`). En host, esa misma ruta la ejercita `test_failsafe_panel_opens` en
`test_panel_scan.c`. Se pide además el diagnóstico (`control-panel-scan-on`) para que el modo seguro
tenga un escaneo que apagar, como pasó en v0.3.

9. **Desplegar** con el diagnóstico pedido. `preboot` borra los `*.trace`, por eso la traza se siembra
   después:
   ```powershell
   & $test -Phase preboot -Loader '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so' -Mods '<REPO_ROOT>\framework\mods\build\mod_control_panel.so' -Flags 'control-panel-on','control-panel-scan-on'
   ```
10. **Sembrar la traza** (después de `preboot` y antes de reiniciar):
    ```powershell
    & $adb shell "printf 'wtfg3-trace 1\npid=0000000980\nstage=scan    \npasses=0000000001\nkeys=0000000000\nlast_ms=000000000001\n' > /data/local/tmp/wtfg3/control-panel.trace && chmod 0666 /data/local/tmp/wtfg3/control-panel.trace && cat /data/local/tmp/wtfg3/control-panel.trace"
    ```
    Debe imprimir 6 líneas, entre ellas `stage=scan`.
11. **Reinicio físico.** Esperar a la vista FPV.
12. **Escenario B.** Pulsar 5D izquierda: **la barra debe abrir** (en v0.3 no abría en este caso).
    Recorrer dos veces el ciclo de 7.1 y cerrar. Esperar 40 s desde la vista FPV.
13. **Recoger B:**
    ```powershell
    & $test -Phase verify
    & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
    & $adb pull /data/local/tmp/wtfg3/control-panel.log "$out\B-control-panel.log"
    ```
    Líneas esperadas:
    ```text
    I start: control-panel v0.3.1 pid=<pid>
    I drawer scan: /data/local/tmp/wtfg3/control-panel-scan-on present (diagnostic on, paused while the panel is attached; open gate = stock focus)
    W trace: previous session ended inside stage=scan: wtfg3-trace 1 pid=0000000980 stage=scan     passes=0000000001 ...
    W fail-safe: drawer scan disabled for this session
    I ready: G3 EW bindings verified
    I drawer: scan=off visited=0 depth=0 containers=0 dist=-1,-1,-1,-1 closed=0 us=0 changes_skipped=0
    I stock focus: clean (DuOSDView (base))
    I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing), cascade on
    I panel enter: depth=1 menu=...
    ```
    **`W fail-safe: …` y `I panel attached: …` en la misma sesión indican que el defecto 2 está
    corregido.** Si `dji_glasses` no pudiera abrir la traza sembrada, en lugar de las dos líneas `W`
    saldrían `W trace: /data/local/tmp/wtfg3/control-panel.trace unavailable errno=<n>` y
    `W fail-safe: drawer scan disabled without crash trace`. También es el modo seguro, y el panel debe
    abrir igual.

### Parte C (opcional): diagnóstico activo, en pausa con el panel abierto

14. **Reinicio físico** sin `preboot` y sin sembrar nada. La bandera `control-panel-scan-on` sigue puesta
    y la traza de B terminó fuera de nuestro código, así que el escaneo arranca activo.
15. **Escenario C.** Esperar 5 s en la vista FPV. Abrir el panel, recorrer el ciclo de 7.1 tres veces y
    cerrar. Repetirlo dos veces más. Esperar 40 s desde la vista FPV.
16. **Recoger C:**
    ```powershell
    & $test -Phase verify
    & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
    & $adb pull /data/local/tmp/wtfg3/control-panel.log "$out\C-control-panel.log"
    ```
    Líneas esperadas en la última sesión:
    ```text
    I trace: previous session ended in stage=<idle|stock>: ...
    I gui: drawer walks deferred (32 completed passes, 1000 ms)
    I gui: drawer walks armed after <n> completed passes and <ms> ms
    I drawer: scan=found visited=<~1100> depth=7 containers=1 dist=0,0,0,0 closed=1 us=<us> ...
    I panel attached: right-edge native menu, 3 entries (...), cascade on
    I drawer: walks paused by the mod
    I panel detached
    I drawer: walks resumed
    ```
    Entre cada `walks paused by the mod` y su `walks resumed` no debe haber ninguna línea
    `drawer: scan=`, `scan time-limit` ni `drawer: census`. Si la sesión C vuelve a mostrar
    `fail-safe` (la traza de B quedó en una etapa propia al apagar), repetir el reinicio.

### Cierre

17. **Revertir** y hacer un reinicio físico:
    ```powershell
    & $test -Phase revert
    & $adb shell ls /data/local/tmp/wtfg3/
    ```
    No debe quedar ningún `*-on` (tampoco `control-panel-scan-on`), `*-open`, `*.trace` ni
    `control-panel.settings`.

Cómo leer los fallos:

- `stock focus: unknown (unreadable)` permanente con el panel sin abrir: el layout de la raíz no casa
  (fail-closed). Enviar el log.
- `crash-guard: unclean previous boot` en la parte A: no debería ocurrir, porque el escaneo está apagado.
  Enviar la salida de `verify` (traza, tombstone y `ew_wdg_anr`). Esa pila es la evidencia que falta
  para cerrar la causa de §2.2.
- Una caída en C con el panel **cerrado** y traza `stage=scan` reproduce §2.2 dentro del diagnóstico
  opcional. Guardar el tombstone con `adb pull`. El siguiente arranque debe mostrar `fail-safe` y el
  panel debe seguir abriendo.

## Commits

| Hash | Asunto |
| --- | --- |
| `8f0c4ec` | `docs(panel-v031): abrir bitacora, defecto de apertura confirmado y analisis de la caida` |
| `b055256` | `fix(control-panel): abrir con el foco limpio aunque el escaneo de cajones este apagado` |
| `1a9f2f8` | `docs(panel-v031): decision de la puerta de apertura (foco) y prueba de regresion` |
| `62b75d9` | `fix(panel): escaneo de cajones opcional y en pausa con el panel abierto` |
| `2e2b9fa` | `feat(control-panel): v0.3.1 (apertura por foco, escaneo de cajones opcional)` |
| `8ab90df` | `docs(panel-v031): escaneo opcional, cifras host/NDK` |
| `3e2ab5d` | `docs(panel-v031): prueba en gafas (modo seguro forzado con traza sembrada)` |
| `54c0a41` | `docs(index): enlazar la bitacora de control-panel v0.3.1 y estado en HANDOFF` |
| _(este)_ | `docs(panel-v031): tabla de commits` |
