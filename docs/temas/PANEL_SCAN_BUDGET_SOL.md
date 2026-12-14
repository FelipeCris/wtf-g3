# Presupuesto de recorrido EW del panel G3

Rama `fix/panel-scan-budget`, base `a362792`. Objetivo en `e3t_zv902`,
firmware `01.00.1600`, build `38460`.

## Diagnóstico y decisión

- ✅ En la [prueba de primer arranque](PANEL_KEYDIAG_FIRSTBOOT_SOL.md#resultado-en-gafas-10-de-diciembre-2ª-g3-fw1600-registrado-por-el-coordinador),
  el árbol FPV tuvo 1073–1155 nodos, profundidad 7 y un contenedor. El
  escaneo aborta antes de confirmar unicidad con el presupuesto de 1024.
  ❌ Se descarta la profundidad como causa en esos arranques.
- ✅ El escaneo de 1024 nodos tomó 0,7–1,15 ms y el censo completo 0,67–0,95 ms.
  Se registraron picos de 2,778 ms y 4,328 ms. El corte de 2 ms cerró ambos
  recorridos tras 33–580 escaneos. El diferido de primer arranque se armó
  tras 192–309 pasadas completas y 1000–1223 ms. Fuente: la misma prueba.
- ✅ [El recorrido compartido](../../framework/mods/ew_panel_ew.c) admite 2048
  nodos, con margen de 893 respecto al mayor censo observado, y conserva la
  profundidad 24. El corte cooperativo de 3 ms cubre los tiempos habituales
  y el pico de 2,778 ms, y descarta una demora como la de 4,328 ms. La
  comprobación se hace entre llamadas EW y al terminar, así que una llamada
  en curso puede terminar después del límite.
- ✅ Tras un corte, el estado vuelve a `unknown` y se reinicia la ventana de
  250 ms de cierre continuo. El siguiente intento se permite a los 100 ms
  desde el inicio del primero que caducó, o a los 200 ms desde el segundo
  consecutivo. Se omiten las muestras periódicas, las muestras por tecla y
  el censo durante la pausa. Las teclas siguen llegando al observador y a
  stock. Un recorrido dentro de tiempo reinicia la racha, incluso si la
  estructura del árbol deja el resultado en `unknown`. El tercer corte
  consecutivo suspende ambos recorridos hasta el reinicio del proceso.
- ✅ El censo conserva su corte de 4 ms, su intervalo de 5 s y su límite
  de 8192 nodos/64 niveles. Se suspende por separado tras tres cortes
  consecutivos. La pérdida del reloj durante un recorrido conserva el
  cierre inmediato de ese recorrido. Se conservan el diferido de 32
  pasadas completas y 1000 ms, el fail-safe de la traza anterior, los
  gates de Build ID, `default:false` y los slots del panel y del compositor.
- ✅ La [regresión de 1155 nodos](../../framework/mods/mods/panel-keydiag/test_panel_scan.c)
  falló en Ubuntu WSL con el código base. Con el ajuste, la suite host
  (`sh framework/mods/mods/control-panel/test_host.sh`, GCC 15.2) pasó 19/19
  normal y 19/19 con `SANITIZE=1` (ASan/UBSan). Cubre el árbol completo, el reinicio de
  admisión tras un exceso puntual y el corte por excesos repetidos.
- 🟡 Aceptación en gafas pendiente para los dos mods. El recorrido es común
  para G3 1400 y 1600. Las mediciones disponibles son de 1600, build 38460.

## Commits

| Hash | Asunto |
| --- | --- |
| `b829e22` | `docs(panel): registrar el diagnostico de presupuesto EW` |
| `42bee84` | `fix(panel): ampliar el recorrido EW y reintentar tras excesos de tiempo` |
| `a0ca509` | `build(panel): aceptar NDK_CC al compilar ambos mods` |

El commit del procedimiento de aceptación se localiza con
`git log --oneline -- docs/temas/PANEL_SCAN_BUDGET_SOL.md`.

## Binarios Android

✅ Los dos `build.sh` aceptan `NDK_CC` y conservan `CC` como alternativa.
Compilados desde Git Bash con NDK r25c (Clang 14.0.7, API 28) y
`-Wall -Wextra -Werror`. `llvm-readelf -h -d --dyn-syms --wide`
confirma ELF64 AArch64, `NOW NODELETE` y un único export definido,
`wtfg3_mod_entry`, en cada binario.

| Artefacto local en `framework/mods/build/` | SHA-256 |
| --- | --- |
| `mod_panel_keydiag.so` | `292e3aa1d41f50660ae3f7453787300853ee9597a4e0a352e140aa15649d314e` |
| `mod_control_panel.so` | `0ce4ac348d2457c26aa78e0b0b672cd3530eb1c5664ac728fc613b7e338c33f3` |

## Prueba en gafas con el harness

🟡 Ejecutar con una G3 `e3t_zv902` build `38460`, en PowerShell como
Administrador desde la raíz del worktree. Usar una unidad limpia o revertida
entre pruebas de mods y guardar la evidencia anterior antes de `preboot`,
que limpia el estado de prueba y la traza. Usar el loader del checkout
principal si el worktree solo contiene los builds de los dos mods.
✅ Sintaxis PowerShell del harness y de los bloques de esta sección validada
con el parser local.

1. Preparar solo el diagnóstico mediante
   [`Test-LoaderOnHardware.ps1`](../../framework/install/Test-LoaderOnHardware.ps1).

   ```powershell
   $harness = '.\framework\install\Test-LoaderOnHardware.ps1'
   $loader = '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so'
   & $harness -Phase enable-adb
   & $harness -Phase status
   # Continuar tras comprobar e3t_zv902, build 38460 y uid=0.
   & $harness -Phase preboot -Loader $loader -Mods (Resolve-Path 'framework/mods/build/mod_panel_keydiag.so').Path -Flags panel-keydiag-on
   ```

2. Reiniciar físicamente. Con FPV y todos los drawers stock cerrados, esperar
   el asentamiento y al menos 250 ms de cierre continuo. Pulsar el 5D y Back,
   anotando el botón físico y su código EW. Repetir con un drawer stock
   abierto, y luego al cerrarlo y esperar más de 250 ms. Dejar más de 5 s
   entre pulsaciones para comparar censos. Tras al menos 30 s desde el inicio
   del loader, recoger el resultado. Repetir al menos un arranque físico
   sin pasar de nuevo por `preboot` o `reset` para conservar la traza.

   ```powershell
   & $harness -Phase verify
   ```

   | Señal en los logs | Resultado esperado |
   | --- | --- |
   | `gui: drawer walks deferred` → `gui: drawer walks armed after …` | Al menos 32 pasadas completas y 1000 ms. Las teclas durante la espera salen con `unknown`. |
   | `drawer: scan=found visited=… depth=… containers=1 dist=… closed=… us=…` | Contenedor único. En FPV se esperan aproximadamente 1073–1155 nodos y profundidad 7, según los censos anteriores. |
   | `stock_closed_250=yes` | Cuatro distancias en cero y 250 ms de cierre continuo. |
   | `stock_closed_250=no` | Drawer abierto o cierre observado durante menos de 250 ms. Contrastar con `dist=…` y `closed=…`. |
   | Si se registra un pico, `drawer: scan=time-limit` y `retry in 100 ms (1/3 consecutive)` | `unknown` durante la pausa. Un recorrido a tiempo vuelve a producir `found` y rearma la ventana de cierre. El siguiente pico aislado empieza otra vez en `1/3`. |
   | `boot marked clean after 30s`, PID estable y sin `crashes=` nuevo | Señal de estabilidad de esa ejecución. Si hay reinicio, guardar la traza y el tombstone del PID previo antes de repetir. |

3. Repetir con el panel visual en una unidad revertida. Guardar el
   `verify` del diagnóstico antes de revertir. Tras el nuevo reinicio
   físico, confirmar que EW `208` abre el panel derecho solo después de
   los 250 ms cerrados y que Back lo cierra con el foco restituido.
   `control-panel.log` registra `drawer: scan=found …`, `panel attached:
   right edge` y `panel detached`. La clasificación por tecla se imprime
   en `panel-keydiag.log`.

   ```powershell
   & $harness -Phase revert
   # Reiniciar físicamente y comprobar el arranque stock antes del siguiente preboot.
   & $harness -Phase preboot -Loader $loader -Mods (Resolve-Path 'framework/mods/build/mod_control_panel.so').Path -Flags control-panel-on
   # Reiniciar físicamente, ejecutar la secuencia del panel y esperar al loader.
   & $harness -Phase verify
   ```

   Para comprobar convivencia con `analog-compositor`, repetir con el
   panel visual y el compositor instalados en el mismo ensayo. Usar el
   [procedimiento de plane-punch](ANALOG_COMPOSITOR_G3.md#prueba-corta-en-gafas--paso-9)
   y confirmar que el compositor adquiere `EwBspTouchEventProcess` mientras
   el panel registra teclas por sus slots habituales.
