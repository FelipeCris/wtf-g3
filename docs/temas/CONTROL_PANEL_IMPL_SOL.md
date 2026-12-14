# Panel propio G3 y diagnóstico de teclas

## Alcance y punto de partida

- ✅ El loader usa `wtfg3_mod_entry` (ABI 1). Los mods se descubren por `mod.json` y pueden iniciar con el manifiesto desactivado. Fuentes: `framework/mods/api.h`, `framework/mods/loader/loader.c` y `framework/mods/host/install_mods.py`.
- ✅ La correlación estática une Linux `105` (`KEY_LEFT` en el NDK) con EW `208`; el framework de terceros llama `right` a esa pareja. La orientación física sigue pendiente. Fuente: investigación de apertura.
- ✅ Diagnóstico compilado y validado fuera del dispositivo. En la 2.ª G3 (fw 1600) el diagnóstico cargó con el arranque limpio, pero no se vio salida en logcat. La causa es la rotación del ring de logd (ver [la prueba sin salida en logcat](#prueba-en-gafas-sin-salida-en-logcat-9-de-diciembre)). Ahora registra en `/data/local/tmp/wtfg3/panel-keydiag.log`. Quedan pendientes en gafas la cobertura de los drawers y la correlación física.
- ✅ Prototipo de panel vacío compilado y verificado con EW simulado. Abre desde la derecha. Felipe confirmó que la UI stock ocupa la izquierda y tiene menús arriba y abajo. Queda pendiente verificar el reemplazo de raíz y el foco en gafas antes de conectar ajustes.

## Commits

| Hash | Asunto |
| --- | --- |
| `45e1df4` | `docs(panel): abrir bitacora de implementacion` |
| `e3e9ff8` | `docs(panel): registrar contrato de entrada EW en ambos firmwares` |
| `d9801ce` | `docs(panel): fijar apertura por el borde derecho` |
| `34add9e` | `wip(panel): preservar diag de teclas + capa EW (entrega parcial, sin auditar)` |
| `a26c5d6` | `merge(panel): integrar main antes de implementar la vista` |
| `4f8f1fb` | `docs(panel): verificar diagnostico y registrar secuencia de log` |
| `3bcfd8f` | `feat(mods): adjuntar panel EW vacio por el borde derecho` |
| `99fc8e2` | `docs(panel): registrar modalidad, anatomia y salida GUI` |
| `bddc0de` | `test(panel): validar entrada, foco y reemplazo de raiz con EW simulado` |
| `437140f` | `docs(panel): registrar pruebas host y criterios de validacion en gafas` |
| `c5004fa` | `docs(panel): enlazar implementacion y actualizar el relevo` |
| `f70ff38` | `fix(mods): limitar los exports del panel a wtfg3_mod_entry` |
| `5a82736` | `tools(mods): listar proveedores de simbolos del grupo global de un ejecutable` |
| `209d124` | `docs(panel): causa de la ausencia de salida de panel-keydiag en logcat` |
| `714b542` | `fix(panel): registrar el arranque y las teclas en un archivo propio` |
| `7bf4a25` | `test(panel): cubrir el log a archivo y la secuencia de arranque de panel-keydiag` |
| `0d9cf22` | `docs(panel): log a archivo, pruebas y secuencia esperada en panel-keydiag.log` |
| `62917f8` | `docs(panel): registrar el ultimo commit de la bitacora` |
| `0c86337` | `docs(panel): analizar el crash del primer arranque y el drawer en unknown` |
| `0869c44` | `fix(panel): traza de fallos, diagnostico del drawer y fail-safe en el hilo GUI` |
| `247cd62` | `test(panel): cubrir diagnostico del drawer, censo, traza y fail-safes` |
| `8fafd27` | `fix(hw): verify muestra las trazas del panel, tombstones y volcados EW_WDG` |
| `723dc65` | `docs(panel): traza de fallos, fail-safes, diagnostico del drawer y lectura de la proxima prueba` |

El historial de esta bitácora se consulta con `git log --oneline -- docs/temas/CONTROL_PANEL_IMPL_SOL.md`.

## Contrato de entrada verificado en los ELF

- ✅ `EwBspGetKeyCommand` recibe `int32_t *` y `uint8_t *`. Devuelve cero con evento y `-1` con la cola vacía. Ambos binarios escriben en las salidas en `0x1c014` y `0x1c01c`. `EwGuiRun` invoca `EwBspKeyEventProcess` desde el bucle GUI y el primer campo de ese contexto contiene la raíz que se usa para entregar la tecla.
- ✅ `DuDrawerContainer__Init` construye cuatro `DuDrawerDrawer` en los offsets `792`, `1352`, `1912` y `2472` en ambas versiones. `DuDrawerDrawer_OnGetCurrentDistance` lee `+524` de cada drawer. El diagnóstico muestreará el contenedor alcanzable desde la raíz activa y usará un valor desconocido mientras falte una muestra válida. Así puede empezar a observar una UI ya inicializada cuando el loader registra el mod.
- ✅ Fuentes stock: `REA-QWEN/work/ota_rootfs/01.00.1400/system_recon.img` (`lib64/`) y `captures/full-dump-20261204-160932/system/lib64/`. `llvm-readelf -n -rW` confirmó las parejas de identificadores de build y las reubicaciones de las llamadas. `llvm-objdump` confirmó las firmas y los offsets de arriba.

## Diagnóstico de teclas

- ✅ [`panel-keydiag`](../../framework/mods/mods/panel-keydiag/) inicia solo con `/data/local/tmp/wtfg3/panel-keydiag-on`. El manifiesto tiene `default: false`. La puerta comprueba dispositivo, firmware, GNU Build ID de las tres bibliotecas EW, símbolos y destinos originales de las reubicaciones. El wrapper devuelve a stock el código, el estado y el retorno originales.
- ✅ El mod toma una muestra al recibir cada evento y a intervalos de al menos 16 ms en el bucle GUI. `yes` requiere 250 ms de muestras con distancias cero en los cuatro drawers del mismo contenedor y raíz. Una interrupción entre muestras superior a 100 ms reinicia la ventana. `unknown` indica que falta un contenedor único o una muestra válida. Una transición completa entre dos muestras puede pasar inadvertida.
- ✅ `build.sh` pasó con NDK r25c, Android API 28 y `-Wall -Wextra -Werror`. `llvm-readelf` verificó ELF64 AArch64, `wtfg3_mod_entry`, `NODELETE` y dependencias Bionic. `test_stock.c` pasó con GCC nativo y en WSL con ASan y UBSan. La prueba cubre 249/250 ms, cierre, cambio de contenedor o raíz, reloj inválido y pérdida de continuidad.
- 🟡 En las gafas, habilitar solo el diagnóstico al iniciar el proceso GUI y leer `/data/local/tmp/wtfg3/panel-keydiag.log`. Desde la rama `fix/panel-keydiag-log`, logcat solo recibe una copia que logd recicla en segundos; ver [la prueba sin salida en logcat](#prueba-en-gafas-sin-salida-en-logcat-9-de-diciembre). Registrar la dirección física de cada movimiento del 5D en vista FPV y repetir con un drawer stock abierto, durante su cierre y después de mantenerlo cerrado al menos 250 ms. El byte original se conserva en `raw`. Secuencia ilustrativa para el gesto que produzca `208`:

  ```text
  ready: G3 EW bindings verified
  ew=208 event=press raw=1 stock_closed_250=yes t_ms=12345
  ew=208 event=release raw=0 stock_closed_250=yes t_ms=12428
  ew=208 event=press raw=1 stock_closed_250=no t_ms=18270
  ```

- 🟡 La asignación Linux `105` a EW `208` está comprobada en los archivos stock. La etiqueta `KEY_LEFT` y el nombre `right` del framework de terceros se conservarán como referencias hasta correlacionar la pulsación física.

## Prototipo de vista

- ✅ [`control_panel.c`](../../framework/mods/mods/control-panel/control_panel.c) crea un `CoreGroup` vacío en el hilo GUI de EW. `EwBspKeyEventProcess` aporta la raíz activa antes de procesar eventos. La ruta de movimiento llama `CoreRectView__OnSetBounds` e invalida el área afectada con `CoreRoot_InvalidateArea`. La apertura empieza con `x = borde_derecho` y termina con `x = borde_derecho − ancho_panel`.
- ✅ El código usa `208` para abrir tras una muestra de cierre de al menos 250 ms, y `201` para Back según el `zv902_gui_input.json` de ambos firmwares. `CoreRoot_BeginModal` toma el foco y `CoreRoot_EndModal` restaura el flujo de entrada stock. Se retienen las liberaciones de las pulsaciones consumidas. El cambio de raíz desmonta el grupo anterior. En el apagado GUI, el wrapper de `EwDoneViewport` desmonta el grupo antes de que `EwGuiRun` libere la raíz. Las llamadas de salida aparecen en `0x954790`/`0x954798` y `0x968d28`/`0x968d30` en las copias stock indicadas arriba. [Referencia de modalidad de Embedded Wizard](https://doc.embedded-wizard.de/mosaic_core_root?v=11.00).
- ✅ `control-panel` mantiene `default: false`. `/data/local/tmp/wtfg3/control-panel-on` se comprueba al iniciar el mod. Las dos banderas son excluyentes porque los mods usan las mismas reubicaciones de entrada. Ambos `.so` compilan con NDK r25c API 28 y exportan `wtfg3_mod_entry`.
- ✅ `SANITIZE=1 sh framework/mods/mods/control-panel/test_host.sh` pasó en WSL con ASan y UBSan. El harness prueba los callbacks del mod con objetos EW simulados. Cubre un símbolo ausente, creación fallida, drawer stock abierto, modalidad stock activa, apertura desde la derecha, Back durante la animación, liberaciones retenidas, cambio de raíz y desmontaje antes de la salida GUI. Verifica que el foco vuelva a stock antes de quitar el grupo y que se suelten ambos objetos.
- ✅ `plan()` y `check_arch()` de `framework/mods/host/install_mods.py` reconocen los dos manifiestos y sus bibliotecas AArch64 como mods de carga gestionada.
- 🟡 Validación pendiente en gafas. Primero usar el diagnóstico para correlacionar `208` con el gesto del 5D y confirmar la ventana de cierre. Después probar el prototipo por separado y registrar `panel attached: right edge` seguido de `panel detached` al pulsar Back. Comprobar que la siguiente navegación llegue a la UI stock y repetir durante la animación y tras cambiar de raíz. El `CoreGroup` está vacío, por lo que la geometría del prototipo se verifica mediante el harness y la restauración del foco mediante la siguiente interacción stock.

## Prueba en gafas sin salida en logcat (9 de diciembre)

Rama `fix/panel-keydiag-log`. Resultado de partida en la 2.ª G3 (fw `01.00.1600`, build `38460`): `loader.log` muestra `mod loaded: panel-keydiag v0.1.0` y `mods loaded: 1`, el arranque queda limpio y `logcat -d -v time -s wtfg3-panel-keydiag:V wtfg3-control-panel:V` no devuelve ninguna línea.

### Causa

- ✅ **El gate pasó completo.** El loader solo escribe `mod loaded` cuando `init()` devuelve `0` (`framework/mods/loader/loader.c`, `self_lib_load_mods`: `init rc=%d, disabled for session` en otro caso). `wtfg3_init` de `panel-keydiag` solo devuelve `0` a través de `wtfg3_ew_panel_start`, y esta función solo devuelve `0` tras pasar target, gate de las tres imágenes, bindings e instalación de slots. Justo antes de volver emite `ready: G3 EW bindings verified` con `__android_log_write` (`framework/mods/ew_panel_ew.c`). Por tanto, la línea `ready` se envió a liblog y los wrappers quedaron instalados. Supuesto: el `.so` del equipo es el build de `main`.
- ✅ **El loader invoca `init` igual que en `analog-source`.** Los dos mods pasan por el mismo `self_lib_load_mods`: `dlopen(RTLD_NOW | RTLD_LOCAL)`, `wtfg3_mod_entry`, `init()` en el hilo worker del loader, unos 5 s después del `dlopen` del loader. La diferencia observada está en el destino del log: `analog-source` escribe con `open(O_APPEND)` en `/data/local/tmp/wtfg3/analog-source.log`, que persiste. `panel-keydiag` solo escribía en el ring buffer de logd.
- ✅ **liblog funciona en `dji_glasses`.** [`scan_symbol_providers.py`](../../framework/mods/tools-dev/scan_symbol_providers.py) recorre en BFS el grupo global de `system/bin/dji_glasses` (167 objetos del volcado `captures/full-dump-20261204-160932/`). El primer y único proveedor de `__android_log_write` y `__android_log_print` es `system/lib64/liblog.so`, así que ninguna biblioteca DJI intercepta esas llamadas. El `liblog.so` de DJI conserva el escritor AOSP: `socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC)` hacia `/dev/socket/logdw` en `0x13658`–`0x136d0`. El único añadido es un aviso en `/dev/kmsg` cuando falla el envío, `WARNING!!!, failed to send android log` (`0x13578`–`0x13598`, rutina `0x137a4`). Ese aviso solo se activa si existe `/data/dji/cfg/enable_log_debug` (`access` en `0x7b88`, byte en `0x30734`). La política SELinux permite el envío a todos los dominios: `plat_sepolicy.cil:5835-5836` (`domain`) y `:5644-5645` (`dji_domain`). Además, el propio `dji_glasses` publica en logd: hay líneas `chatty ... ew_gui_thread` del PID 977 en `blackbox/blackbox/system/system.log.2`.
- ✅ **El ring de logd se recicla en segundos.** `system_log` (`etc/init/init.log.rc:10`) solo copia a `/blackbox/system/system.log` un subconjunto de tags DUSS/OMX en `I` más `*:E`. Aun así, rota 32 MiB cada 23 min (`system.log.1`: 15:43:57 → 16:06:33, 256 404 líneas, unos 24 KB/s) o cada 2 h 17 min (`system.log.2`). Solo el PID 977 aporta 67 145 líneas `DUSS70` en `system.log.2`. `getprop` no define `ro.logd.size` ni `persist.logd.size`, por lo que logd usa el tamaño por defecto de Android 9 para `main` (256 KiB; 🟡 valor de AOSP, no leído del equipo). Todos los procesos DJI y `dji_glasses` corren como UID 0, así que el borrado por UID no protege nuestras líneas.
- **Conclusión:** la línea `ready`, escrita unos 5 s después del arranque, ya no estaba en el buffer cuando se ejecutó `logcat -d`. Ningún paso del arranque falló.
- 🟡 **Sin confirmar si llegaron eventos de tecla.** Sin registro persistente no es posible separar dos casos: líneas de tecla emitidas y rotadas antes del `logcat -d`, o un wrapper de tecla que nunca se ejecutó porque el camino `EwBspKeyEventProcess` → `EwBspGetKeyCommand` no pasa por los slots. El log a archivo y los marcadores de primera llamada lo resuelven en la próxima prueba.
- ❌ **Descartadas:** una biblioteca DJI que intercepte liblog (no hay otro proveedor), un `log.tag` global que silencie los mensajes (`getprop` solo define `log.tag.stats_log=I`) y un bloqueo SELinux de `logdw`.

### Corrección: log a archivo propio

- ✅ [`ew_panel_log.c`](../../framework/mods/ew_panel_log.c) escribe en `/data/local/tmp/wtfg3/panel-keydiag.log` y `/data/local/tmp/wtfg3/control-panel.log`. Abre con `O_APPEND | O_NOFOLLOW | O_CLOEXEC` y modo `0600`, como `analog-source`. Si al abrir el archivo supera 1 MiB, lo trunca y lo deja registrado. Cada línea tiene el formato `[<ms CLOCK_MONOTONIC>] <I|W|E> <texto>` y una longitud máxima de 256 bytes. Todas se copian también a logcat con el tag de siempre.
- ✅ **Sin bloquear el hilo GUI.** El hilo init del loader escribe directo. Antes de cambiar los slots se arranca un worker (`wtfg3-panel-log`). Desde ese momento, `wtfg3_log()` solo formatea la línea y la envía con `send(MSG_DONTWAIT)` por un `socketpair` `SOCK_SEQPACKET`, y el worker hace todas las escrituras. Con la cola llena, la línea se descarta y el worker registra `log: dropped N lines`. La cola de un socket Unix admite unas 10 entradas (`net.unix.max_dgram_qlen`; 🟡 valor por defecto del kernel, no leído del equipo), suficiente para eventos de tecla. `wtfg3_log()` preserva `errno`. Si el worker no arranca, se cierra el archivo y queda solo logcat, que también es no bloqueante.
- ✅ **Cada paso del arranque deja su resultado:** flag, valores de `ro.product.device` y `ro.build.version.incremental`, el Build ID encontrado y el esperado de cada imagen (o `mapped=N` o el `dlerror()` de `RTLD_NOLOAD`), cada símbolo ausente, la página RELRO (modo en `/proc/self/maps`), el valor actual de cada slot frente al stock, el `errno` de `mprotect`, la instalación y `ready`. Las rutas de fallo terminan en `disabled: ...`.
- ✅ **Marcadores de una sola vez, sin cambiar los hooks:** `gui: first EwBspKeyEventProcess pass`, `gui: first key event through the EwBspGetKeyCommand slot` y `gui: key ew=N outside EwBspKeyEventProcess, not observed`. El último aparece si la tecla llega por el slot fuera del contexto del wrapper BSP. Ayudan a separar los dos casos pendientes de la causa. `control-panel` registra también `gui: EwDoneViewport, tearing down`.
- ✅ **Sin cambios funcionales.** Los wrappers devuelven los mismos valores y respetan el mismo orden de gate e instalación. La lectura del Build ID se separó de la comparación con la misma semántica. Únicamente cambia el destino de los mensajes: `panel attached` y `panel detached` siguen saliendo en los mismos puntos.
- ✅ **Build:** NDK r25c `aarch64-linux-android28-clang` con `-Wall -Wextra -Werror`. `llvm-readelf` verifica ELF64 AArch64, `NOW NODELETE` y dependencias `libdl`, `liblog` y `libc`. `llvm-nm -D --defined-only` muestra un único export, `wtfg3_mod_entry`, en los dos `.so`.
- ✅ **Pruebas host** (`SANITIZE=1 sh framework/mods/mods/control-panel/test_host.sh`, WSL gcc 15.2, ASan y UBSan; también pasan sin sanitizers). [`test_panel_log.c`](../../framework/mods/mods/panel-keydiag/test_panel_log.c) cubre:
  - líneas síncronas con prefijo, truncado a 256 bytes, `errno` preservado y copia en logcat con prioridad I/W/E;
  - modo `0600` cuando el sistema de archivos lo respeta;
  - worker con orden por hilo y descartes contados (en una ráfaga de 1200 líneas desde 4 hilos se escriben unas 280 y el resto queda en `dropped`);
  - directorio ausente, rechazo de symlink y tope de 1 MiB;
  - el `init` real de `panel-keydiag` en un directorio temporal (`WTF-G3_PANEL_DIR`) con flag ausente, ambas flags, device o build no admitidos y gate de `libew_gls.so` sin imagen en el host;
  - el formato de línea de tecla desde el worker.

  `test_control_panel.c` comprueba que `panel attached` y `panel detached` pasan por el logger.

### Secuencia esperada en `panel-keydiag.log` (G3 fw 1600, build 38460)

Solo con `/data/local/tmp/wtfg3/panel-keydiag-on` (sin `control-panel-on`). Leer con `adb shell cat /data/local/tmp/wtfg3/panel-keydiag.log` junto con `loader.log`. El archivo se acumula entre arranques; cada sesión empieza en `start:` con su `pid`. Las rutas de las imágenes son las que reporta `dl_iterate_phdr` (🟡 se espera `/system/lib64/...`).

```text
[<ms>] I start: panel-keydiag v0.1.0 pid=<pid>
[<ms>] I flag: /data/local/tmp/wtfg3/panel-keydiag-on present
[<ms>] I target: ro.product.device=e3t_zv902 ro.build.version.incremental=38460
[<ms>] I target: G3 build 38460 supported
[<ms>] I gate: /system/lib64/libew_gls.so build-id 54323da7526004b9e5c3d75d172539e5 ok
[<ms>] I gate: /system/lib64/libewrte_gfx_soft.11.00.so build-id f1662405458f0826d78484cade290068 ok
[<ms>] I gate: /system/lib64/libewplatform_unity.so build-id 1c3dde6e1e41977c1b385cac7bc5923e ok
[<ms>] I bind: shared EW symbols verified
[<ms>] I log: worker running
[<ms>] I slots: 2 installed (key, bsp), RELRO restored
[<ms>] I ready: G3 EW bindings verified
[<ms>] I gui: first EwBspKeyEventProcess pass root=CoreRoot
[<ms>] I gui: first key event through the EwBspGetKeyCommand slot
[<ms>] I ew=208 event=press raw=1 stock_closed_250=yes t_ms=<ms>
[<ms>] I ew=208 event=release raw=0 stock_closed_250=yes t_ms=<ms>
```

En la build 32055 (fw 1400) cambian `incremental` y los Build ID de `libew_gls.so` (`3d91065c…`) y `libewplatform_unity.so` (`55ffda36…`). `control-panel.log` sigue el mismo orden y añade `bind: mod EW symbols verified`, `bind: EwDoneViewport verified` y `slots: 3 installed (key, bsp, viewport)`. Después muestra `panel attached: right edge` y `panel detached`.

Lectura de los resultados posibles:

| Lo que aparece en el log | Interpretación |
| --- | --- |
| Termina en `ready` sin ninguna línea `gui:` | Los slots no se usan. El wrapper BSP no corre en ese camino de EW. |
| `gui: first EwBspKeyEventProcess pass`, pero nunca `first key event` ni `ew=` | La pasada BSP corre y las teclas llegan sin pasar por el slot `EwBspGetKeyCommand`. |
| `gui: key ew=N outside EwBspKeyEventProcess` | Las teclas pasan por el slot fuera del contexto BSP y no se pueden atribuir a una raíz. |
| `disabled: ...` | Indica el paso exacto que falló, con el valor hallado. |
| `log: dropped N lines` | Se perdieron N líneas. La cola se llenó. |

## Prueba en gafas con log a archivo (9 de diciembre, `b63593b`)

Rama `fix/panel-keydiag-crash`. Unidad: 2.ª G3, fw 1600, build 38460. Solo estaba activo `panel-keydiag-on`.

- ✅ **El log a archivo funciona.** En el primer arranque (pid 978), `panel-keydiag.log` llega a `[13932] slots: 2 installed (key, bsp), RELRO restored` y `[13932] ready`. La última línea es `[13992] gui: first EwBspKeyEventProcess pass root=CoreRoot`. Las marcas son `CLOCK_MONOTONIC` en ms, es decir, unos 14 s desde el arranque.
- ❌ **El primer arranque murió.** No hubo ninguna línea más. `loader.log` muestra un nuevo arranque (pid 2402) con `crash-guard: unclean previous boot, crashes=1`. Según el coordinador, el proceso murió unos 14 s después de la primera pasada GUI. El segundo arranque cargó el mismo mod y llegó a `boot marked clean after 30s`.
- ❌ **`stock_closed_250=unknown` en todos los eventos del segundo arranque.** Llegaron, en orden, `208, 205, 205, 205, 206, 206, 206, 208, 207, 208, 209, 201, 201`, todos con `press` y `release`. Back es probablemente `201`; la correspondencia física queda pendiente.

### Qué difiere de la versión que solo usaba logcat

- ✅ **El código del hilo GUI cambió poco.** Después de la línea `gui: first ...`, que se escribió bien, el camino por frame de `b63593b` es el de la versión anterior más un `atomic_flag_test_and_set` relajado por pasada. Con teclas se añade un `send(MSG_DONTWAIT)` por evento. El muestreo de drawers, la lectura de la raíz y la llamada al stock no cambiaron. El worker del log solo hace `recv`, `write` y `__android_log_write`, y `analog-source` usa el mismo patrón (socketpair, worker y `O_APPEND`) sin fallos en HW. Por diferencia de código no hay un candidato claro en el log. 🟡 La prueba anterior fue un único arranque, así que con un solo arranque de cada versión no se puede descartar un fallo intermitente que ya existiera.
- ✅ **Las lecturas del recorrido son de memoria simple.** `CoreGroup_GetViewAtIndex` en `libew_gls.so` (38460, `0x7224a8`) lee `group+96` (primer hijo) y sigue `view+32` (siguiente). Cada llamada es O(i), así que recorrer un grupo de k hijos cuesta O(k²). `DuDrawerDrawer_OnGetCurrentDistance` (`0x8da894`) es solo `ldr w0, [x0, #524]`. Ninguna de las dos tiene efectos secundarios; un fallo ahí exigiría objetos inválidos en el árbol.
- 🟡 **Hipótesis compatibles, sin evidencia todavía:**
  1. un fallo intermitente en el recorrido del árbol durante el arranque de la UI, con el árbol mutando (presente en las dos versiones);
  2. un hilo GUI bloqueado que activa el watchdog `EW_WDG` de `libewplatform_unity.so`, cuyas cadenas incluyen `GUI has been blocked over %d seconds!` y `calling debuggerd`, con volcados `ew_wdg_anr_*.log` en `/blackbox/system/`. El recorrido completo cada 16 ms tiene coste O(k²) por grupo;
  3. un fallo ajeno al mod en ese arranque.

  Falta el tombstone o la traza de esa muerte.

### Por qué la observación del drawer queda en `unknown`

- ✅ **`unknown` significa contenedor o raíz nulos.** Como `root=CoreRoot`, el contenedor es nulo. `wtfg3_find_container` devuelve falso, y deja el contenedor en nulo, en tres casos:
  - un nodo alcanza la profundidad 24: aborta todo el recorrido, no solo esa rama;
  - se agota el presupuesto de 1024 nodos;
  - aparece un segundo `DuDrawerContainer`.

  Para comprobar que el contenedor es único, el recorrido tiene que visitar el árbol entero. Por tanto, cualquier árbol de más de 1024 vistas, o con una rama de más de 24 niveles, da siempre `unknown`. 🟡 Es probable en la UI FPV de DJI, pero falta medirlo; el siguiente cambio lo registra.

### Corrección: traza de fallos, diagnóstico del drawer y fail-safe

- ✅ **Traza de fallos `<mod>.trace`** ([`ew_panel_log.c`](../../framework/mods/ew_panel_log.c)). Es un archivo ASCII de unos 90 bytes, mapeado `MAP_SHARED` en `/data/local/tmp/wtfg3/panel-keydiag.trace` (o `control-panel.trace`). Guarda `pid=`, `stage=`, `passes=`, `keys=` y `last_ms=`. El hilo GUI solo hace stores en memoria, sin syscalls. Si el proceso muere, la página queda en la page cache y el proceso reiniciado la lee.
  - Etapas: `bsp`, `scan`, `census`, `frame`, `key`, `stock` (dentro de la llamada al stock que hace nuestro wrapper), `teardown`, `idle` (fuera de todo wrapper) e `init`.
  - Al iniciar, el mod registra `trace: previous session ended in stage=...` con el contenido anterior.
- ✅ **Fail-safe de la sesión siguiente.** Si la sesión anterior murió dentro de código nuestro (`bsp`, `scan`, `census`, `frame`, `key` o `teardown`), se registra `fail-safe: drawer scan disabled for this session`. En ese arranque no se recorre el árbol: el estado queda `unknown` y el panel no abre (fail-closed). La observación de teclas sigue activa. El crash-guard del loader sigue como red final: con 5 arranques sucios escribe `DISABLED`.
- ✅ **Fail-safe de coste.** Si un recorrido supera 20 ms o un censo 50 ms, esa medición se desactiva para la sesión y queda registrado. El muestreo periódico pasa de 16 a 50 ms, un tercio del coste anterior. Las muestras siguen a menos de los 100 ms de continuidad que exige `ew_panel_state.h`, y cada evento de tecla sigue muestreando.
- ✅ **Diagnóstico del drawer.** El recorrido da el mismo resultado que antes, pero ahora registra por qué se rinde: `found`, `absent`, `depth-24`, `budget-1024`, `duplicate`, `no-root` u `off`. Registra también los nodos visitados, la profundidad máxima, los contenedores, las cuatro distancias, `closed` y la duración en µs. Escribe una línea `drawer: scan=...` en cada cambio de resultado, contenedores, distancias o `closed`, como máximo una por segundo; `changes_skipped` cuenta los cambios omitidos.
- ✅ **Censo con límites amplios** (8192 nodos, profundidad 64). No se detiene en duplicados. Se ejecuta en cada pulsación, como máximo cada 5 s. Registra `drawer: census nodes=N max_depth=D containers=C at_depth=a,b,c,d us=T`, y un `+ (limit ...)` si toca un límite. Con esto la próxima prueba separa los cuatro casos: árbol de más de 1024 nodos, rama de más de 24 niveles, varios contenedores o ningún contenedor.
- ✅ **Latido** `gui: alive passes=N scans=M max_scan_us=X` en la primera pasada y luego cada 30 s. Permite fechar la muerte y medir el coste del recorrido en HW.
- ✅ **Verify** ([`Test-LoaderOnHardware.ps1`](../../framework/install/Test-LoaderOnHardware.ps1)). Muestra `*.trace`, la cabecera de los tres tombstones más recientes de `dji_glasses` y la lista `ew_wdg_anr_*`. `Clear-State` borra `*.trace` para que una prueba nueva no herede el fail-safe.
- ✅ **Build:** NDK r25c API 28 con `-Wall -Wextra -Werror`. ELF64 AArch64, `NOW NODELETE`, único export `wtfg3_mod_entry`.
- ✅ **Pruebas host:** `SANITIZE=1 sh framework/mods/mods/control-panel/test_host.sh` pasa en WSL (gcc 15.2, ASan y UBSan) y también sin sanitizers. [`test_panel_scan.c`](../../framework/mods/mods/panel-keydiag/test_panel_scan.c) cubre, con vistas EW simuladas:
  - contenedor hallado y abierto o cerrado, con una línea por cambio;
  - `depth-24` (25 visitados, aunque el contenedor estaba arriba), `budget-1024`, `duplicate`, `absent` y `off`;
  - censo de 1278 nodos con contenedores a profundidad 31 y 6, y sus dos límites;
  - fail-safe de 20 ms;
  - formato de la traza y etapas propias frente a ajenas;
  - `wtfg3_ew_panel_start` desactivando el recorrido tras una muerte en `scan`.
- 🟡 **Causa del crash:** sigue sin confirmar. La traza del próximo arranque sucio indicará si murió dentro de nuestro código y en qué etapa, o fuera (`stock` o `idle`). El tombstone o el `ew_wdg_anr` darán la pila.

### Secuencia esperada en la próxima prueba (fw 1600, `panel-keydiag-on`)

```text
[<ms>] I start: panel-keydiag v0.1.0 pid=<pid>
[<ms>] I flag: /data/local/tmp/wtfg3/panel-keydiag-on present
[<ms>] I target: ro.product.device=e3t_zv902 ro.build.version.incremental=38460
[<ms>] I target: G3 build 38460 supported
[<ms>] I trace: no previous session                (o: previous session ended in stage=...)
[<ms>] I gate: ... build-id ... ok                  (x3)
[<ms>] I bind: shared EW symbols verified
[<ms>] I log: worker running
[<ms>] I slots: 2 installed (key, bsp), RELRO restored
[<ms>] I ready: G3 EW bindings verified
[<ms>] I gui: first EwBspKeyEventProcess pass root=CoreRoot
[<ms>] I gui: alive passes=1 scans=0 max_scan_us=0
[<ms>] I drawer: scan=<motivo> visited=N depth=D containers=C dist=... closed=0 us=T changes_skipped=0
[<ms>] I gui: first key event through the EwBspGetKeyCommand slot
[<ms>] I drawer: census nodes=N max_depth=D containers=C at_depth=... us=T
[<ms>] I ew=208 event=press raw=1 stock_closed_250=... t_ms=...
[<ms>] I gui: alive passes=... scans=... max_scan_us=...   (cada 30 s)
```

| En el log o la traza | Lectura |
| --- | --- |
| `drawer: scan=budget-1024` + `census nodes=N` con N > 1024 | El árbol supera el presupuesto. Hay que subir el límite o recorrer de otra forma. |
| `drawer: scan=depth-24` + `census max_depth` > 23 | Una rama profunda aborta todo el recorrido. Hay que saltar la rama en vez de abortar. |
| `drawer: scan=duplicate` o `census containers` > 1 | Hay varios `DuDrawerContainer`. Hay que elegir el visible o el de la raíz activa. |
| `census containers=0` | El contenedor no está bajo la raíz del contexto BSP. |
| `drawer: scan=found ... dist=a,b,c,d` | Distancias reales. Con el drawer stock cerrado deberían ser todas 0. |
| Arranque sucio + `trace: previous session ended inside stage=X` | Murió en código nuestro, en la etapa X. El arranque siguiente aplica el fail-safe. |
| Arranque sucio + `stage=stock` o `idle` | Murió fuera de nuestros wrappers (`stock` = dentro del EW stock llamado desde el wrapper). Ver el tombstone. |
| `fail-safe: drawer scan took N us` | El recorrido es demasiado caro en HW. Ese tiempo es el dato a corregir. |

## Artefactos locales

`llvm-nm -D --defined-only` confirma que ambos binarios exportan únicamente `wtfg3_mod_entry`. Los binarios quedan en `framework/mods/build/`.

| Archivo | SHA-256 |
| --- | --- |
| `mod_panel_keydiag.so` (traza y diagnóstico, `247cd62`) | `c9a24d4948aa3fd02f41c960840e8d6763a6d4579fa7172e1b931b79de275970` |
| `mod_control_panel.so` (traza y diagnóstico, `247cd62`) | `3a861e1b6911debb2714321634083e4711f6c3f75e670d71835e131e30539973` |
| `mod_panel_keydiag.so` (con log a archivo, `714b542`) | `5c212318ac9a9694e78bfd3e412b1d5681a87cfbac64c9b47b521a39890c9e58` |
| `mod_control_panel.so` (con log a archivo, `714b542`) | `6cc0aced643eeb2e77186d39fbd89cd8781fca0a48114d4c6a3853bcbcfd99c5` |
| `mod_panel_keydiag.so` (anterior, solo logcat) | `5fe1b61c152facce08157753e25289e2b315830bc9b146ca65683f7377a3bca5` |
| `mod_control_panel.so` (anterior, solo logcat) | `9fe4fe6b61c7eb90a265aa602c0cd93cdeb0d6324b7c6212fc6284c37dbba662` |
