# V2 — Frente `v2-analog-dsp` (Fase 1, análisis estático)

> Bitácora del frente **v2-analog-dsp** del plan [`V2_ANALISIS_PLAN.md`](V2_ANALISIS_PLAN.md).
> Unidad: DJI Goggles 3 `e3t_zv902`, build `38460`. Análisis **estático**: sin hardware ni ADB.
> Premisa (§0 del plan): v2 se caracteriza en sus propios términos; v1 solo como **contraste**.
> Certeza: ✅ Confirmado (ruta+offset) · 🟡 Hipótesis/Parcial · ❌ Descartado.
> Imágenes de firmware y blobs: solo en `captures/` (ignorado). A git: hashes, offsets y manifiestos.

## Fuentes
- **Fuente de verdad (desde 2026-12-12):** volcado limpio de nuestra unidad con nuestra v2,
  `captures/clean-v2-20261212/` (abreviado `CV/`). `CV/tree/` = `/blackbox/system/the third-party framework`;
  `CV/cv2/run/` = instantánea de `run/`; `CV/cv2/proc/{978,2097,3037}.{cmdline,maps}`;
  `CV/cv2/meta/ps.txt`. Manifiesto: [`clean-v2-20261212.manifest.txt`](clean-v2-20261212.manifest.txt).
  El analógico estaba funcionando durante el volcado.
- Contraste (instalador oficial, unidad de terceros): `captures/framework-V2/blackbox/system/the third-party framework/`
  (`V2/`). 374/386 archivos idénticos bit a bit a `CV/tree/` (plan §3b).
- Captura viva previa con cmdlines completas de todos los procesos del host:
  `captures/v2-analog-live-20261211/analog_proc_maps.txt` (`VL/`).
- v1 (contraste): `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/` (`V1/`).
- Análisis ya hecho y reutilizado (no se repite): DVR v2 en [`V2_DVR_ANALISIS.md`](V2_DVR_ANALISIS.md);
  objeto sellado (v1) en `SEALED_OBJECT_RE.md`.

## Hallazgos

### H1 — Árbol de procesos del analógico en v2 ✅
Evidencia: `CV/cv2/meta/ps.txt`, `CV/cv2/proc/*.cmdline`, `VL/analog_proc_maps.txt`.

```
dji_glasses (978)  ── precarga libanalog_video.so (run/preload/dji-glasses.list)
 └─ the third-party framework-analog-host --serve (3037)            ← ÚNICO que mapea libanalog_loader.so
     ├─ --controller /tmp/g3-analog-the third-party framework/session <pid> <n> memfd:<fd>  (3212)
     │   └─ the third-party framework-analog-host /tmp/g3-analog-the third-party framework/session stdin        (3213)
     ├─ --reader --interface 7 --endpoint 0x88 … --fm-monitor          (3214 = pid del DVR)
     ├─ --guard /tmp/g3-analog-the third-party framework/session                            (3216)
     └─ --scanout-guardian                                              (3226)
         └─ --scanout-guardian                                          (3227)
```
- ✅ `the third-party framework-analog-host --serve` es **hijo de `dji_glasses`** (PPID 978): lo lanza el plugin
  precargado en el proceso de UI, no `pluginloaderd` ni init. `pluginloaderd` (2097) no mapea
  ningún `.so` de the third-party framework.
- ✅ El árbol del volcado limpio (3037→3212/3213, 3214, 3216, 3226/3227) es **isomorfo** al de
  `VL/` (5396→5530/5531, 5532, 5534, 5543/5544). Los roles se toman de las cmdlines de `VL/`
  (el `ps.txt` limpio no trae argumentos) — 🟡 la correspondencia 1:1 de PIDs en `CV/` se infiere
  por la forma del árbol y porque `run/analog-dvr.status` da `pid=3214` (el `--reader` en `VL/`
  también era el pid del DVR, `V2_DVR_ANALISIS.md` §3.2).
- ✅ Solo `--serve` mapea `libanalog_loader.so` (8 mapeos); los hijos `--controller/--reader/--guard`
  mapean `libpluginloader.so` + `libanalog_video.so`; `--scanout-guardian` solo el ejecutable.
  ⇒ la carga del módem (loader + blob sellado) vive en `--serve`; demod/decod y DVR en el `--reader`.
- ✅ Sesión: directorio `/tmp/g3-analog-the third-party framework/session`; el `--controller` recibe un **memfd** por fd.

### H2 — Mapeos de memoria compartida del analógico ✅
Evidencia: `CV/cv2/proc/3037.maps`, `CV/cv2/proc/978.maps`.
- `--serve` (3037): `memfd:g3-analog-rows` **0x291000 B** (rw-s), `memfd:the third-party framework-session-control`
  ×2 (**0x79000** y **0x1000** B, rw-s), un `dmabuf` de **0x32a000 B** y el **BSS de
  `libanalog_video.so` = 0x1ae2000 B (~27 MiB)** (coincide con `MemSiz 0x1ae21c1` del PT_LOAD RW).
- `dji_glasses` (978) **no mapea ningún memfd**: los `g3-analog-rows`/`session-control` se reparten
  entre `--serve` y sus hijos (🟡 no tenemos maps de los hijos en `CV/`). 978 sí mapea
  `/dev/mem` (2×1 MiB en físicas `0x39c01000`, `0x39d5d000`; 2 páginas en `0xf8041000`,
  `0xfffef000`) y varios `dmabuf` (3×0x384000, 2×0x7e9000, 0x300000, 0x200000). 🟡 Atribución
  (stock DJI vs plugin) pendiente: no hay maps de un `dji_glasses` stock para contrastar.

### H3 — Estado del DVR y decodificador en el instante del volcado ✅
Evidencia: `CV/cv2/run/analog-dvr.status`, `analog-decoder.status`, `dvr-enc/venc.json`.
- DVR `state=idle reason=ok` tras una grabación de **1184 campos / 19 s**, `height=240 fps=60
  kbps=4000`, `rate=60000/1001`, `sd=1`, `path=…/DCIM/ANALOG/VISR_0002_UNPROCESSED.mp4`,
  `rx_lost=20`, `ring_peak=192/20480`, `osd=1`. Coincide con el modelo de `V2_DVR_ANALISIS.md` §4.
- `venc.json`: 640×240, stride 768, NV12, 60/1, IDR 60, 4 Mb/s, h265, `enc_mode storage`,
  `hw_core_num 2`, `in_file/out_file` en `run/dvr-enc/` (backend `segment`/`fifo`).
- `analog-decoder.status`: `standard=undecided`, `lines=0` y DVR `feed_absent_ms=2469` ⇒ en el
  instante exacto del volcado **no entraba señal** (sesión viva, receptor sin campos).

### H4 — El loader verifica el stock Y reconstruye las imágenes del módem (allowlist de 13 hashes) ✅
Evidencia: `libanalog_loader.so` (`CV/…/libanalog_loader.so`, sha256 `6529dff2…`; idéntico bit a bit
al de `V2/` y al del tercero), hashes extraídos en `captures/v2-analog-dsp/work/v2_loader_hashes.txt`,
cruce contra `captures/v2-analog-dsp/work/vendorscan.sha256` y
`captures/thirdparty-modem-imgs-20241211/SHA256SUMS`.
- ✅ El loader incrusta **13 hashes SHA-256** en ASCII (rodata, offsets `0x950b`–`0xbd6b`, uno cada
  uno). La lista es **idéntica en v1 y v2** (`diff` de los `[0-9a-f]{64}` de ambos `.so` = vacío) ⇒
  **no es divergencia v1→v2**. Clasificación por cruce de hashes (identidad verificada, no inferida):
  - **4 = imágenes stock** `/vendor/modem_firmware/sparrow2/za530_pro/{ap,cp,dsp,l1c}.img`
    (`58b074…`=ap, `2b223d…`=cp, `aa2d37…`=dsp, `05563b…`=l1c; iguales a `baseline_vendor2` y al
    `/vendor` de `full-dump-20261204`).
  - **4 = conjunto del tercero** `captures/thirdparty-modem-imgs-20241211/{ap,cp,dsp,l1c}.img`
    (`6fa654…`=ap, `3b3820…`=cp, `1e985c…`=dsp, `075c89…`=l1c).
  - **5 sin identificar** (`726981e0…`, `7d5a9f27…`, `697d44…`, `5d305d…`, `1d69f11f…`): no aparecen
    en ningún manifiesto de `captures/`. 🟡 Hipótesis: hashes de los otros artefactos que el loader
    nombra (`scp.img`, `pwr.bin`, `ipc.bin`, `amt.bin`, `bootarea.img`, `cp_nvram.bin`,
    `rf_nvram.bin`) reconstruidos; sin descifrar el blob no se confirma.
- ✅ Las etiquetas de rodata contiguas a la tabla describen la máquina de estados del loader
  (no hace falta descifrar): `missing verified stock runtime`, `native stock boot did not reach
  verified runtime`, `verify-stock`, `prepare-stock-boot`, `native image reconstruction`,
  `private reconstructed image hash`, `sealed patch authentication/hash`, `protected controller
  authentication/hash`, `vendor modem image unavailable`, `missing pre-recovery bringup witness`,
  `private RAM workspace unavailable`, `modem-sparrow-{ap,cp,dsp,l1c,scp,pwr,ipc,amt,info,cpnvram,
  rfnvram}`. ⇒ el loader (a) **verifica el runtime stock** contra los 4 hashes `za530_pro` y
  (b) **reconstruye** un conjunto de imágenes del módem (`native image reconstruction`) y las
  **verifica** contra hashes propios (`private reconstructed image hash`).
- ✅ **Correlación de tamaños:** las 4 imágenes del tercero suman **1 753 536 B**
  (ap 326 048 + cp 440 960 + dsp 368 064 + l1c 618 464) ≈ **blob sellado 1 767 992 B** (§H5). ⇒ lo
  que el blob reconstruye es **esencialmente el conjunto ap/cp/dsp/l1c completo**, no solo el DSP ni
  un firmware nuevo y enorme. Esto encaja y precisa la pregunta abierta de
  `SEALED_OBJECT_RE.md` (parche-vs-nuevo).
- 🟡 **Tensión a reconciliar por el frente del objeto sellado (no resuelta aquí):** las 4 imágenes
  del tercero **difieren** de las stock `za530_pro` del `/vendor` también en ap/cp/l1c, no solo en
  dsp (los 8 hashes son distintos entre sí). Posible explicación: las `thirdparty-modem-imgs` se
  volcaron del estado **reconstruido en RAM** (framing distinto al flasheado) y/o el `/vendor` de
  nuestro volcado es otra versión que la base `2024-12-11`. No lo decido: toca al área sellada/DSP
  (trabajo previo pesado, regla "no RE de la ISA del DSP"). [[tercero-analogico-dsp-propio]]
  [[tbie-otp-callejon-y-brick]]

### H5 — Estructura del objeto sellado en el loader v2 (ChaCha20, cabecera `RGT1`) ✅
Evidencia: dump de `libanalog_loader.so` (v1 vs v2) con `python`/`capstone`.
- ✅ **Región sellada v2:** primer byte que difiere de v1 en `0xc328`; bloque de alta entropía
  (ventanas de 4 KiB todas > 7.9) **`0xd000`–`0x1bb000`**, última no-cero en `0x1bbe2f`. Tomando el
  mismo marco que v1 (`SEALED_OBJECT_RE.md`: `0xc400`–`0x1bbe38`), el bloque mide **1 767 992 B
  (1,69 MiB)**, **mismo offset/tamaño que v1** pero **contenido totalmente distinto** (solo ~6 990 de
  1 767 992 bytes coinciden con v1 ≈ azar 1/256). El header `0..0xc000` y el código coinciden en gran
  parte con v1; lo que cambia es el blob y su cabecera.
- ✅ **Cifrado ChaCha20 confirmado por constante:** la sigma `expand 32-byte k` está incrustada en
  `0xc150` (offset 49488), justo **antes** del inicio del blob; dos magics **`RGT1`** en `0xc070` y
  `0xc0f0` (cabeceras de registro/descriptor del contenedor sellado). Coherente con "blob sellado
  ChaCha20" de `SEALED_OBJECT_RE.md` y con que la clave (TBIE/OTP) no es recuperable
  [[tbie-otp-callejon-y-brick]] — **no se intenta descifrar**.

### H6 — Secuencia real de carga del módem (receiver transaction → run-video) ✅
Evidencia: `CV/tree/var/log/analog-session.log` (boot `a7ef6e29…`, nuestra v2 limpia, en vivo).
- ✅ Secuencia completa y con tiempos (mono_ms), toda `code=0`:
  `source start-request` (*"explicit receiver selection"*, 46963) → `host session-start`
  (**"Core receiver transaction accepted"**, errno=11, 47022) → `loader preflight` begin/complete
  (47182/47827) → `stop-agent` (47828/47993) → `quiet-preflight` (47995/**52047**, ~4 s) →
  `load-candidate` (52048/**56746**, ~4,7 s) → `check-candidate` (56747/**62201**, ~5,5 s) →
  `start-video` (62202/63076) → `run-video begin` (63078). ⇒ **nuestra v2 limpia llega a
  `run-video`** por sí sola (no solo la del tercero).
- ✅ Confirma el modelo [[analog-gate-receiver-transaction]]: el pipeline del loader
  (preflight→load/check-candidate→start/run-video) **solo arranca después** de que Core acepta la
  *receiver transaction* (fuente seleccionada). Las etapas pesadas (quiet-preflight, load-candidate,
  check-candidate) son la **reconstrucción + verificación de imágenes** de H4 (4–5,5 s cada una).
- ✅ Gate S2 satisfecho en limpio: `etc/plugins/analog-video.s2.lock` presente (size 0),
  `analog-video.state` 8192 B (AVSTATE1, slot activo v3 con boot_id del arranque
  `a7ef6e29…`), coherente con [[analog-video-gate-s2-loader]]. El `.s2.lock` sale 0644 en el pull
  (pérdida de modos); en vivo el gate exige 0600 (ya documentado).

### H7 — Un solo `libanalog_video.so` en dos roles; ruta de datos USB; deltas de motor v2 ✅
Evidencia: `CV/cv2/proc/{978,3037}.maps`, `VL/analog_proc_maps.txt`, strings v1 vs v2 en
`captures/v2-analog-dsp/work/*.str`.
- ✅ **Mismo `.so`, dos roles** (seleccionados por `av_runtime_role_v1`, símbolo presente en v1 y v2):
  - en **`dji_glasses` (978)** = **presentador/UI**: produce las capas para goggles-ui y aloja el
    desvío del REC nativo (ver cruce de v2-ui-panel §4.1). Su BSS de `libanalog_video` es pequeño.
  - en **`the third-party framework-analog-host --reader` (3214)** = **decodificador/core**: BSS de `libanalog_video`
    **~27 MiB** (anillos del `g3_live_decoder` + pipeline `parallel::`), es quien demodula/decodifica
    por campos. `libanalog_loader.so` solo lo mapea **`--serve` (3037)** ⇒ la carga del módem está
    aislada del decodificador.
- ✅ **Ruta de datos USB del módem** (cmdline del `--reader` en `VL/`): `--interface 7
  --endpoint 0x88` (bulk IN), `--read-bytes 65536 --async-urbs 32 --fifo 10 --cpu 2 --fm-monitor
  --no-transfer-timestamps --output /dev/null`. Es el stream RF del Sparrow2 **ya traído** por el
  loader; relevante para el diseño de la captura de Fase 2 (no reventar el `--serve`).
- ✅ **Deltas de motor v2 vs v1** (cadenas nuevas en `libanalog_video`, aparte de todo el DVR ya
  cubierto en `V2_DVR_ANALISIS.md`): **desentrelazado** (`dji.analog.deint[.t]`,
  `deint_apply/read/row`), **política de huecos** (`g3_gap_policy`, `dji.analog.gapkeep`,
  `max_pts_gap_ms`), **re-adquisición/estándar** (`g3_reacquire`, `g3_sync_policy`, `restandardise`,
  `standard_changes`, `comb_miss`), **watchdog nativo** (`av_native_watchdog`, `wd_mode/resets/
  escalations`), **quiesce de cámara/PiP** (`dji.analog.quiesce.camera`, `cam-quiesce`,
  `goggles-ui.pip.camera.*`). El `--scanout-guardian` **ya existía en v1** (no es nuevo).
- 🟡 **Fingerprint de build** (en el propio binario): v2 = tag `simfix-20261208`, v1 =
  `analog83-fixed35-20261202` (ambos `…/analog-video/src/engine/g3_live_decoder.cpp`). ⇒ v2 es una
  recompilación **posterior** del mismo árbol de fuentes, no un rediseño. (Son rutas del framework de
  terceros, se cita solo el tag.)

## Bitácora
- 2026-12-11 — Apertura del frente. Lecturas previas: plan, HANDOFF, INDEX, sesión v2 §6–§14,
  `SEALED_OBJECT_RE.md`, `LK_VERIFY_BYPASS.md`, `FMS1_PRODUCER_RE.md`.
- 2026-12-12 — Fuente cambiada al volcado limpio `clean-v2-20261212`. H1 (árbol de procesos),
  H2 (memfd/dmabuf) y H3 (estado DVR/decoder) a partir de `cv2/`.
- 2026-12-12 — H4 (allowlist de 13 hashes: 4 stock + 4 tercero + 5 sin id; verify-stock +
  reconstrucción), H5 (blob ChaCha20/`RGT1`, mismo offset que v1, contenido distinto), H6 (secuencia
  receiver-transaction → run-video con tiempos, nuestra v2 limpia llega a run-video). Reusado trabajo
  previo del frente en `captures/v2-analog-dsp/work/` (hashes, vendorscan). Descartado por decisión de
  Felipe: `bulk.token`/canal USB bulk/`log-tcp` no se usan (instalación por script propio).
- 2026-12-12 — H7 (roles de libanalog_video, ruta USB `--reader` iface7/ep0x88, deltas de motor v2:
  deinterlace/gap/reacquire/watchdog/quiesce; fingerprint de build v2=simfix-20261208).

## Commits
| Hash | Asunto |
|---|---|
