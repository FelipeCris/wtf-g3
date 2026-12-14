# Analógico G3 — I/Q en crudo al A53 (M7 fuera del camino por muestra)

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`, perfil
`za530_pro`. Rama: `worktree-agent-a66a7347e0932986e` (worktree del agente, desde `main`
`920d2b5`).

**Objetivo.** Diseñar con números y prototipar un transporte en el que el Cortex-M7 solo
gestione descriptores y punteros, y la discriminación FM y la decodificación CVBS ocurran en
el A53. Punto de partida: el productor FM-S8 del M7 no llega a tiempo real (~250 ns por
muestra frente a 65 ns; [FM_S8_M7_RATE](FM_S8_M7_RATE.md)), y el framework de terceros no
usa el M7 en el camino por muestra ([FMS1_PRODUCER_RE](FMS1_PRODUCER_RE.md)).

**Restricciones.** Sin hardware (las pruebas en gafas las hace Felipe). Todo cambio del hook va
bajo `TARGET_G3_1400`; el hook N3 queda byte a byte igual. Fail-closed hacia la captura
legada. No se copia nada del framework de terceros: solo se usa como referencia de
comportamiento.

## Línea base

- ✅ Runner `wsl -d Ubuntu -- bash framework/sdr/test_fase2.sh` en `920d2b5`: **ALL GREEN**.
  Hook N3 `e0388fc9…` (3 935 B, byte-idéntico); hook G3 `9a4aa083…` (18 432 B de `.text` sobre
  24 KiB de ITCM, `.bss` 202 560 B sobre 256 KiB de `HOOK_RAM`). Margen de ITCM para código
  nuevo: **6 144 B**.

## 1. Formato del anillo DMA del RXDFE en G3

| Propiedad | Valor | Evidencia |
|---|---|---|
| Ventana del anillo (G3) | `0x73278000`, 1 310 720 B (1,25 MiB) | ✅ `framework/sdr/s2_shareram.h` (`S2_IQ_DUMP_DST_G3`, `S2_IQ_RING_I8_LEN_G3`) |
| Bytes por instante | **8 B** (dos palabras de 32 bits) | ✅ `s2_ap_hook.c` `run_iq_stream_i8` (`in_stride_bytes = 8u * decim`); `s2_fm_s8.h` `s2_fm_gather` (`dst[k] = src[2k + word]`); el anillo de 1 310 720 B son 163 840 instantes = 10,67 ms a 15,36 MS/s (`s2_shareram.h`) |
| Palabra | `[I:s16 en bits 15:0 | Q:s16 en bits 31:16]`, little-endian | ✅ `rxdfe-and-iq-streaming.md` §«Sample Format»; `s2_fm_s8.h` (`s2_fm_lo16`/`s2_fm_hi16`) |
| Palabras pares e impares | Sí: palabra 0 (par) y palabra 1 (impar) de cada instante | ✅ mismo apartado: word 0 = `ANT2`, word 1 = `ANT3` |
| Una antena (`0x04`/`0x08`, o `0x01`/`0x02`) | Una de las dos palabras lleva la antena; la otra va a cero o con ruido bajo. El anillo **sigue escribiendo 8 B por instante** | ✅ `rxdfe-and-iq-streaming.md` §4 («true un-duplicated 15.36 MSPS samples in the even 32-bit words», 0x1e0000 B = 16 ms); 🟡 qué palabra lleva cada cadena en G3 1600: el hook elige por AC (`fm_word_ac`, `s2_ap_hook_fm.h`) |
| Dos antenas (`0x0c`) a `bw=4` | 🟡 Contradictorio: OpenDJI G3 1400 describe pares de 64 bits a 30,72 MHz con retención (ZOH), es decir, 245,76 MB/s; AnalG3N describe `[A, B]` limpio a 8 B por instante (122,88 MB/s) | `rxdfe-and-iq-streaming.md` §4; [ANALG3N_ANALISIS_GEMINI](ANALG3N_ANALISIS_GEMINI.md) fila «MRC dual-antena». No afecta al diseño: aquí solo se usa una antena |
| Tasa | 15,36 M instantes/s con `bw=4` y `tap=1` | ✅ tabla `bw_code` de L1C (`rxdfe-and-iq-streaming.md` §2); 🟡 que la DMA escriba **de forma continua** a esa tasa con L1C2 en 1600 sigue abierto: lo mide `fmdiag` ([FM_S8_M7_RATE](FM_S8_M7_RATE.md), hipótesis b) |
| `tap=1` = `[desc+0x9c]` bit 4 | Ya es la salida **post-decimación** a la tasa del `bw_code`. `tap=0` es el ADC crudo (61,44 MS/s) | ✅ `rxdfe-and-iq-streaming.md:41`; el hook programa `0x00103100` y `RXDFE_DUMP_CTL = 1 | (1 << 8) | (mask << 16)` (`s2_ap_hook_fm.h` `fm_dma_start`) |

## 2. Presupuesto de ancho de banda

Tasas que hay que mover **sin que el M7 toque los datos** a 15,36 MS/s:

| Variante | Qué se envía | MB/s necesarios | × 25,52 (raw medido) | × 32,77 (tercero) | ¿Sin M7 por muestra? |
|---|---|---:|---:|---:|---|
| (a) Anillo completo, una antena | 8 B/instante (palabra útil + palabra vacía) | **122,88** | 4,82× | 3,75× | ✅ Sí: ventanas contiguas del anillo directo a USB |
| (a′) Anillo completo, dos antenas | 8 B/instante o 16 B con ZOH | 122,88 o 245,76 | 4,8× o 9,6× | 3,8× o 7,5× | ✅ Sí, pero 🟡 formato dudoso |
| (b) Solo la palabra de una antena, i16 | 4 B/instante | **61,44** | 2,41× | 1,87× | ❌ No: hace falta un *stride* de 8 B con elementos de 4 B. El motor de volcado solo tiene destino, longitud y puntero (`+0x28`, `+0x2c`, `+0x5c`), y `DEV_WRITE` y un TRB de DWC3 toman un búfer contiguo. Seleccionar por TRB exigiría 15,36 M TRB/s |
| (b′) Una antena en int8 | 2 B/instante | 30,72 | 1,20× | 0,94× | ❌ No: estrechar a 8 bits lo hace el M7 (`CMD_IQ_STREAM_I8`, techo medido de 4,12 MS/s por lecturas AXI no cacheables) |
| (c) `[desc+0x9c]` bit 4 (post-decimación) | Ya es lo que se usa (`tap=1`); no reduce nada | 122,88 | — | — | — |
| (c′) Menos decimación: `bw=3` | 7,68 MS/s × 8 B | 61,44 | 2,41× | 1,87× | ❌ `bw=3` reinicia L1C en G3 (el hook lo rechaza; `s2_ap_hook.c` `CMD_SET_BW`). Además, Nyquist de ±3,84 MHz no basta para ±4 MHz de desviación: el H no engancha ([FM_S8_M7_RATE](FM_S8_M7_RATE.md), modo 7,68 MS/s) |
| (c″) `bw` 0..2 | 3,84 MS/s × 8 B | 30,72 | 1,20× | 0,94× | ❌ Cabe, pero ±1,92 MHz no lleva vídeo FM |

Referencias de caudal:

- ✅ **25,52 MB/s**: `CMD_IQ_STREAM_RAW` (cmd 13), zero-copy, 8 MiB en 313,5 ms, **síncrono** con
  `USBDEVFS_BULK` de 64 KiB (G3 1400, `usb0bulk10`). **27,47 MB/s** con `CMD_BENCH_TX`.
  `rxdfe-and-iq-streaming.md` §1 (punto 6) y §4.
- 🟡 **~28 MB/s asíncrono frente a ~16 MB/s síncrono** (AnalG3N, 32 URB de 3 072 B). Atribuye la
  mejora al troceado del IN del Sparrow2 G3 en **transferencias de 2 048 B + ZLP**. Dato de un
  tercero (MIT) sin verificar por nosotros ([ANALG3N_ANALISIS_GEMINI](ANALG3N_ANALISIS_GEMINI.md),
  fila «Bulk IN asíncrono»).
- ✅ **Tercero: 30,72 MB/s de muestras (32,77 MB/s con registros)** por la interfaz stock 7 /
  EP `0x88`, con 32 URB de 64 KiB. Es la cuenta del formato `FMS1` (1 000 bloques de 32 768 B por
  segundo), no una medida del techo del bus (THIRDPARTY_ANALOG_OBSERVE,
  fila `g3_live_accept`; [FMS1_PRODUCER_RE](FMS1_PRODUCER_RE.md) §2).
- ✅ **Enlace USB 3.0 SuperSpeed (5000 Mb/s)** entre el Sparrow2 y el Exynos: `2ca3:1020 speed=5000M`
  en los logs de bringup ([ANALOG_RF_BRINGUP_G3_1600](ANALOG_RF_BRINGUP_G3_1600.md)). El techo
  práctico de un bulk SuperSpeed ronda los 350–400 MB/s: **el cable no limita**; limita el
  lado del dispositivo (CherryUSB/DWC3 servido por el M7, o el firmware stock en la interfaz 7).

**Interfaz y endpoint.** ✅ Nosotros usamos `usb0bulk10` (interfaz 10, EP `0x8b` IN / `0x0b` OUT),
que abre el hook M7 con CherryUSB (`DEV_FIND_NAME("usb0bulk10")`, `s2_ap_hook.c`) en paralelo al
stack stock. ✅ El tercero lee la interfaz 7 / EP `0x88`, la del `dji_sdrs_agent` stock, servida
por el firmware del módem que él mismo arranca (THIRDPARTY_ANALOG_OBSERVE,
`--interface 7 --endpoint 0x88`). 🟡 El número de interfaz no es el límite en sí: las dos van por el
mismo enlace de 5 Gb/s. Lo que cambia es **quién alimenta el endpoint en el dispositivo**. La
interfaz 7 no está a nuestro alcance sin desplazar al agente stock y su firmware.

### Veredicto

- ❌ **Ninguna variante sin M7 por muestra cabe con los caudales medidos.** La única que no
  toca datos es la (a), y necesita 122,88 MB/s: 4,8× lo medido en raw y 3,75× lo que mueve el
  tercero. (b) no se puede seleccionar sin el M7, y aun así pediría 2,4×. (c) ya está aplicada
  (`tap=1`), y bajar el `bw_code` rompe L1C o el vídeo.
- 🟡 **Lo que no está medido** es el techo del camino zero-copy **continuo** con lectura
  asíncrona profunda (32 URB) y escrituras grandes en el dispositivo. El 25,52 es síncrono, y
  OpenDJI dejó «async scaling» como *untested*. Con los datos de AnalG3N (~28 MB/s asíncrono), lo
  más probable es que el techo del lado del dispositivo ronde los 25–33 MB/s, lejos de 122,88.
- ➡️ **Decisión:** se prototipa la variante (a) como **experimento medible y fail-closed**. El banco
  `rawbench` da la respuesta en una sola prueba (MB/s sostenidos, cobertura del anillo y
  tiempo por `DEV_WRITE`). El transporte `-Transport raw` solo se mantiene si hay tiempo real;
  si no, vuelve a la captura legada con `raw-slow`. **Alternativa propuesta, sin implementar:**
  configuración del motor de volcado del RXDFE (sección 5).

## 3. Coste en el A53 e hilos de tiempo real

**Dato de referencia** (THIRDPARTY_ANALOG_OBSERVE):
el analógico del tercero recibe `FMS1` ya discriminado y solo hace CVBS, color y display. Aun
así, cuesta **174–271 % de un núcleo** (un hilo `SCHED_FIFO 49` al 66–86 %, uno `FIFO 10` al ~15 %
y tres `SCHED_RR 2` al 30–60 %). La CPU total llega al 85–99 % de los 4 núcleos, porque
`dji_media_server` (~20–60 %) y `dji_glasses` (~25 %) siguen corriendo. La IRQ `irq/14-xhci-hcd`
es `FIFO 50`; un proceso CFS se queda sin CPU durante su sesión, y un registrador a FIFO 80 cortó
su vídeo.

**Nuestro coste estimado por campo** (discriminación + CVBS, 256 k instantes por campo NTSC):

| Tramo | Host x86 (medido) | A53 (estimado, 3–5× x86) | Fuente |
|---|---:|---:|---|
| Discriminador entero (`s2_fm_s8_demod_fast` en C) | ~1,0 ms | 3–5 ms | ~4 ns/muestra en x86 ([ANALOG_FASE2](ANALOG_FASE2_FM_STREAMING.md), hito 2a) |
| CVBS desde S8 (`fm_cvbs_process_fm_s8`) | ~2,4 ms | 7–12 ms | 9,2 ns/muestra en x86 (misma fuente) |
| **Total medido** (`dsp_us_per_field`, `test_s2_raw_rx`) | **~3,7 ms** | **~11–19 ms** | este frente |
| Lector: `REAPURB` + copia al anillo (122,88 MB/s) | — | 🟡 0,1–0,6 núcleos | con troceado 2 048 B + ZLP serían ~120 000 completados/s |

- 🟡 A 59,94 campos/s, la decodificación pediría **0,7–1,1 núcleos** del A53 y el lector, 0,1–0,6
  más. Cabe en los ~2 núcleos libres, pero justo. A eso se suma la composición y el display (el
  compositor `plane-punch` ya existe) y la carga de IRQ del xHCI, que crecería con el caudal (el
  tercero da ~1 000 IRQ/s a ~32 MB/s). **Es secundario:** el ancho de banda USB no da (sección 2).
- ✅ **Diseño de hilos (implementado, opt-in):**
  - **Lector** (cosecha de URB y copia al anillo SPSC): hilo propio con `clone(2)`, fijado a la
    CPU 2 (`--fm-thread 2`, la misma que usa el tercero) y con **`SCHED_FIFO 20`** (`--raw-rt-reader`).
  - **Decodificación** (discriminador + CVBS + publicación): el hilo principal del daemon, fijado
    a la CPU 3 (`--raw-cpu 3`) y con **`SCHED_FIFO 10`** (`--raw-rt-dsp`) solo mientras dura la
    sesión. Al pararla vuelve a `SCHED_OTHER` y a todas las CPU.
  - **Prioridades:** ambas por debajo de la IRQ del xHCI (FIFO 50), para no retrasar la
    finalización de transferencias que el lector necesita, y del hilo FIFO 49 del tercero. El
    lector va por encima de la decodificación: si se retrasa la cosecha, se vacía la cola de URB y
    se pierden datos en el dispositivo; si se retrasa la decodificación, el anillo de 8 MiB
    (68 ms) lo absorbe. 🟡 Las prioridades de los hilos de display de DJI no están medidas, así
    que se eligen valores bajos (10 y 20) y no se sube por encima sin medición. 🟡 Con
    `sched_rt_runtime_us` por defecto (950 000 de 1 000 000), un hilo FIFO no puede acaparar más
    del 95 % de su CPU (sin verificar en G3).
  - **Fallback documentado:** si `sched_setscheduler` se rechaza (por ejemplo, por política
    SELinux o rlimit), la sesión **sigue en CFS** y lo dice: `raw_rt_reader=0`, `raw_rt_dsp=0` en
    `analog.status` y `rt_dsp=cfs (RT not granted: CFS fallback)` en el log. Con CFS hay que contar
    con huecos bajo carga (lo que vio el tercero con procesos normales). `-RawRtReader 0 -RawRtDsp 0`
    fuerza CFS para comparar.

## 4. Variante elegida y prototipo

- ✅ **Variante (a), anillo completo de una antena, zero-copy.** Es la única en la que el M7 no
  toca ninguna muestra. (b) y (c) no son seleccionables sin el M7 o ya están aplicadas
  (sección 2).
- ✅ **Por qué prototiparla aunque no quepa con lo medido:** el techo del camino zero-copy
  **continuo** con lectura asíncrona profunda no está medido (el 25,52 MB/s es síncrono). El
  prototipo convierte la pregunta en **una sola prueba** (`rawbench`), que además dice **dónde**
  está el límite: `raw_m7_tx_busy_permille` cerca de 1 000 con `raw_m7_tx_us_avg` alto significa que
  limita el lado del dispositivo; un valor bajo con `usb_drops` significa que limita el host. Y si
  el techo resultara alto, el transporte `-Transport raw` ya está listo y probado en host.
- ✅ **Fail-closed:** `-Transport raw` vuelve a la captura legada con `raw-slow` en cuanto el hook
  cuenta ≥ 2 saltos en una ventana de STAT. Con el caudal esperado, esa es la salida prevista.

## 5. Alternativa propuesta (sin implementar): configuración del motor de volcado del RXDFE

Si `rawbench` confirma un techo de ~25–33 MB/s, la única forma de sacar al M7 del camino por
muestra **con nuestro hook** es que **el propio motor DMA escriba menos bytes por instante**:

1. **RE del registro de configuración del canal 1 del motor de volcado** (`base + 0x24`: `0x00103100`
   con `tap=1`, `0x00123100` con `tap=0`; `+0x20 = 0x55aa`). Solo se conoce el bit 17 (`tap`). Se
   busca en `l1c_bllk` y en el firmware stock (con `scripts/Invoke-GhidraHeadless.cmd`) quién
   escribe estos registros y con qué otros valores. Objetivo: un modo de **una antena empaquetada**
   (4 B/instante → **61,44 MB/s**) o de **8 bits** (2 B/instante → **30,72 MB/s**, el mismo caudal que
   el tercero). Solo el segundo cabe.
2. **Prueba en banco** con `CMD_W32` sobre `+0x24` y `CMD_IQ_CAPTURE` (sin código nuevo en el
   hook): comprobar el paso de escritura del puntero `+0x5c` por instante y la forma de las
   muestras con `iq_inspect.py`.
3. Si existe el modo de 8 bits: añadir `S2_RAW_START_PACK8` al hook RAW1 (programar `+0x24`) y un
   decodificador de 2 B/instante en el A53 (`fm_cvbs_process_i8` ya existe). El resto del camino
   (parser, sesión, banco, hilos RT) se reutiliza tal cual.
4. Si no existe: la vía restante es la del tercero (firmware del módem que discrimina en el
   DSP), fuera de alcance porque es firmware sellado, o mantener el M7 en el lazo con la palanca
   P3 de [FMS1_PRODUCER_RE](FMS1_PRODUCER_RE.md) (región MPU cacheable + `LDM`, que mide `fmdiag`).

## Bitácora

- ✅ (inicio) Lectura de AGENTS, HANDOFF, INDEX, `FMS1_PRODUCER_RE.md`, `FM_S8_M7_RATE.md`,
  `ANALOG_FASE2_FM_STREAMING.md`, `THIRDPARTY_ANALOG_OBSERVE.md`, `rxdfe-and-iq-streaming.md`,
  `framework/sdr/README.md`, `s2_ap_hook.c` (`run_iq_stream_raw`), `s2_ap_hook_fm.h`,
  `s2_shareram.h`, `s2_usb_stream.*`, `s2_fm_rx.*`, el daemon y `Invoke-AnalogRfG3.ps1`.
- ✅ Formato del anillo y presupuesto (secciones 1 y 2).
- ✅ **Decisión de framing.** Si el IN del Sparrow2 G3 llega troceado en 2 048 B + ZLP (dato de
  AnalG3N, 🟡), los límites de URB no sirven para separar datos de registros de control. El flujo
  se define como **secuencia de bytes con cabeceras** (`RAW1`, 32 B) que anuncian cuántos bytes de
  anillo siguen. La cabecera sale de `HOOK_RAM` en su propio `DEV_WRITE`. Los datos salen con
  `DEV_WRITE` directos sobre SHARERAM (zero-copy) en tandas de hasta 256 KiB por cabecera, así que
  el coste de cabecera es despreciable. Un parser en bytes, que se resincroniza por magic,
  sesión y comprobación, tolera cualquier troceado.

- ✅ **Hook RAW1 (`CMD_IQ_RAW_CONT` = 16, solo G3).** `s2_raw_iq.h` (contrato) y
  `s2_ap_hook_raw.h`. Una tarea (`wtfg3_raw`, prio 0x1b) sigue el puntero DMA con el seguimiento
  sin aliasing de FM-S8 (`fm_poll`), y entrega ventanas contiguas del anillo a `DEV_WRITE` sin
  leer muestras. Cada ventana va precedida de una cabecera `RAW1` de 32 B. Si el envío va más
  de medio anillo por detrás, salta a 1/4 de anillo del escritor y lo cuenta (`GAP`). Si la DMA
  pudo pisar una carga mientras se enviaba, la marca (`TORN`). Emite STAT cada ~1 s y END
  (stop/lease/usb/dma) + ACK. `raw_dispatch` va **antes** de `fm_dispatch`, así un START de
  FM-S8 no puede reprogramar la DMA durante RAW1 (y al revés, `fm_dispatch` consume los RAW1
  durante FM-S8). Opción experimental `S2_RAW_START_BIGWRITE`: un solo `DEV_WRITE` por tanda;
  si el primero falla, vuelve a trozos de 64 KiB.
- ✅ **Tamaño.** `.text` del hook G3 = **20 480 B** (era 18 432): la copia del bringup sigue siendo
  `0x5000` B, como en la prueba de FM-S8. **Margen 0 B:** cualquier código nuevo haría que la
  copia pasara a `0x6000` (toda la ventana de 24 KiB, nunca probada en el chip). Hook N3
  byte-idéntico (`e0388fc9…`).
- ✅ **Daemon.** `s2_raw_stream.{h,c}` (parser en bytes; se resincroniza por magic, sesión y
  `check`) y `s2_raw_rx.{h,c}` (sesión, banco y fail-closed). El A53 toma la palabra de la
  antena y aplica el **mismo discriminador entero** que corre el M7 en FM-S8 (`s2_fm_s8_demod_fast`
  en C, bit-exacto con el de referencia; DC cada 8 192 instantes, como el M7), y luego
  `fm_cvbs_process_fm_s8`. Así el resultado de punta a punta ya validado de FM-S8 (PSNR de luma
  igual que i16, color en NTSC y PAL) vale también aquí.
- ✅ **`test_s2_raw_rx` 35/0** (hook falso con el formato del anillo, troceado 2 048 B + ZLP, reloj
  virtual):
  - a 400 MB/s, **60 campos/s con color**, 15,36 M instantes/s y 122,9 MB/s por el parser; basura
    entre registros resincronizada una vez; 180 000 ZLP absorbidos;
  - banco a 400 MB/s: `rawbench_fits_realtime=1`; banco a **25,52 MB/s**: cobertura **207 ‰**,
    424 huecos, `fits_realtime=0`; huecos del parser = huecos del hook (salvo el último salto
    sin datos detrás);
  - fail-closed: `raw-caps`, `start-rejected`, `ant-mask`, `raw-slow` (25,52 MB/s),
    `raw-host-slow`, `no-data`, `end-lease`; STOP con END + ACK y todos los URB cosechados.
- ✅ **Coste A53 en host (x86):** discriminador + CVBS = **~3,7 ms de CPU por campo** (22 % de un
  núcleo x86 a 60 campos/s). 🟡 En el A53 se espera 3–5× más: **~11–19 ms por campo, 0,7–1,1
  núcleos**. Lo mide `dsp_us_per_field` en gafas.
- ❌→✅ **Fallo hallado por el arnés del hook:** con envíos seguidos (USB lento), la lectura del
  puntero al inicio del bucle nunca veía avance (la de después del envío ya lo había consumido),
  así que el hook cerraba con END(dma) a los 500 ms. Se arregló: la lectura tras cada envío
  también cuenta como progreso.
- ✅ **`test_s2_ap_hook_raw` 27/0** (código real del hook con tareas pthread, DMA simulada a 15,36 MHz
  y USB falso): 2,4 s sin huecos a 59,9 campos/s con color; USB a 25,52 MB/s → ~25 MB/s
  enviados, saltos contados (parser = hook), cargas `TORN` señaladas; *big writes* aceptados y
  rechazados (vuelta a 64 KiB sin pérdida); lease, DMA parada, fallo USB, STOP idempotente y RAW1
  ignorado durante FM-S8.
- 🟡 **`TORN` con USB lento:** una tanda de 256 KiB a 25 MB/s tarda ~10 ms, casi una vuelta del
  anillo (10,67 ms), así que la DMA pisa el principio de la carga. Se señala y el decoder
  resincroniza. Con USB a tiempo real no pasa (la tanda tarda < 2,2 ms). No se gasta ITCM en
  tandas adaptativas: con USB lento la sesión ya cae con `raw-slow`.

- ✅ **Integración en el daemon y el script.** `s2_sdr_daemon`: `--transport raw` y
  `set-transport raw` (solo G3), `--raw-caps`, `--raw-bench SEG [--raw-freq MHz] [--raw-ant M]`,
  `--raw-batch`, `--raw-bigwrite`, `--raw-keep-slow`, `--raw-cpu`, `--raw-rt-reader` y
  `--raw-rt-dsp`. RAW1 y FM-S8 comparten los búferes (nunca van a la vez). Antes de cualquier
  comando síncrono se para el transporte que esté activo. `Invoke-AnalogRfG3.ps1`: `-Transport raw`,
  `-Phase rawcaps` / `rawbench`, `-Seconds`, `-RawCpu`, `-RawRtReader`, `-RawRtDsp`, `-RawBatchKiB`,
  `-RawBigWrite` y `-RawKeepSlow`. `fmstatus` recoge `raw_*` y `dsp_*`. Parser de PowerShell: 0
  errores.
- ❌→✅ **Carrera en la prioridad del lector (revisión propia):** el daemon ponía la prioridad
  del lector a 0 justo después del `clone`, y el hilo la lee al arrancar: podía quedarse en CFS.
  Ahora se queda puesta; FM-S8 la pone a 0 (sin cambios para FM-S8).
- ✅ **Resultados finales en host** (runner `wsl -d Ubuntu -- bash framework/sdr/test_fase2.sh`,
  **ALL GREEN**): `test_s2_usb_stream` 234/0, `test_fm_s8` 86/0, `test_s2_fm_rx` 40/0,
  `test_s2_ap_hook_fm` 62/0, **`test_s2_raw_rx` 35/0**, **`test_s2_ap_hook_raw` 27/0**, `test_fm_s8_m7`
  (qemu) 10/0, `test_fm_cvbs` con las cifras de la línea base, VOP 219/0, shareram 43/0 ×2,
  selftest 9/9. Hook N3 **byte-idéntico** (`e0388fc9…`).
- ✅ **Binarios** (`-Phase build`, NDK r25c + `arm-none-eabi-gcc` 14.2.1; 0 indefinidos):
  `s2_ap_hook_g3.bin` **20 480 B**, sha256
  `14600fd027289290f2c6c126280076de863273d66fac41b1ea30d15dc2f572b4`; `s2_sdr_daemon` **238 568 B**,
  sha256 `d2f176348c644d804a96a462d7fc712ffaf2aceae7d7ad00a257a73e97ca2472`.

## Prueba en gafas (para Felipe)

Requisitos: la 2.ª G3 con fw 01.00.1600 (build 38460), perfil `za530_pro` (O4 Pro emparejada), un
VTX analógico encendido en R7 (5880 MHz) a 1–3 m, PowerShell **como administrador** y el harness
del loader preparado (`Test-LoaderOnHardware.ps1 -Phase enable-adb` y `-Phase permissive`;
permissive se repite tras cada reinicio), con el compositor `analog-compositor` configurado.
**Todo lo del chip de radio es volátil:** apagar y encender las gafas devuelve el estado stock. Si
el coordinador aún no integró la rama en `main`, usa la ruta del worktree en `$rf`.

1. **Variables y conexión.**
   ```powershell
   $rf = '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1'
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' devices
   ```
   Esperado: una línea `<serie>  device`. **Parada** si sale `unauthorized` u `offline`: reconecta
   el USB y repite `enable-adb`.
2. **Compilar (solo PC).** `& $rf -Phase build`. Esperado: `s2_ap_hook_g3.bin 20480 B
   sha256=14600fd027289290`, `s2_sdr_daemon 238568 B sha256=d2f176348c644d80` y `build OK`. Si
   recompilas otro commit, los hashes cambian; lo que importa es `build OK` y que el hook no pase de
   **20 480 B**: más grande, el bringup copiaría `0x6000` B, algo nunca probado.
3. **Comprobación sin cambios.** `& $rf -Phase preflight`. **Parada** si termina en `PARADA:`.
4. **Subir binarios.** `& $rf -Phase deploy`. Esperado: `OK (sha256 …)` en los tres.
5. **Cargar el hook (volátil).** `& $rf -Phase bringup -Yes`. Esperado: `copy 0x5000 B`,
   `L1C2 continuous RX lock applied` y `bringup OK: hook vivo`. **Parada** ante cualquier `PARADA:`:
   apaga y enciende las gafas.
6. **¿El hook ofrece RAW1? (solo lectura, daemon parado).** `& $rf -Phase rawcaps`. Esperado:
   `RAW1 CAPS OK version=1 ring=1310720 rate=15360000 inst_bytes=8 batch_max=655360 lease_ms=5000
   features=N` y `el hook ofrece RAW1`. `features`: **7** = escritura grande + contador de ciclos +
   privilegiado; **5** = sin contador de ciclos (los tiempos van en ticks de 1 ms); **1** = tarea no
   privilegiada. **Parada** si dice `NO`: el chip tiene un hook antiguo; repite los pasos 2, 4 y 5.
7. **El banco: la medida clave (daemon parado, ~12 s).**
   `& $rf -Phase rawbench -Seconds 10 -Antenna 1 -Freq 5880`. Sintoniza R7, arranca RAW1 sin
   decodificar y mide durante 10 s. Se guarda en `framework\sdr\build\logs\rawbench-*.log` y se
   resumen las líneas clave:
   - `rawbench_mb_per_s_x100`: MB/s sostenidos ×100 (p. ej. `2552` = 25,52 MB/s). Hacen falta
     **12 288** (122,88 MB/s) para tiempo real.
   - `rawbench_need_ratio_x100`: cuántas veces falta (p. ej. `481` = hace falta 4,81× más). ≤ 100 =
     cabe.
   - `rawbench_coverage_permille`: fracción del anillo que llega al A53. **≥ 995 = tiempo real**;
     ~200 es lo esperado con ~25 MB/s.
   - `rawbench_gap_events`, `rawbench_torn`, `rawbench_usb_drops`: huecos que saltó el hook,
     cargas que la DMA pudo pisar mientras salían y bytes que el A53 no pudo guardar. Con USB lento,
     los dos primeros crecen y `usb_drops` debe quedarse en **0** (si no, el límite está en el A53).
   - `raw_m7_dma_hz`: tasa real de la DMA. **≈ 15 360 000** → bien. Muy distinta → anótala; responde
     a la hipótesis (b) de [FM_S8_M7_RATE](FM_S8_M7_RATE.md).
   - `raw_m7_tx_us_avg` / `raw_m7_tx_us_max`: tiempo por `DEV_WRITE` de datos. Con trozos de 64 KiB,
     ~2 500 µs equivale a ~26 MB/s. `raw_m7_tx_busy_permille` ≈ 1 000 → el M7 pasa todo el tiempo
     enviando: **el límite está en el lado del chip de radio**, no en el A53.
   - `raw_rt_reader=1`: el lector obtuvo `SCHED_FIFO`. Con `0`, siguió en CFS (anótalo).
   - Veredicto: `VEREDICTO: el anillo completo CABE…` (`rawbench_fits_realtime=1`) o `NO cabe…`
     (`=0`). **Las dos son un resultado válido**; lo que se busca son los números.
   **Parada** si sale `el banco no corrio`: copia el log y salta al paso 13.
8. **(Opcional) Banco con escrituras grandes.**
   `& $rf -Phase rawbench -Seconds 10 -Antenna 1 -Freq 5880 -RawBigWrite`. Compara
   `rawbench_mb_per_s_x100` con el paso 7. `raw_m7_bigwrite=1`: el chip aceptó `DEV_WRITE` de 256 KiB;
   `=2`: los rechazó y volvió a 64 KiB. Si las gafas se cuelgan o el banco no termina, apaga y
   enciende, repite desde el paso 5 y **no repitas este paso**.
9. **Transporte RAW1 con imagen.**
   ```powershell
   & $rf -Phase start -Transport raw
   & $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell 'tail -5 /data/local/tmp/wtfg3/sdr-daemon.log'
   ```
   Esperado en el log: `RAW1 stream up: session=<n> reader=thread rt_reader=fifo rt_dsp=fifo`. Si dice
   `rt_dsp=cfs (RT not granted: CFS fallback)`, anótalo y sigue. Con el caudal del paso 7 por debajo
   de 122,88 MB/s, lo previsto a los ~2–3 s es `RAW1 stopped, back to legacy capture: raw-slow`: es
   la vuelta segura, no un fallo. Si aparece `RAW1 not started (fail-closed, legacy capture): <razón>`,
   anota la razón.
10. **Medir 10 s.** `& $rf -Phase fmstatus -Samples 10` (se guarda en `build\logs\fmstatus-*.log`).
    - Si `transport=raw` sigue: éxito = `fields_per_s` ≈ 60 (NTSC) o 50 (PAL), `color_locked=1`,
      `raw_coverage_permille` ≥ 995, `gap_events` sin crecer y `usb_drops=0`. Anota
      `dsp_us_per_field` (CPU del A53 por campo; < 16 683 µs para llegar a 60 campos/s) y
      `dsp_load_permille`.
    - Si `transport=legacy` con `transport_why=raw-slow`: confirma que no cabe; las claves `raw_*`
      conservan las últimas cifras (`raw_m7_tx_bytes_per_s`, `raw_coverage_permille`).
11. **(Opcional, coste del A53 con datos reales.)** `& $rf -Phase stop`, luego
    `& $rf -Phase start -Transport raw -RawKeepSlow`, el `tune` del paso 9 y `fmstatus -Samples 10`.
    La imagen saldrá a trozos (~20 % del anillo), pero `dsp_load_permille` dividido entre
    `raw_inst_per_s` da el coste real por instante en el A53, y así se valida la estimación de la
    sección 3.
12. **Ver la imagen** si algún modo quedó en marcha: `& $rf -Phase show`. Anota color, fluidez y
    nitidez. Luego `& $rf -Phase hide`.
13. **Cierre.** `& $rf -Phase hide`, `& $rf -Phase stop` y `& $rf -Phase restore -Yes` (o apagar y
    encender, lo más seguro). Para el informe: `framework\sdr\build\logs\` (rawbench, fmstatus,
    bringup) y la salida de
    `& '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell 'cat /data/local/tmp/wtfg3/sdr-daemon.log'`.

## Estado y pendiente

- ✅ Formato del anillo y presupuesto de ancho de banda con evidencia. Ninguna variante sin M7 cabe
  con lo medido (122,88 MB/s frente a 25,52).
- ✅ Prototipo de la variante (a) completo y fail-closed: hook RAW1 (solo G3, N3 idéntico), parser,
  sesión, FM+CVBS en el A53 con hilos RT y fallback CFS, banco y fases del script. Probado en host.
- 🟡 Pendiente en gafas: `rawbench` (techo real del zero-copy continuo y dónde está el límite) y,
  si cabe, `-Transport raw` con imagen. Si no cabe: RE del registro `+0x24` del motor de volcado
  (sección 5).

## Commits

| Hash | Asunto |
|---|---|
| `242eabd` | docs(sdr): abrir bitacora ANALOG_RAW_A53 con formato del anillo y presupuesto de ancho de banda |
| `f33032a` | wip(sdr): hook RAW1 continuo zero-copy (CMD_IQ_RAW_CONT=16), solo G3 |
| `fa98651` | feat(sdr): sesion RAW1 del daemon -- parser en bytes, FM+CVBS en el A53, banco y fail-closed |
| `0000ba4` | test(sdr): arnes host del hook RAW1 + fix de deteccion de DMA parada con envios seguidos |
| `b35de0c` | docs(sdr): bitacora ANALOG_RAW_A53 -- hook RAW1, daemon, tests y coste A53 en host |
| `a87ec48` | feat(sdr): daemon --transport raw, --raw-bench y --raw-caps; fases rawcaps/rawbench y -Transport raw |
| `1e21708` | docs(sdr): ANALOG_RAW_A53 -- hilos RT, variante elegida, alternativa RXDFE y prueba en gafas; INDEX y README |
| `db13938` | fix(sdr): RAW1 -- la prioridad FIFO del lector no se pierde por carrera con el clone |
| (este commit) | docs(sdr): ANALOG_RAW_A53 -- hash del daemon tras el fix y tabla de commits |
