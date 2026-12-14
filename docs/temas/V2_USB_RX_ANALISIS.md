# V2 — Flujo USB receptor→decodificador del analógico (2026-12-12)

> Captura acotada y solo-lectura del endpoint `0x88` que el `the third-party framework-analog-host --reader`
> recibe del módem, en **nuestra** unidad con v2 y un dron real transmitiendo analógico en R7
> (PAL). Herramientas nuevas: `framework/sdr/frida_usb_rx_dump.js` + `capture_usb_rx.py`.
> Evidencia: `framework/sdr/build/usbrx/{t1,t2,t3}/` (ignorada). Certeza: ✅ · 🟡 · ❌.

## Método
- frida-server 17.27.5 (setup/stop con `Trace-ThirdPartyAnalog.ps1`). El gancho se adjunta
  **por PID** al `--reader` ya vivo (modo mínimo, el que no rompió el vídeo), engancha `ioctl`,
  y en cada `USBDEVFS_REAPURB`/`REAPURBNDELAY` del endpoint `0x88` manda el payload por el canal
  frida (no por archivo: la G3 no expone `File`/`Memory.readByteArray` en esta build; se usa
  `ptr.readByteArray` y `send(payload,data)`).
- 3 tandas en tiempos distintos, 120 bloques c/u (360 en total). Adjuntarse **no cortó** el vídeo
  en ninguna (desmiente el miedo de las trazas 2/3 de v1, que eran al `--serve` nacи́ente).

## Hallazgos
- ✅ **Ritmo:** ~1.000 URB/s, **~33 MB/s** (32,7–32,9 MB/s estable). Muy por encima de los 4 Mb/s
  del DVR comprimido ⇒ el flujo USB **no es el vídeo comprimido**, es algo mucho más crudo.
- ✅ **Enmarcado fijo:** cada URB = **32.768 B exactos**. Cabecera de 32 B: `u32 counter` (sube de
  1 en 1 entre URBs) + magic ASCII **`FMS1`** + copia del counter + marca de tiempo (`*5f fd`, sube
  ~monótona) + campos cortos. Una sola `FMS1` por URB.
- ✅ **Subestructura:** dentro del payload aparece un 2º magic ASCII **`APt1`** con counter y marca
  de tiempo repetidos ⇒ hay transporte anidado/etiquetado (no es un volcado plano de muestras). 🟡
  sin desglosar del todo.
- ✅ **Es vídeo compuesto digitalizado, no IQ:** interpretado como int16 LE, std≈799, **no** está
  saturado a ±1448 (el IQ del RXDFE sí; ver [[iq-tap-rxdfe-2-cadenas]]) ⇒ es una etapa **posterior**
  al buffer RXDFE. Dominan 0x00/0xff (~48%).
- ✅ **Periodicidad de línea:** autocorrelación del payload concatenado (20 URBs) con **pico en
  lag 972** (+0,49), y secundarios en 988/1004. Coincide con las **983 muestras/línea** que mide
  `analog-decoder.status`. ⇒ El payload lleva la **señal CVBS muestreada, línea por línea**.
- ✅ **Cuadra el ritmo:** 983 muestras/línea × 15.625 líneas/s × 2 B ≈ **30,7 MB/s** ≈ los 33 MB/s
  medidos. Confirma ~15,36 MS/s, 16 bit.

## Qué significa para nuestra vía
- El módem (con el firmware del tercero cargado) entrega al procesador **CVBS muestreado** (no IQ, no
  vídeo comprimido). El decodificador del lado AP hace sincronismo + muestreo de línea + decode PAL.
- 🟡 Ese flujo **no existe con nuestro bringup**: lo produce el firmware del módem del tercero
  (`FMS1_PRODUCER_RE.md`). Para la cadena propia sirve como **formato objetivo y señal de
  referencia**, no como sustituto de la discriminación FM. Detalle en §Implicación para nuestra vía.
- ✅ **Corrección (2026-12-12, `V2_CVBS_DECODER_VALIDACION.md`):** el payload `FMS1` **no** se alimenta
  por `fm_cvbs_process_i16` (esa entrada espera pares I/Q y aplica un discriminador FM; da ruido con
  esta señal). La entrada correcta es `fm_cvbs_process_fm_s8` (banda base ya demodulada, muestras ÷3 a
  `int8`), la misma que usan nuestros transportes continuos. Con ella **nuestro decodificador engancha
  la señal real**: sincronismo 6/6 campos, luma NCC 0,98–0,99, y color PAL 99 % de líneas tras arreglar
  la rama PAL (signo de V, conmutación y *color killer*). Supera la lectura inicial de que el `int16`
  entraba "directo": entra, pero por el camino de banda base demodulada, no por el de IQ.

## Salida del decodificador — memoria compartida (tarea 3, 2026-12-12)
Lectura SOLO-LECTURA de las memorias compartidas del `the third-party framework-analog-host --serve` (pid 3037) con
vídeo vivo (R7, PAL), por `/proc/<pid>/fd/<fd>` como root (sin frida; el decodificador casi no
exporta funciones: 11 símbolos, un solo `av_runtime_*` útil). Vía robusta: `head -c <size>` (toybox
`dd` con bloque grande devolvía 0). Evidencia: `framework/sdr/build/rows/` (ignorada).

- ✅ **`g3-analog-rows` (fd 15, 2.691.072 B) NO son los píxeles:** 99,99 % ceros, entropía 0,00. Es
  una **tabla de descriptores**: cabecera magic **`G3S6`** (`00000400`=1024, `00000a40`=2624, 2) y una
  zona viva en `[512,1152)` con registros anidados **`SCK1`** y **`VDC1`** (contadores, índices y
  marcas de tiempo de la familia `FMS1`, p.ej. `0x7d8`=2008). Apunta a los **dmabuf** donde están los
  fotogramas (no capturados: no son leíbles por fd como el memfd).
- ✅ **`the third-party framework-session-control` (fd 11, 492.712 B, entropía 0,21):** registros etiquetados
  **`AUI1`** (UI), **`TLM1`** (telemetría), **`AVT1`**, y cadenas de banda lateral. Es el canal de
  control/metadatos de la sesión, no vídeo.
- ✅ **Pipeline de extremo a extremo (cerrado con los 3 frentes):**
  USB `0x88` = tramas `FMS1`, **15.360 `int16`/ms a 15,36 MS/s = CVBS PAL ya demodulado** (la cabecera
  lo declara) → el decodificador AP hace sincronismo + muestreo de línea + decode PAL → escribe los
  **fotogramas en dmabuf**, con descriptores `G3S6`/`SCK1`/`VDC1` en `g3-analog-rows` y
  telemetría/UI (`TLM1`/`AUI1`/`AVT1`) en `the third-party framework-session-control`.
- ✅ **Imagen validada** (frente CVBS, `V2_USB_RX_CVBS.md`): se reconstruye el cuadro PAL en luma y
  color desde el flujo USB; OSD legible (`DISARMED`, `R:7:400`, `10MW`, `AOS 5R`). Periodo de línea
  983,032 muestras (fH 15.625,13 Hz), croma 4,43 MHz con alternancia PAL, sync 4,7 µs, campos
  entrelazados cada 312,5 líneas.

### Implicación para nuestra vía
- ✅ **El contrato de entrada del decodificador queda fijado con señal real:** bloque `FMS1` de 1 ms,
  15.360 muestras `int16` a 15,36 MS/s, CVBS PAL. Las capturas `t1`–`t3` sirven de **referencia
  reproducible sin hardware** para probar nuestro decodificador CVBS (`fm_cvbs_demod`, daemon).
- 🟡 **Alcance (corrige la lectura inicial de esta sección):** el CVBS ya demodulado existe porque el
  módem corre el firmware del tercero (demodulación del lado del dispositivo, ya fijada en
  `FMS1_PRODUCER_RE.md`). Con **nuestro** bringup el módem no emite `FMS1`; quién discrimina FM en
  tiempo real en la cadena propia sigue abierto (`FM_S8_M7_RATE.md`, `ANALOG_RAW_A53.md`, `rawbench`
  pendiente en gafas). Lo nuevo de hoy es el formato exacto y la referencia, no un atajo de RF.
- ✅ El caudal de referencia (1.000 URB/s de 32 KiB, sin saltos de contador en 3 capturas) es el
  objetivo que nuestro productor tendría que igualar si adopta el mismo enmarcado.

## Subportadora de audio — descartada en estas capturas (2026-12-12)

Herramienta versionada: `framework/sdr/usbrx_subcarrier_scan.py` (Python puro, solo lectura) sobre
`framework/sdr/build/usbrx/{t1,t2,t3}` (ignorado). Baja a banda base 5,5 / 6,0 / 6,5 / 7,0 MHz
(240 kHz, resolución ~7 Hz) y clasifica cada línea por su índice de armónico de línea `h = f/fH`.

- ❌ **La "joroba" de ~6,5 MHz no es audio: es el segundo armónico de la croma plegado por el
  muestreo.** Línea dominante en **6,49269 MHz** en las tres capturas (36–41 dB sobre la mediana);
  predicción `fs − 2·fsc` = 15,36 − 2·4,43361875 = **6,49276 MHz** (diferencia ~70 Hz). El resto de
  la joroba es su peine a `fH/2` (h = 415,03 / 415,53 / 416,03 / 416,53), como corresponde a croma PAL.
- ❌ **6,0 MHz:** solo armónicos enteros de línea (h = 381…387,00), es decir, luma del propio vídeo.
- ❌ **5,5 MHz:** peine a `fH` (h = 348,28…355,28), ligado al vídeo; sin portadora libre.
- 🟡 **7,0 MHz:** línea estable en 6,94437 MHz (h = 444,44) con bandas laterales a `fH` y ±50 Hz en
  las tres capturas. Está enganchada al vídeo (no es un oscilador libre); origen sin identificar.
- ✅ **Ninguna portadora libre** (fuera de las rejillas de `fH`) entre 5,4 y 7,1 MHz. Una subportadora
  de audio FM sería un oscilador independiente del vídeo y no aparece.
- ✅ **Los binarios del analógico v2 no contienen cadenas de audio** (`strings` sobre
  `libexec/the third-party framework-analog-host` y `lib/plugins/analog-video/libanalog_video.so` del volcado
  `captures/clean-v2-20261212/`: cero coincidencias de audio/aac/pcm/alsa/volume). El analógico del
  tercero no reproduce ni graba audio (evidencia estática; 🟡 no se inspeccionó la pista del `.mp4`).
- ✅ **Subproducto:** del alias sale la subportadora real de la cámara: `fsc ≈ (fs − 6.492.690)/2 ≈
  4.433.655 Hz` (+36 Hz sobre la nominal, ~8 ppm, relativa al reloj del módem; ±~10 Hz).
- 🟡 **Límite:** solo dice que **este VTX en esta sesión** no emite audio. La banda base llega hasta
  7,68 MHz y deja pasar componentes en 6,5 MHz (se ve el alias a −33 dB), así que una subportadora
  de 6,0/6,5 MHz de un VTX con micrófono llegaría dentro del mismo flujo. Comprobarlo = una captura
  con un VTX que emita audio y volver a pasar la herramienta.

## Pendiente
- 🟡 Probar nuestro decodificador CVBS propio contra `t1`–`t3` (reproducción offline del flujo `FMS1`).
- 🟡 Captura más larga (segundos) para pruebas de robustez de sincronismo; la actual son 120 ms por toma.
- 🟡 Captura con un VTX que emita audio, para cerrar la pregunta de la subportadora.
- 🟡 Semántica de `MOT1`/`DCB1` y de las constantes de cabecera `0x28`/`0x2c` (`V2_USB_RX_TRANSPORTE.md`).
- 🟡 Origen de la línea de 6,94437 MHz.

## Commits
| Hash | Asunto |
|---|---|
| `f17570a` | docs(v2): flujo USB 0x88 = CVBS muestreado (FMS1, 32KB/URB) + herramienta frida |
| `2948c30` | docs(v2): salida del decodificador (G3S6/descriptores, control TLM1); pipeline cerrado |
| `c755c81` | docs(v2): subportadora de audio descartada (alias de 2·fsc) + herramienta de barrido |
