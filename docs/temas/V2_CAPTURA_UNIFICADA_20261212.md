# V2 — Captura unificada en vivo (2026-12-12)

> Sesión transversal del coordinador sobre **nuestra** unidad limpia con v2 (`e3t_zv902`, build 38460).
> Ejecuta el plan de `V2_ANALISIS_PLAN.md` §7. Evidencia en `captures/v2-unified-20261212/` (ignorada).
> Certeza: ✅ Confirmado · 🟡 Hipótesis/Parcial · ❌ Descartado.

## Qué se capturó
| Carpeta | Contenido |
|---|---|
| `pasivo/` | logcat completo, dmesg, procesos e hilos con prioridades, `var/log` (12 logs), listados de `run/`, `var/state`, almacenamiento y sockets. Sin señal analógica. |
| `vivo/00-antes.txt`, `30-despues.txt` | propiedades `*analog*`, `run/`, estado de decodificador y DVR, carpeta de sesión, archivos DVR. |
| `vivo/10-logcat-vivo.txt` | logcat de todos los buffers en continuo durante la sesión (73.691 líneas). |
| `vivo/11-linea-de-tiempo.txt` | 106 muestras de `analog-decoder.status`, `analog-dvr.status`, propiedades, procesos y carpeta de sesión. |
| `vivo/20-logs-tras-bloqueo/`, `40-logs-despues/` | `var/log` tras el bloqueo y al final. |
| `vivo/41-dmesg-despues.txt` | dmesg al final. |
| `vivo/50-dvr/ANALOG/` | 3 grabaciones de `/mnt/media_rw/sdcard0/DCIM/ANALOG/`. |

Fuente: dron con VTX en R7 (5880 MHz), PAL. Observadores a prioridad normal por ADB.

## Hallazgos
- ✅ **Ruta real de las grabaciones:** `/mnt/media_rw/sdcard0/DCIM/ANALOG/VISR_NNNN_UNPROCESSED.mp4`.
  `VISR_0003` (esta sesión): 6.213.998 B, 511 frames, sha256 `376171f8a8baa4ecabb565ff7702a5e06c8720130810e810aa2ba2904b089c95`.
- ✅ **Adquisición:** de `standard=undecided` a `PAL-625/50`, 288 líneas activas. Entre selección de
  fuente e imagen pasan ~17 s (`start-request` → `start-video` en `analog-session.log`).
- ✅ **Ritmo normal del decodificador:** 12.000–15.000 líneas/s (nominal PAL 15.625).
- ✅ **Bloqueo de imagen en la primera entrada.** Tras grabar (01:06:33–01:06:51), el ritmo cae a
  4.700–9.700 líneas/s; parón de 8 s (01:07:09–01:07:17) y parón total desde 01:07:25 hasta la salida
  manual (01:07:43). Ningún proceso cae: mismos PID, `stop=requested`, códigos 0. El lector reporta
  `lost=40`. Contadores de fallo del DVR en 0. Sin tombstones.
- ✅ **Segunda entrada sin bloqueo total:** 90 s de vídeo, `lost=5`. Hubo una caída puntual del ritmo
  (439 líneas/s hacia 01:09:41–01:09:44) que se recuperó sola. No se grabó en esta entrada.
- ✅ **El ajuste de OSD del DVR es una propiedad viva:** `dji.analog.dvr.osd` pasó 1→0→1 durante el
  recorrido del menú.
- ✅ **El menú deja rastro en `goggles-ui.log`** (+128 líneas: `stock settings group refreshed`,
  `command cache refreshed`). `events.ndjson` no cambió.
- 🟡 **Causa del bloqueo sin identificar.** Coincide con el fin de la grabación, pero hay un factor de
  confusión: los observadores cargaban el equipo (logcat ~300 líneas/s por ADB) y la carga ya era
  alta antes de arrancarlos (load average 15). Con el analógico activo el muestreo cayó de 1 muestra
  cada 2 s a 1 cada 9–18 s, así que las horas tienen ±10 s.

## Pasadas con un solo registrador (misma secuencia, decisión de Felipe)
Tras el bloqueo se cambió el método: **la misma secuencia fija, un registrador distinto por pasada**.
Secuencia: entrar en R7 y esperar 30 s · REC ~20 s · menú a ritmo normal y OSD del DVR off/on ·
R6 10 s y vuelta a R7 · apagar/encender el dron · salir. Tras cada pasada se recogen `var/log`,
dmesg y la grabación nueva.

| Pasada | Carpeta | Registrador | Resultado |
|---|---|---|---|
| 1 | `p1-estado/` | `analog-decoder.status` + `analog-dvr.status`, 1/s | 109 muestras, hueco máx. 6 s. Sin anomalías visibles. |
| 2 | `p2-logcat/` | logcat `-b all` en directo | 50.736 líneas. Sin anomalías visibles. |
| 3 | `p3-procesos/` | `top` + hilos de `the third-party framework-analog-host`/`dji_glasses`, cada 5 s | 28 muestras. Sin anomalías visibles. |
| 4 | `p4-menu-rapido-estado/` | como la 1, con **menú rápido** | 115 muestras. **No se trabó.** |

- ✅ **Grabaciones DVR de v2:** HEVC 640×288, 50 fps, ~4,04 Mb/s, SAR 3:5 (DAR 4:3).
  `VISR_0004` 562 frames/11,24 s; `VISR_0005` 345/6,90 s; `VISR_0006` 405/8,10 s. Contadores de
  fallo (`gaps`, `frames_dropped`, `aus_lost`, `enc_restarts`) en 0 en todas.
- ✅ **CPU con vídeo analógico** (pasada 3): en reposo 77–87 % libre; cargando el analógico 32–52 %
  (`dji_media_server`); con vídeo **0,2–1 % libre en los picos**. `the third-party framework-analog-host --reader` consume
  53–63 % del total (~1,8 de 4 núcleos): tres hilos a `rtprio 2` (~43 % de un núcleo cada uno) y uno a
  `rtprio 49`. La carga promedio (16–22) no refleja CPU saturada en reposo, sino hilos en cola.
- ✅ **`ew_gui_thread` de `dji_glasses` corre a `rtprio 2`**, la misma prioridad RT que los tres hilos
  de trabajo del decodificador (~38 % de un núcleo con el menú a ritmo normal).
- ❌ **Descartado: "el menú rápido solo traba el vídeo".** La pasada 4 no se trabó.
- 🟡 **El bloqueo original se atribuye en parte a la captura:** ocurrió con dos observadores pesados a
  la vez (logcat en directo + sondeo con `ps` y `getprop`) y no se reprodujo con uno liviano.
- ❌ **`lines` de `analog-decoder.status` no detecta congelamientos:** se queda quieto en ventanas de
  4–31 s (también en la pasada 1, a ritmo normal) sin que la imagen se congele. `lost` del lector
  por sesión: 5, 40, 70 y 119.
- ❌ **Captura USB por `usbmon`: no viable** (sin `debugfs`/`usbmon` en el kernel). Ya constaba en
  `SEALED_OBJECT_RE.md` (2026-12-10); se volvió a comprobar por error.
- ❌ **Sonda IQ (`s2_iq_probe.py`) fuera de este plan:** toma el control del módem (carga firmware,
  escribe registros); no puede observar el analógico de v2 en marcha.

## Pendiente
- **Flujo receptor→decodificador durante el vídeo** (USB interno, `--interface 7 --endpoint 0x88`):
  nunca capturado. Única vía: respaldo frida (`Capture-FridaBuffer.ps1`, sin probar en hardware).
  Riesgo: con 0–1 % de CPU libre es probable que corte el vídeo de esa entrada; las trazas 2 y 3 del
  2026-12-10 rompieron el arranque del analógico (sin daño persistente).
- Minar `p2-logcat/logcat.txt` contra los tiempos de `p1-estado/estado.txt` (retardo REC→grabación,
  cambio de canal, pérdida de señal).
- Analizar `VISR_0003`–`VISR_0006` (SEI, frames) con el método de `V2_DVR_ANALISIS.md`.
- Explicar por qué `lines` se detiene con el menú abierto.

## Commits
| Hash | Asunto |
|---|---|
| `15a3225` | docs(v2): captura unificada en vivo; bloqueo de imagen tras grabar |
| (este) | docs(v2): cuatro pasadas con un registrador; CPU con analógico; menú rápido no traba |
