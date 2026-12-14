# RE — Activar "Share Liveview" (wifi-share / transmisión de pantalla) G3 por comando

> Bitácora de agente RE. Objetivo: hallar el **cmdSet/cmdId DUML** (o la IPC/llamada)
> que pone el liveview/wifi-share de las DJI Goggles 3 en **ON** por comando, cómo
> enviarlo y cómo lo consumiría `g3-viewer`. Análisis **estático** de binarios ya
> volcados (sin tocar HW).

## Objetivo y alcance
- Mecanismo nativo de DJI (no plugin) en `dji_glasses`.
- Entregable: cmdSet/cmd DUML (o IPC) del setter de liveview/wifi-share.

## Artefactos y evidencia base
- `captures/framework-V2/system/bin/dji_glasses` — ELF arm64 **stripped**, build 38460.
  - sha256 `79a38d1c38e782e08e3aa33b5034c7f9ac4949e761921fbc1ccf0efdbb92a426` ✅ (verificado con `sha256sum`).
- `captures/framework-V2/system/lib*/libgoggles_ui.so` — contiene `MediaServiceManager::SetWifiShare(bool)`.
- g3-viewer (SOLO LECTURA): `D:\Pipeline\Documents\Developer\REA\g3-viewer\docs\` — catálogo de comandos.

## Hechos confirmados (✅) / Hipótesis (🟡) / Descartado (❌)

### ✅ DUML v1 framing (de `docs/temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`)
Trama: `55 | ver_len(u16LE, len=&0x3FF) | crc8 | src | dst | seq(u16LE) | cmd_type | cmd_set | cmd_id | payload | crc16`.
- `cmd_type` bit7=Resp/ACK, bit6=Req-ACK.
- Destino `dji_glasses` / servicios de las gafas: ver tabla de rutas (`0x3C` dji_sys, etc.).
- Host PC = `0x0A`/`0x2A`.

### ✅ Tags de log presentes en `dji_glasses` (son `__func__`, no símbolos; stripped)
(offsets de archivo vía `strings -t x`)
- `0x44d3` `auxiliary_liveview_get_mode`
- `0x4514` `auxiliary_liveview_get_state`
- `0x4531` `auxiliary_liveview_request_data_push`
- `0x4588` `auxiliary_liveview_set_mode`
- `0x45c9` `auxiliary_liveview_set_state`
- `0x45e6` `auxiliary_liveview_set_state_and_mode`
- `0x39fa7` `gs_request_auxiliary_liveview_state_and_mode`
  - fmt `0x39fd4`: `media_service: To request auxiliary liveview state %d, mode %d`
- `0x3a021` `gs_get_auxiliary_liveview_state`
- `0x3a0d9` `gs_set_auxiliary_liveview_settings_type`
- `0x7489` `set_liveview_param`
- `0x70e5` `media_service_get_liveview_mute_state`

Interpretación 🟡: capa `gs_*` = "goggle service"; capa `auxiliary_liveview_*` = objeto
MediaService del liveview auxiliar. El setter ON/OFF más probable es
`auxiliary_liveview_set_state(_and_mode)`.

## Método
- Ghidra headless (REA MCP no analiza arm64 en Windows).
  - `GHIDRA_HOME=D:\Pipeline\Documents\Developer\REA\.tools\ghidra_12.1.4_PUBLIC` ✅ presente.
  - Lanzador `scripts\Invoke-GhidraHeadless.cmd`, scripts en `scripts\ghidra\`.
- Ruta: cadena→xref→handler→tabla de dispatch DUML `{cmd_set,cmd_id,handler}`.

## ✅ HALLAZGO PRINCIPAL — mecanismo nativo del "wifi share" (ruta LOCAL, verificable con root ADB)

El actuador del Share Liveview **no es `dji_glasses`** sino el proceso **`dji_media_server`**
(config `system/etc/dji_media_service.json`), que expone una IPC de **binder** vía
`libmediabinder.so`. DJI trae su **propio script de prueba** que lo enciende/apaga:

- `captures/framework-V2/system/bin/test_wifi_share_switch.sh` (setuid 4755). Secuencia exacta:
  1. `stop dji_media_server; start dji_media_server`
  2. Lanza el binario **`test_binder`** (`system/bin/test_binder`) leyendo de un FIFO.
  3. Escribe al FIFO: `8` (= **modo setParameter**), luego
     `liveview_wifi_share_enable_state 1 1` → **ENCENDER** wifi share.
     (`... 1 0` → apagar; `liveview_vst_state 0 0` → salir de VST.)
  4. Éxito en logcat: `Workmode start wifi share pipe succeed` con tag `DUSS85`.

### ✅ Capa binder (`libmediabinder.so`, lib64, símbolos C++ presentes)
- IPC: `dji::MediaBinderService::setParameter(const MediaDataItem&, int*)`
  (`_ZN3dji18MediaBinderService12setParameterERKNS_13MediaDataItemEPi`) y `getParameter`.
  Cliente: `dji::MediaBinderClient::setParameter(const MbDataItem&)`.
- Tabla de nombres de parámetro (offsets de archivo, `strings -t x`):
  - `0x1bc2c` `media_workmode_type`
  - `0x1bc57` `liveview_vst_state`, `0x1bc6a` `liveview_vst_mode`, `0x1bc7c` `liveview_vst_type`
  - `0x1beee` `liveview_mctf_enable_state`, `0x1bf09` `liveview_dewarp_enable_state`
  - `0x1bf26` **`liveview_wifi_share_enable_state`**
  - `0x1bf47` `liveview_vst_virtual_lv_center_reset`
- Semántica de los 2 enteros (🟡 por confirmar en decompilado): `<media_workmode_type> <value>`.
  En el script, `liveview_wifi_share_enable_state 1 1`: `1`=workmode liveview, `1`=ON.
  (Cf. `MediaBinderClient::setMuteState(ms_binder_workmode_type_e, bool)`.)
- Tag de log `DUSS75` (0x1bc03) en libmediabinder; `DUSS85` en dji_media_server.

### ✅ Pipeline que produce el vídeo compartido (lo que consume g3-viewer)
- `system/etc/wifi_share_pipe.json`: fuente `OMX.dji.video_reader.mdc` canal
  `zv900_liveview_lcdc_chn` (= **mirror del display LCDC de las gafas**) → sink
  `OMX.dji.iv_renderer.yuv.wl_encode` con `/etc/wifi_share_cfg.json`
  (`output_fmt:6`, 1920x1080 YUV420SP). Es exactamente la pantalla compartida por RNDIS/UDP.
- `wifi_share_last_frame_pipe.json`: variante desde `/vendor/last_frame`.
- `dji_media_service.json`: workmode `liveview` → subfunciones `app_liveview`, **`wifi_share`**,
  `vst`, `virtual_liveview` (todas `supportable:true`).

### ✅ Workmode que implementa el encendido (`libWorkModeLiveview.so`)
- `dji::LiveviewWorkMode::dealWithWifiShareAndAppLiveviewStateChange()` y `updateWifiShareFramerate()`.
- Mensaje interno **`MEDIA_MESSAGE_ID_C_SET_WIFI_SHARE_STATE %d`** (y `_GET_`): es el evento
  que dispara el arranque/parada del pipeline `wifi_share_pipe.json`.
- Log: `Liveview workmode config: wifi_share is enabled`.

### Cadena completa (🟡 el borde DUML remoto, resto ✅)
`[host/app] --DUML--> dji_glasses (gs_*/auxiliary_liveview_*) --> dji_media_server
(DussDds/MediaBinderService.setParameter "liveview_wifi_share_enable_state") -->
LiveviewWorkMode (MEDIA_MESSAGE_ID_C_SET_WIFI_SHARE_STATE) --> arranca wifi_share_pipe.json`.

## ✅ CONCLUSIÓN — NO hay comando DUML; es un parámetro Binder LOCAL

Decompilado (Ghidra headless) del setter nativo stock, en **`system/lib64/libapp_util.so`**:
`MediaServiceManager::SetWifiShare(bool)` @0x191e34
(fuente DJI: `hardware/dji/app/ew_widgets/native/app_utils/commands/MediaService/MediaServiceManager.cpp:0x38f`):
```c
handle = MediaBinderHandle::getInstance()->getHandle();
ret = media_binder_set_bool(handle, kLiveviewEnableWifiShare /* = "liveview_wifi_share_enable_state" */, param_1);
```
- `media_binder_set_bool` está en `system/lib64/libcmediabinder.so`; el servicio es **`dji_media_server`**
  (Binder `MediaBinderService::setParameter`, transacción Binder **code 8** = el mismo `8` del script).
- `MediaBinderService::setParameter` @0x16760 conmuta por tipo de valor de `MediaDataItem`
  (0=int, **1=bool**, 2=long, 3=blob); wifi share usa la rama **bool**.
- El menú nativo "Share the goggles display over USB / Wi-Fi" llama a este `SetWifiShare`;
  para el caso Wi-Fi añade `wifi_set_wifi_transmission_async` (radio). Para **USB/RNDIS**
  (lo que usa g3-viewer) **basta el parámetro Binder**.

### ✅ `dji_glasses` NO interviene en wifi share
`strings dji_glasses | grep wifi_share` → **vacío**. Los `auxiliary_liveview_*` / `gs_*` de
`dji_glasses` son **otra** función (auxiliary liveview del display), no el Share Liveview.
→ **No existe un cmd_set/cmd_id DUML discreto de "set wifi share"** en el firmware stock.
Esto **confirma el hallazgo de la comunidad** (g3-viewer: "nadie halló un setter remoto"):
el toggle es un parámetro Binder en el dispositivo, no un comando de cable.

## 🟡 (Histórico) Búsqueda del cmd_set/cmd_id DUML del borde remoto — descartado como inexistente
Candidatos en dji_glasses (handlers DUML, tags `__func__`): `auxiliary_liveview_set_state`,
`auxiliary_liveview_set_state_and_mode`, `gs_request_auxiliary_liveview_state_and_mode`,
`media_service_set_workmode_wrap`. El string `auxiliary_liveview_set_state_and_mode`
(@0x1045e6) **no tiene xref directa** en el análisis por defecto (ARM64 stripped: ADRP+ADD
sin referencia resuelta) → hay que ubicar el ADRP+ADD o la tabla de dispatch por patrón.
`dji_media_server` recibe por `MediaServerDussDds`/`AuxServiceModeController(duss_event_client*)`;
`dji_media_service.json` da `aux_service_mode_controller.host_id=["0x0e00"]`, `sysmode.host_id="0x1c07"`.

## ✅ Ruta recomendada (nuestra ventaja: root ADB) — NO requiere el cmd DUML remoto
Con ADB root en las gafas, encender Share Liveview por comando sin tocar el menú:
```
# (en /system/bin; test_binder necesita el FIFO)
infifo=/blackbox/test_binder_infifo
busybox mkfifo $infifo
test_binder < $infifo > /dev/null &
echo 8 > $infifo                                   # modo setParameter
echo "liveview_wifi_share_enable_state 1 1" > $infifo   # ON  (… 1 0 = OFF)
sleep 2; echo x > $infifo                           # salir
```
Esto reproduce el `enable_wifi_share()` oficial. g3-viewer consumiría el vídeo resultante
por RNDIS/UDP igual que hoy, pero con Share Liveview activado por comando.

## Entregable (resumen)
- **Qué pone Share Liveview en ON por comando:** el parámetro Binder `kLiveviewEnableWifiShare`
  (= `liveview_wifi_share_enable_state`) a `true` en el servicio `dji_media_server`
  (`media_binder_set_bool` / `MediaBinderService::setParameter`, tx code 8). **No es DUML.**
- **Cómo enviarlo (con root ADB, nuestra ventaja):** `test_binder` (DJI) → FIFO: `8` y luego
  `liveview_wifi_share_enable_state 1 1` (ON) / `1 0` (OFF). Alternativa: binario propio que
  llame `media_binder_set_bool(handle, kLiveviewEnableWifiShare, true)` (libcmediabinder) o
  `MediaServiceManager::SetWifiShare(true)` (libapp_util).
- **Cómo lo consume g3-viewer:** sin cambios en su recepción; solo necesita Share Liveview ON,
  que este comando activa. El pipeline `wifi_share_pipe.json` codifica el mirror del display
  (canal LCDC `zv900_liveview_lcdc_chn`) y lo entrega por RNDIS/UDP.

## Evidencia (rutas/offsets)
- `captures/framework-V2/system/bin/test_wifi_share_switch.sh` — método oficial.
- `captures/framework-V2/system/lib64/libmediabinder.so` — `setParameter` @0x16760; parámetro
  `liveview_wifi_share_enable_state` @file 0x1bf26.
- `captures/framework-V2/system/lib64/libapp_util.so` — `MediaServiceManager::SetWifiShare` @0x191e34.
- `captures/framework-V2/system/lib64/libWorkModeLiveview.so` — `MEDIA_MESSAGE_ID_C_SET_WIFI_SHARE_STATE`.
- `captures/framework-V2/system/etc/{wifi_share_pipe.json,wifi_share_cfg.json,dji_media_service.json}`.
- Proyectos Ghidra: `REA-QWEN/work/ghidra-projects/{DjiGlLV,MbLV,GuiLV,AuLV}` (ignorados).

## Próximos pasos (opcionales)
1. (Opcional) Precisar en `test_binder` la semántica exacta de los 2 enteros del comando de FIFO.
2. (Opcional) Verificar en HW (con autorización) el encendido por `test_binder` y la recepción en g3-viewer.

## Commits
- `1f0a5cb` docs(liveview): bitacora inicial RE del setter Share Liveview (DUML)
- `4486b0d` docs(liveview): hallazgo principal -- wifi share via test_binder/MediaBinder
- (este) docs(liveview): conclusion -- setter Binder local SetWifiShare, no DUML
