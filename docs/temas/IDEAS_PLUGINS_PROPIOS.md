# Ideas y backlog de plugins propios (Fase 5)

> Backlog vivo de ideas de Felipe (2026-12-04) para plugins propios sobre la infraestructura de the third-party framework
> ya reversada. Cada idea lleva un juicio de factibilidad con la evidencia que tenemos:
> `✅ factible` (camino claro, software) · `🟡 plausible/parcial` (con condiciones o pendiente de
> verificar) · `❌ bloqueado` (muro de hardware). Nada aquí está construido salvo lo que diga.
> Toda prueba en hardware requiere root + aprobación explícita de Felipe (comandos presentados antes).

## 0. Base ya establecida (no repetir)
- **Conceptos básicos** (qué es un `.so`, plugin, instalar≠ejecutar): `CONCEPTOS_PLUGINS_THIRD-PARTY.md`.
- **Inyección sin firma:** añadir un `.so` a `run/preload/<svc>.list` NO requiere firma
  (`RE_ELF_SIGNATURE_FIRMA.md`, [[inyeccion-no-requiere-firma]]).
- **Patrón de plugin:** `RE_PLUGIN_FONT_ENGINE.md` (comandos + hooks GOT),
  `RE_PLUGIN_GOGGLES_UI.md` (API de menú/OSD exportada), y
  `RE_PLUGIN_ANALOG_VIDEO.md` (DSP propio, host dedicado, **plano DUSS**).
- **Portabilidad:** copiable a otra G3 mismo-modelo+build sin firma (`RE_INSTALADOR_SELLADO.md` §7).

## 1. Arquitectura: ¿dependemos de the third-party framework?
- **Instalar:** NO. Con root, instalar = copiar archivos; nuestro instalador propio es un script
  (`adb push` + colocar + editar el `.list`). Cero `the third-party framework-sealed-installer`/TEE.
- **Ejecutar:** hoy sí, **por elección** (el shim de the third-party framework carga nuestro `.so`). Es el camino corto.
- **Independencia total (Fase 5.1):** factible — reversamos cómo inyecta the third-party framework (service-wrapper + shim
  + override de init). Podríamos construir un **inyector propio**; único hueco: capturar el override
  de init (`/vendor/etc/init`, requiere la unidad). No es bloqueo, es trabajo.
- **Reformular plugins:** libertad total — la ABI está en claro (`include/pluginloader/*.h`); podemos
  reinterpretar la funcionalidad de los de DJI (no recompilar su fuente, pero sí reproducirla).

## 2. Hito 0 — "Hola Mundo" (BUILD ✅ / pendiente prueba en gafas)
Plugin mínimo en `framework/plugins/helloworld/` (`plugin.json` + `helloworld.c`): registra el comando
`the third-party framework-helloworld.ping` y una entrada de menú propia vía `the third-party framework_gui_native_menu_register_v1`. Objetivo:
**validar la cadena completa** (build NDK → copiar → `.list` → carga → aparece en UI) en la 2ª G3.

**✅ Compilado y validado (2026-12-04)** con el **NDK r25c** (`C:\Android\ndk\android-ndk-r25c`),
clang 14.0.7/`r450784d1` — **idéntico** al compilador de the third-party framework (verificado por `.comment` de
goggles-ui/font-engine/pluginloader/analog-video: misma cadena `Android (9352603, based on r450784d1)`).
Comando: `aarch64-linux-android28-clang -shared -fPIC -O2 -Wall -I <dump>/system/the third-party framework/include helloworld.c -o build/libthe third-party framework-helloworld.so`.
Artefacto: `framework/plugins/helloworld/build/libthe third-party framework-helloworld.so` (7.672 B; carpeta `build/` ignorada).
ELF verificado (`llvm-readelf`): `AArch64` `DYN`; `NEEDED = libdl.so, libc.so`; `INIT_ARRAY` = 1 entrada
(= constructor `helloworld_start`, lo que dispara el shim); `pluginloader_connect`/`register_command`/`run`
quedan **U** (sin definir) → se resuelven en runtime por `RTLD_DEFAULT` dentro de `dji_glasses`, igual que
font-engine; `dlsym`/`pthread_create`/`snprintf` resuelven de libc.

**Siguiente (🟡 requiere aprobación + gafas):** preparar los comandos exactos de instalación por ADB
(push a `lib/plugins/the third-party framework-helloworld/`, manifiesto, añadir al `run/preload/dji-glasses.list`, reiniciar
el servicio) **con backup del `.list` original**, y probar en la 2ª G3. Sin probar en hardware aún.

---

## 3. Salida de vídeo por USB a máxima bitrate (idea prioritaria de Felipe)
**Meta:** sacar el vídeo que reciben las gafas por USB, idealmente sin compresión y con mínima latencia.
- `🟡 Factible con matices.` El punto de captura natural es el **frame ya decodificado** (tap del
  framebuffer / del plano **DUSS** — `duss_hal_display_push_frame`, visto en analog-video). Un plugin
  puede engancharse ahí y copiar los frames.
- **Muro real = ancho de banda USB, no software.** Sin compresión, 1080p60 ≈ 3 Gbit/s → **imposible por
  USB2 (~480 Mbit/s)**; incluso 720p crudo excede. Opciones realistas: (a) resolución/fps reducidos
  crudos, (b) compresión ligera/rápida (MJPEG o el encoder HW que ya usa analog-video, `spawn_venc`),
  (c) comprobar si el USB de las gafas negocia USB3. "Como llega de la unidad" = la unidad manda
  comprimido; el tap de menor latencia es el framebuffer post-decode en las gafas.
- **Pendiente verificar 🟡:** formato/stride del framebuffer, clase USB disponible para streaming
  (hoy la composición es `rndis,mass_storage,bulk,acm,adb`; habría que exponer un bulk/UVC).
- **Keystone compartido:** esto es el primitivo "**tap de frames de salida**" que también habilita #6.

## 4. Enviar vídeo A las gafas (inyectar vídeo para mostrar)
**Meta:** mostrar vídeo propio en la pantalla de las gafas (hay código abierto por ahí que adaptar).
- `✅ Factible.` analog-video demuestra el camino: **empujar frames al plano DUSS**
  (`duss_hal_display_push_frame`) + capas `row_canvas_v3`. Un plugin "player" decodifica (Android tiene
  códecs, o nuestro decode) y empuja frames.
- **Incorporar código abierto:** envolverlo como plugin (constructor → hilo → produce frames → push al
  plano). El reto es el pegamento (formato de frame, sincronización), no el acceso.
- **Keystone compartido:** primitivo "**push de frames de entrada**" (también sirve para #8).

## 5. Retrocompatibilidad con Caddx Vista / unidades viejas
**Meta:** que las G3 hablen con una Caddx Vista (u otras air units antiguas).
- **Aclaración:** la Vista es **digital** (OcuSync O1/O2), NO analógica — el path analógico de las gafas
  no aplica aquí; es cuestión de **generación de radio** (ver [`EXTENSION_O4_V2.md`](EXTENSION_O4_V2.md)).
- `🟡 Más plausible que O4→V2` porque es la dirección **fácil**: gafa **nueva** (G3) ← unidad **vieja**
  (Vista) = compat *hacia atrás*. Depende de si el baseband de la G3 (`sparrow2`/`za530`/"pigeon")
  soporta OcuSync antiguo. Si lo soporta, podría ser desbloqueo por firmware; si no, muro de hardware.
- **Pendiente:** reversar el subsistema de transmisión de la G3 (target nuevo, fuera del dump de the third-party framework).

## 6. Vídeo sobre WiFi
**Meta:** sacar el vídeo por WiFi en vez de/además de USB.
- `✅ Factible (software).` Las gafas son Android con WiFi. Reusa el keystone #3 (tap de frames) y los
  manda por red (RTSP/UDP/WebRTC). Latencia mayor que USB pero sin límite de cable.
- **Pendiente:** encoder (el HW `spawn_venc` o software) + stack de red; y no saturar la CPU/latencia.

## 7. ELRS: programar y transmitir headtracker por ELRS
**Meta:** que las gafas manden los canales del headtracker por un enlace ExpressLRS.
- `🟡 Parcial.` Las gafas tienen **headtracker (IMU)** cuyos datos un plugin puede leer. Pero **no traen
  radio ELRS**: haría falta un **módulo ELRS externo** conectado (USB/UART). El plugin leería el
  headtracker → emitiría canales por USB-serial (CRSF) a ese módulo.
- "Programar ELRS" (configurar el módulo) es otra cosa, vía su propio protocolo.
- **Pendiente:** localizar la fuente del headtracker (¿comando goggles-ui? ¿sensor Android?) y exponer
  un puerto serie USB. Requiere hardware externo.

## 8. Reproducir vídeos 3D
**Meta:** reproducir ficheros de vídeo 3D (estereoscópico) en las gafas.
- `✅ Factible.` Las gafas son estéreo (dos paneles). Reusa el keystone #4 (push de frames): un player
  que decodifica un fichero SBS/OU local y renderiza por-ojo al plano de display.
- **Pendiente:** cómo direccionar cada ojo en el plano DUSS (¿dos capas/regiones?); verificar en vivo.

## 9. Grabar con dos unidades a la vez
**Meta:** grabar de dos fuentes simultáneamente.
- **Dos enlaces digitales O4 a la vez:** `❌ probable muro de hardware` — el front-end RF suele manejar
  **un** enlace a la vez.
- **Digital + analógico a la vez:** `🟡 plausible` — hay **dos pipelines distintos** (el O4 stock y el
  módulo analógico de `analog-video`). Grabar ambos en paralelo podría ser viable si no comparten un
  recurso exclusivo. A verificar.
- **Pendiente:** confirmar si los dos pipelines pueden correr y escribirse a la vez.

---

## 10. Observación transversal: el "keystone" de frames
Las ideas #3, #4, #6 y #8 giran todas alrededor de **acceso a frames**: *sacar* los frames de salida
(tap del plano DUSS/framebuffer) o *meter* frames propios (push al plano DUSS). analog-video ya nos dio
ambas mitades (`duss_hal_display_push_frame`, capas `row_canvas_v3`, memoria de sesión compartida).
**Construir primero ese primitivo de I/O de frames** desbloquea cuatro ideas de golpe — es el mejor
segundo objetivo tras el hola-mundo.

## 11. Orden sugerido
1. **Hola-mundo** (§2) — validar la cadena. *(en curso)*
2. **Primitivo de frames** (§10) — tap + push al plano DUSS.
3. Sobre él: **salida USB/WiFi** (#3/#6) y **player / vídeo a gafas / 3D** (#4/#8).
4. **Inyector propio** independiente de the third-party framework (Fase 5.1, necesita capturar el init override).
5. Investigaciones RF (parkeadas): **Caddx Vista→G3** (#5) y [`EXTENSION_O4_V2.md`](EXTENSION_O4_V2.md); **ELRS** (#7, hardware externo).
