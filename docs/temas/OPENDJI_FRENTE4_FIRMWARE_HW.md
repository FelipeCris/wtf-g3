# OpenDJI Frente 4 — RE estático del firmware stock G3 (`e3t_zv902`): VENC, USB, telemetría, HW exclusivo

## Objetivo

Documentar para OpenDJI (MIT, clean-room) a partir **solo** de firmware stock DJI:

- (a) HAL del codificador de vídeo por hardware `duss_hal_venc_*` (DVR H.264/H.265);
- (b) composiciones USB gadget (`rndis+adb`, `uvc`, …) y cómo se conmutan;
- (c) fuentes reales de telemetría (batería, temperatura, estado `armed`) legibles por un mod/daemon;
- (d) hardware exclusivo G3: táctil `event1` + botón 5D, `dcam` passthrough, Iris6.

Entregable: rama `contrib/g3-firmware-venc-usb-telemetry` en
`REA-QWEN/work/opendji-wt-firmware-hw` (desde `upstream/main` de LAP87/OpenDJI) + borrador de PR en
`REA-QWEN/work/opendji-wt-firmware-hw.PR.md`. Sin push ni PR (lo hace el coordinador).

Reglas: clean-room (nada de the third-party framework: se ignoran `/blackbox/system/the third-party framework`, `/vendor/lib64/the third-party framework-*`
y cualquier archivo no stock del dump), sin hardware, sin secretos.

## Fuentes (SHA-256 corto = primeros 16 hex)

| Archivo | Build | Tamaño | SHA-256 corto |
|---|---|---:|---|
| `captures/full-dump-20261204-160932/system/lib64/libduml_vcodec.so` | G3 `1600` (build `38460`) | 332784 | `43e3a531a9eaf8b2` |
| `.../system/lib64/libduml_frwk.so` | `1600` | 2512592 | `917f9fbfdaf977d7` |
| `.../system/lib64/libOmxVC8000Enc.so` | `1600` | 68528 | `e2ba2ad3d47a6ef9` |
| `.../system/lib64/libwl_codec.so` | `1600` | 265664 | `d0b6a3a9afa63ba8` |
| `.../system/lib64/camera/plugins/venc/libdcam_venc_h26x.so` | `1600` | 463296 | `85a873f4f7f769bc` |
| `.../system/bin/e3t_venc_test` | `1600` | 135672 | `92de93379473ed45` |
| `.../system/lib64/libduml_hal.so` | `1600` | — | `a0eae435c39b1740` |

(Se completa a medida que avanza.)

## Bitácora

### 2026-12-07 — arranque

- Leídas reglas `CONTRIBUTING.md` (worktree dev-rules), `SECURITY.md`, `AGENTS.md`.
- Revisado lo que ya documenta OpenDJI upstream (`g3-root-and-comparison.md`,
  `display-compositor-and-ui.md`, `duml-and-duss.md`): ya cubre composición `acm,adb` tras ADB,
  `setup_usb.sh` (rama por `mp_state`/`/data/wifi_factory`), PID `2ca3:0020` con RNDIS+MSC+bulk
  DUML, Iris6 (`irisdbgd`, `i2c @0x26`, modos `1|2|4|6`), CPLD, `plugins.conf` (`dcam`), mapeo
  `gui_input.json` (`158/28/108/103/106/105`). **No** cubre nada de VENC ni telemetría.
- Inventario VENC (1600): `duss_hal_venc_*` y `duss_hal_attach/detach_dji_venc` están **definidos en
  `libduml_vcodec.so`** (no en `libduml_hal.so`). Consumidores: `libOmxVC8000Enc.so`,
  `libwl_codec.so`, `libdcam_venc_h26x.so`, `libduml_frwk.so` (vía `wl_codec_venc_*_api`),
  `e3t_venc_test` (binario de prueba stock que usa la API completa).

### 2026-12-07 — (a) VENC: método y fallos

- Ghidra 12 headless (`scripts/Invoke-GhidraHeadless.cmd` + `DecompileFunctions.java`), proyecto
  propio en `REA-QWEN/work/opendji-wt-firmware-hw/_scratch/gh` (ignorado). **No** se reutilizó
  `VENC_HAL.gpr` de Gemini (no confiable); se reimportó desde el dump.
- ❌ (herramienta, 2026-12-07) `cmd.exe /c gh.cmd …` con ruta relativa desde Git Bash → "no se
  reconoce como comando"; solución: ruta absoluta Windows del `.cmd`.
- `libduml_vcodec.so` no tiene `.symtab`, pero sí `.gnu_debugdata` (minidebuginfo): Ghidra nombra las
  funciones internas (`hal_venc_open`, `priv_check_venc_start_config`, …).

### Hallazgos (a) VENC — G3 `1600` (paridad `1400` indicada)

- ✅ (estático, alta confianza) **Capas**: OMX `OMX.dji.video_encoder.{avc,hevc}.vc8000e`
  (`libOmxVC8000Enc.so`) → HAL DUSS `duss_hal_venc_*` (`libduml_vcodec.so`, fuente interna
  `hardware/dji/common/codec/hal/venc/e3t/e3_venc.c`) → `J1_drv_*` (`lib264_drv.so`, H.264) /
  `hevc_enc_*` (`libhevc_enc.so`, H.265) → nodos kernel `/dev/codec-h264e`, `/dev/codec-h265e`,
  `/dev/codec-cdma`, `/dev/codec-r2t` (+ `/dev/mem`). El nombre "VC8000E" del componente OMX es
  histórico: el backend es el HAL DJI, no `lib_vc_encoder.so` (`/dev/hx280`, Verisilicon, usado para JPEG).
- ✅ `/dev/venc0..3` **no son nodos de kernel**: son nombres del registro de objetos HAL en proceso.
  Tabla `{name, attach, detach, priv}` de 32 B en `libduml_vcodec.so` `.data` `0x60248` (4 entradas,
  terminada en NULL) y lista de nombres en `0x602e8`; `e3_venc_create_handle@0x363f4` llama
  `duss_hal_initialize(tabla)` y prueba `duss_hal_device_open("/dev/vencN")` N=0..3.
- ✅ `duss_hal_attach_dji_venc@0x152c4` → `duss_hal_core_register_device(name, desc, 0x28, 0x12610, &obj)`:
  descriptor de 0x68 B (`+0x09` módulo log `0x11`; ops `+0x28 open`, `+0x30 close`, `+0x38 set_cfg`,
  `+0x40 get_cfg`, `+0x48 start`, `+0x50 stop`), 0x28 B de ops extendidas, 0x12610 B de priv.
- ✅ Objeto HAL (`libduml_hal.so` `duss_hal_core_register_device@0x232f0`): `+0x00 name`, `+0x08 u8
  state` (0 cerrado, 1 abierto, 2 arrancado), `+0x09 u8 módulo`, `+0x0a u16 instancia`, `+0x0c u32
  refcount`, `+0x18/+0x20 mutex`, `+0x28..+0x50 ops`, `+0x68 → ext ops`, `+0x70 → priv`.
- ✅ Ext ops venc (wrappers `0x7360..0x7460`, idénticos byte a byte en `1400` y `1600`):
  `[0] set_ratectrl`, `[1] get_ratectrl`, `[2] get_info`, `[3] set_info`, `[4] encfrm`.
  `set/get_ratectrl` y `encfrm` exigen state bit1 (arrancado); `get/set_info` aceptan abierto o
  arrancado. Errores: `-1009` op ausente, `-1004` estado, `-1003` mutex, `-1007` objeto no encontrado.
- ✅ API genérica (`libduml_hal.so`, mismas direcciones en `1400`/`1600`):
  `duss_hal_initialize(tabla)@0x2463c`, `duss_hal_device_open(name, arg, &obj)@0x23a60`,
  `duss_hal_device_set_cfg(obj, cfg)@0x2418c` (requiere abierto), `duss_hal_device_start(obj,
  cfg)@0x24330` (→ state 2), `duss_hal_device_stop(obj, arg)@0x243b4` (→ state 1),
  `duss_hal_device_close@0x23e34`, `duss_hal_deinitialize@0x24a48`.
- ✅ Secuencia stock (OMX `VC8000EVideoEnc::start@0x7d68`): `memset(cfg,0,0x120)` →
  `updateStartCfg@0x7418` → `duss_hal_device_set_cfg` → `duss_hal_device_start` →
  `getVencExtraData@0x5b0c` (2× `get_info`) → por frame `duss_hal_venc_encfrm`
  (`processBuffer@0xa5b4`) → callbacks → `stop@0x86f0` (`duss_hal_device_stop`).
- ⚠️ `duss_hal_venc_start_cfg` = **0x120 B** (memset de OMX). Campos verificados por lectura cruzada
  OMX↔HAL (`priv_check_venc_start_config`, `hal_venc_set_config@0x17070`, `hal_venc_start`):
  `+0x00 pix_fmt` (2=NV12; 0x3eb=NV12 10-bit, solo HEVC), `+0x04/+0x08` ancho/alto de entrada,
  `+0x14/+0x18` fps num/den, `+0x28 codec` (0=H.264, 1=H.265), `+0x2c bitrate` (bps),
  `+0x30 enc_mode` (0 storage, 1 v_storage, 2 playback, 3 liveview, 4 msliceliveview,
  5 ondi_liveview, 6 interactive, 7 auxliveview, 8 low_bandwidth, 9 iqv), `+0x40 work_mode`
  (0 offline, 1 hardlink, 2 linesync), `+0x44..+0x50` crop l/r/t/b, `+0x54/+0x58` ancho/alto de
  codificación, `+0x70/+0x78` callback stream-lleno + ctx, `+0x88/+0x90` callback frame-vacío + ctx,
  `+0x98/+0xa0` tercer par callback (sin nombre), `+0xa8` puntero opcional a pool de buffers (0x30 B),
  `+0xb0` (OMX pone 1), `+0xc0` GOP/intervalo IDR (0=por defecto), `+0xde` bit0 re-encode,
  `+0xe0/+0xe8` callback re-encode + ctx, `+0x110 u64` versión de cabecera (`0x10134d88f`, solo
  liveview), `+0x118` paralelismo (<3; OMX pone 1).
- ✅ Restricciones: H.264 solo NV12; H.265 NV12/NV12-10bit; HEVC ancho mín. 640 y crop alineado a 2;
  `w*h*fps > 3840*2160*60` fuerza paralelismo 2; offsets de plano alineados a 256.
- ✅ `ratectrl` = `{u32 bit_rate; u32 fps_num; u32 fps_den}` (12 B); `set` rechaza ceros (`-1003`),
  se aplica en el siguiente frame (solo avisa si el cambio es >50 %).
- ✅ `get_info` = `{u32 type; u32 pad; u64 rsv; void *data}` (0x18 B): `type 2` → tamaño de cabecera
  (SPS/PPS[/VPS]) en `*(u32*)data`; `type 1` → copia la cabecera a `data` (OMX: 2, malloc, 1);
  3/9/11 solo HEVC (`MAX_CBSIZE`, `MIN_CB_PER_ENCODE`, …); 0/4–8 no soportados.
- ⚠️ `encfrm` param: `+0x00 duss_frame_buffer*`, `+0x10 duss_stream_buffer*` primario,
  `+0x18` secundario (OMX lo rellena cuando codec=1), `+0x30/+0x38` (OMX pone 0). `frame_buffer`:
  `+0x20` handle de memoria HAL, `+0x30 pts`, `+0x38/+0x3c` ancho/alto, `+0x44`/`+0x60` offsets
  plano 0/1. `stream_buffer`: `+0x20` handle, `+0x3c` offset plano 0.
- ✅ Callbacks: `frm_buf_empty_param +0x00 = duss_frame_buffer*`; `strm_buf_full_param`:
  `+0x00 stream1*`, `+0x08 stream2*` (debe ser NULL), `+0x20 int` (índice/flag), `+0x24 int` error
  HW (≠0 → OMX reinicia la instancia).
- ✅ DVR stock (`/system/etc/recorder_cfg.json`, idéntico `1400`/`1600`): `video_reader.mdc` →
  `video_encoder.avc` (H.264, 50 fps, 30 Mb/s; perfiles 1440×1080 y 1920×1080 a 30/50/60 fps:
  `30M,30M,40M`) → `container_muxer.mp4`; fondo `container_muxer.ldremux` 30 s; fuente
  `channel_zv902`/`dev_zv902` con filtro `HI556_LEFT|OV5675_LEFT` (cámaras passthrough).
  Consumidores: `libMediaRecorderServer.so`, `libOmxRecorder.so`.
- ⚠️ Recurso compartido: OMX adquiere `/dev/venc0` vía `dji::ResourceManager::acquire` (en
  proceso). Varias instancias de proceso distintas compiten por `/dev/codec-h26?e` en kernel; no se
  verificó qué ocurre si un daemon externo codifica mientras el DVR stock graba.
- Paridad: `libOmxVC8000Enc.so`, `libhevc_enc.so`, `lib264_drv.so`, `e3t_venc_test`,
  `recorder_cfg.json` **idénticos** `1400`=`1600`; `libduml_vcodec.so` y `libduml_hal.so` difieren
  pero conservan tamaños (`0x28`, `0x12610`, módulo `0x11`), wrappers y API core en las mismas
  direcciones. SHA corto `1400`: `libduml_vcodec.so 7d684b3c84676e2a`, `libduml_hal.so a69bfc082e7a282f`.

> Nota de convención: en este log `✅` = confirmado **estáticamente** con evidencia y ruta. En
> OpenDJI todo lo estático se publica como `⚠️` (no hay prueba en hardware).

### 2026-12-07 — reanudación tras parada del coordinador

- Una orden de lectura (`grep` en bucle sobre `bin/`+`lib64/`) fue rechazada/interrumpida; el
  coordinador indicó que la parada fue un error suyo y que se continúe. Se siguió con búsquedas
  más acotadas (solo lectura).
- ❌ (herramienta) `Grep` (ripgrep) sobre `.so` no devuelve coincidencias en binarios; usar `grep -a`.

### Hallazgos (c) telemetría — en curso

- ✅ Batería (stock `dji_charger` `98afd7eee3fdaa0c`, `/system/etc/battery_info.json`): la batería la
  informa el agente MCU `e3tm7` en **host `0x1902`** (tipo 25, índice 2). Petición
  `cmd_set 0x0d` / `cmd_id 0x1a`, payload `00` (`get_battery_info_from_agent@0x3120`,
  `duss_event_send_sync`, timeout 1 s). Respuesta de 43 B (`len:0x2b`):
  `+0x00 u8 SoC %`, `+0x01 u16 tensión mV` (`<3200` → aviso), `+0x05 u16 capacidad total`,
  `+0x08 u16 ciclos`, `+0x0e s16 corriente`, `+0x20 s16 temperatura`, `+0x27 u8 presente`,
  `+0x28 u8 autenticada`, `+0x2a` flags (bits0-1 estado de carga, bit6 power-good, bit5 apagado
  pedido). Nombres desde las cadenas de log de `get_battery_info_from_agent` y `combine_bat_info@0x23f0`.
- ✅ Scripts stock de prueba (`/system/bin/test_bat_info.sh` `a196b9bfe7e29fc7`): lectura simple
  `duss_shell msg_send host_id=0x1902 cmd_set=0x0d cmd_id=0x44 data=0x01|02|03` → `vbat|soc|temp`,
  respuesta `[u8 signo][u16 LE valor]`. `test_charger_good.sh`: `0x0d/0x27` data `00` → `01` = OK.
- ✅ `/dev/fg_pm` **no** da datos: solo `ioctl 0x4601` (rpm on) y `0x4605` (rpm off) desde
  `set_charging_chip_refcnt@0x35cc`. No tocar (gestión de energía del fuel gauge).
- ✅ Temperatura SoC (stock `dji_sys` `81724ff8071aecc1` + `dji.json`): `e3t_temperature_group.omc_node =
  /sys/bus/platform/drivers/omc-v1/f8046000.omc`, `local_chan.thm_chan = 5`, formato `"%s/temp%d"` →
  `.../f8046000.omc/temp5` (m°C según `temperature_get_soc.sh`, que lee `temp0..4` y **escribe**
  `start`: no replicar la escritura). Umbrales en `dji.json` en décimas de °C (e3t: ventilador
  35 % ≥30.0 °C … aviso ≥100.0 °C, excepción ≥110.0 °C). Grupos: `panel` (host 28), `s2` (host 14),
  `rf`, `e3t` (local). Otros nodos OMC en `dji_sys`: `f6409000.omc`, `f8153000.omc/voltage6|8`.
- ✅ Temperatura de paneles: `test_panel_temp.sh` lee i2c-0/i2c-9 `@0x4c` reg `0xbf02` pero
  **requiere escritura previa** de página (`0xf000/0xf001`) → no es lectura pasiva; no recomendado.
- ✅ Corrección para OpenDJI upstream: `sdr/s2_sdr_daemon.c` `read_soc_temp_c()` lee
  `/sys/class/thermal/thermal_zone0/temp` con *fallback* fijo `42`, y `write_analog_status()`
  escribe `armed=0` **fijo**; el stock no usa `thermal_zone` (solo OMC). Pendiente HW: comprobar si
  `thermal_zone0` existe en G3.

- ✅ `armed` (aeronave): `libapp_util.so` (`afe182d6ce84a9dc`, cargado por `dji_glasses`) construye
  `FlyCtrlCmd(3)` (`0x105c00`); la tabla de saltos de `handleCmdReq@0x1f3920` (base `0x31ab60`,
  cmd_id−9) envía `cmd_id 0x43` a `handlePushOsdData@0x1c2a00`, que copia ≤0x52 B del payload a
  `this+0x51`. `getMoterStatus()@0x1cb704` = bit 3 de `u32 this+0x71` → **payload `0x03/0x43`
  byte `0x20` bit 3**. `getGroundOrSkyState()` = bits 1–2. En `1400`: `getMoterStatus@0x1c3030`,
  mismo `+113` bit 3.
- ✅ `BatteryManager::getGLSBatteryPercent()@0xe0560` devuelve 100 si el byte de validez `+41` es 0
  (trampa para mods).
- ❌ (2026-12-07) registro de `0x03/0x43` vía relocaciones: solo aparecen PLT; resuelto decodificando
  la tabla de saltos (`.rodata`, VA−`0xd000` = offset de archivo).
- 🟡 `bin/Image_k2` (kernel `kdump` 5.4.123-rt59) contiene `thermal_zone%d`: el framework térmico
  existe; no se sabe si `thermal_zone0` existe ni qué mide en G3.
- Paridad `1400`: `dji_charger`, `battery_info.json`, `test_bat_info.sh`, `temperature_get_soc.sh`
  idénticos; `dji.json` `1400` con el mismo `omc_node`/`thm_chan`.

### Hallazgos (b) USB y (d) entrada/cámaras — 2026-12-07

- ✅ `init.e3t.usb.rc` (`cf2459e6441f91e2`, idéntico `1400`): 7 composiciones (`rndis,mass_storage,bulk,acm,adb`,
  `rndis,mass_storage,bulk,acm`, `acm,adb`, `acm`, `uvc,adb`, `uvc`, `none`); VID `0x2ca3`, PID `0x0020`
  (UVC `0x0021`). Las dos `rndis,…,acm` **no** enlazan `acm.0`. 5 FunctionFS bulk + `ffs.adb`.
- ✅ `setup_usb.sh` (`904d3fd8c4b40640`): producción → sin ADB; resto → con ADB. La rama
  `acm,adb` usa `if [-f /data/wifi_factory ]` (falta espacio) → nunca se toma. Prueba en host con
  `sh`: `[-f: command not found`, rama no tomada. **Corrige** la nota upstream.
- ✅ `acm,adb` lo pone `dji_network` (`ec9d250360055a9a`) en modo certificación RF / `dji_engpc`
  (`setenforce 0`, `/data/wifi_factory`, `/data/misc/wifi/start_engpc`). 🟡 posible origen del
  `acm,adb` observado upstream (no probado). No disparar nunca.
- ✅ UVC: `uvc.usb0` MJPEG 1920×1080@60 (`dwFrameInterval 166667`), pero
  `dji_media_service.json` `modes.uvc_only.supportable=false` en G3.
- ✅ Entrada: `libewplatform_unity.so` asocia dispositivos **por nombre** (`gpio_keys`, `omc_keys`,
  `wheel_keys`, `ext_touch`, `ext_key`) y vigila `/dev/input` con inotify → `eventN` no fijo.
  Mapa EW: 158→201, 28→209, 108→206, 103→205, 106→207, 105→208; `touch_log_divider=5`.
- ✅ Cámaras passthrough: `HI556_LEFT|OV5675_LEFT` (`_RIGHT` en 3D), stitch 2×1280×720 →
  2560×720, canal MDC `zv902_3d_vst_chn`; plugin `libdcam_venc_h26x.so` usa el mismo HAL venc.
- No se profundizó en Iris6/CPLD: ya cubierto upstream; sin datos nuevos verificables en este frente.
- ❌ (2026-12-07) primer intento de insertar esta sección con Python falló en silencio (fin de línea
  CRLF mezclado); corregido normalizando a LF.

## Commits

(G3 = este repo; WTF-G3 = rama `contrib/g3-firmware-venc-usb-telemetry`.)

- G3 `fbcf93d` docs(opendji): Frente 4 - VENC HAL y telemetria (bateria/temperatura) estaticos
- WTF-G3 `e48130b` research(firmware): document G3 duss_hal_venc encoder HAL and DVR pipeline
- WTF-G3 `008c185` research(firmware): document G3 battery, temperature and armed sources
- G3 `d8a43d1` docs(opendji): Frente 4 - armed (0x03/0x43 bit3) y commits WTF-G3
- WTF-G3 `edd1dd9` research(firmware): map G3 USB gadget compositions, input binding and cameras
- G3 `142b3d1` docs(opendji): Frente 4 - seccion USB/entrada/camaras que faltaba
- WTF-G3 `b7f7dd7` docs(findings): index G3 encoder, telemetry and USB findings
- WTF-G3 `66162ba` docs(findings): correct setup_usb.sh acm,adb note for G3

## Estado y pendientes (cierre 2026-12-07)

- Rama WTF-G3 `contrib/g3-firmware-venc-usb-telemetry`: 5 commits sobre `upstream/main` `c140dbf`,
  9 archivos, solo documentación. Borrador de PR: `REA-QWEN/work/opendji-wt-firmware-hw.PR.md`.
  Sin push ni PR (lo hace el coordinador).
- Pendientes de hardware (en orden de seguridad): `ls -lZ /dev/codec-*`; `cat .../f8046000.omc/temp5`
  y `ls /sys/class/thermal`; `duss_event_shell msg_send host_id=0x1902 cmd_set=0x0d cmd_id=0x44 data=02`;
  log de `03/43` byte `0x20` armando/desarmando **sin hélices**; `getprop sys.usb.config` antes/después
  de habilitar ADB; `/proc/bus/input/devices`; sonda NDK mínima del HAL venc (sin codificar).
- Fuera de alcance deliberado: cambiar `s2_sdr_daemon.c` (`armed=0`, `thermal_zone0`/42 °C) hasta
  verificar en HW; layouts completos de `duss_frame_buffer`/`duss_stream_buffer`; Iris6/CPLD.
