# Analógico G3 — fase 2: streaming continuo FM-S8

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`.
Rama `worktree-agent-a2841734a7b098fc8`, creada desde `main` (`4032a11`).

**Objetivo:** pasar de capturas I/Q por ráfagas (~8,6 cuadros/s, B/N) a vídeo
continuo, en color y fluido. Se hace en cuatro hitos: un lector USB continuo en el
daemon, la demodulación FM-S8 en el Cortex-M7, el consumo de FM-S8 en el daemon
y un diseño para la memoria compartida y `/dev/dji_c2d`.

**Fuentes:** observación del framework de terceros y spec FM-S8,
[bringup RF G3](ANALOG_RF_BRINGUP_G3_1600.md), [RX continuo L1C2](RX_CONTINUO_L1C2_G3.md),
[AnalG3N §3.1](ANALG3N_ANALISIS_GEMINI.md#31-módem-sparrow2-rfic-l1c2-y-captura-cortex-m7).
El framework de terceros solo se usa como fuente de conocimiento, con la procedencia
marcada. No se copia ningún binario ni código suyo.

## Línea base (antes de tocar código)

- ✅ Hooks compilados en WSL con `arm-none-eabi-gcc` 14.2.1 desde `4032a11`:
  - N3 `s2_ap_hook.bin` 3935 B, sha256 `e0388fc9b1fca68283b27683fa1bb932dfe81e9cf9fc90739303984dc904c95f`
  - G3 `s2_ap_hook_g3.bin` 4031 B, sha256 `7f10c98b30bfb5656ab7c3dad9074780daac676a6de2de64d29d4ab6d70be01b`
  - `.bss` 69 636 B (sobre 256 KiB de `HOOK_RAM`), texto 4 KiB (sobre 24 KiB de ITCM),
    0 símbolos indefinidos.
- ✅ Regresión host: `test_fm_cvbs` ALL PASS (TEST1 color=1 PSNR 25,15 dB,
  3,12 ms/campo en x86), `test_dji_vop_display` 219/0, `s2_ap_bringup.py --selftest` 9/9.
- Criterio N3: el hook N3 debe seguir **byte-idéntico** (mismo sha256) tras los cambios.

## Bitácora

- ✅ (inicio) Lectura de HANDOFF, INDEX, spec FM-S8, daemon, hook, `s2_usb_bulk`,
  `fm_cvbs_demod` y el script de fases. Decisiones de diseño, en la sección siguiente.
- ✅ **Hito 1a — anillo SPSC y lector de URB asíncronos (host).** Archivos nuevos:
  `framework/sdr/s2_ring.h`, `s2_usb_stream.{h,c}`, `test_s2_usb_stream.c` y el
  runner `test_fase2.sh`, que ejecuta todo en WSL y compara el hook N3 con la línea base.
  - `test_s2_usb_stream` **234/0**. Con dos hilos (pthread), el anillo pasó **512 MiB
    en orden** a 13 805 MB/s en x86, sin perder ni reordenar bytes. La ruta del lector
    (usbfs falso, 32×64 KiB, relleno, anillo y drenaje) movió 1 GiB a **1 801 MB/s**:
    116,8 veces la tasa FM-S8 de 15,42 MB/s. Es una cifra de host; el coste en A53 o M3
    queda 🟡 sin medir.
  - Casos cubiertos: 32 URB en vuelo; reenvío que mantiene la cola llena; URB cortos
    (1 de cada 5, de 8 224 B); anillo lleno, que **descarta el URB entero** sin escribir
    medio bloque y lo cuenta; error `-EPIPE`, que se cuenta y se reenvía; `ENODEV`, que es
    fatal; y la parada (`DISCARDURB` + cosecha hasta 0 en vuelo, sin reenvío).
  - ✅ `s2_usb_stream.c` compila para aarch64 freestanding (NDK r25c `clang -O3
    -ffreestanding -fno-builtin -nostdlib`) con **0 símbolos indefinidos**.
  - ✅ Regresión intacta: `test_fm_cvbs` ALL PASS, VOP 219/0, shareram 43/0 en G3 y N3,
    selftest 9/9. Hook N3 **byte-idéntico** a la línea base.

- ✅ **Hito 2a — contrato FM-S8, discriminador entero, parser y entrada del decoder
  (host).** Archivos nuevos: `s2_fm_s8.h` (contrato y discriminador; solo cabecera,
  sin libc ni libgcc), `s2_fm_stream.{h,c}` (parser incremental) y `test_fm_s8.c`.
  `fm_cvbs_demod`: `fm_cvbs_process_fm_s8`, `fm_cvbs_resync` y
  `fm_cvbs_enable_stream_mode`. **`test_fm_s8` 61/0.** Cifras:
  - **Discriminador** (`atan2` en una LUT de 257 entradas con 1 UDIV y 1 CLZ, sin
    ramas largas): en 2 000 000 pares aleatorios (|z| de 4 a 32 767) acierta exacto en
    el **96,06 %**, con un **error máximo de ±1 LSB** (1 LSB = π/128 rad ≈ 60 kHz).
    La LUT está a ≤ 0,5 unidades finas de libm. A escala completa no desborda (se probó
    en ±π/2 y ±π).
  - **Tonos** de −7 a +7 MHz (amplitud 2000, DC (300, −200), seguimiento de DC):
    sesgo medio máximo de **0,341 LSB**. Con un DC del 83 % de la amplitud, el
    seguimiento baja el error RMS de 16,14 a **0,33 LSB**. Un tono débil de 8 LSB
    sale sin sesgo (−0,06 LSB; RMS 2,0 LSB). Un barrido de −6 a +6 MHz en 1 ms se
    sigue con un error máximo de **1 LSB**. Partido en bloques, el resultado es
    **idéntico bit a bit** al de un bloque único.
  - **Parser**: una sesión de 202 registros, troceada al azar en fragmentos de 1 a
    70 000 B o byte a byte, entrega todas las muestras en orden con su índice. También
    se comprobó: hueco SEQ con 8 192 muestras perdidas exactas; hueco con bandera GAP
    (5 000); basura con un magic falso, versión mala, tasa mala, WTF-G3 sobredimensionado
    y sesión ajena (todo saltado, y un solo hueco RESYNC); STAT; END(stop); y el ACK
    WTF-G3 de STOP después de END.
  - **FM→CVBS de punta a punta.** La cadena: I/Q sintética empaquetada como las
    instancias DMA de 8 B, discriminador del M7 compilado en host, registros FMS8,
    parser con fragmentos aleatorios de hasta 64 KiB y `fm_cvbs_process_fm_s8`. Resultados:

    | Caso | Campos | Color | Líneas con burst (S8 / i16) | PSNR luma (i16 / S8) | S8 frente a i16 (RGB) |
    |---|---|---|---|---|---|
    | NTSC 25 dB | 7 / 7 | sí | 100 % / 100 % | 27,27 / 27,27 dB | 46,11 dB |
    | NTSC 12 dB | 7 / 7 | sí | 95 % / 95 % | 26,15 / 26,13 dB | 47,08 dB |
    | PAL 25 dB | 7 / 7 | sí | 89 % / 89 % | 26,80 / 26,80 dB | 47,11 dB |
    | NTSC 25 dB, 3 registros perdidos | 6 / 7 | sí | 100 % / 100 % | 27,26 / 27,26 dB | 45,43 dB |

    Barras NTSC decodificadas: roja RGB (219, 21, 28) y azul (17, 20, 213). La
    cuantización a 8 bits **no degrada** la luma ni el color frente al camino i16.
  - **Coste en host x86** (no es el M7 ni el A53): decodificar S8 cuesta 9,2 ns/muestra,
    frente a 13,6 de i16, porque se ahorra el `atan2` en coma flotante. Eso da unas 7×
    tiempo real en x86. El modelo del discriminador del M7 tarda unos 4 ns/muestra en x86.
  - ✅ Sin regresión: `test_fm_cvbs` da **las mismas cifras exactas** que la línea base
    (PSNR 25,15 / 22,20 / 24,15; hsync 776/772/776). Además, VOP 219/0, shareram 43/0
    ×2, selftest 9/9 y hook N3 byte-idéntico. `s2_fm_stream.c` y `fm_cvbs_demod.c`
    compilan para aarch64 freestanding con 0 indefinidos.
- ✅ **Hallazgo (decoder): readquisición H.** Al perder el lock (`missed_hsync≥10`), un
  decoder sin lock solo acepta pulsos con `line_pos > 0,55·nom`. Como el flywheel
  envuelve exactamente una línea, la fase nunca deriva: un pulso que cae en la primera
  mitad se **rechaza indefinidamente**. Lo destapó el caso del hueco: tras el resync solo
  hubo 11 hsync en 5 campos y el PSNR cayó a 5,3 dB. Se corrigió **solo en modo stream**
  (`stream_mode`, que activan `fm_cvbs_enable_stream_mode` y `fm_cvbs_resync`), así que
  la ruta legada y N3 quedan idénticas. 🟡 Es posible que el mismo efecto degrade el lock
  de la ruta por ráfagas en G3. No se cambió; queda anotado para evaluarlo aparte.

- ✅ **Hito 2b — modo FM-S8 en el hook M7 (solo G3).** `s2_ap_hook_fm.h` solo se
  incluye con `TARGET_G3_1400`. `s2_ap_hook.c` añade una línea de despacho
  (`fm_dispatch`) en el bucle de comandos. Partes:
  - Tarea **productora** (`wtfg3_fm_prod`, prio 0x1a): anillo DMA RXDFE (el mismo
    programa que `CMD_IQ_STREAM_I8`, 1,25 MiB en `0x73278000`) → `s2_fm_s8_demod` →
    16 slots de 8 224 B.
  - Tarea **TX** (`wtfg3_fm_tx`, prio 0x1b): es la única escritora de IN durante la
    sesión. Junta slots llenos contiguos hasta 64 KiB y envía el ACK de STOP tras END.
  - **Lease** de 5 s; registros **STAT** (~1/s y antes de END); **END** con razón
    stop/lease/usb/dma.
  - Pérdidas **contadas, nunca rellenadas**: se cuentan el retraso frente al DMA
    (> 3/4 del anillo), la cola TX llena y la instancia semilla tras cada discontinuidad.
  - **START valida**: 15,36 MHz y una sola antena (0x01/0x02/0x04/0x08); hace falta que
    el DMA arranque en ≤ 100 ms. Elige la palabra con más AC (word0/word1).
  - Mientras hay sesión, todo comando que no sea STOP/KEEPALIVE de esa sesión se
    **ignora** (se cuenta) y nada reprograma el DMA.
  - Las tareas se crean en el primer START y luego quedan aparcadas, porque una tarea
    FreeRTOS no debe retornar.
- ✅ **Compilación del hook** (`arm-none-eabi-gcc` 14.2.1, WSL, flags de `build.sh`):
  - G3 `s2_ap_hook_g3.bin` **7 598 B**, sha256
    `8e2d3ffa0026e08fd57817043f80b6de8a4d247c40f1668d69ba32cd56d25a46`. `.text` 7 598 B
    de 24 KiB de ITCM; `.bss` **201 376 B** de 256 KiB de `HOOK_RAM` (quedan 60 KiB).
    **0 símbolos indefinidos**, entrada `wtfg3_omc_hook` en `0x00051000`.
  - N3 `s2_ap_hook.bin` **byte-idéntico** a la línea base (`e0388fc9…`).
  - ❌→✅ GCC convertía la puesta a cero de un agregado en `memset`, sin libc. Se
    resolvió con bucles sobre `volatile` y sin tocar los flags compartidos.
- ✅ **Arnés host del hook real** (`test_s2_ap_hook_fm.c` **33/0**). Ejecuta *el mismo*
  `s2_ap_hook_fm.h` con pthreads como tareas, un hilo que simula el DMA (escribe I/Q
  NTSC FM sintética a 15,36 M instancias/s reales y mueve `+0x5c`), un USB falso y un
  "daemon" (parser + `fm_cvbs_process_fm_s8`). El generador sintético se movió a
  `test_fm_synth.h`, que comparten ambos tests. Resultados en tiempo real de reloj:
  - Sesión de 3 s con KEEPALIVE: **3,00 s de muestras continuas**, 5 635 registros,
    **59,9 campos/s**, color con burst en el 100 % de las líneas, 0 huecos y 0 errores de
    trama. La tasa medida por STAT fue de 15 349 073 a 15 364 562 Hz. Hubo 2 comandos
    ignorados durante la sesión y 3 keepalives. **De STOP a inactivo: 55 ms**, con END(stop)
    y luego el ACK. Un STOP repetido recibe un ACK idempotente.
  - Lease: END(lease) a los 1 500 ms (en el test el lease es de 1,5 s).
  - **USB lento**: 2 729 overruns TX. Las muestras perdidas según el parser
    (22 356 573) **son exactamente** las `gap_samples` del M7. Hubo 605 huecos y 605
    resync del decoder; el decoder volvió a enganchar con color.
  - DMA congelado: END(dma) a los 503 ms y el DMA queda apagado. Fallo USB: la sesión se
    cierra sin ACK y el hook vuelve a contestar comandos.
  - ❌→✅ **Bug encontrado por el arnés:** tras el arreglo de `memset`, `res` pasó a ser
    un puntero y `sizeof(res)` daba 4 B en el M7. CAPS y START habrían respondido con
    payload truncado. Se corrigió a `sizeof(res_v)` (32 B).
  - ❌→✅ El parser contaba 1 muestra más por hueco que el M7 (la instancia semilla). Ahora
    el M7 la suma a `gap_samples` y las dos cifras coinciden.
- 🟡 **Sin medir en el chip:** ciclos por muestra del discriminador en el M7 (el
  presupuesto es ≤ 0,53 ms por bloque de 8 192), latencia de lectura de SHARERAM no
  cacheable, prioridades frente a las tareas stock, si `DEV_READ` y `DEV_WRITE` pueden ir
  concurrentes en tareas distintas (AnalG3N lo hace con una tarea TX separada) y si
  `DEV_WRITE` bloquea cuando el host no lee. Los indicadores en gafas serán
  `busy_permille`, `dma_overruns` y `tx_overruns` del STAT.

- ✅ **Hito 3a — sesión FM-S8 del daemon** (`s2_fm_rx.{h,c}`, `test_s2_fm_rx.c`
  **19/0**, contra un hook falso que habla el protocolo con reloj virtual). Flujo:
  CAPS/START síncronos → 32 URB × 64 KiB → anillo de 8 MiB → parser → decoder S8 →
  publicación por campo terminado → KEEPALIVE cada 1 s → STOP (END + ACK, y se cosechan
  todos los URB).
  - Sesión sana de 4 s: 241 campos, 241 válidos, **240 publicados**, **61 campos/s**,
    **15 428 320 B/s**, color y 4 keepalives. Tras STOP no queda nada en la tubería IN.
  - Tope de publicación de 30/s: se publican **30/s** y se descartan 89 campos; el decoder
    sigue a 60 campos/s. El tope usa una agenda con tolerancia de ±½ periodo. ❌→✅ Con un
    tope estricto se perdían campos por el jitter: 151 de 241.
  - 4 registros perdidos: **1 hueco de 32 768 muestras exactas** y 1 resync; el color se
    mantiene.
  - **Fail-closed**: hook antiguo → `caps`; START rechazado → `start-rejected`; máscara
    de doble antena → `ant-mask`, sin E/S; tasa M7 de 7,68 MHz → `m7-rate`; hook mudo →
    `no-data` a los 1 505 ms. Una sesión fallida también se para limpia.
  - Publicación: solo campos válidos (V-sync nuevo, H enganchado y sin esperar resync).
    Si no hubo uno válido en 200 ms, se publica uno degradado. Si hay atraso (anillo
    > 1/4), se descarta la publicación para alcanzar al stream sin perder decodificación.
- ✅ **Hito 3b — integración en `s2_sdr_daemon.c`** (commit del coordinador `66ff6ce`,
  revisado y verificado en esta sesión). **Opt-in y solo G3:** `--transport fm` o
  `set-transport fm` en `analog.cmd`, siempre que `g_is_g3 == 1`.
  - Tras `set-mode analog`, `search` o `set-antenna` se intenta START con la máscara de
    antena única (con AUTO, la cadena activa del sondeo de diversidad). Si falla, sigue
    la captura legada y `transport_why` dice por qué.
  - Antes de cualquier comando síncrono se hace STOP (`set-mode`, `search`,
    `set-antenna`, `capture`, `set-transport`).
  - Si la sesión falla en marcha, el daemon vuelve a la captura legada y no reintenta
    solo.
  - `analog.status`, solo en G3 con FM pedido o probado, muestra `transport`,
    `transport_want`, `transport_why` y la telemetría de `s2_fm_rx_status`: caudal,
    URB, huecos, `m7_rate_hz`, `m7_busy_permille`, overruns DMA/TX,
    `fields_per_s`/`published_per_s`, `valid_fields`/`degraded_fields`, `color_locked`
    y `color_line_pct`. En N3 la salida no cambia.
  - Opciones: `--fm-thread [cpu]` crea un lector dedicado con `clone(2)` en crudo (pila
    propia de 64 KiB y `sched_setaffinity` opcional); sin esa opción, el bucle principal
    sondea con `REAPURBNDELAY`. `--fm-max-fps N` (60 por defecto) y `--fm-caps` (sonda de
    solo lectura).
  - ✅ Compila con NDK r25c (aarch64, `-ffreestanding -nostdlib`): 0 avisos, **0 símbolos
    indefinidos** y 167 088 B. Se revisó el desensamblado del trampolín `clone`: `x9` =
    `rd_thread_entry`, `x1` = tope de pila alineado a 16, flags `0x50f00`, y el hijo
    nunca retorna. 🟡 El hilo no se puede probar en host porque usa `clone` en crudo; se
    valida en gafas y la opción por defecto es el sondeo.
  - ✅ `Invoke-AnalogRfG3.ps1 -Phase build` completo (solo PC): hook G3 `8e2d3ffa…`
    (7 598 B), daemon `5bdda373…`, `wtfg3_omc_hook=0x00051000` y 0 indefinidos. Fases
    nuevas: `fmcaps` (solo lectura, con el daemon parado), `transport` y `fmstatus`.
    Parámetros nuevos: `-Transport`, `-FmThread`, `-FmCpu`, `-FmMaxFps` y `-Samples`.
    El script se analizó con el parser de PowerShell: 0 errores.

## Decisiones de diseño

- **Lector (hito 1).** Se usa usbfs directo: `SUBMITURB` / `REAPURB(NDELAY)` /
  `DISCARDURB` con el layout LP64 de `usbdevfs_urb` (56 B; los offsets se comprueban
  con `_Static_assert`). Va sobre el **mismo** `usb0bulk10` (iface 10, EP `0x8b`) que el
  resto del protocolo; el iface 7 / EP `0x88` del tercero es del stack stock y no se usa.
  Por defecto: 32 URB × 64 KiB (2 MiB en vuelo ≈ 136 ms a 15,42 MB/s) y un anillo de
  8 MiB (≈ 0,54 s). La API `pump()` vale para un hilo lector dedicado (`REAPURB`
  bloqueante) y para sondeo desde el bucle principal (`REAPURBNDELAY`).
- **Sin pérdidas silenciosas.** Un URB entra entero en el anillo o se descarta entero y
  se cuenta (`dropped_bytes`, `ring.overflows`). Así el parser de registros detecta el
  hueco por secuencia y no recibe medio registro.
- **Contrato FM-S8 (hito 2).** Sigue la spec de `THIRDPARTY_ANALOG_OBSERVE.md`:
  `CMD_IQ_FIELD_FM=15` con `a0`=CAPS/START/STOP/KEEPALIVE, una cabecera de 32 B con
  magic `FMS8`, payload ≤ 8 192 y la cuantización `clamp(round(Δφ·128/π))`. Se
  documentan estas **desviaciones**:
  1. **KEEPALIVE no lleva ACK** mientras hay streaming. Así solo la tarea TX escribe en
     IN y nada se intercala dentro de un registro.
  2. Hay un **registro STAT** (`flags=0x08`, 64 B), cada ~1 s y antes de END. Lleva los
     contadores del M7: overruns DMA/TX, tasa medida, ocupación, DC y palabra elegida.
  3. **La razón de END** va en `flags[7:4]` (stop, lease, usb, dma).
  4. Tras una discontinuidad, la primera instancia solo siembra `prev` y **no se
     fabrica muestra**. `first_sample` refleja el índice real.
- **DC:** se estima con la media de bloque (EMA 1/4 por bloque de 8 192). Así no hay
  división de 64 bits en el M7 ni llamadas a libgcc.

## Hito 4 — diseño: entrega por memoria compartida y escalado con `/dev/dji_c2d` (sin implementar)

**Por qué no se implementó ahora.** Antes hay que medir en gafas qué tramo limita con
FM-S8. Hoy cada publicación escribe 921 664 B en `sdr-canvas.bin` y luego hace
`rename`; el compositor lo lee con inotify. En host, el compositor NV12 superó los
~1 000 cuadros/s ([COMPOSITOR_60FPS_SOL](COMPOSITOR_60FPS_SOL.md)). Los contadores
`fields_per_s` frente a `published_per_s` y `publish_skipped` dirán si la escritura del
archivo es el cuello de botella.

**Estado del conocimiento.**
- ✅ El framework de terceros pasa filas por `memfd:g3-analog-rows` entre su lector y el
  dueño de `VIDEO0` (observación en vivo).
- 🟡 **c2d:** en vivo, el proceso `--serve` tenía dos descriptores `/dev/dji_c2d`. Sin
  embargo, la RE estática de su ruta analógica no encontró llamadas a c2d: va por
  `duss_hal_display_*` y `duss_hal_mem_*` (THIRDPARTY_DRAW_PATH_RE).
  Pueden ser descriptores heredados o de bibliotecas. **No consta** que escalen con c2d.

**Diseño A — canvas compartido (prioridad 1, si `published_per_s < fields_per_s`).**
1. **Transporte.** El daemon crea un `memfd` y lo pasa al compositor por un socket
   UNIX abstracto con `SCM_RIGHTS` (`socket`/`sendmsg` son syscalls simples en el daemon
   freestanding). No se usa un archivo en `/data`: un `MAP_SHARED` sobre ext4/f2fs
   escribiría ~46 MB/s de páginas sucias en la flash. Si falla el traspaso, se sigue con
   `sdr-canvas.bin`; es fail-closed y opt-in con `source=shm` en el compositor, solo G3.
2. **Layout.** Una cabecera de 64 B (`magic "ODJS"`, versión, ancho, alto, formato
   NV12/ARGB, número de slots, índice publicado) y **3 slots** (triple búfer) de NV12
   640×360, de 345 600 B cada uno. Cada slot lleva un seqlock: el escritor pone `seq`
   impar, escribe, lo pone par y publica el índice con *release*. El lector toma el último
   publicado y lo descarta si `seq` cambió durante la copia.
3. **Aviso.** `FUTEX_WAKE` sobre el índice publicado, que funciona entre procesos sobre
   un mapeo compartido. El compositor espera con `FUTEX_WAIT` y timeout en lugar de inotify.
4. **NV12 directo.** El daemon convierte a NV12 al publicar, con
   `fm_cvbs_blit_640x360` adaptado a NV12. Se quitan la conversión ARGB→NV12 del compositor
   y 576 KB por cuadro. Coste estimado: ~21 MB/s de memoria a 60 publicaciones/s.
5. **Pruebas host:** seqlock con lector y escritor concurrentes (sin cuadros rasgados),
   reconexión del compositor, ruta de respaldo a archivo y equivalencia NV12 bit a bit
   con la conversión actual.

**Diseño B — escalado con `/dev/dji_c2d` (prioridad 2, solo si el compositor se mide como
límite).**
1. RE de la ABI de `libc2d_eng.so` (`EwAddons::C2dEngine::doComposing*`): ioctls,
   descriptores de superficie y requisitos de memoria física/ION. Se haría con
   `scripts/Invoke-GhidraHeadless.cmd`, que ya se usó para `libdisp_eng.so`.
2. Una sonda aislada (`c2d_probe`, sin GUI): reserva dos búferes con `duss_hal_mem_alloc`,
   hace un blit NV12 de 640×360 al tamaño del plano y compara el tiempo frente al
   escalado por CPU del compositor. Requiere autorización para HW.
3. Integración: los slots del diseño A en memoria ION/dmabuf, de modo que el compositor
   entregue el slot a c2d sin copia por CPU. **Riesgo:** compartir el motor c2d con la
   composición de la GUI de EW. Hay que serializar con su uso o descartarlo.

**Orden recomendado:** (a) medir FM-S8 en gafas con `-Phase fmstatus`; (b) diseño A si
`publish_skipped` crece o `published_per_s < fields_per_s`; (c) diseño B solo con
medición del compositor que lo justifique.

## Prueba en gafas (para el humano)

Requisitos: la 2.ª G3 con fw 01.00.1600 (build 38460), un VTX analógico encendido en un
canal conocido (por ejemplo R7, 5880 MHz) a 1–3 m, y la rama integrada en `main` (o
usar la ruta del worktree en `$rf`). Hay que abrir **PowerShell como administrador**.
El harness del loader debe estar preparado como en
[ANALOG_RF_BRINGUP_G3_1600](ANALOG_RF_BRINGUP_G3_1600.md): `Test-LoaderOnHardware.ps1 -Phase enable-adb`
y `-Phase permissive` (hay que repetir permissive tras cada reinicio), con el compositor
`analog-compositor` configurado. **Todo lo del chip de radio es volátil:** apagar y
encender las gafas devuelve el estado stock.

1. Variables y conexión:
   ```powershell
   $adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   $rf  = '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1'
   & $adb devices
   ```
   Esperado: una línea `<serie>  device`. **Parada** si sale `unauthorized` u
   `offline`: reconecta el USB y vuelve a hacer `enable-adb`.
2. Compilar (solo PC): `& $rf -Phase build`. Esperado:
   `s2_ap_hook_g3.bin 7598 B sha256=8e2d3ffa0026e08f`, `s2_sdr_daemon 167088 B` y
   `build OK (wtfg3_omc_hook=0x00051000, 0 simbolos indefinidos)`. **Parada** si falla.
   Los hashes pueden cambiar si se recompila otro commit; lo que importa es `build OK`.
3. Comprobación sin cambios: `& $rf -Phase preflight`. **Parada** si termina con
   `PARADA:`.
4. Subir binarios: `& $rf -Phase deploy`. Esperado: `... OK (sha256 ...)` para los tres.
5. Cargar el hook nuevo en el chip de radio (volátil): `& $rf -Phase bringup -Yes`.
   Esperado: `L1C2 RX continuo activo` y `bringup OK: hook vivo`. **Parada** ante
   cualquier `PARADA:`: apaga y enciende las gafas.
6. Preguntar al hook por FM-S8 (solo lectura, con el daemon parado): `& $rf -Phase fmcaps`.
   Esperado: `FM-S8 CAPS OK version=1 rate=15360000 payload=8192 slots=16 lease_ms=5000 ring=1310720`
   y `el hook ofrece FM-S8`. **Parada** si dice `NO`: el chip tiene un hook antiguo.
   Repite los pasos 2 y 5.
7. Arrancar el daemon con FM-S8: `& $rf -Phase start -Transport fm`. Esperado:
   `daemon: s2_sdr_daemon --daemon --transport fm --fm-max-fps 60` y `daemon en marcha`.
8. Sintonizar el canal del VTX con una antena: `& $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1`.
   Para comprobar el log del daemon:
   `& $adb shell 'tail -5 /data/local/tmp/wtfg3/sdr-daemon.log'`. Esperado:
   `FM-S8 stream up: session=<n> reader=poll`. Si aparece
   `FM-S8 not started (fail-closed, legacy capture): <razón>`, **anota la razón**. El
   daemon sigue en modo ráfagas (comportamiento de hoy). Puedes continuar con el paso 9
   para la parte legacy o detenerte y reportar.
9. Medir 10 s: `& $rf -Phase fmstatus -Samples 10`. Se guarda en
   `framework\sdr\build\logs\fmstatus-*.log`. Valores esperados con buena señal:
   - `transport=fm-s8`, `transport_state=streaming`;
   - `bytes_per_s` ≈ 15 400 000 (±3 %) y `m7_rate_hz` ≈ 15 360 000 (±3 %);
   - `dma_overruns`, `tx_overruns` y `usb_drops` en **0** o casi sin crecer;
     `m7_busy_permille` por debajo de 900;
   - `fields_per_s` ≈ 60 (NTSC) o 50 (PAL), y `published_per_s` similar;
   - `color_locked=1` y `color_line_pct` > 80.

   **Puntos de parada e interpretación:**
   - `transport=legacy` con `transport_why=m7-rate`, `no-data`, `end-dma`, `end-usb` o
     `end-lease`: el daemon ya volvió a ráfagas. Copia el log y sigue con el paso 13.
   - `dma_overruns` crece más de 1/s, o `m7_busy_permille` ≥ 950: el M7 no llega a
     tiempo real. Es el dato clave; repórtalo.
   - `usb_drops` > 0 o `tx_overruns` crece con `m7_busy_permille` bajo: el lector del
     daemon se retrasa. Prueba el paso 11.
10. Ver la imagen: `& $rf -Phase show`. Mira las gafas y anota si hay **color**, si la
    imagen es **fluida** y si es **nítida** frente a la prueba anterior (~8,6 cuadros/s
    en blanco y negro). Si la imagen está bien, un `fmstatus -Samples 5` adicional deja
    las cifras.
11. (Opcional) Lector en hilo dedicado fijado a la CPU 2:
    `& $rf -Phase stop`, después `& $rf -Phase start -Transport fm -FmThread -FmCpu 2` y
    repite los pasos 8–10. Esperado en el log: `reader=thread` y `reader_thread=1` en
    `fmstatus`.
12. (Opcional) Volver a ráfagas sin reiniciar: `& $rf -Phase transport -Transport legacy`.
    Esperado: `transport=legacy` y `transport_why=legacy-requested`. Para volver:
    `& $rf -Phase transport -Transport fm`.
13. (Opcional; comprueba el *lease* del hook) Matar el daemon de golpe con
    `& $adb shell 'pkill -9 -x s2_sdr_daemon'` y esperar 7 s:
    `Start-Sleep -Seconds 7`. Después, `& $rf -Phase fmcaps`. Esperado: `FM-S8 CAPS OK`,
    lo que significa que el hook cerró la sesión solo por lease y vuelve a responder.
    **Parada** si no responde: apaga y enciende.
14. Cierre: `& $rf -Phase hide`, `& $rf -Phase stop` y luego `& $rf -Phase restore -Yes`
    (o apagar y encender, que es lo más seguro). Para reportar, guarda
    `framework\sdr\build\logs\` (bringup, fmstatus) y el resultado de
    `& $adb shell 'cat /data/local/tmp/wtfg3/sdr-daemon.log'`.

## Primera prueba en gafas (2026-12-10, G3 fw1600 build 38460, VTX en R7 5880 MHz)

Log: `framework/sdr/build/logs/fmstatus-20261210-141644.log` (ignorado). Perfil `za530_pro`,
`bringup OK` con L1C2, hook de 7 598 B.

- ✅ **CAPS en el chip real:** `FM-S8 CAPS OK version=1 rate=15360000 payload=8192 slots=16
  lease_ms=5000 ring=1310720`. Es la primera vez que el código FM-S8 corre en el Cortex-M7.
- ✅ **Señal y canal correctos:** `signal_db=-37`, `detected_std=NTSC`, `hsync`/`vsync`
  creciendo. El VTX está en el canal sintonizado: hay sincronismo de vídeo.
- ❌ **La sesión FM-S8 no se sostuvo:** el daemon volvió a ráfagas con
  `transport=legacy transport_why=m7-rate transport_state=stopped`. Último STAT del M7:
  `m7_rate_hz=5216835` (34 % de 15 360 000), `m7_busy_permille=902`, `dma_overruns=26`,
  `gap_events=26`, `gap_samples=2816914`, `tx_overruns=0`, `usb_drops=0`,
  `bytes_per_s=3632110`, `valid_fields=15`, `degraded_fields=4`, `color_locked=0`,
  `color_line_pct=5–6`, `decoder_resyncs=26`. Los contadores no cambian entre muestras:
  son el STAT final de una sesión ya parada.
- Resultado visible: más cuadros que antes, pero en blanco y negro, con interferencia y lag
  (es la captura legada).
- 🟡 **Hipótesis a separar (sin confirmar):**
  1. el discriminador no llega a tiempo real en el M7 (busy 90 % y overruns DMA);
  2. la DMA del RXDFE no entrega 15,36 MS/s con la configuración stock de L1C2 (la tasa
     medida es la del escritor DMA, `inst + avail/8`);
  3. el tick de `XTASK_GET_TICK` no es de 1 ms en el chip, lo que falsearía `m7_rate_hz`
     (15,36/5,22 ≈ 2,94) y los plazos de lease y DMA.
- 🟡 Durante `fmstatus` se perdió ADB desde el PC (`no devices/emulators found`). Las gafas
  no se reiniciaron (ADB seguía habilitado y SELinux en Permissive tras reconectar), y el
  compositor siguió funcionando. Causa sin determinar.
- ➡️ **Análisis y siguiente prueba:** [FM_S8_M7_RATE](FM_S8_M7_RATE.md). (a) confirmada: el M7
  entregó ≈ 3,63 MS/s con reloj del host, ≈ 26 % del tiempo real. (b) sigue abierta: el
  `m7_rate_hz` de 5,2 MHz es aliasing de vueltas del anillo. (c) descartada: tick ≈ 1 ms.
  Contrato v2 con STAT sin aliasing, DIAG, kernels `fast`/`lut`/`ref` y modo 7,68 MS/s.
  La prueba en gafas empieza por `-Phase fmdiag`.

## Commits

| Hash | Asunto |
|---|---|
| `7eb55d4` | docs(sdr): abrir bitacora fase 2 FM-S8 continuo G3 |
| `ecf8031` | feat(sdr): lector USB continuo con URB asincronos y anillo SPSC (hito 1a) |
| `c7b2b65` | feat(sdr): contrato FM-S8, discriminador entero, parser y decoder S8 (hito 2a) |
| `80288b8` | feat(sdr): modo FM-S8 continuo en el hook M7, solo G3 (hito 2b) |
| `cc9bc1a` | test(sdr): arnes host del hook FM-S8 real + fix de payload CAPS/START (hito 2b) |
| `a345d51` | feat(sdr): sesion FM-S8 del daemon s2_fm_rx (hito 3a) |
| `66ff6ce` | wip(sdr): hito 3b en curso (preservado por el coordinador) |
| `a1833f1` | docs(sdr): bitacora fase 2 -- hitos 3a y 3b verificados |
| `c4adacf` | docs(sdr): hito 4 (diseno SHM + c2d) y prueba en gafas de FM-S8 |
| (este commit) | docs(sdr): cerrar bitacora fase 2 con la tabla de commits |

**Estado final:** hitos 1, 2 y 3 implementados y probados en host. El hito 4 queda en
diseño. **Nada se ejecutó en gafas.** Runner: `wsl -d Ubuntu -- bash
framework/sdr/test_fase2.sh` (ALL GREEN: 234/0, 61/0, 19/0, 33/0, fm_cvbs con cifras de
la línea base, VOP 219/0, shareram 43/0 ×2, selftest 9/9 y hook N3 idéntico).
