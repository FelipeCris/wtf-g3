# Primer arranque de `panel-keydiag` en G3

Rama `fix/panel-keydiag-firstboot`, base `e63c561`. Caso observado en G3
`e3t_zv902`, firmware `01.00.1600`, build `38460`.

## Reconstrucción estática

- ✅ La [prueba anterior](CONTROL_PANEL_IMPL_SOL.md#prueba-en-gafas-con-log-a-archivo-9-de-diciembre-b63593b) dejó como última línea `gui: first EwBspKeyEventProcess pass root=CoreRoot` en `t=13992 ms` y el loader registró `crashes=1` al reiniciar. El tiempo corresponde al marcador de la primera pasada. No hay traza ni pila de esa muerte.
- ✅ En el ELF local `captures/full-dump-20261204-160932/system/lib64/libew_gls.so`, `EwGuiRun @ 0x968534` llama al BSP por PLT en `0x9689fc`. El wrapper lee `context+0` y hace `EwCastObject(..., __vmt_CoreRoot)` antes de emitir el marcador. `EwBspKeyEventProcess @ 0x968300` consulta la tecla en `0x968340` y `0x9683d8` y pasa la raíz al dispatch stock en `0x9683ac`–`0x9683bc`. En `38460`, las reubicaciones están en `0x6cdff38` para el BSP y `0x6cdfed0` para las teclas. Se contrastó la versión `714b542` de [`ew_panel_ew.c`](../../framework/mods/ew_panel_ew.c) con el desensamblado de esos rangos.
- ✅ En `714b542`, para una raíz válida y un reloj válido, el marcador da paso a `wtfg3_sample` **antes** de llamar al BSP original. `wtfg3_sampled_root` vale cero y `wtfg3_sampled_ms` arranca en `UINT64_MAX`: la primera llamada supera el filtro periódico. El recorrido hace casts por nodo, busca unicidad y llama a `CoreGroup_GetViewAtIndex @ 0x7224a8`. Las cargas en `0x7224ac` (`group+96`) y `0x7224b8` (`view+32`) hacen que enumerar k hermanos por índice cueste O(k²). Si el recorrido acepta un contenedor, lee cuatro distancias (`DuDrawerDrawer_OnGetCurrentDistance @ 0x8da894`). El callback `frame` de `panel-keydiag` es nulo. Una tecla válida en el BSP stock dispara otro muestreo antes de registrarse y volver a stock.
- ❌ El censo como causa del crash histórico. Llegó después, en `0869c44`. En la base de esta rama puede ejecutarse en la misma primera pasada si el BSP entrega una pulsación (`edge == 1`); la ruta es `wtfg3_key_hook` → `wtfg3_sample` → `wtfg3_run_census`. La traza de la base restaura la etapa anterior antes de leer las cuatro distancias. Los límites de tiempo de la base se verifican al terminar el recorrido.
- 🟡 El primer escaneo es el candidato propio inmediato. Una vista, enlace o clase con vida útil inválida podría provocar un fallo dentro de una llamada EW. Un recorrido caro podría retrasar la GUI. Una raíz que pasa el cast no prueba que sus descendientes estén listos. La pila o `ew_wdg_anr` permiten distinguir estas hipótesis de un fallo en stock o ajeno al mod. El presupuesto 1024/24 explica que el recorrido se quede sin resultado si el árbol FPV lo rebasa; el censo en gafas cuantificará el caso.

## Endurecimiento y verificación

✅ La suite anterior emitió 13 grupos PASS en WSL. La regresión de primera pasada compila y falla deliberadamente con el código base en `test_firstboot`: una tecla llega al callback con observación de drawer en vez de `unknown`.

- ✅ El BSP y las teclas pasan por el mismo filtro. Hacen falta 32 pasadas BSP completas y 1000 ms con la misma raíz antes de recorrer. Un cambio de raíz o un reloj inválido reinicia el asentamiento y borra la observación acumulada. Las teclas siguen llegando con `stock_closed_250=unknown` durante la espera.
- ✅ El reloj monotónico limita el escaneo a 2 ms y el censo a 4 ms. Se comprueba entre llamadas EW y al terminar, incluidas las lecturas de distancia, cubiertas por `stage=scan`. Un escaneo que caduca descarta su resultado y deshabilita ambos recorridos para esa sesión. Si el censo caduca, se deshabilita solo el censo. El corte es cooperativo y puede ocurrir cuando retorna una llamada EW en curso.
- ✅ Se conserva el fail-safe de la sesión precedente. Si falta la traza solicitada, quedan habilitadas las teclas y se cierran los recorridos. El primer latido marca `passes=1 scans=0` incluso con menos de 30 s de uptime.
- ✅ La suite host con el ajuste emitió 15 grupos PASS en WSL. Los dos `build.sh` del panel compilaron con NDK r25c. `llvm-readelf` y `llvm-nm` verificaron ELF64 AArch64, `NOW NODELETE` y el export `wtfg3_mod_entry` en el diagnóstico.
- ✅ Con GCC 15.2 en WSL, `sh framework/mods/mods/control-panel/test_host.sh` y la misma ejecución con `SANITIZE=1` (ASan y UBSan) emitieron **17 grupos PASS cada una, sin fallos**. El reloj simulado cubre el último retorno de distancia que caduca y la pérdida de reloj durante el recorrido. El BSP simulado verifica la llegada de la tecla y la traza de la primera pasada, el reinicio al cambiar de raíz y la ausencia de reintentos tras un fail-safe.
- ✅ `gcov` sobre `test_panel_scan` midió 100 % de líneas en el asentamiento y la comprobación del tiempo (18 y 13 líneas, respectivamente), 93,18 % en `wtfg3_sample` y 100 % en `wtfg3_run_census`. El archivo entero obtuvo 56,28 %, incluyendo el enlace a imágenes EW y la instalación de slots que el host simulado no ejecuta.
- 🟡 Pendiente la comprobación en gafas.

## Lectura de `stock_closed_250`

✅ Se conservan los presupuestos de 1024 nodos/24 niveles para decidir y 8192/64
para diagnosticar. El escaneo solo acepta un contenedor único en el árbol
completo. Identifica el cierre cuando las cuatro distancias son cero y exige 250
ms de muestras continuas, con no más de 100 ms entre muestras. Si encuentra un
contenedor temprano y luego topa un límite, el resultado es `unknown`. El censo
parcial proporciona un mínimo observado y registra `limit 8192`, `limit 64` o
`time-limit`, según corresponda.

🟡 Elevar el presupuesto periódico puede aumentar el coste del hilo GUI y el
límite de 2 ms puede producir más `unknown` en FPV. Un observador basado en
eventos de cada drawer necesitaría evidencia de identidad, alta y baja de los
contenedores para preservar la unicidad. Esperar a medir el censo y `us=` en
gafas antes de ajustar el recorrido periódico.

## Prueba en gafas

🟡 Secuencia pendiente para la G3 `e3t_zv902` build `38460`, con el loader ya
instalado, ADB root autorizado y escritura en `/vendor` disponible. Habilitar
solo `panel-keydiag`. Guardar evidencia anterior antes de iniciar un ensayo nuevo.

1. Desde la raíz del worktree, compilar y comprobar el destino en PowerShell.

   ```powershell
   $env:CC = '/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang'
   sh framework/mods/mods/panel-keydiag/build.sh
   if ($LASTEXITCODE) { throw 'Falló el build de panel-keydiag' }
   $adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   & $adb shell getprop ro.product.device
   & $adb shell getprop ro.build.version.incremental
   & $adb shell id
   ```

2. Con `e3t_zv902`, `38460` y `uid=0`, actualizar el binario por renombrado
   en `/vendor`; así se conserva el archivo que pueda estar mapeado en el
   proceso actual. Detenerse si existe `DISABLED` o `control-panel-on`.

   ```powershell
   & $adb shell 'test ! -e /data/local/tmp/wtfg3/DISABLED && test ! -e /data/local/tmp/wtfg3/control-panel-on && test -d /vendor/lib64/wtfg3-mods && mount -o remount,rw /vendor'
   if ($LASTEXITCODE) { throw 'Revisar flags y montaje de vendor' }
   & $adb push framework/mods/build/mod_panel_keydiag.so /vendor/lib64/wtfg3-mods/.panel-keydiag.new
   if ($LASTEXITCODE) { throw 'Falló la copia del mod' }
   & $adb shell 'cd /vendor/lib64/wtfg3-mods && chmod 0644 .panel-keydiag.new && chcon u:object_r:vendor_file:s0 .panel-keydiag.new && mv .panel-keydiag.new mod_panel_keydiag.so && mount -o remount,ro /vendor && mkdir -p /data/local/tmp/wtfg3/enabled && touch /data/local/tmp/wtfg3/enabled/mod_panel_keydiag.so /data/local/tmp/wtfg3/panel-keydiag-on'
   if ($LASTEXITCODE) { throw 'Falló la activación del mod' }
   ```

3. Reiniciar y capturar en dos arranques. En cada uno, mover el 5D al aparecer
   FPV y volver a pulsar con el drawer abierto, tras cerrarlo y más de 250 ms
   después. Dejar más de 5 s entre pulsaciones al comparar censos y dar al loader
   al menos 30 s desde `start` antes de recoger el log. Conservar la traza entre
   reinicios.

   ```powershell
   & $adb reboot
   & $adb wait-for-device
   # Tras la secuencia de 5D y la espera del loader
   & $adb shell pidof dji_glasses
   & $adb shell cat /data/local/tmp/wtfg3/loader.log
   & $adb shell cat /data/local/tmp/wtfg3/panel-keydiag.log
   & $adb shell cat /data/local/tmp/wtfg3/panel-keydiag.trace
   & $adb shell 'ls -lt /data/tombstones/tombstone_* /blackbox/system/ew_wdg_anr_* 2>/dev/null'
   ```

| Señal por PID o arranque | Lectura |
| --- | --- |
| `ready`, `gui: drawer walks deferred`, `passes=1 scans=0`; luego `gui: drawer walks armed after …` con al menos 32 pasadas y 1000 ms | Se verifica en FW el orden. Una tecla durante la espera se registra con `unknown`. |
| `drawer: scan=…`; en una pulsación admitida, `drawer: census … us=…` | Se verifica el recorrido diferido. Un censo con más de 1024 nodos o profundidad de al menos 24 explica el motivo correspondiente del escaneo; los marcadores de corte indican que faltan datos. |
| `drawer: scan=time-limit`, seguido de `fail-safe` y teclas con `unknown` | El escaneo se cerró por tiempo. El censo queda suspendido en esa sesión. Si caduca solo el censo, mantiene su decisión de cierre el escaneo válido. |
| Mismo PID después de la espera y `boot marked clean after 30s`, sin `crashes=` nuevo, en ambos arranques | Criterio mínimo de éxito en gafas. Falta aún atribuir el crash histórico aunque se cumpla. |
| Reinicio y traza previa `scan` o `census` | Correlacionar el PID con el tombstone o `ew_wdg_anr` y guardar el archivo coincidente con `adb pull`. Una pila con las cargas de EW apunta al acceso, una pila del watchdog muestra dónde se bloqueó. En el PID siguiente deben quedar las teclas activas y los recorridos suspendidos. |
| Reinicio y traza previa `stock`, `idle` o `bsp` antes de armar el recorrido | El recorrido EW diferido queda fuera de esa etapa. La traza y la pila del PID previo delimitan la investigación. |

## Commits

| Hash | Asunto |
| --- | --- |
| `c346e30` | `docs(panel): trazar el primer escaneo de panel-keydiag` |
| `f28534b` | `test(panel): reproducir el acceso al drawer en la primera pasada` |
| `0077ea9` | `fix(panel): diferir y acotar por tiempo los recorridos EW en G3` |
| `f583abf` | `test(panel): verificar distancia tardia, reloj y fail-safe` |

El commit de este plan y su indexación se obtienen con `git log --oneline -- docs/temas/PANEL_KEYDIAG_FIRSTBOOT_SOL.md`.

## Resultado en gafas (10 de diciembre, 2.ª G3 fw1600, registrado por el coordinador)

Tres arranques con solo `panel-keydiag` (preboot desde unidad revertida; reinicios físicos).

- ❌ **1.er arranque (pid 980): murió `dji_glasses`** (`crash-guard: unclean previous boot, crashes=1`
  en pid 2406). El usuario vio la UI sin responder, pantalla negra y recuperación.
- ✅ **Tombstone de esa muerte** (`/data/tombstones/tombstone_00`): hilo **`McTutorialState`**
  (tid 2025), `SIGSEGV SEGV_MAPERR` en `0x74` (null deref), `#00 libapp_util.so
  (McTutorial::Manager::runStateMachine()+48)` ← `libduml_osal.so` ← `__pthread_start`.
  El `Abort message: 'Can't get mb_channel, the rmlsync channel attr is not enabled'` es
  ambiental: aparece también en un crash stock sin relación (`dji_media_server`, fw 24626,
  `captures/full-dump-20261204-160932/.../tombstone_1`), por lo que no se toma como causa.
- ✅ **Nuestro código no ejecutaba al morir:** la traza previa leída por pid 2406 es
  `stage=idle passes=248 keys=0 last_ms=16413`; el hilo GUI estaba vivo y el fallo es en
  otro hilo. Último log del pid 980: `drawer: scan=time-limit visited=10 … us=4328` (16282 ms).
- 🟡 **Correlación:** 2/2 primeros arranques con `panel-keydiag` murieron (histórico + este);
  0/1 con `analog-compositor` (mismo día). En frío la carga del mod tardó ~1,25 s
  (`scanning mods` +5129 ms → `mod loaded` +6378 ms; `bind` 272 ms) frente a ~16 ms en
  caliente. Hipótesis abiertas: carrera stock de `McTutorial` al arranque que nuestro mod
  ensancha (retardo/E-S en frío o los slots `key`/`bsp`), o fallo stock independiente.
- ✅ **2.º y 3.er arranque limpios** (`boot marked clean after 30s`, sin `crashes=` nuevo).
  Diferido OK: `drawer walks deferred` → `armed after 192–309 completed passes and 1000–1223 ms`;
  teclas durante la espera llegan a stock con `unknown`.
- ✅ **Causa de `stock_closed_250=unknown` medida:** `census nodes=1073–1155 max_depth=7
  containers=1` → el árbol rebasa `budget-1024` (no la profundidad). `scan` completo de
  1024 nodos ≈ 0,7–1,15 ms; `census` del árbol entero ≈ 0,67–0,95 ms.
- 🟡 **El corte de 2 ms dispara ocasionalmente** (`max_scan_us=2778`, también 4328 en frío) y
  apaga los recorridos toda la sesión (`scans=33` y `580` antes del corte). Ajuste propuesto:
  presupuesto ~2048 nodos y que un exceso puntual de tiempo salte esa muestra con back-off en
  vez de desactivar la sesión.
- ✅ **Códigos EW observados:** `205, 206, 207, 208` (direcciones del 5D), `209`, `201` (Back).

Pendiente: RE de `McTutorial::Manager::runStateMachine()+48` (qué objeto es nulo en `+0x74`,
quién lo inicializa y si depende de GUI/teclas o de tiempos de arranque) y un A/B en gafas de
primer arranque sin `panel-keydiag` (loader solo o `mod_probe`) para separar causa stock vs mod.

### A/B de primer arranque (10 de diciembre, registrado por el coordinador)

- ✅ **A — solo loader, sin mods** (revert → `preboot` sin `-Mods` → reinicio físico, 5D al
  aparecer la UI): `loader start pid 977`, `mods loaded: 0`, `boot marked clean after 30s`,
  sin `crashes=`; el usuario no vio pantalla negra.
- Resumen de primeros arranques tras `preboot`: `panel-keydiag` 2/2 murieron;
  `analog-compositor` 0/1; loader solo 0/1.
- 🟡 **Lectura:** el crash depende de que `panel-keydiag` esté cargado, aunque el tombstone
  muestra la muerte en el hilo DJI `McTutorialState` con nuestra traza en `stage=idle`.
  Hipótesis principal: el mod provoca o ensancha una carrera stock de arranque (tiempo de
  carga en frío, slots `key`/`bsp`), no un fallo en código propio. Muestras pequeñas; RE en
  curso en `docs/temas/MCTUTORIAL_CRASH_RE.md`.
