# NV12 en VIDEO0 del compositor analógico G3

Rama `fix/vop-nv12-video0`, base `53cc13b`. Goggles 3 `e3t_zv902`, firmware
`01.00.1600`, build `38460`.

## Diagnóstico inicial

- ✅ El [Paso 9](ANALOG_COMPOSITOR_G3.md#paso-9--resultado-en-gafas-10-de-diciembre-2-g3-fw1600-registrado-por-el-coordinador)
  registra NV12 negro con `VIDEO0`, orden 0, `punch_img=yes` y `frames=1 errors=0`.
  En la misma sesión, ARGB mostró el placeholder con los menús por encima.
- ✅ La ruta original escribía y entregaba el mismo slot del ring desde el worker.
  El ioctl usa `kapi_fmt=2`, dos planos lineales y UV intercalado. El conversor
  BT.601 de rango limitado genera Y entre 16 y 235. La prueba anterior solo
  contaba bytes de Y distintos de cero, condición que cumple incluso el negro.
- ✅ Divergencia verificable en el descriptor wide de `the third-party framework-analog-host`
  (`submit`, `0x108fc`–`0x10908`) frente a `framework/sdr/dji_vop_display.c`.
  El stride del tercero es 2048 B en ambos planos y UV empieza en 2 211 840 B.
  El compositor usaba 1920 B y UV empezaba en 2 073 600 B. El tamaño útil cambia
  de 3 110 400 a 3 317 760 B al igualar el layout wide.
- 🟡 La discrepancia de pitch y offset es la primera hipótesis del negro. Un
  consumidor que use el pitch wide recorrería filas y crominancia en posiciones
  distintas a las escritas por la ruta anterior, y el frame excedería por
  204 800 B su asignación redondeada. El retorno 0 de `PUSH_FRAME` confirma
  que el kernel aceptó la llamada. La lectura efectiva del DMA se verifica en gafas.

## Contraste con el HAL stock

✅ Evidencia local en `captures/full-dump-20261204-160932/system/lib64/libduml_hal.so`
(Build ID `444eb131dc95f2d66da2092fb5b49c3b`) y en
`captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/libexec/the third-party framework-analog-host`.
Ver también la configuración del plano del tercero.

| Campo | Ruta anterior del compositor | Tercero wide y layout del ajuste |
| --- | ---: | ---: |
| Imagen activa | 1920×1080 | 1920×1080 |
| Formato KAPI y nº de planos | 2, 2 | 2, 2 |
| Stride Y y UV | 1920 B | 2048 B |
| Y (offset, filas, bytes) | 0, 1080, 2 073 600 | 0, 1080, 2 211 840 |
| UV (offset, filas, bytes) | 2 073 600, 540, 1 036 800 | 2 211 840, 540, 1 105 920 |
| Tamaño útil | 3 110 400 B | 3 317 760 B |
| ION solicitado por slot del compositor (páginas de 4096 B) | 3 112 960 B | 3 317 760 B |

- ✅ `get_kapi_fmt_define` (`0x74df0`) busca pares DUSS→KAPI en `.rodata`
  (`0xb6110`, par `2,2` en `0xb6118`). `ioctl_disp_vop_push_frame` copia las
  descripciones de planos desde la estructura del llamador (`0x79d94`–`0x79de0`)
  y pasa el resultado a `0xc4204462` (`0x79f54`–`0x79f64`). El formato 2 es
  lineal y los strides y offsets son explícitos en el descriptor. El HAL
  transmite estos campos tal como los proporciona el tercero. Esto descarta
  una traducción DUSS→KAPI incorrecta o un pitch de 2048 impuesto por el HAL.
- ✅ El HAL obtiene tamaño, dirección física y handle compartido del mismo
  búfer (`0x79b20`–`0x79b84`). El compositor hace el equivalente vía ION y
  pone en el descriptor `GET_PA.size` cuando está disponible. El tercero
  solicita su único búfer con alineación 1024 y flag DUSS `0x10` (*cached*),
  inicializa con Y=16 y UV=128 y usa `dmb ish` y `duss_hal_mem_sync_ext(...,2,...)`
  (`allocate`, `0x10460`–`0x10558`). `2` ahí pertenece a la API DUSS.
  El compositor conserva ION *uncached* con alineación solicitada de 1024 B.
- ✅ El tercero habilita el blending al adquirir el plano, registra callback,
  hace un `push_frame` y limpia las escrituras posteriores en el mismo búfer.
  El compositor escribe un slot libre, lo entrega al driver y luego activa
  el blending. El worker solicita perforar `GRAPH0` cuando tiene un frame
  aceptado y el blending activo. El mismo slot queda en vuelo hasta que el
  driver devuelva su cookie o se libere el plano. Un placeholder estático
  implica una entrega al iniciar la selección. Las actualizaciones cambian de
  slot según el ring existente.
- ❌ Conversión a luma negra en el host. Se mantiene BT.601 limitado. Los
  coeficientes enteros Y, U y V son `(66,129,25)`, `(-38,-74,112)` y
  `(112,-94,-18)`, con dithe third-party framework 256 y offsets 16, 128 y 128. Los casos con
  color comprueban negro `(16,128,128)`, blanco `(235,128,128)`, rojo
  `(82,90,240)`, verde `(144,54,34)` y azul `(41,240,110)`. Una lectura
  incorrecta de UV puede teñir la imagen. Las muestras del marco y la barra
  cian distinguen una superficie con luma válida de un búfer negro.

## Ajuste y verificación

- ✅ `framework/sdr/dji_vop_display.c` usa alineación de 256 B para el layout
  NV12 1920×1080 únicamente con `tolerant_probe`, VOP 0 y `VIDEO0`. La
  asignación, las escrituras de ambos caminos de entrada y el descriptor de
  `PUSH_FRAME` comparten el cálculo. La regresión N3 verifica los strides de
  1920 B, los tamaños, los offsets, el slot y los bytes para el mismo tamaño
  con el sondeo desactivado. También pasan las 185 comprobaciones originales.
- ✅ `analog_compositor_engine.h` registra el descriptor, tamaño de ION y
  tres muestras YUV del primer slot aceptado por adquisición, desde el worker
  antes de mostrar el plano. El test verifica las muestras del placeholder,
  los cuatro colores del siguiente frame y que el log se emite una sola vez.
- ✅ Host `test_host.sh` **645/0** tanto en WSL (GCC 15.2, ASan/UBSan) como
  en MinGW UCRT64 (GCC 16.2, `CC=gcc SANITIZERS=`). `test_dji_vop_display`
  **219/0** en ambos. Antes del ajuste, el nuevo caso wide fallaba 8
  comprobaciones únicamente en la variante con sondeo G3.
- ✅ `build.sh` con NDK r25c, Android API 28 y `-Werror`.
  `llvm-readelf --dyn-syms --wide` identifica `wtfg3_mod_entry` como único
  export. ELF64 AArch64 `DYN`, `NOW NODELETE`. Artefacto local ignorado
  `framework/mods/build/mod_analog_compositor.so`, 55 448 B, SHA-256
  `753f7dec2dd2661295439588a6db7fb3dd02310e99a639ebc9eeeea8ee183465`.
- 🟡 Visibilidad y color de NV12 pendientes en G3 `38460`. El modo
  `fmt=auto` sigue solicitando ARGB. El contraste de caché y estado del
  plano es el siguiente frente si persiste el negro con las muestras correctas.

## Prueba en gafas

1. En PowerShell como administrador, con las G3 `38460` de prueba y el daemon de
   RF detenido, preparar solo `analog-compositor` y el loader conocido. Usar el
   `.so` de esta rama.

   ```powershell
   $test = '.\framework\install\Test-LoaderOnHardware.ps1'
   $mod = (Resolve-Path '.\framework\mods\build\mod_analog_compositor.so').Path
   $loader = (Resolve-Path '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so').Path
   $adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   & $test -Phase preboot -Loader $loader -Mods $mod -Flags analog-compositor-on -Adb $adb
   ```

2. Reiniciar físicamente, comprobar que la UI DJI responde y activar la
   selección explícita de NV12.

   ```powershell
   & $test -Phase enable-adb -Adb $adb
   & $test -Phase permissive -Adb $adb
   & $adb shell "printf 'mode=plane-punch\nfmt=nv12\n' > /data/local/tmp/wtfg3/analog-compositor.conf"
   & $adb shell touch /data/local/tmp/wtfg3/analog-on
   ```

3. Dejar la selección activa al menos 11 segundos. Comprobar el marco y la
   barra cian sobre el fondo oscuro a pantalla completa, con los menús visibles
   encima y el 5D fluido. Leer el estado del display mientras el plano está activo.

   ```powershell
   & $adb shell cat /proc/display/status
   ```

4. Retirar `analog-on`, confirmar que reaparece el fondo stock y recoger el log.
   Hacer `verify` tras al menos 30 segundos de arranque para ver
   `boot marked clean after 30s` y un solo mod cargado en `loader.log`.

   ```powershell
   & $adb shell rm /data/local/tmp/wtfg3/analog-on
   & $test -Phase verify -Adb $adb
   ```

   Líneas esperadas en `analog-compositor.log` para la primera selección sin
   canvas vivo. El `ion_size` real puede variar según lo que devuelva ION.

   ```text
   plane: acquired VIDEO0 fmt=NV12 scaler=0 upscale=1 order=0 (fallback from 3) dst=1920x1080@0,0
   nv12: submit plane=4 slot=0 frame=1 fmt=2 1920x1080 planes=2 bytes=3317760 ion_alloc=3317760 ion_size=3317760 cached=0 rc=0
   nv12: Y stride=2048 off=0 rows=1080 bytes=2211840 UV stride=2048 off=2211840 rows=540 bytes=1105920
   nv12: sample x=0 y=0 Y=154 U=148 V=57
   nv12: sample x=32 y=32 Y=30 U=133 V=123
   nv12: sample x=960 y=540 Y=154 U=148 V=57
   stats: mode=plane-punch view=placeholder fmt=nv12 frames=1 errors=0 order=0 punch_img=yes punches=1 restores=0 locate_tries=1
   plane: released (analog off) pushed=1 errors=0
   punch: background restored restores=1
   ```

5. Si el fondo se ve negro con `punch_img=yes` y las tres muestras coinciden,
   conservar los logs y `/proc/display/status` de esa selección. Las muestras
   prueban que la CPU entregó píxeles válidos al ioctl. El estado del plano
   ayudará a distinguir una ruta inactiva de un plano activo con problemas de
   scanout. Si `punch_img=no`, revisar el gate y `locate_tries`. Si falta
   `nv12: submit`, conservar `plane: push failed` y los mensajes `vop:`.

## Commits

| Hash | Asunto |
| --- | --- |
| `42f8105` | `docs(vop): registrar diagnóstico inicial de NV12 en VIDEO0` |
| `97e5f56` | `fix(vop): align G3 wide VIDEO0 NV12 rows to 2048 bytes` |
| `5209711` | `feat(analog-compositor): log the first submitted NV12 frame` |
| `5c7131b` | `docs(g3): enlazar la validación pendiente de VIDEO0 NV12` |
| Este commit | `docs(vop): documentar el layout NV12 y la prueba en gafas` |
