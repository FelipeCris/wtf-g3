# Minería completa de logs del 2026-12-10 (línea por línea, sin sesgo de vídeo)

Bitácora interna. Alcance: Goggles 3 propias de Felipe (`e3t_zv902`, build `38460`,
fw `01.00.1400`/`1600`). **Solo lectura** de logs locales ya capturados. No se tocó
hardware ni código. El objetivo fue extraer *todo* lo aprovechable de los logs del día,
no solo lo analógico: mapa de hardware, IPC, energía/GPIO, GNSS, DUML, UI del tercero,
RT, seguridad y particiones.

Fuentes (rutas relativas al checkout principal, carpetas ignoradas `build/logs/`):
- `framework/sdr/build/logs/`: `observe-digital-20261210-0956*/0957*.log`,
  `observe-analog-20261210-101611.log`, `mload-20261210-174901.log`,
  `mcmd-20261210-182908.log`, `mrate-r7-rt-20261210-154127.log`,
  `the third-party framework-logs-analog.log`, `bringup-/preflight-/fmstatus-*.log`.
- `framework/install/build/logs/`: `observe-ui-01..20-*.log`, `thirdparty-conf/`
  (`ui-design.json`, `goggles-ui-audio.conf`, `goggles-ui-warnings.conf`,
  `analog-video`, `events.ndjson`).

Rigor: `✅ Confirmado` (cita log aprox.), `🟡 Hipótesis/Parcial`, `❌ Descartado`.
Gran parte de la arquitectura analógica (procesos `the third-party framework-analog-host`, planos VOP,
fds de HW, etapas del loader, medición RT, reencuadre FMS1) **ya está documentada** en
`THIRDPARTY_ANALOG_OBSERVE.md`. Aquí se cita como base y
se marca aparte lo que **no** estaba (sección «NUEVO»).

---

## 0. NUEVO (no estaba documentado) — resumen

1. **GNSS: `gnss-control.lock` es el candado que el analógico toma para reflashear el
   módem.** Lo sostienen a la vez `the third-party framework-analog-host --serve`, `dji_mb_ctrl` y `brload`
   (fd 199) durante el switch. Es el mecanismo de «aparcar el GPS». (ver §4)
2. **`gpio0` = pin de reset P1/S1 del Sparrow2, y lo maneja `dji_sdrs_agent` (stock), NO
   el host analógico.** Separación clara: `gpio0` (reset SDR, agente stock) vs
   `gpio17/gpio24` (los que hereda el host analógico). (ver §3)
3. **`dji_sdrs_agent` mapea `/dev/ttyS1` (consola LK Sparrow2) y los tres ficheros de
   power-management `/data/dji_sdrs_agent_pm_{data,hash,recovery}.txt`; escribe
   `SDRUART-NNNN.log` y `S2Whole-NNNN.log` en `/blackbox/flightNNNN/sdrs/`.** (ver §3)
4. **Decodificación del comando DUML `dji_mb_ctrl ... -R diag` y de su juego de fds.**
   `dji_mb_ctrl` escribe pwm1 (ventilador) y el expansor i2c-9/0x20, lee `omc/voltage5`.
   (ver §5)
5. **Formato de configuración/estado del tercero en disco: contenedor `VFR1` + registros
   `VSD1`/`VSA1`/`VSW1`/`VRT1`** (append-log con contador `revision`, gana el último).
   Recetas completas de tema, audio, avisos y estado de plugin. (ver §6)
6. **Mapa de HW por IRQ (de `observe-digital`):** `irq/103-tca9535` = el expansor
   I2C-GPIO `9-0020` (`expand-gpio IO0_/IO1_`); `irq/154-lp8758` y `irq/154-tps6591`
   = PMICs; `irq/123-back_key` / `irq/124-5d_key` = teclas físicas; `irq/66-ttyS1`,
   `irq/70-f8046000` (omc), `irq/229/230-vop*_bl`, bloque `irq/252..267-dsp_core`. (ver §1)
7. **Scancodes de las teclas físicas:** `persist.gpio-keys.5d_key=6542`,
   `persist.gpio-keys.back_key=5764`. (ver §1, §7)
8. **Catálogo de comandos `goggles-ui.*` observado en runtime** y modelo JSON de estado de
   plugin `{supported,desired,actual,status,revision,epoch,reason}`; sobre de aviso
   `_the third-party framework{severity,title,text}`. (ver §7)
9. **Árbol `etc/` de the third-party framework con md5 y claves:** 3 pubkeys de 32 B
   (`authorization/core/packages.pub`), `security.conf`, `boot-permissive-pa`. (ver §8)
10. **`/blackbox` al 95 %** (confirmación directa de la nota de memoria sobre ADB). (ver §9)

---

## 1. Mapa de hardware (nodos /dev, sysfs e IRQ)

### 1.1 Nodos abiertos por los procesos del analógico (base ya documentada)
`✅` El host `the third-party framework-analog-host` (todos sus roles) y, al reflashear, `dji_mb_ctrl`/`brload`
comparten por herencia el mismo juego de fds de HW
(`observe-analog-20261210-101611.log:72-118`, `mload-20261210-174901.log:45-220`):

| Nodo | Para qué (confirmado/hipótesis) |
|---|---|
| `/dev/dji_display` ×1-2 | Driver de pantalla DJI (plano VOP, modos). ✅ |
| `/dev/dji_c2d` ×2 | Motor 2D por hardware (escala/convierte fuera de CPU). ✅ |
| `/dev/iris` | Procesador de imagen Iris (dmesg: `iris_send_lut SDR2HDR_LUT`, `observe-digital:550-555`). ✅ |
| `/dev/icc_dev` ×4 | Canal inter-core (ICC) con el DSP/otros núcleos. 🟡 |
| `/dev/shared_mem` ×2, `/dev/mem` | Memoria compartida HW y acceso físico (registros). ✅ |
| `/dev/ion`, `/dmabuf:` ×2 | Buffers gráficos ION/dma-buf. ✅ |
| `/dev/i2c-0`, `/dev/i2c-1`, `/dev/i2c-9` | Buses I2C. `i2c-9/9-0020` = expansor TCA9535 (ver 1.3). ✅ |
| `/dev/uinput` ×3, `/dev/input/event0..3` | Inyección y lectura de teclas (menús). ✅ |
| `/dev/bus/usb/002/003` | Chip de radio Sparrow2 por USB 3.0 (lo abre `--reader`). ✅ |

### 1.2 GPIO / PWM / voltage (energía-térmico)
`✅` Heredados por el host analógico y **escritos por `dji_mb_ctrl`**
(`mload-20261210-174901.log:58-60, 90-97`):
- `f804c000.pwm0/.../pwm1/{enable,period,duty_cycle}` → PWM1. 🟡 Ventilador o
  retroiluminación; `dji_mb_ctrl` lo abre en escritura (`l-wx`) durante el diag/switch.
- `f8036000.gpio0/.../gpio17/{direction,edge,value}` y `.../gpio24/{...}` → dos GPIO con
  interrupción por flanco (`edge`), heredados por el host analógico. 🟡 Reset/power de la
  ruta de vídeo del módem.
- `f8046000.omc/voltage5` → lectura (`r-x`) de un raíl de tensión (`omc` = output/monitor
  controller). IRQ asociada `irq/70-f8046000` (`observe-digital:166`). ✅
- `f805b000.i2c9/.../9-0020/expand-gpio/IO0_0..7` e `IO1_0..7` → 16 líneas del expansor
  I2C-GPIO, abiertas por el host y por `dji_mb_ctrl`. ✅

### 1.3 NUEVO — mapa por IRQ (de `observe-digital-20261210-095621.log:83-315`)
`✅` Identificación de chips desde la tabla de hilos de IRQ del kernel:
- `irq/103-tca9535` (`:122`) → **TCA9535**, el expansor I2C en `i2c-9` addr `0x20`
  (`9-0020`), que expone `expand-gpio IO0_/IO1_`. Liga el bus i2c-9 con las 16 líneas GPIO.
- `irq/154-lp8758` (`:123`) y `irq/154-tps6591` (`:159`) → PMICs (LP8758 buck, TPS6591).
- `irq/119-apm16d2` (`:160`), `irq/83-gimbal_i` (`:158`) → otros reguladores/sensores.
- `irq/123-back_ke` (`:199`) y `irq/124-5d_key` (`:200`) → **teclas físicas** Back y 5D.
- `irq/66-ttyS1` (`:274`), `irq/65-ttyS4` (`:344`) → UARTs (ttyS1 = consola LK Sparrow2).
- `irq/71-video-tx` (`:165`), `irq/229-vop0_bl`/`irq/230-vop1_bl` (`:208,211`) →
  TX de vídeo y backlight de los dos VOP.
- Bloque `irq/252..267-dsp_cor` (`:279-292`) → 14 IRQ de cores DSP; más
  `codec_noc/dsp_noc/vo_noc/vi_noc/mctf_noc/...` (`:190-197`) = buses NoC por subsistema.
- Pipeline de cámara/vídeo: `raw_pip`, `yuv_pip`, `pyramid`, `gdc2`, `mctf2`, `vtx`,
  `idi2vbus`, `csi_host`, `mipi`, `combo0/1`, `h264enc`, `hevc`, `hantrode` (`:219-303`).

`✅` Planos VOP (base ya documentada): VOP0 `1920x1080@100` DSI2DSI, VOP1 `1280x720@59`
MIPI-DSI; en analógico `plane 4 video order 0` lo usa el host, `gfx0/gfx1/wrb` el stock
(`observe-analog:11-28`, `observe-digital:12-29`).

---

## 2. IPC y coordinación entre procesos

`✅` Canales vistos (`observe-analog:67-123`, `the third-party framework-logs-analog.log`):
- **`/tmp/ewplatform-cmd-dji_glasses`** — socket/cmd del framework EW de DJI; lo abren
  todos los roles del host y `dji_mb_ctrl` (`mload:107,199`). Es el bus de comandos UI.
- **`/tmp/g3-analog-the third-party framework/session`** — directorio de sesión; `--controller` recibe
  `session 5658 36 memfd:196`, `session stdin` arranca los 8 hilos DUML
  (`observe-analog:169,240`).
- **memfd anónimos:** `g3-analog-rows` (filas CVBS decodificadas, server↔reader) y
  `the third-party framework-session-control` (`observe-analog:89-90`). Sin fichero en disco.
- **tmpfs `the third-party framework-runtime` (1 MiB)** en `/blackbox/system/the third-party framework/run/` con
  `bulk.status`, `upgrade-guard.status`, `control.sock` (`observe-digital:491-493`).
- **Locks (`run/*.lock` y `etc/plugins/*.lock`):** `analog-owner.lock`,
  `display-session.lock`, `analog-video.s2.lock`, y **`gnss-control.lock`** (ver §4).
- **`/tmp/dji_mb_ctrl_0x9001e07.flock`** — exclusión del cliente DUML del módem
  (`observe-analog:295`).
- `pluginloaderd` (daemon, pid 2058) coordina la carga; `preload-shim.log` registra el
  orden de carga de `.so` por arranque (`the third-party framework-logs-analog.log:279-299`).

`🟡` `dji_glasses` usa binder (`binder_thread_read`, `observe-digital:314`); el canal UI
del tercero parece ir por el socket `ewplatform-cmd`, no binder.

---

## 3. NUEVO — `dji_sdrs_agent`: reset del Sparrow2, UART LK y persistencia

`✅` De `mload-20261210-174901.log:2-35` (fds del agente stock pid 336) y
`preflight-20261210-141456.log:19-30`, `bringup-20261210-141517.log:7`:
- **`gpio0`** (`/sys/.../f8036000.gpio0/.../gpio0/{value,direction,edge}`) lo abre
  **`dji_sdrs_agent`**, no el host analógico. dmesg: `release P1/S1 reset pin`
  (`observe-digital:560`); bringup: «Stopping dji_sdrs_agent and pulsing gpio0 reset»
  (`bringup:7`). → **`gpio0` = reset del Sparrow2 (P1/S1)**; `gpio17/24` son de la ruta
  analógica (distinción nueva).
- **`/dev/ttyS1`** (fd 11) = consola LK/fastboot del Sparrow2 (coincide `irq/66-ttyS1`).
- **Persistencia power-management** (fds 13-15):
  `/data/dji_sdrs_agent_pm_{data,hash,recovery}.txt`. Los nombres se conocían por
  manifiestos; aquí se ve su **uso vivo** por el agente.
- **Logs de radio por vuelo:** fd 26 `SDRUART-0593-01.log`, fd 29 `S2Whole-0593-01.log`
  bajo `/blackbox/flightNNNN/sdrs/` (también `observe-ui-17:12` → `SDRUART-0575-01.log`
  de 2,6 MB). Entrada `/dev/input/event0` (fd 25): el agente escucha una tecla.

`✅` Ciclo stock↔analógico (confirmado por RT): al entrar al analógico se **para**
`dji_sdrs_agent` y al salir **reaparece** con pid nuevo (`mrate` §5; `observe-analog`
`stop-agent`/`restore-agent`). El agente stock y el host analógico se turnan el Sparrow2.

---

## 4. NUEVO — GNSS: `gnss-control.lock` aparca el GPS durante el switch del módem

`✅` Durante la secuencia de reflasheo del módem, **tres procesos sostienen a la vez** el
candado `/blackbox/system/the third-party framework/run/gnss-control.lock`:
- `the third-party framework-analog-host --serve` (`observe-analog:71`).
- `dji_mb_ctrl -S test -R diag ...` (fd 199, `mcmd-20261210-182908.log:6`,
  `mload:54`).
- `brload /vendor/modem_firmware/sparrow2/bootarea.img` (fd 199, `mcmd:9`, `mload:155`).

`✅` Interpretación: el Sparrow2 también es la fuente GNSS/GPS de las gafas; al tomarse el
chip para cargar firmware de vídeo, el tercero **adquiere `gnss-control.lock`** para
impedir que el stack de GPS use el módem mientras se reflashea, y lo libera en
`restore-agent`/`verify-stock`. Es el «candado de GNSS» y la «restauración de GNSS» que
pedía investigar la tarea. Encaja con el aviso visible `RESTORING MODEM / Model switching
is locked until recovery completes` ya documentado.

`🟡` No se capturó ningún log específico de GPS (NMEA, fix) en esta tanda; la relación
GNSS↔Sparrow2 se infiere del nombre del lock y de quién lo toma, no de tráfico GNSS.

---

## 5. NUEVO — DUML / comando de módem decodificado

`✅` Comando observado (idéntico en bringup, mcmd y mload):
```
/system/bin/dji_mb_ctrl -S test -R diag -g 28 -t 1 -q 115 -s 0x3e -c 1 -o 10000000 00
```
`mb_ctrl` = *message bus control*, el cliente DUML (`libduml_*`, `mload:3-6,66-77`).
Decodificación de flags (🟡 por nomenclatura DJI estándar, no por fuente del binario):

| Flag | Valor | Lectura propuesta |
|---|---|---|
| `-S test` | — | *sender/source* = identidad de origen «test». |
| `-R diag` | — | *receiver/role* = **diag** (destino diagnóstico del módem). |
| `-g 28` | 28 | *group/cmdset* = 0x1C. |
| `-t 1` | 1 | *type* (petición vs respuesta) / target. |
| `-q 115` | 115 | *cmd id* = 0x73 dentro del set. |
| `-s 0x3e` | 0x3e | *sender id* (host 0x3e). |
| `-c 1` | 1 | *count*/ack. |
| `-o 10000000` | 0x10000000 | *offset/operand* (payload base). |
| `00` | — | byte de datos. |

`✅` fds que acompañan al comando (`mload:45-139`): además de GNSS/pwm1/i2c/voltage5,
abre toda la pila `libwlm*`, `libwl_codec`, `libduml_vcodec`, `libfw_util*`,
`libdji_crypto_lib` (implícita en el host), `/dev/icc_dev` ×4 → es un cliente completo
de la pila inalámbrica/codec, no un simple ping.

`✅` Respuesta diag stock (del ping de bringup, `bringup-...141517.log:47,49`):
`PONG tick=... dump_id=0xc4670000 dump_cfg=0x00130101 dump_dst=0x731d8000
rxdfetop=0xc4680000 rfc_id=0xc4680000 txpool=0x50020000(1342308352)`. Son punteros a
regiones del módem (RXDFE top, RFC, pool TX) útiles para la ruta de I/Q propia.

`✅` Flasheo fastboot stock (12 imágenes, `observe-digital:567-577`, `preflight:40-51`):
`scp, info(share_info.bin), amt, pwr, cpnvram, rfnvram, ipc, dsp, l1c, cp, ap` +
`pub_key(bootarea.img)`, perfil `za530_pro`. nvrams desde `/cali/sdr/nvram/`. Coincide con
que el tercero carga **firmware stock** (ya cerrado en docs).

---

## 6. NUEVO — Formato de configuración/estado del tercero (contenedor VFR1)

`✅` Los ficheros de `thirdparty-conf/` son un **contenedor binario de 8192 B** con cabecera
`VFR1` (magic) seguida de registros tipados en **append-log**: se añaden versiones y gana
la de mayor `revision`/último registro. Subtipos vistos:

| Fichero | Subtipo | Contenido (último registro) |
|---|---|---|
| `ui-design.json` | `VSD1` | JSON de tema: `{"schema":4,"active":2,"has_custom":1,"revision":85,"rounding":12,"highlight":"#FFCC00","background":"#17191A","selection":"#000000","text":"#FFFFFF","secondary":"#A2A3A3","icon_color":"#FFFFFF","enabled":"#8D89F0","background_opacity":242,"selection_opacity":179}` |
| `goggles-ui-audio.conf` | `VSA1` | `mute_ui=0 / mute_warnings=0 / mute_all=0 / the third-party framework_navigation=1` |
| `goggles-ui-warnings.conf` | `VSW1` | `camera_calibration=0 / otg_indicator=0` |
| `analog-video` (estado) | `VRT1` | `VRT1 3 1` (y antes `VRT1 2 0`) → generación 3, activo=1 |

`✅` El `revision` del tema (85/84) y el `VRT1 3 1`/`2 0` del plugin **cuadran** con las
líneas de runtime de `goggles-ui.log`: `plugin analog-video runtime ... "revision":"3"...
"actual":true` vs `"revision":"2"..."actual":false` (`observe-ui-17:105,111`). Es decir, el
contador de revisión del VFR = el `revision` del estado de plugin.

`✅` Árbol `etc/`+`var/state/` con md5 (`observe-ui-17:119-151`):
- `var/state/enabled/{analog-video,font-engine,goggles-ui,log-tcp}` (ficheros marcador 0 B).
- `var/state/runtime/{analog-video,font-engine}` (+ `.lock` de 0 B) = los VFR de estado vivo.
- `var/state/font-engine-active/{manifest.record(16 KiB), slot-1.font, slot-2.font}`
  (**12 648 448 B ≈ 12 MiB cada atlas**), `font-engine-metadata/{index.json,settings.json}`.
- `etc/plugins/analog-video.{state(8 KiB),s2.lock}`, `etc/boot-entry`, `etc/opkg.conf`,
  `etc/native-ui-theme.json` (376 B, solo md5), `etc/adb.conf` (13 B).

`🟡` Receta de replicación del store de ajustes: escribir un contenedor `VFR1` + registro
`VSx1` con `revision` incremental y tocar el marcador `var/state/enabled/<id>` + el
`var/state/runtime/<id>` con su `.lock`. (No probado; solo lectura.)

---

## 7. Sistema de UI del tercero (para replicar menú/UX)

### 7.1 NUEVO — catálogo de comandos `goggles-ui.*` observado
`✅` Comandos vistos en runtime (`observe-ui-*`, `grep` agregado):
- `goggles-ui.audio.ui.set {dji_menu_sounds}` · `goggles-ui.audio.warnings.set
  {dji_warning_sounds}` · `goggles-ui.audio.the third-party framework.set {the third-party framework_menu_sounds}`.
- `goggles-ui.warnings.camera.set {camera_calibration,...}` ·
  `goggles-ui.warnings.otg.set {otg_indicator,...}` → respuesta
  `{...,"available":true,"phase":"queued","fallbacks":0}`.
- `goggles-ui.storage.keep-sd.set` → `{"applied":false,"_the third-party framework":{"severity":"warning",
  "title":"SD card over USB","text":"Unplug USB, then change this setting."}}`
  (sobre de aviso `_the third-party framework{severity,title,text}` — patrón reutilizable para avisos propios).
- `goggles-ui.log`.
- Sondeo periódico: `command cache refreshed: 11 entries` (~cada 5 s),
  `plugin cache refreshed: 2 entries`, `stock settings group refreshed: 3`
  (`observe-ui-17:57-116`).

`✅` Modelo de estado de plugin (JSON de `plugin <id> runtime result=0`):
`{"supported","desired","actual","status","revision","epoch","reason"}` — `desired` vs
`actual` es el patrón reconciliador (deseado/real), con `epoch "2056-16469"`.

### 7.2 NUEVO — hooks de arranque y de UI (font-engine, `events.ndjson`)
`✅` `font-engine` engancha la GUI EW (`libew_gls.so`, base/size `0x7ed410a000`/`0x68f9cd4`)
vía GOT y saltos absolutos — **8/8 hooks** (`thirdparty-conf/events.ndjson:4-34`):
`EwLoadResource`, `EwSetRectH`, `EwSetRectW`,
`DeviceExternalFlycontrolDisplayPortFcType_OnSetValue`, `ViewsGroup_OnSetScrollOffset`,
`DisplayPortProcess` (en `libapp_util.so`), `DuDisplayPortView_setConfig`,
`DuDisplayPortView_onDisplayPortRows`, + «UHD parent destructor». Reporta
`GUI FcType=INAV layout=Auto`.
`🟡`/`❌` Errores observados: `goggles-ui.extensions.setting.set failed rc=-1` (repetido),
`missing DrawScreen path view=0x0`, y `SD scan failed ... reason=isolation_unavailable
generation=2` (`events.ndjson:35-56`). El font-engine arranca pero varias extensiones de
ajuste y el escaneo de SD fallan en esta sesión.

### 7.3 Arranque de GUI (gui-boot / boot-shim)
`✅` Fases (`the third-party framework-logs-analog.log:268-299`): `runtime-prepare → boot →
begin → plans-ready → capture-ready → gui-adopted → usb-ready`, con JSON final
`{"active":true,"persistent":true,"usb_config":"rndis,mass_storage,bulk,acm,adb",
"hardware":"e3t_zv902","firmware":"38460","usb_state":"...","authorized":true}`.
`✅` `boot-shim.log`: `tutorial fresh-allocation default armed=1` en cada arranque de GUI
(mitigación del crash de tutorial ya documentada); en el arranque `b1ac2df1`, `dji_glasses`
se reinició 4-5 veces (`startup failed; no persistent safe-mode marker`).
`✅` Orden de carga (`preload-shim.log`): `libpluginloader → goggles-ui → font-engine →
analog-video` por inyección en `dji_glasses`.

### 7.4 Barra/menú (confirmación de fotos, ya documentado)
`✅` En analógico la barra inferior stock se reusa con contenido propio (Band/Channel/
Aspect/Record) y hay un menú lateral derecho `Plugins/Settings/Design`. Base en
`THIRDPARTY_ANALOG_OBSERVE.md`.

---

## 8. Seguridad / SELinux / claves

`✅` `selinux=Permissive` en todas las cabeceras (`observe-*`, `observe-ui-*:4`). La shell
de observación corre como `u:r:su:s0`; `device-access.log` registra acciones en
`u:r:dji_services:s0` (`the third-party framework-logs-analog.log:139`).
`❌` **No se capturó ningún AVC/denial** en estos logs (dmesg y logcat mostrados no incluyen
`avc:`). No hay evidencia nueva de qué operaciones exigen permissive más allá de lo ya
sabido (arranque Enforcing en unidad limpia; nota de memoria).
`✅` NUEVO — claves y marcadores de confianza (`observe-ui-17:120-135`):
- `etc/keys/authorization.pub`, `etc/keys/core.pub`, `etc/keys/packages.pub` — **32 B cada
  una** (🟡 ed25519): tres dominios de firma (autorización, core, paquetes).
- `etc/security.conf` (33 B), `etc/boot-permissive-pa` (45 B), `etc/boot-entry` (7 B),
  `etc/pc-link-install.capability` (10 B).
`✅` `boot.log`: bind-mount de `the third-party framework-upgrade-launcher` sobre `/system/bin/dji_upgrade`
(«DJI update protection active; uninstall the third-party framework and reboot before updating») — protección de
OTA ya documentada; aquí con el texto literal.

---

## 9. Mediciones RT (reconstrucción del árbol) y particiones

### 9.1 RT (base ya documentada; se añade el volcado crudo)
`✅` Durante vídeo activo (`mrate-r7-rt-20261210-154127.log:1-40`): proceso de sesión
`the third-party framework-analog(FIFO10)` 174-271 % de un núcleo; hilos `FIFO49` (~66-86 %),
`FIFO10` (~15 %) y 3× `SCHED_RR 2` (~30-60 %); control `local_router_ta`/`MB_Socket_Recei`
= `RR 19`. `irq/14-xhci-hcd` = `FIFO 50`. CPU total 85-99 % de 4 núcleos; `load1` sube a ~19.
`xhci-hcd:usb1` 840-1 070 IRQ/s en régimen (picos 2 000-3 500 al arrancar), vs ~145 en reposo.
`✅` NUEVO — del **volcado crudo al final** (`mrate...:7090-7148`, formato
`P <n> <pid> - <ticks> <policy> <rtprio> <cpu> <comm>`, policy 1=FIFO 2=RR 0=normal):
árbol RT estable del sistema (no solo el analógico):
- `migration/*` FIFO 99; `watchdogd` FIFO 10; IRQs de display/USB/codec/ddr
  (`irq/227/228-vop*_bl`, `irq/13-dwc3`, `irq/14-xhci`, `irq/74-rfe_pipe`, `irq/78-h264enc`,
  `irq/21/22-dw_axi_d`, `irq/40-ddr_trace`) todas **FIFO 50**.
- `file-storage` RR 23; `vop0/1_rt_work`, `vop_dly_work`, `rcuc/*`, `ddr_trace_0` RR 1-4.
- Contadores finales: `irq_13 dwc3=41 612`, `irq_14 xhci-hcd:usb1=868 858`, `load 16.64`.
`✅` NUEVO — el registrador propio corre como `sh(FIFO80)` ~19-21 % constante; con FIFO 80
tenía más prioridad que los hilos del tercero (10/49/2) y perturbó el vídeo → ya corregido a
`chrt -f 1` (coherente con la nota del commit `df67179`).

### 9.2 Pipeline digital de referencia (ya documentado)
`✅` `observe-digital:518-544`: `OMXVC8000Enc` 1920×1080, `OMXMdcSenderSink` ~50/44,7 fps,
`plane7 get 101 frame 50.05fps`. gfsk_agent emite RSSI/miss por canal (`:516,523,531`).

### 9.3 NUEVO — particiones y almacenamiento
`✅` (`observe-digital:585-591`):
- `/blackbox` (`mmcblk0p21`) **95 % lleno** (3 813 856 / 4 030 656 KiB) → confirma la nota
  de memoria «/blackbox lleno bloquea adb persistente».
- `/data` (`mmcblk0p22`) 14 %; `/blackbox/upgrade` (`mmcblk0p23`) 47 %;
  `/factory_data` (`mmcblk0p4`) 4 %; tmpfs `the third-party framework-runtime` 3 % (28/1024 KiB).
`✅` `/blackbox` tiene ~40 dirs `flightNNNN`; `persist.sys.boot_index=610` (`observe-ui-17:201`).

---

## 10. fmstatus del analógico (observación de una sesión)

`✅` `fmstatus-20261210-141644.log:1-5`: `temp_c=42 detected_std=NTSC transport=legacy
transport_why=m7-rate transport_state=stopped bytes_per_s=3 632 110 urbs_done=4475
urb_errors=0 usb_drops=0 ring_high_water=53472 m7_rate_hz=5 216 835 m7_busy_permille=902
dma_overruns=26 valid_fields=15 degraded_fields=4 published_fields=15 fields_per_s=7
published_per_s=5 color_locked=0 decoder_resyncs=26`.
`🟡` El campo `transport=legacy transport_why=m7-rate` es de **nuestro** registrador
(`fmstatus`), no del tercero; describe la ruta propia (legacy por tasa M7), con
`color_locked=0` y 26 resyncs → la toma propia aún era B/N y con huecos. Tras `:5` el
dispositivo dejó de responder a ADB (`adb: no devices`) → coherente con la saturación RT
durante el analógico.

---

## 11. Propiedades del sistema relevantes (NUEVO, de `observe-ui-17:154-205`)

`✅` Teclas físicas: `persist.gpio-keys.5d_key=6542`, `persist.gpio-keys.back_key=5764`.
`✅` USB/ADB: `persist.sys.usb.config=adb`, estado vivo
`rndis,mass_storage,bulk,acm,adb` (`device-access.log`); `dji.goggles.mode=released`.
`✅` Perfil del reproductor O4: `dji.player.version BuildAt:2026-10-19`,
`dji.recorder.version OMX Release 2026-10-19`. `persist.sys.timezone=GMT-5`.
`✅` Servicios DJI todos a `1` (agent, amt, arhome, audio, camera, charger, config_store,
dsp, gfsk_agent, glasses, interconnect, lte, media_player/server, network, sdrs_agent, sec,
sw_uav, system, upgrade, wlm). `dji.check_tombstone.completed=true`.

---

## 12. Contradicciones / avisos para otros frentes

- `🟡` **GNSS vs nuestro bringup:** si el Sparrow2 es también el GNSS, nuestro bringup
  (que para `dji_sdrs_agent` y pulsa `gpio0`) deja el GPS sin servicio; conviene tomar/soltar
  `gnss-control.lock` como hace el tercero para no chocar con el stack de GPS. (§3, §4)
- `🟡` **Energía/térmico:** `dji_mb_ctrl` escribe `pwm1` en el switch; antes de atribuir el
  PWM a «ventilador» hay que leer `duty_cycle/period` reales (no capturados). (§1.2)
- `✅` **Ventilador/reset no son del host de vídeo:** `gpio0`+UART+PM son del agente stock,
  no del host analógico (corrige cualquier suposición de que el host «resetea la radio»). (§3)
- `✅` **`/blackbox` 95 %**: planificar limpieza antes de cualquier prueba que escriba
  (adb.conf, bundles). (§9.3)
- `🟡` **Replicar UI:** el store `VFR1` + catálogo `goggles-ui.*` + sobre `_the third-party framework` dan una
  ruta para ajustes/avisos propios con aspecto nativo sin dibujar vistas EW sueltas. (§6, §7)

---

## Commits

| Hash | Asunto |
|---|---|
| (este commit) | `docs(logs): mineria completa de logs 20261210 (hw/IPC/GNSS/DUML/UI/RT/seguridad)` |
