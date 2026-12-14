# FMS1 — dónde se produce el flujo del framework de terceros y cómo se carga

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`,
perfil `za530_pro`. Rama de trabajo: `research/fms1-producer-re` (worktree del
agente, desde `main` `3c41201`).

**Procedencia de la evidencia.** Binarios del framework de terceros en el volcado
local **solo lectura** `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/`
(no se modifica nada dentro de `captures/`). Direcciones = VA del ELF salvo que se
diga "offset de archivo". No se copia código, bytes, tablas ni constantes del
tercero al repositorio: se describe el mecanismo y se citan direcciones.

Hashes (SHA-256, iguales al manifiesto del volcado):
- `lib/plugins/analog-video/libanalog_loader.so` `0b3315168cc62a1e770284aa96dad636699e9991aab871442dc178057bed5bf7`
- `lib/plugins/analog-video/libanalog_video.so` `dca05c5cd54e756f7a6c9156f0fd1f882338e72ee870e00f8081426fb8836f14`
- `libexec/the third-party framework-analog-host` `30f98e16390cadd7b4c5842fafbf69c095114d1110130be5babc2f29e3764676`

## Objetivo

1. Localizar el payload que el tercero carga en el Sparrow2 (blob / imagen / archivo)
   y cómo lo carga (dirección, tamaño, mecanismo, relación con LK/brload).
2. Responder: cómo obtiene muestras del RXDFE; dónde/cómo discrimina y con qué coste;
   cómo empaqueta y envía; ajustes de reloj/caché/MPU.
3. Comparar con nuestro hook (`framework/sdr/s2_ap_hook*`) y concluir el cambio que
   cierra la diferencia. Prototipo propio solo si es claro y acotado.

## Bitácora

- ✅ (inicio) Lectura de AGENTS, HANDOFF, INDEX, `THIRDPARTY_ANALOG_OBSERVE.md`,
  `ANALOG_FASE2_FM_STREAMING.md`, `FM_S8_M7_RATE.md`, y las RE previas del plugin
  (`RE_PLUGIN_ANALOG_VIDEO.md`, `THIRD-PARTY_DIVERSITY_ANALISIS_SOL.md`).

### 1. Dónde está el productor y cómo se carga

- ✅ **El productor de `FMS1` NO es un blob Thumb-2 propio inyectado en el M7.** El
  tercero **arranca el firmware del módem Sparrow2 completo** y la discriminación
  corre dentro de ese firmware (DSP/L1C), no en el Cortex-M7 del AP ni en el host
  ARM64. Evidencia convergente:
  - `libanalog_loader.so` es un **cargador/superthe third-party framework de firmware del módem**, no un
    códec (ya fijado en `RE_PLUGIN_ANALOG_VIDEO.md` §3). Exporta solo
    `av_protected_session_v1/v2` y `av_protected_upload_v1`.
  - Cadenas (offsets de archivo, `llvm-strings -t x`): imágenes stock
    `/vendor/modem_firmware/sparrow2/za530_pro/{ap,cp,dsp,l1c,scp}.img`,
    `{ipc,pwr}.bin`, `bootarea.img`; herramientas `/system/bin/brload` (`0xb85b`),
    `/system/bin/dji_mb_ctrl`, `/system/bin/fastboot`; fases `load-candidate`,
    `check-candidate`, `prepare-stock-boot`, `start-video`/`retire-video`,
    `bootstrap FM drain did not retire cleanly` (`0xae1e`),
    `candidate bootstrap FM drain failed to start` (`0xbbaf`),
    `sealed patch authentication/hash` (`0xb83a`), `patch header/size` (`0xa06b`).
  - Secuencia observada en el propio log de sesión del tercero
    (`captures/.../var/log/analog-session.log`): `preflight` → `stop-agent` →
    `quiet-preflight` → `load-candidate` → `check-candidate` → `start-video` →
    `run-video`. Es decir: **para el agente SDR stock, carga un firmware "candidato"
    y arranca el vídeo.**
- 🟡 **Payload embebido = objeto sellado opaco (candidato/parche), ~1,74 MiB.**
  `libanalog_loader.so` lleva en su segmento R (RODATA) un bloque de **entropía
  plana ≈ 8,0 bits/byte** en el rango de offset de archivo **`0xc400`–`0x1bbe38`**
  (medido con un perfil de entropía por bloques de 1 KiB; el resto del archivo es
  código/rodata de libc++ NDK r25 con entropía 5–7). Justo antes del bloque
  (`~0xc150`) aparece la constante ChaCha20 `expand 32-byte k` y tablas de
  constantes SHA-256 (`0xc1f4`/`0xc214`); encaja con las cadenas *sealed patch
  authentication/hash*. De 1 335 relocaciones `R_AARCH64_RELATIVE`, **solo 5**
  apuntan dentro del bloque: no es una estructura direccionada por punteros, sino un
  **objeto opaco tratado como un todo** (se lee por dirección+longitud y se
  descifra/verifica). No se descifra ni se copia (contenido sellado de terceros).
  Dirección exacta de carga en el módem y si es parche vs imagen completa:
  **no decidido** (requeriría descifrar el sello, fuera de alcance).
- ✅ **Relación con LK/brload nuestro.** Mecanismo **distinto** al nuestro. Nosotros
  inyectamos un hook en el **M7 vivo** vía LK (`dw`/`s2_ap_bringup.py`, 18 432 B al
  ITCM) sin reiniciar el módem. El tercero **reinicia el módem** cargando un conjunto
  de imágenes de firmware (candidato sellado) con `brload`/`dji_mb_ctrl`/`fastboot`,
  deteniendo antes el `dji_sdrs_agent` stock. Mayor privilegio y alcance; su "FM
  drain" es una capacidad **del firmware del módem**, no código del AP.

> ⚠️ **Corrección (2026-12-10), tras la RE del cifrado del módem.** La idea de un firmware
> candidato **sellado/propio** estaba **sobre-interpretada**. El módem exige imágenes `IM*H`
> firmadas RSA-3072 y cifradas TBIE con clave en **OTP** del chip; nadie puede fabricar firmware
> de módem a medida (ver SEALED_OBJECT_RE, [STOCK_MODEM_FW_RE](STOCK_MODEM_FW_RE.md)).
> ❌ **Corrección (2026-12-10, noche):** el candidato **no** es stock: `dsp/l1c/cp/ap` son imágenes `IM*H` PRAK/TBIE distintas de las 55 stock (ver `SEALED_OBJECT_RE.md` §CORRECCIÓN). Texto original:
> Por tanto el "candidato" que cargan por `brload` es **casi con certeza firmware STOCK de DJI**
> (a lo sumo con ediciones de cabecera), no uno propietario. Lo que **sí** queda sólido es que el
> host recibe banda base **ya demodulada** (escalar, no I/Q): la demodulación ocurre **aguas
> arriba**. 🟡 **Abierto:** si esa demod la hace el **DSP stock** (una capacidad de fábrica que
> ellos **configuran**, no escriben) o un paso intermedio. La conclusión "la FM corre en un
> firmware sellado **propio**" se degrada a hipótesis improbable; "capacidad del firmware **stock**
> configurada por el tercero" es lo coherente con el muro de cifrado. Lo resuelve el análisis
> profundo en curso.

### 2. Respuestas a las preguntas

- ✅ **Muestras del RXDFE: el M7 no está en el camino por-muestra.** Lo que cruza USB
  es **banda base de vídeo ya discriminada** (CVBS escalar), no I/Q. El host
  (`libanalog_video.so`) recibe bloques `FMS1` de **32 768 B** = `FMS1` +
  **15 360 muestras de 10 bits en `int16`** a **15,36 MS/s** + telemetría `MOT1`
  (descriptor en offset `0xf800`; `g3_live_accept @0x65590`, `g3_feed_at @0x3f200`).
  `g3_feed_at` entrega `15 360 short` a `parallel::Frontend::feed(const short*, int)`
  (`0x3e4b0`). Un *Frontend* CVBS que opera sobre un **escalar real** ⇒ es banda base
  FM demodulada, no I/Q (I/Q serían dos componentes). El productor en el módem toma
  del RXDFE y entrega el escalar; el drenaje a USB usa la vía **zero-copy** del stock
  (ver abajo), sin copia por el M7.
- ✅ **Dónde/cómo discrimina: en el firmware del módem (DSP/L1C), NO en el M7 ni en el
  host.** El host solo hace **decodificación CVBS**: `Frontend::edges_predictive`,
  `vertical_fast`, `seed_sync`, `change_standard`, `precise_sync_candidate`,
  `BurstTracker::update`, `ChromaReference::observe`, `chroma_lowpass` (sync/luma/
  croma). ❌ **Descartado** que el host discrimine FM: el símbolo `parse_discriminator`
  del ELF está en el **namespace `itanium_demangle`** (es el demangler de C++ de
  libc++abi), y los `atan2/atanf/atanl` son de libm usados en la fase de color, no un
  discriminador por-muestra. Coste de discriminación en el AP ≈ **0** (se hace en el
  DSP/silicio del módem). Algoritmo exacto del módem: **no observable** desde estos
  ELF (está en el firmware sellado); por formato de salida (banda base FM) es
  equivalente a un discriminador de fase, pero **no se puede citar su núcleo**.
- ✅ **Empaquetado y envío.** Bloques de **32 768 B** (`FMS1` + 15 360×`int16` +
  `MOT1`), ~**1 ms de señal por bloque** ⇒ ~1 000 bloques/s ⇒ ~**30,72 MB/s** de
  muestras. Transporte por la **interfaz bulk stock 7 / EP `0x88`** (la misma de
  `dji_sdrs_agent`), drenada por el host con **32 URB asíncronas de 64 KiB** fijadas a
  la CPU 2 (`--fm-monitor`, observado en `/proc/<pid>` en
  `THIRDPARTY_ANALOG_OBSERVE.md`). No usa nuestra `usb0bulk10` (iface 10).
- ✅ **Reloj/caché/MPU del M7: ninguno, porque no corre nada en el M7.** El AP solo
  drena USB; el firmware del módem gestiona su propio reloj y la cadena RXDFE→USB. Ese
  es justamente el punto.

### 3. Diferencia clave con nuestro hook y plan

- ✅ **La diferencia es arquitectónica, no de micro-optimización.**
  - **Tercero:** discriminación FM **en el DSP/L1C del módem** + drenaje **zero-copy
    DMA** del anillo a USB. El M7 **nunca** toca datos por-muestra.
  - **Nuestro `s2_ap_hook_fm`:** discriminación FM **en el M7 (AP) en software**,
    leyendo el anillo DMA **no cacheable** una palabra por muestra (~250 ns/muestra,
    3,8× por encima del presupuesto de 65 ns; `FM_S8_M7_RATE.md`). El M7 está en el
    camino por-muestra tanto en **lectura** como en **cálculo**.
  - Nuestras propias mediciones OpenDJI ya mostraban el techo: `CMD_IQ_STREAM_I8`
    quedó en **4,12 MB/s "capped by uncached Cortex-M7 AXI reads"**, mientras que
    `CMD_IQ_STREAM_RAW (cmd=13)` **zero-copy DMA** alcanzó **25,52 MB/s** sin copia por
    el M7 (`framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md` §6, §3).
    Y `fm_cvbs_demod.c` ya **demodula FM-CVBS en el A53** a 242 fps sintéticos y
    verificado en vivo en G3 1400. **Tenemos las dos piezas; el error es poner el M7 en
    el lazo.**
- **Plan priorizado (cerrar la diferencia = sacar al M7 del camino por-muestra):**
  1. 🟡→**(P1, más fiel al tercero)** **I/Q RAW zero-copy a 15,36 MS/s al A53 +
     discriminar FM en el A53** (reusar `fm_cvbs_demod.c`). Camino: `CMD_IQ_STREAM_RAW`
     (cmd=13, DMA zero-copy ya probado a 25,5 MB/s) en lugar del hook M7. Restricción a
     cerrar en banco: el ancho de banda USB para 15,36 MS/s (i8 complejo ≈ 30,72 MB/s;
     el bench USB3 dio 27,47 MB/s y el tercero sostiene ~30+). Mitigaciones: antena
     única con empaquetado de palabras pares (15,36 MS/s sin duplicar, §
     `rxdfe-and-iq-streaming.md`), I/Q int8, o confirmar cabecera USB3. **Es la vía que
     reproduce la arquitectura del tercero con código que ya tenemos.**
  2. 🟡 **(P2)** Investigar si el firmware **stock** `za530_pro` expone un modo
     **banda base post-decimación** en el descriptor RX (`[desc+0x9c]` bit 4 =
     `post-decimation baseband`, documentado en `rxdfe-and-iq-streaming.md:41`) que
     reduzca la tasa/formato que el M7 debe mover, o incluso una salida escalar tipo
     FM. Es RE del descriptor RX stock + prueba en banco (no un cambio de código
     acotado).
  3. 🟡 **(P3, solo si el M7 debe seguir en el lazo)** Agotar la palanca de lectura ya
     prevista en `FM_S8_M7_RATE.md` (región MPU cacheable del anillo durante sesión +
     ráfagas `LDM`), medida por el paso DIAG. El modelo de ciclos dice que a ~400 MHz
     **ningún kernel** llega a 15,36 MS/s con lectura por-muestra; por eso P1 es la
     correcta.
- ❌ **No procede prototipo que cierre la diferencia en esta sesión.** El cambio que la
  cierra (P1) es un **rediseño** (no cabe bajo un `#ifdef` pequeño), su viabilidad
  depende de ancho de banda USB que **solo se valida en gafas** (prohibido aquí), y P2/P3
  requieren RE de firmware stock y banco. Se entrega **análisis + plan**; no se fabrica
  un prototipo con afirmación de tiempo real sin medición. El hook N3 queda
  **byte-idéntico** (rama sin tocar código; `e0388fc9…` según `FM_S8_M7_RATE.md`).
- 🟡 **Qué medir en gafas para validar P1** (cuando se implemente): con
  `CMD_IQ_STREAM_RAW` antena única a 15,36 MS/s, `bytes_per_s` sostenido ≥ 30 MB/s sin
  `usb_drops`, `fields_per_s` ≈ 60 (NTSC)/50 (PAL) y color, demodulando en A53; comparar
  CPU del A53 contra el presupuesto de 60 campos/s.

## Commits

| Hash | Asunto |
|---|---|
| `4936b4a` | docs(sdr): abrir bitacora FMS1 productor RE |
| (este) | docs(sdr): FMS1 producer RE -- productor en firmware del modem, no M7; diferencia y plan |
