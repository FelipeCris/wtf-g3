# Compositor analógico G3 a 60 cuadros/s

Rama `perf/analog-compositor-60fps`, base `f7cff4d`. Goggles 3 `e3t_zv902`,
firmware `01.00.1600`, build `38460`.

- ✅ Línea base en gafas con `anim_loop.sh 0`: ARGB ~8,6 cuadros/s,
  NV12 ~12,4 cuadros/s y productor ~14 cuadros/s. NV12 validado con
  stride 2048 y UV en 2 211 840 B. [Bitácora](ANALOG_COMPOSITOR_G3.md#etapa-1--prueba-de-velocidad-10-de-diciembre).
- ✅ Línea base reproducida en host con `framework/mods/mods/analog-compositor/test_host.sh`:
  645/0 tanto en WSL (ASan/UBSan) como en MinGW UCRT64 (`SANITIZERS=`).
- ✅ `analog_compositor.c` suma 33 ms de espera tras el trabajo de cada
  iteración con la configuración predeterminada. Aun con coste cero, el
  sondeo limita la ruta a ~30 cuadros/s.
- ✅ Instrumentación en `plane-punch`, por ventana de aproximadamente 10 s:
  cada fase escribe `media/máximo/muestras` en µs. Lectura mide la carga
  de un archivo nuevo. Render mide conversión, ampliación y escrituras
  de píxeles. VOP suma reciclaje/adquisición (incluida espera VSYNC)
  y envío. `received` cuenta archivos válidos observados, `discarded`
  cuenta descartes de esos cuadros, `pending` indica un cuadro retenido
  al cierre y `shown` cuenta envíos aceptados con el blending habilitado.
  Un archivo sustituido antes de poder abrirlo queda fuera de `received`.
- ✅ Benchmark inicial en WSL, GCC `-O2`, 600 cuadros, archivo caliente
  y VOP simulado: **428,7 cuadros/s**. Lectura 66/155 µs,
  render 2265/3687 µs, VOP simulado 0/10 µs (media/máximo).
- ✅ NV12 3× en `plane-punch`: cada bloque ARGB 2×2 alimenta 6×6 Y y
  3×3 UV. Las filas se construyen en memoria con caché y se copian
  a ION sin releer el mapeo ni generar el ARGB de 1920×1080. La comparación
  contra la ruta anterior es bit a bit para Y, UV y VU, incluidos los
  bordes y el padding con stride 2048. WSL ASan/UBSan y MinGW: 681/0.
- ✅ Tras la conversión nueva, mismo benchmark: **942,2 cuadros/s**.
  Lectura 48/180 µs, render 1012/2747 µs y VOP simulado 0/2 µs.
  La media de render pasa de 2265 a 1012 µs (−55 %).
- ✅ `source=test` genera barras y un cuadro móvil en memoria solo en
  `plane-punch`. `test_fps=60` usa plazos monotónicos sin acumular el
  coste de render. `test_fps=0` quita la espera entre envíos aceptados.
  `gen_us` mide la generación y `source_skipped` cuenta plazos vencidos
  sin producir un cuadro. WSL ASan/UBSan y MinGW: 1898/0, incluyendo
  600 plazos de 60 Hz sin deriva y el salto tras un retraso de 100 ms.
- ✅ Benchmark sintético en WSL: **948,8 cuadros/s**. Generación
  17/78 µs, render 1035/2710 µs y VOP simulado 0/2 µs.
- ✅ `source=file` en `plane-punch` usa inotify sobre el directorio
  para despertar cuando cambia `sdr-canvas.bin` por rename. Conserva
  el sondeo en `frame_ms` como respaldo, también al perder el watch.
  En un sondeo de archivo sin cambios consulta metadatos y reutiliza
  el canvas sin abrirlo. WSL ASan/UBSan 1913/0 y MinGW 1898/0.
- ✅ Ensayo WSL (sistema Linux, 120 publicaciones a 60 Hz, mensajes
  pequeños, de escritura a lectura): sondeo de 33 ms capturó 61/120,
  latencia 11,40/22,41 ms (media/máx.). Con inotify capturó 120/120
  y 0,22/0,62 ms. La suite verifica el rename, el filtrado de temporales,
  el borrado y la pérdida del watch. ❌ DrvFS no reprodujo esas
  notificaciones. El caso de integración usa el sistema Linux de WSL.
- ✅ ARGB 3× en `plane-punch` también replica filas desde caché, con
  equivalencia bit a bit y respeto del padding. Benchmark WSL: render
  386/765 → 342/691 µs y 2312,7 → 2571,5 cuadros/s.
- 🟡 Pendiente la prueba visual en G3.

## Medición reproducible en host

Ejecutar desde la raíz de la rama. Los benchmarks compilan con `-O2`,
descartan 24 cuadros de calentamiento y cronometran los 600 siguientes.

```sh
sh framework/mods/mods/analog-compositor/test_host.sh
CC=gcc SANITIZERS= sh framework/mods/mods/analog-compositor/test_host.sh
SANITIZERS= sh framework/mods/mods/analog-compositor/test_host.sh --bench-nv12
SANITIZERS= sh framework/mods/mods/analog-compositor/test_host.sh --bench-test-nv12
SANITIZERS= sh framework/mods/mods/analog-compositor/test_host.sh --bench-argb
```

| Ruta en WSL | Lectura o generación media/máx. (µs) | Render media/máx. (µs) | VOP simulado media/máx. (µs) | Cuadros/s |
| --- | ---: | ---: | ---: | ---: |
| NV12 archivo, previo a optimizar | 66/155 | 2265/3687 | 0/10 | 428,7 |
| NV12 archivo, final | 41/129 | 959/2790 | 0/18 | 998,6 |
| NV12 sintético, final | 17/108 | 961/1487 | 0/2 | 1021,1 |
| ARGB archivo, previo a optimizar | 45/151 | 386/765 | 0/13 | 2312,7 |
| ARGB archivo, final | 45/174 | 342/691 | 0/30 | 2571,5 |

El benchmark de archivo usa una lectura caliente del canvas de 921 664 B
y el benchmark sintético genera cuadros sin pausa. El mock usa RAM con caché
y simula los ioctls y el reciclaje de slots. Los promedios de 0 µs se deben
a la resolución y al redondeo entero. Las cifras de gafas disponibles
son las del baseline con productor externo. Quedan por medir los tiempos
en ION uncached y el scanout real con esta rama.

- ✅ Compositor final: WSL con ASan/UBSan **1914/0**, MinGW UCRT64 sin
  sanitizers **1899/0**. Los 15 checks adicionales son de inotify en Linux.
- ✅ VOP compartido y su prueba sin cambios frente a `f7cff4d`. Suite de
  regresión **219/0** en WSL con ASan/UBSan y en MinGW. Los tests incluyen
  el layout N3, el layout wide G3 y el reciclaje de slots.
- ✅ NDK r25c, API 28, ELF64 AArch64 DYN, `NOW NODELETE`. Único símbolo
  dinámico definido y exportado: `wtfg3_mod_entry`. Artefacto local
  `framework/mods/build/mod_analog_compositor.so`, 62 328 B, SHA-256
  `6d4d4d0c9b94dd210cf36c4ad254a7867d245476871f5389793b5a052836e195`.
- ✅ Gates, estados de GRAPH0 y código de la GUI sin cambios. Las
  conversiones, fuentes, relojes y esperas nuevos se usan desde el worker
  en `plane-punch`. Se mantiene `fmt=auto` → NV12 y `default:false`.

## Prueba en gafas

🟡 Prueba pendiente en Goggles 3 `e3t_zv902`, fw `01.00.1600`, build `38460`.

1. Desde la raíz del worktree, compilar el mod en MSYS2. En PowerShell como
   administrador, usar el loader conocido de G3 y conectar solo las gafas
   de prueba. Mantener el daemon de RF y `anim_loop.sh` detenidos.

   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd sh framework/mods/mods/analog-compositor/build.sh
   ```

   ```powershell
   $test = '.\framework\install\Test-LoaderOnHardware.ps1'
   $loader = (Resolve-Path '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so').Path
   $mod = (Resolve-Path '.\framework\mods\build\mod_analog_compositor.so').Path
   $adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   $state = '/data/local/tmp/wtfg3'
   ```

2. Si estas gafas conservan los mods de otra sesión de este harness, usar
   `& $test -Phase revert -Adb $adb` y reiniciar físicamente antes de preparar
   esta prueba aislada. Ejecutar `preboot` con solo el compositor y verificar
   que informa `install OK` y el mod instalado. Reiniciar físicamente.

   ```powershell
   & $test -Phase preboot -Loader $loader -Mods $mod -Flags analog-compositor-on -Adb $adb
   ```

3. Comprobar que la interfaz arranca y responde, esperar al menos 30 s de
   arranque y ejecutar `verify`. Buscar un solo `mod loaded: analog-compositor`,
   `ready: waiting for analog-on` y `boot marked clean after 30s`. Si hay
   reinicios del proceso o `crash-guard: unclean previous boot`, guardar
   el resultado de `verify` antes de activar la fuente.

   ```powershell
   & $test -Phase verify -Adb $adb
   ```

4. Activar `plane-punch` con fuente interna a 60 Hz y dejarla al menos
   32 s para obtener tres ventanas. Comprobar las barras y el cuadrado móvil
   a pantalla completa, los colores, el 5D y los menús encima del vídeo.

   ```powershell
   & $adb shell "printf 'mode=plane-punch\nfmt=auto\nsource=test\ntest_fps=60\n' > $state/analog-compositor.conf"
   & $adb shell "touch $state/analog-on"
   Start-Sleep -Seconds 32
   & $adb shell 'cat /proc/display/status'
   & $adb shell "tail -n 28 $state/analog-compositor.log"
   ```

   Buscar VOP 0 a 1920×1080@100, VIDEO0 en orden 0 y GRAPH0 en orden 2.
   Las líneas esperadas tienen esta forma (los puntos suspensivos son
   valores variables).

   ```text
   conf: file mode=plane-punch … source=test test_fps=60 rejected=0
   view: off -> canvas
   plane: acquired VIDEO0 fmt=NV12 scaler=0 upscale=1 order=0 … dst=1920x1080@0,0
   nv12: submit plane=4 … fmt=2 1920x1080 planes=2 bytes=3317760 … cached=0 rc=0
   nv12: Y stride=2048 off=0 rows=1080 bytes=2211840 UV stride=2048 off=2211840 rows=540 bytes=1105920
   punch: open GRAPH0 hole (view=canvas)
   stats: mode=plane-punch view=canvas fmt=nv12 frames=… errors=0 order=0 punch_img=yes … window_ms=… shown=… received=… discarded=0 pending=0 read_us=0/0/0 render_us=… vop_us=… source=test gen_us=… source_skipped=0
   ```

   Calcular `1000 × shown / window_ms` en las dos ventanas posteriores al
   arranque. La meta es ~60 envíos/s (unos 600 por ventana de 10 s), con
   `shown` y `received` iguales y `source_skipped=0`. Si el ritmo cae, guardar
   `gen_us`, `render_us`, `vop_us` y el estado del plano. Para confirmar
   cuadros distintos en pantalla, grabar el patrón a 240 fps o más y contar
   cambios de posición del cuadrado durante un segundo de reproducción.

5. Retirar `analog-on`, comprobar el fondo stock y dejar al worker observar
   la desactivación antes de volver a activar. Repetir con `test_fps=0` para
   medir el máximo del dispositivo y guardar también dos ventanas estables.

   ```powershell
   & $adb shell "rm -f $state/analog-on"
   Start-Sleep -Milliseconds 200
   & $adb shell "printf 'mode=plane-punch\nfmt=auto\nsource=test\ntest_fps=0\n' > $state/analog-compositor.conf"
   & $adb shell "touch $state/analog-on"
   Start-Sleep -Seconds 32
   & $adb shell 'cat /proc/display/status'
   & $adb shell "tail -n 28 $state/analog-compositor.log"
   ```

6. Retirar el selector y la configuración, mover el 5D para dar paso al BSP
   si hace falta y comprobar la restauración del fondo stock. Ejecutar
   `verify` para conservar el log completo y el estado de arranque.

   ```powershell
   & $adb shell "rm -f $state/analog-on $state/analog-compositor.conf"
   & $test -Phase verify -Adb $adb
   ```

   Esperar `plane: released (analog off) pushed=… errors=0` y
   `punch: background restored restores=…`. Conservar los resultados
   en una captura local e incorporar a la bitácora las tasas medidas y la
   observación visual. Para retirar el loader de esta prueba aislada, usar
   `& $test -Phase revert -Adb $adb` y reiniciar físicamente.

## Commits

| Hash | Asunto |
| --- | --- |
| `f91e0e8` | `docs(analog-compositor): registrar linea base de 60 fps` |
| `c8047a3` | `perf(analog-compositor): medir fases y cuadros del compositor` |
| `d68237b` | `perf(analog-compositor): ampliar y convertir filas NV12 en cache` |
| `2d0936c` | `feat(analog-compositor): agregar fuente sintetica de 60 Hz` |
| `cc589a2` | `perf(analog-compositor): presentar al cambiar el canvas` |
| `ff1d564` | `perf(analog-compositor): copiar filas ARGB desde cache` |
| Este commit | `docs(analog-compositor): registrar resultados y prueba de 60 fps en G3` |
