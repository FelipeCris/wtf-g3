# V2_DVR_ANALISIS — cómo graba el DVR del analógico del framework V2

> **Frente (2026-12-11).** Felipe grabó dos vídeos con el DVR del plugin analógico del
> framework de terceros V2 (`analog-video`) y pregunta: (1) por qué uno lleva el OSD y el
> otro no; (2) por qué el cambio de resolución que hizo en las gafas no se ve en la
> grabación; (3) cuál es el formato y cómo funciona el DVR.
>
> **Solo análisis local** (vídeos + volcado `captures/framework-V2/`). **No se tocó hardware.**
> Rigor: `✅` confirmado (con ruta) · `🟡` hipótesis · `❌` descartado.

## 0. Evidencia

- `✅` Copias de preservación (originales intactos en las subidas de Paseo) en
  `captures/v2-dvr-20261211/` (ignorada por git: `.gitignore:9 captures/`). Hashes y tamaños en
  [`v2-dvr.manifest.txt`](v2-dvr.manifest.txt). Las copias coinciden byte a byte con los originales.
- Herramientas: `ffprobe`/`ffmpeg` del PATH del PC; parsers propios (solo stdlib, `python -I`):
  [`scripts/analysis/mp4_atoms.py`](../../scripts/analysis/mp4_atoms.py) (árbol de átomos) y
  [`scripts/analysis/hevc_mp4_nals.py`](../../scripts/analysis/hevc_mp4_nals.py) (NAL/SEI por muestra).

## 1. Forense de contenedor y stream

Fuentes: `ffprobe -show_format -show_streams`, `scripts/analysis/mp4_atoms.py`,
`ffmpeg -bsf:v trace_headers` (salida local `captures/v2-dvr-20261211/trace_0001_head.txt`) y
`scripts/analysis/hevc_mp4_nals.py` (salida local `captures/v2-dvr-20261211/sei_*.txt`).

### 1.1 Contenedor `✅`

- `ftyp`: major `mp42`, minor 0, compatibles `mp42 isom iso6 hvc1`.
- **`moov` al principio** (offset `0x20`), seguido de un **`free` de ~1 MiB a ceros**
  (1 044 324 B en 0001; 1 043 656 B en 0002) y de un `free` de 8 B; el **`mdat` empieza siempre
  en el offset fijo `0x1002fa`**. Es decir: el muxer **reserva ~1 MiB al inicio** para escribir
  el `moov` definitivo al cerrar, sin reescribir el fichero. Ese hueco explica que el bitrate del
  fichero (4,53 / 4,45 Mb/s) supere al del stream (4,03 / 4,02 Mb/s).
- **Dentro del `mdat` exterior hay un MP4 fragmentado completo**: secuencia de pares
  `moof`(`mfhd`,`traf`:`tfhd` flags `0x020000` default-base-is-moof, `tfdt`, `trun` flags `0x000701`)
  + `mdat` interior, **un fragmento por GOP de 60 muestras**. El `moov` final (`stco`) apunta a los
  datos dentro de esos `mdat` interiores (primer chunk en `0x100632`, justo tras el `moof`+cabecera
  del primer fragmento en `0x100302`). Diseño típico de **grabación a prueba de cortes**: mientras
  graba escribe fragmentos (recuperables si se corta la energía) y al parar "envuelve" todo en un
  `mdat` y escribe un `moov` clásico no fragmentado en el hueco reservado.
  `🟡` "UNPROCESSED" podría aludir a esta fase (fichero ya cerrado pero sin post-proceso), ver §4.
- Sin `udta`, sin `meta`/`ilst`, sin etiqueta de encoder, sin `edts`, sin pista de audio.
  Una sola pista `vide`, `hdlr` name = **`G3 analogue`**.
- `creation_time` (mvhd/mdhd): 0001 = `2026-12-12T04:43:00Z`, 0002 = `2026-12-12T04:44:50Z`
  (hora local GMT-5: 23:43:00 y 23:44:50 del 11-dic). No hay serial ni identificador de la unidad
  en los metadatos.
- `tkhd`: 640×240 (sin matriz de rotación). `pasp` = **1:2** (SAR).
- `stts`: **una sola entrada**, duración 1001 a timescale 60000 → **CFR 59,94 fps**.
- `stss`: un keyframe cada **60 muestras** (1, 61, 121…) → GOP fijo ≈ 1 s. `stsc`: 60 muestras
  por chunk (= 1 fragmento).

### 1.2 Stream HEVC `✅`

- **H.265/HEVC Main, tier High, level_idc 150 (5.0)**, 4:2:0 8 bit, `yuv420p`, rango TV.
  VUI: BT.709 (primaries/transfer/matrix = 1), `video_format=5`, SAR explícito 1:2
  (`aspect_ratio_idc=255`), `field_seq_flag=0`, `frame_field_info_present_flag=0`,
  `general_progressive_source_flag=0` e `interlaced_source_flag=0` (no declara campos),
  `vui_time_scale=60`/`num_units_in_tick=1` (la VUI dice 60 fps exactos; el contenedor 59,94).
- **640×240 codificados**, sin ventana de recorte. DAR 4:3 con SAR 1:2.
- Solo **P** (sin B, `max_num_reorder_pics=0`, `max_dec_pic_buffering=2`, 1 referencia),
  IDR = `IDR_N_LP` (tipo 20), resto `TRAIL_R` (tipo 1). CTU 32, SAO on, AMP off,
  `cu_qp_delta` on, `cb/cr_qp_offset=-4`. Parámetros VPS/SPS/PPS **solo en `hvcC`** (no en banda).
  Perfil compatible con un **encoder hardware** (P-only, GOP fijo, level fijo alto, sin SEI de
  versión de x265). `🟡` cuál (MFC del Exynos vía `duss_hal_venc`/OMX): ver §3.
- **Cada muestra lleva un SEI `user_data_unregistered`** con UUID
  `a896e984-e1f1-d6e5-9b9c-78c1a76d69af` y 19 B ASCII, p. ej. `10n800001da00000001`:
  - car. 0 = `1` siempre (`🟡` versión);
  - car. 1 = `0`/`1` alternando (`🟡` **paridad de campo**: superior/inferior);
  - car. 2 = `n` siempre (`🟡` estándar **NTSC**);
  - car. 3–10 = contador hex de 32 bits con el bit alto puesto (`0x800001da`…), **+1 por muestra**
    (`✅`): es un **contador de campos** del decodificador, monótono entre grabaciones
    (0001: `0x800001da`→`0x800005d6`; 0002: `0x80001a4f`→`0x80001f78`);
  - car. 11–18 = `00000001` constante (`🟡` id de fuente/modo).
- **Salto de contador en 0002**: entre las muestras 1093 y 1094 el contador avanza **139**
  (faltan 138 campos ≈ 2,3 s). El contenedor sigue siendo CFR (`stts` de una entrada), así que
  **el hueco se colapsa** en la línea de tiempo. 0001 no tiene saltos. Ver §2 para la correlación.

### 1.3 Lectura: 640×240 @ 59,94 = un campo NTSC por muestra `🟡→✅ parcial`

`✅` 240 líneas × 59,94 Hz con SAR 1:2 es exactamente **un campo NTSC por muestra**; el SAR 1:2
pide al reproductor duplicar la altura para mostrar 4:3. `✅` Coincide con el RE previo:
`av_dvr_source_geometry(0xf0)` = 240 líneas y filas de 640 B (`RE_PLUGIN_ANALOG_VIDEO.md` §2.4).
`🟡` El DVR graba **los campos tal cual salen del decodificador** (sin entrelazar/combinar ni
desentrelazar), de ahí 59,94 muestras/s y no 29,97 cuadros/s.

## 2. Contenido visual y diferencias entre los dos vídeos

Fotogramas extraídos con `ffmpeg` (`select`, `tile`, `tmix`) a `captures/v2-dvr-20261211/frames/`
(ignorada) y revisados a ojo. Para detectar OSD fijo sobre ruido se promedió en el tiempo
(`tmix`) y se normalizó el contraste.

### 2.1 Qué se ve `✅`

- **Ambos vídeos son ruido de recepción** (sin transmisor; banda R canal 1 según el panel). No
  hay imagen de cámara, así que no se puede juzgar nitidez ni color de la señal.
- **Primera muestra de ambos**: barras verticales en la parte superior (0001: ~1/6 de la altura;
  0002: ~2/5) y ruido debajo. `🟡` Es el buffer de filas antes de que el decodificador haya
  escrito todas las líneas del primer campo (encaja con la copia de "filas sucias" de
  `handle_frame`, `RE_PLUGIN_ANALOG_VIDEO.md` §0).
- **VISR_0001: sin ningún OSD.** Ni panel, ni indicador REC, ni batería. El promedio de 1000
  muestras normalizado (`frames/0001_mean1000_norm.png`) es ruido uniforme: no hay ningún
  píxel fijo. `✅`
- **VISR_0002: OSD quemado en el vídeo** (`frames/0002_every30_5x8.png`, `0002_mean100_contrast.png`,
  `0002_n240_2x.png`). Línea de tiempo (muestra ≈ 1/59,94 s):
  - n≈30–90: barra superior de iconos con la etiqueta **"Grabar"** (la barra desde la que se
    pulsó grabar; UI de las gafas en español).
  - desde n≈120: **`● MM:SS`** arriba a la derecha (contador de grabación, rojo) y, abajo a la
    derecha, **`REC MM:SS R1 [icono gafas] 96%`** (estado: tiempo, banda/canal `R1`, batería de
    las gafas). Coincide con los formatos `REC %02u:%02u%s` / `REC %u:%02u:%02u%s` del binario (§3).
  - n≈390–1050: **panel inferior del analógico** (`Channel scanner | Band R | Channel 1 |
    Aspect 4:3 | DJI OSD: Next rec… | Screen size …`) y el **selector de "Screen size"** con
    `640x480 · 768x576 · 960x720 · 1280x960 · 1440x1080`. Se ve a Felipe recorrer
    1440x1080 → 1280x960 → 960x720 → 768x576 → 640x480 y volver a 1440x1080.
  - Al final, sin panel, solo los indicadores REC.
- **Geometría del OSD en la grabación** `✅`: el OSD está **dentro** del cuadro 640×240 (se ve
  achatado verticalmente en nativo y correcto al aplicar SAR 1:2 → 640×480). No hay
  letterbox ni bordes: el vídeo ocupa todo el cuadro en ambos ficheros. El panel y los
  indicadores **no cambian de tamaño ni de posición** al cambiar "Screen size".
- **Salto de 138 campos en 0002 (muestras 1093→1094)** (`frames/0002_gap_1090-1097.png`): justo
  ahí el panel desaparece y las muestras siguientes muestran bandas grises/estáticas en la mitad
  inferior durante unos campos. `🟡` Corresponde a un corte de la alimentación de campos
  (p. ej. al cerrar el panel o por un reinicio/hipo del decodificador); el DVR no rellena el
  hueco con duplicados y el MP4 CFR lo colapsa (el `● MM:SS` sigue contando en tiempo real).

### 2.2 Tabla comparativa

| Campo | VISR_0001_UNPROCESSED | VISR_0002_UNPROCESSED |
|---|---|---|
| Tamaño / SHA-256 | 9 635 786 B / `cb69c4cb…` | 10 987 146 B / `969e7284…` |
| creation_time (UTC) | 2026-12-12 04:43:00 | 2026-12-12 04:44:50 |
| Contenedor | MP4 `mp42`, moov al inicio + free ~1 MiB + mdat con fragmentos moof/mdat | idéntico |
| Pista | 1 vídeo, `hdlr` "G3 analogue", sin audio, sin udta | idéntico |
| Códec | HEVC Main, High tier, L5.0, P-only | idéntico (mismo `hvcC` byte a byte) |
| Resolución codificada | 640×240, SAR 1:2, DAR 4:3 | idéntico |
| Cadencia | CFR 59,94 (1001/60000), GOP 60 | idéntico |
| Muestras / duración | 1021 / 17,03 s | 1184 / 19,75 s |
| Bitrate stream / fichero | 4,03 / 4,53 Mb/s | 4,02 / 4,45 Mb/s |
| Keyframes | 18 | 20 |
| SEI por muestra (contador) | `0x800001da`→`0x800005d6`, sin saltos | `0x80001a4f`→`0x80001f78`, **1 salto de 139** |
| OSD quemado | **No** | **Sí** (barra "Grabar", REC, panel, selector) |
| Efecto de "Screen size" | n/a | **Ninguno** sobre el vídeo grabado |

## 3. Correlación con los binarios del framework V2

Binario: `captures/framework-V2/blackbox/system/the third-party framework/lib/plugins/analog-video/libanalog_video.so`
(SHA-256 `32784f0aa4603013…`, 3 145 768 B; idéntico al de `captures/v2-analog-live-20261211/the third-party framework/`
y a `the third-party framework-update/previous/3/`). El de V1 (`captures/full-dump-20261204-160932/…`, `dca05c5cd54e756f…`)
**no** contiene `VISR_`: el DVR operativo es novedad de V2 (en V1 `PL_ANALOG_RECORDING=0`,
`RE_PLUGIN_ANALOG_VIDEO.md` §2.6). Ninguna otra pieza del volcado V2 contiene `VISR_` ni
`UNPROCESSED` (`grep -rla` sobre `captures/framework-V2/`). Cadenas con
`strings -a -t x`; símbolos con `llvm-nm -n` (NDK r25c).

### 3.1 Cadenas y símbolos (offsets del fichero) `✅`

- **Nombre y destino**: `%s/VISR_%04u_UNPROCESSED.mp4` (`0xfed4`), `VISR_%u_UNPROCESSED.mp4`
  (`0xe1f9`), carpetas `%s/media/0/DCIM/ANALOG` (`0xe909`), `media/0/DCIM/ANALOG/` (`0xf440`),
  `%s/DCIM/ANALOG` (`0xc68b`), `DCIM/ANALOG/` (`0xef17`), `/DCIM/`. Nombre heredado
  `ANALOG_%u.MP4` (`0xc5ad`) y `.MP4`/`.mp4`. Índice SQLite (`AV_DVR_INDEX_DB`,
  `g3_dvr_index_record.sql`, `sqlite3_*`, `libsqlite3.so`). Errores de UI: `NO SD CARD`, `No SD`,
  `SD CARD FULL`, `Storage low`, `storage-low`, `NO VIDEO TO RECORD`, `RECORDER BUSY`,
  `RECORDING FAILED`, `Encoder error`, `no-encoder`, `no-storage`; umbrales `AV_DVR_START_FREE_MB`,
  `AV_DVR_STOP_FREE_MB`.
- **Encoder hardware DJI por proceso externo**: `/system/bin/e3t_venc_test` (`0xf6fa`, binario
  **stock** de prueba del VENC, presente en `captures/framework-V2/bin/e3t_venc_test`), sobrescribible
  con `AV_DVR_VENC_BIN`. Funciones `spawn_venc @0xb7c30`, `enc_start @0xa5d30`,
  `g3_enc_backend @0xb6ff0`, `g3_enc_confine_threads @0xb6dd0`, `enc_teardown`. Config JSON que
  escribe el plugin (`%s/venc.json`, `0xf9e4…`): `"venc": { "total_enc", "bitrate",
  "codec_type": "h265", "enc_mode": "storage", "config_num": 1, "fps_ctrl": 0 }`. Ficheros de
  trabajo en el directorio de ejecución (`AV_DVR_RUN_DIR`, `%s/local/tmp/dvr`, `%s/dvr-enc`):
  `seg.nv12` (entrada), `seg.h265`/`out.h265` (salida), `seg.json`, `seg.log`, `venc.log`,
  `dvr-diag.log`. Backend por segmentos: `seg_open/submit/poll/finish/close/encode_chunk`
  (`0xb7f60…0xb8260`, tabla `seg_ops`). Propiedad `dji.analog.dvr.encpin` + `enc_cpus`,
  `enc_resched` (fijar núcleos del encoder).
- **Muxer MP4 propio** (`g3_dvr_mp4.c`): `g3_dvr_mp4_open @0xa76b0`, `_set_sar @0xa77c0`,
  `_require_vui_aspect @0xa77d0`, `_write_au @0xa77f0`, `_flush @0xa8de0`, `_close @0xa9770`,
  `_get_stats`; `g3_dvr_sps_variants` (datos), cadena `hvc1`, `hdlr` `G3 analogue` (`0x2f000`).
  `av_dvr_au_sanitize @0x9d120` (limpia AU del encoder).
- **Marcas de campo (SEI)**: `g3_dvr_fieldmark_write.uuid` (`0x115e0`) y `.hex` (`0xe39c`),
  `av_dvr_field_boundary @0x9d380`, `g3_dvr_parity_row @0xa7060`, `g_parity`,
  `dji.analog.dvr.parity`. Explican el SEI de §1.2.
- **Toma de vídeo**: `av_dvr_tap_on`, `av_dvr_tap_slow @0x9c6e0`, `av_dvr_source_geometry @0x9c6c0`,
  `av_dvr_host_attach @0x9db90` (adjunta al `the third-party framework-analog-host`), `AV_DVR_COPY_FRAMES`,
  anillo `the third-party framework-dvr-ring` (`ring_cap=20480` en `run/analog-dvr.status`), hilos `the third-party framework-dvr`,
  `the third-party framework-dvr-io`, `the third-party framework-dvr-ctl`, `the third-party framework-dvr-osd`.
- **OSD de la grabación** (`g3_dvr_osd_src.c`): `av_osd_start @0xb8760`, `osd_main @0xb8ac0`,
  `av_osd_parse_plane @0xb8460`, `av_osd_stop`, `av_osd_current`, `av_osd_stats_get`; entradas
  `AV_OSD_PLANE_FILE`, `AV_OSD_MEM_FILE`, `AV_OSD_PERIOD_MS`, `/proc/display/plane`; propiedad
  `dji.analog.dvr.osd`; estado `osd`, `osd_armed`, `osd_source`, `osd_rows`, `osd_alpha`,
  `osd_updates`, `osd_frames`, `osd_us`.
- **Ajustes de UI** (JSON del panel): `{"id":"osd","label":"DJI OSD","type":"toggle",…}` con
  texto `,"text":"Next recording"` (`0xbba4`); `{"id":"size","label":"Screen size","type":"select",…}`;
  `{"id":"aspect","label":"Aspect",…}`. Estado persistente en
  `/blackbox/system/the third-party framework/var/state/analog-dvr.conf` (`AV_DVR_CONF`). Comandos/estado:
  `analog-dvr.cmd`, `analog-dvr.status`, `av_dvr_request_v1`, `av_dvr_ui_v1` (exports).
- **Integración con el botón REC nativo**: `the third-party framework_gui_record_button_v1`, `record_button_owned`,
  `av_native_record_notice`, `av_native_recording_seconds`, `av_dt_recording`,
  `the third-party framework_gui_toolbar_toggle_status_v1`, `the third-party framework_gui_native_osd_register_v1`; formatos
  `REC %02u:%02u%s` y `REC %u:%02u:%02u%s`.
- **Escala de pantalla**: esquema `scale_percent` 100–225 en pasos de 5 (`0xff98`),
  `THIRD-PARTY_ANALOG_INITIAL_SCALE`, `dji.analog.sharp.hscale`/`G3_SHARP_HSCALE`, `av_presenter_aspect`.
  `✅` Los cinco valores de "Screen size" son exactamente 640×480 × {1,00; 1,20; 1,50; 2,00; 2,25}.
- **Otras propiedades del DVR**: `dji.analog.dvr.real`, `.cont`, `.sched`, `.soften`.
- **Contador de estado** (`run/analog-dvr.status`, plantilla en `0xd640…`): `state`, `reason`,
  `frames`, `bytes`, `secs`, `height`, `fps`, `kbps`, `rows_dropped`, `frames_dropped`, `gaps`,
  `frames_dup`, `static_fields`, `partial_fields`, `real_fields`, `locked_fields`, `timeline_pauses`,
  `max_pts_gap_ms`, `backlog_cuts`, `osd*`, `index_rc`, `sd`, `path`. Copia en reposo:
  `captures/v2-analog-live-20261211/the third-party framework/run/analog-dvr.status` (`state=idle`, `sd=1`).
- **Cabecera pública** `include/pluginloader/native_osd.h`: perfil `PL_NATIVE_OSD_LOCAL_DVR=2`,
  "retains the source OSD while native menus are open and admits goggles-local recording
  presentation/control".

### 3.2 Decompilación Ghidra (1.ª pasada) `✅`

Ghidra 12.1.4 headless con `scripts/Invoke-GhidraHeadless.cmd` + `DecompileFunctions.java`
(proyecto y log en `REA-QWEN/work/ghidra-projects/v2-dvr/`, ignorado; `DECOMPILE_OK`).
Direcciones Ghidra = offset ELF + `0x100000`.

- **Comando del DVR** (`av_dvr_parse_cmd @0x19cac0`): el fichero `analog-dvr.cmd` admite
  `stop` o `start [<ruta absoluta> [<kbps> [full|half]]]`. **Bitrate por defecto 4000 kb/s**
  (rango 1000–12000) → encaja con los 4,02–4,03 Mb/s medidos. `full`/`half` ⇒ `g_cmd_div` 0/1
  (`🟡` todos los campos frente a la mitad).
- **Quién manda el comando** (`av_dvr_ui_v1 @0x19eb00`): lee `run/analog-dvr.status` (lo da por
  vivo si su `mtime` tiene < 4 s) y escribe `start\n`/`stop\n` de forma atómica en
  `/blackbox/system/the third-party framework/run/analog-dvr.cmd` (`AV_DVR_RUN_DIR` lo cambia). El motor del DVR vive
  en **otro proceso**: el `pid` del `analog-dvr.status` capturado (5532) es
  `the third-party framework-analog-host --reader --interface 7 --endpoint 0x88 …` (`captures/v2-analog-live-20261211/
  analog_proc_maps.txt`, `meta_ps.txt`), donde `av_dvr_host_attach @0x19db90` arranca el hilo
  `control_main`.
- **Interruptor "DJI OSD"** (`osd_set @0x1987b0`): guarda `"1"`/`"0"` en la propiedad del sistema
  **`dji.analog.dvr.osd`** y la relee para verificar. El panel muestra el texto
  **"Next recording"** junto al interruptor (`0xbba4`) ⇒ el valor se **aplica al iniciar la
  siguiente grabación**, no a la que está en curso (`🟡` el latch exacto está en `control_main`).
- **Geometría de la fuente** (`av_dvr_source_geometry @0x19c6c0`): solo admite **240** (`0xf0`,
  campo NTSC) o **288** (`0x120`, campo PAL); otro valor ⇒ 0. `av_dvr_field_boundary @0x19d380`
  reconoce 240/288/480/576 filas, monta el campo en un búfer **NV12** de stride 768 (`0x300`) y
  ancho útil 640 (`0x280`), inicializa luma a 16 y croma a 128 (negro), y **rellena las filas
  que faltan copiando la fila anterior** (ocultación de pérdidas). `av_dvr_set_aspect`: 3 valores
  (0–2) en `g_dvr_aspect`.
- **Encoder** (`enc_start @0x1a5d30`): backend **`fifo`** (`g3_enc_backend`: `replay`, `fifo`,
  `segment`). Ejecuta **`/system/bin/e3t_venc_test`** (o `AV_DVR_VENC_BIN`) con
  `LD_LIBRARY_PATH=/system/lib64`, stdout/stderr a `/dev/null`, `PR_SET_PDEATHSIG=SIGKILL`
  (`spawn_venc @0x1b7c30`: `vfork`+`execle(bin, bin, <json>)`). Parámetros de entrada: ancho 640,
  stride 768, alto = alto del campo. El JSON que genera (`seg_encode_chunk @0x1b8260`, backend
  `segment`) muestra el contrato: `input_pix_fmt "NV12"`, `frame_rate_num`, `idr_interval`,
  `bitrate` (kbps×1000), `codec_type "h265"`, `enc_mode "storage"`, `hw_core_num 2`,
  `fps_ctrl 0`, `in_file`/`out_file`. La salida Annex-B se trocea con `g3_annexb_create/feed`
  y cada AU va a `on_au` → muxer. Opcional: fijar los hilos del encoder a CPUs
  (`g3_enc_confine_threads`, `dji.analog.dvr.encpin`).
- **Muxer** (`g3_dvr_mp4_open @0x1a76b0`): `fopen(path,"wb")`, **reserva `0x100000` (1 MiB)**
  para la cabecera (= el `free` de §1.1), timescale = `num` (60000) y duración = `den` (1001) (si
  `den==1` multiplica ×1000). `g3_dvr_mp4_flush` = `commit_pending` + **`write_fragment`**;
  `g3_dvr_mp4_close` = último fragmento + **`finalize`** (escribe el `moov` construido por
  `build_moov` en el hueco reservado). `set_sar`/`require_vui_aspect` fijan el SAR (`pasp` y VUI).
- **Destino** (`g3_dvr_storage_find @0x19f290`): recorre `/proc/mounts` buscando puntos de montaje
  bajo **`/mnt/media_rw/`**, montados `rw`, con sistema `exfat`/`vfat`/`sdfat`/`texfat`, cuyo
  bloque tenga `/sys/block/<dev>/device/type` = **`SD`** y que **no** sea el disco de `/data`; elige el
  de más espacio libre (`statvfs`). Es decir, **la microSD de las gafas**, carpeta `DCIM/ANALOG/`.
- **OSD de la grabación** (`av_osd_start @0x1b8760`, `osd_main @0x1b8ac0`,
  `av_osd_parse_plane @0x1b8460`): hilo `the third-party framework-dvr-osd` que lee **`/proc/display/plane`**, busca en
  `VOP` el plano **`gfx0`** con `status … actually enabled`, `res: 1920x1080` y `argb8888`, toma su
  dirección física (`phy:`) y `frame cnt:`, y lo **mapea de solo lectura desde `/dev/mem`**
  (`AV_OSD_MEM_FILE`/`AV_OSD_PLANE_FILE` lo cambian). Copia solo las filas con contenido
  (±64 px alrededor de los tramos no transparentes), **reduce por promedio de cajas el plano
  completo 1920×1080 al tamaño del campo** (columnas `1920/ancho`, filas `1080·y/alto`),
  premultiplica alfa y convierte a YUV con coeficientes tipo BT.601 (`0x41bd`, `0x810f`, `0x1910`
  ≈ 0,257/0,504/0,098). Es decir: **graba la capa GUI de las gafas (OSD nativo DJI + interfaz
  del framework) y la mezcla sobre el campo analógico**, no la imagen compuesta de la pantalla.
  - Consecuencia medida `✅`: el plano GUI es 16:9 y se mete entero en un cuadro 4:3, así que el
    OSD grabado sale **~25 % más estrecho**: el icono circular de contraste de la barra "Grabar"
    mide ≈135×180 px tras corregir el SAR (ancho/alto ≈ 0,75;
    `frames/0002_toolbar_zoom_sar.png`).

### 3.3 Decompilación Ghidra (2.ª y 3.ª pasada) `✅`

Mismo proyecto, `-process libanalog_video.so -noanalysis` (logs `headless2.log`/`headless3.log`,
`DECOMPILE_OK`). Referencias cruzadas a cadenas con
[`scripts/analysis/a64_string_xrefs.py`](../../scripts/analysis/a64_string_xrefs.py) sobre
`llvm-objdump -d`.

- **Arranque de una grabación** (`control_main @0x19dcb0`, hilo `the third-party framework-dvr-ctl`): sondea
  `analog-dvr.cmd`; con `start` reserva **6 búferes de `0xa2000` B** (NV12 768×576×1,5, el máximo
  PAL), normaliza el bitrate (fuera de 1000–12000 ⇒ 4000), busca la SD
  (`g3_dvr_storage_find`), crea `<SD>/DCIM/ANALOG` (modo 0770) y verifica con `realpath`+`stat` que
  está en el mismo dispositivo; exige **≥ 64 MiB libres** (`AV_DVR_START_FREE_MB`, si no ⇒
  `storage-low`), crea el directorio de trabajo `run/dvr-enc` y comprueba que
  `/system/bin/e3t_venc_test` sea ejecutable (si no ⇒ `no-encoder`).
- **Ajustes que se congelan al empezar** (`worker_main @0x19f7f0`): lee **una sola vez por
  grabación** las propiedades `dji.analog.dvr.parity` (0–2), `.cont` (def. 1), `.real` (def. 1),
  `.encpin` (0–2), `.sched` (def. 2), `.soften` y **`.osd`**. Si `osd=1` reserva dos búferes de
  composición y pone la bandera que `out_open` usa para lanzar `av_osd_start`; si `osd=0` la
  grabación no lleva hilo de OSD. ⇒ **"DJI OSD" solo afecta a la grabación siguiente.**
- **El panel** (`av_toolbar_model_command @0x196a40`): el interruptor "DJI OSD" refleja
  `dji.analog.dvr.osd`; añade el texto **"Next recording"** cuando hay grabación en curso y
  goggles-ui exporta `the third-party framework_gui_toolbar_toggle_status_v1`. "Aspect" ofrece **`4:3`, `16:9`,
  `16:9 crop`** (0/1/2). "Screen size" se calcula como
  **`(640·scale/100)x(480·scale/100)`** a partir de `scale_percent`.
- **Apertura del fichero** (`out_open @0x1a2570`):
  - cadencia: fuente 288/576 líneas ⇒ **PAL 50/1** (×1000 ⇒ 50000/1000); si no, **NTSC
    60000/1001**; con `half` la base se divide por 2. GOP (`idr_interval`) = 60 (NTSC) o 50 (PAL)
    dividido por el dithe third-party framework ⇒ **GOP 60** observado.
  - **nombre**: recorre `DCIM/ANALOG/`, toma el mayor `N` de `VISR_%u_UNPROCESSED.mp4` o
    `ANALOG_%u.MP4` y usa **`N+1`** (máximo 9999) ⇒ `VISR_0001…`, `VISR_0002…`.
  - **SAR** según fuente y "Aspect": 240 líneas ⇒ **1:2** (4:3) o **2:3** (16:9); 288 líneas ⇒
    **3:5** (4:3) o **4:5** (16:9). `require_vui_aspect=1`. ⇒ el "Aspect" sí llega a la
    grabación, pero **solo como metadato SAR** (no reescala píxeles). `🟡` `16:9 crop` (=2) no
    tiene rama propia en `out_open` (cae en el SAR de 4:3).
  - arranca `writer_main`, `enc_start` y, si procede, `av_osd_start(640, alto_del_campo)`.
- **Origen de los píxeles** `✅`: `av_dvr_tap_slow @0x19c6e0` lo llaman `prepared @0x873a0` ←
  `g3_live_field_push @0x83d80` / `emit @0x848f0`, es decir, **las filas del decodificador por
  campo** (640 B de luma, o 1280 B con croma) entran en un anillo de **20 480 filas** (`0x5000`,
  = `ring_cap=20480` del estado). Nada de este camino toca `scale_percent` ni el plano de
  vídeo del display.
- **Índice de medios**: al cerrar, intenta registrar el fichero en
  **`<SD>/MISC/dji_finfo.db`** (`AV_DVR_INDEX_DB`; `dlopen` de `libsqlite.so`/`libsqlite3.so(.0)`),
  `🟡` para que aparezca en la galería nativa de las gafas.

## 4. Modelo del pipeline del DVR

```
 Sparrow2 (RF) ─USB─► the third-party framework-analog-host --reader  (proceso propio, pid del analog-dvr.status)
                         │ libanalog_video.so (rol core): demod/decod CVBS por campos
                         │ g3_live_field_push/emit → prepared
                         ├──────────────► presentación en pantalla (plano de vídeo, escala
                         │                 scale_percent 100–225 % = "Screen size")   ✗ no se graba
                         ▼
                 av_dvr_tap_slow → anillo de 20 480 filas (640 px) ─► av_dvr_field_boundary
                         (campo de 240 NTSC / 288 PAL; filas perdidas = copia de la anterior)
                         ▼
                 búfer NV12 640×240 (stride 768)   ◄── [si dji.analog.dvr.osd=1 al empezar]
                         │                              the third-party framework-dvr-osd: plano GUI gfx0 1920×1080
                         │                              ARGB leído de /dev/mem → reducido a
                         │                              640×240 → mezcla alfa (OSD DJI + panel)
                         ▼
                 FIFO NV12 → /system/bin/e3t_venc_test (VENC hardware DJI, H.265,
                         enc_mode "storage", 4000 kb/s por defecto, GOP 60, P-only)
                         ▼
                 Annex-B → on_au → SEI "fieldmark" (paridad + contador de campo)
                         ▼
                 g3_dvr_mp4 (muxer propio): reserva 1 MiB + fragmentos moof/mdat por GOP;
                         al parar: finalize → moov clásico en la reserva
                         ▼
     <microSD>/DCIM/ANALOG/VISR_%04u_UNPROCESSED.mp4   (+ registro en MISC/dji_finfo.db)
```

Control: botón REC nativo/barra "Grabar" o panel → `av_dvr_ui_v1` (en `dji_glasses`) →
`run/analog-dvr.cmd` (`start`/`stop`) → `control_main` (en `the third-party framework-analog-host --reader`) →
`run/analog-dvr.status` (estado, contadores, `path`) ← leído por la UI para `REC MM:SS`.

- `✅` Fuente: campos del decodificador propio, **antes** del escalado de pantalla.
- `✅` OSD: **opcional**, tomado de la capa GUI (no del vídeo compuesto en pantalla) y mezclado
  sobre el campo **antes** del encoder; se decide al **empezar** cada grabación.
- `✅` Encoder: VENC hardware vía el binario stock `e3t_venc_test`. Muxer: propio.
- `✅` Nombre/destino: `VISR_%04u_UNPROCESSED.mp4`, numeración correlativa, `DCIM/ANALOG/` de la SD.

## 5. Respuestas a las tres observaciones de Felipe

1. **"Uno lleva OSD y el otro no"** — `✅` **Confirmado.** VISR_0001 no tiene ningún píxel de OSD;
   VISR_0002 lleva quemados la barra "Grabar", los indicadores `● MM:SS` y
   `REC MM:SS R1 96%`, el panel inferior y el selector "Screen size". Mecanismo `✅`: el interruptor
   "DJI OSD" del panel escribe `dji.analog.dvr.osd`; el DVR lo lee **una vez al iniciar cada
   grabación** y solo entonces lanza el hilo que copia la capa GUI (1920×1080) sobre el vídeo.
   Por eso el panel avisa "Next recording": cambiarlo durante una grabación afecta a la
   siguiente. `🟡` Orden más probable: 0001 se grabó con el OSD apagado, se activó (quizá
   durante 0001 o justo después) y 0002 ya salió con OSD. Detalles: "DJI OSD" no graba solo el
   OSD de DJI, sino **toda la capa GUI**, incluido el panel del framework y sus menús; y el OSD
   sale **~25 % más estrecho** porque el plano 16:9 se mete entero en el cuadro 4:3.
2. **"El cambio de resolución se ve en pantalla pero no en el vídeo"** — `✅` **Confirmado y
   explicado.** "Screen size" (640×480 … 1440×1080) es `scale_percent` 100/120/150/200/225 %
   del **presentador en pantalla**. El DVR toma los campos **directamente del decodificador**
   (640 px de ancho, 240 líneas NTSC), antes de ese escalado, y su geometría depende solo del
   estándar (240/288 líneas) y de "Aspect" (SAR). En 0002 se ve a Felipe recorrer todos los
   tamaños y el vídeo grabado no cambia ni de tamaño ni de encuadre (y el OSD tampoco se mueve,
   porque procede de la capa GUI, independiente de la escala del vídeo). No hay pérdida: el
   escalado en pantalla no añade información, así que grabar a resolución de origen es lo correcto.
3. **"Formato y funcionamiento"** — `✅` MP4 (`mp42`), una pista HEVC/H.265 Main 640×240, SAR 1:2
   (se ve 4:3 a 640×480), **un campo NTSC por muestra a 59,94**, ~4 Mb/s (ajuste por defecto),
   GOP 60, solo P, sin audio, cada muestra con un SEI de marca de campo (paridad + contador),
   `moov` al principio con hueco de 1 MiB y fragmentos internos (a prueba de cortes de energía).
   Ver §1 y §4.
   - `🟡` **Por qué "UNPROCESSED"**: no hay en el volcado V2 ningún consumidor ni productor de
     un fichero "PROCESSED" (`grep -rla` sin resultados fuera de `libanalog_video.so`). El
     fichero guarda **campos sueltos** con su paridad y contador en un SEI propio: es la materia
     prima para un post-proceso que **entrelace o desentrelace** los campos en cuadros de 480
     líneas a 29,97/59,94 y que restaure los huecos de tiempo (p. ej. los 138 campos perdidos en
     0002). Lo más probable es que ese post-proceso viva **fuera de las gafas** (herramienta de
     PC o app del framework) o que esté previsto y no publicado. Sin evidencia directa.
   - Reproducción práctica: cualquier reproductor que respete el SAR lo muestra 4:3 a 59,94 Hz
     (campos alternos, con "bob" vertical). Para obtener un vídeo de 480 líneas basta con
     agrupar campos: `ffmpeg -i VISR_….mp4 -vf "weave=first_field=top,setsar=1" …` produce
     640×480 a 29,97 fps (`✅` probado sobre 3 s de 0002: 90 cuadros, salida local
     `captures/v2-dvr-20261211/woven_0002_test.mp4`). `🟡` Qué campo va primero (la paridad del SEI)
     y la calidad del resultado solo se pueden validar con imagen real (P5).

## 6. Preguntas abiertas y pruebas en hardware propuestas

| # | Pregunta | Prueba en gafas (sin riesgo; solo grabar y copiar la SD) |
|---|---|---|
| P1 | ¿Confirmar que "DJI OSD" se congela al empezar? | Grabar A con OSD off; durante A activar OSD; parar; grabar B. Esperado: A sin OSD, B con OSD. Repetir al revés (B sin OSD). |
| P2 | ¿"Aspect" cambia solo el SAR? ¿Qué hace `16:9 crop`? | Grabar 3 clips cortos con Aspect 4:3, 16:9 y 16:9 crop; `ffprobe` (`pasp`/VUI). Esperado: 1:2, 2:3 y `🟡`1:2. |
| P3 | ¿Grabación PAL? | Con un transmisor PAL, grabar: esperado 640×288, SAR 3:5, 50 fps (50000/1000), GOP 50. |
| P4 | ¿Qué ocurre en los huecos (como el de 138 campos)? | Grabar mientras se apaga y enciende el transmisor o se abre/cierra el panel; copiar a la vez `/blackbox/system/the third-party framework/run/analog-dvr.status` (`gaps`, `timeline_pauses`, `max_pts_gap_ms`, `frames_dup`, `aus_lost`). |
| P5 | ¿La imagen real tiene el aspecto y el entrelazado esperados? | Grabar con cámara analógica real (carta de ajuste o tablero) y extraer pares de campos; comprobar que paridad 0/1 alterna líneas pares/impares. |
| P6 | ¿Dónde está la SD y el índice? | Tras grabar: listar `DCIM/ANALOG/` y `MISC/dji_finfo.db` de la microSD (en el PC). ¿Aparecen los VISR en la galería de las gafas? |
| P7 | ¿Se pueden cambiar bitrate y `full/half` desde la UI? | Inspeccionar `run/analog-dvr.cmd` en el momento de pulsar REC (solo lectura por ADB, cuando ADB responda) y `getprop | grep dji.analog.dvr`. |
| P8 | ¿Existe un "PROCESSED"? | Revisar si la app/herramienta de PC del framework (si existe) importa los `VISR_*_UNPROCESSED.mp4`; buscar en la SD ficheros con otro sufijo tras conectar al PC. |

## 7. Estado

- `✅` Hecho: preservación + manifiesto, forense de contenedor/stream, comparación visual,
  correlación estática con `libanalog_video.so` V2 (cadenas, símbolos y decompilación de
  control, encoder, muxer, destino, OSD y ajustes).
- Pendiente: pruebas P1–P8 en hardware; RE de `on_au`/`emit_slot`/`handle_frame` para
  documentar exactamente el formato de la marca de campo y la política de duplicados/huecos;
  `build_moov`/`write_fragment` byte a byte (no necesario para responder a Felipe).

## Commits

| Hash | Asunto |
|---|---|
| `69b1651` | docs(v2-dvr): manifiesto de evidencia y forense de contenedor/stream del DVR V2 |
| `9b9a505` | docs(v2-dvr): comparativa visual de los dos videos y cadenas DVR del plugin V2 |
| `d65aaaf` | docs(v2-dvr): decompilacion del DVR V2 (comando, encoder, muxer, destino, OSD) |
| `26f2d77` | docs(v2-dvr): modelo del pipeline DVR, respuestas a Felipe y pruebas HW propuestas |
| (este commit) | docs(v2-dvr): seccion Commits de la bitacora |
