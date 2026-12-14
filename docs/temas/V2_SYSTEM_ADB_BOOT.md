# V2 — Frente `v2-system-adb-boot` (Fase 1, análisis estático)

> Bitácora del frente **v2-system-adb-boot** del plan [`V2_ANALISIS_PLAN.md`](V2_ANALISIS_PLAN.md).
> Alcance: cadena de arranque, preload/shim, watchdog/ADB (persistencia y cierre), security/unlock,
> crypto/install y upgrade-guard del framework V2 (core 0.3.243), con v1 (core 0.3.239) solo como
> contraste. Análisis **estático**: no se tocó hardware ni se usó adb.
> Rigor: `✅ Confirmado` (ruta/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.
>
> **Fuente de verdad (desde 2026-12-12):** `captures/clean-v2-20261212/` (ignorado), nuestra unidad con
> nuestra v2: `tree/` = `/blackbox/system/the third-party framework`, `cv2/run/` = instantánea de `run/`, `cv2/proc/` = maps,
> `cv2/meta/` = ps/mount/`ls -lRZ`/uname. Manifiesto: [`clean-v2-20261212.manifest.txt`](clean-v2-20261212.manifest.txt).
> Contraste: tercero = `captures/framework-V2/`; v1 = `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/`.
> Proyecto Ghidra exclusivo del frente: `captures/ghidra-v2-system/` (ignorado; logs en `out/`).
> En esta bitácora **no** se transcriben `boot_id`, `bulk.token`, `device.id`, `getprop` ni seriales.

## 0. Punto de partida: qué cambió realmente en el sistema de v1 a v2  `✅`

Diff por sha256 de `bin sbin libexec lib etc share include` (325 ficheros en cada árbol) y de los
artefactos de `/vendor`:

- `✅ /vendor idéntico byte a byte`: `libthe third-party framework-boot-prep-a7aee21c….so`, `libthe third-party framework-gui-boot-1c163e69….so`,
  `the third-party framework-gui.json` (`a5176ce9…`), `the third-party framework-default.prop.stock` (`4f9f2793…`) y `vendor/default.prop`
  (`acfbe372…`, con la línea `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`) son iguales en v1 y v2.
  ⇒ El gancho de arranque de v2 es **el mismo** que el de v1.
- `✅ Componentes de sistema que NO cambian` (mismo sha256 en v1 y v2): `the third-party framework-device-access`
  (`949b572c…`), `the third-party framework-upgrade-guard` (`56cd904f…`), `lib/libthe third-party framework-upgrade-guard.so` (`417f6732…`),
  `the third-party framework-upgrade-launcher` (`91befda3…`), `the third-party framework-removal` (`88f36c65…`), `libpluginloader-shim.so`
  (`2738e2b2…`), `pluginloader-service-wrapper` (`89d2dd8e…`), `pluginloader-elf-signature`
  (`32691e01…`), `the third-party framework-security` (`49934e30…`), `pluginloader-mount` (`19e63fe1…`),
  `the third-party framework-boot-handoff` (`7cfb591e…`), `share/gui-boot/*.so` (= los de `/vendor`).
- `✅ Componentes de sistema que SÍ cambian`: `sbin/pluginloaderd` (mismo tamaño 135 368 B,
  `c07fed1b…` → `230b5a21…`), `libexec/pluginloader-boot` (script, 6 408 → 8 590 B) y
  `libexec/the third-party framework-gui-files` (27 384 → 34 480 B), además de `share/core/version` (0.3.239 → 0.3.243).
- Resto de diferencias (fuera de este frente): plugins (`libgoggles_ui.so`, `libanalog_*`,
  `libfont_engine.so`, `the third-party framework-analog-host`, `the third-party framework-pip-camera`, sus `plugin.json`/`runtime.plan`),
  configuración de UI y `etc/bulk.token` (secreto por unidad; no se transcribe).
- `✅ etc/adb.conf` **existe en nuestra v2 limpia (`persistent=1`) y no existe en `framework-V2`**: la
  unidad del tercero no tenía ADB persistente (se entró congelando el watchdog). Ver §2.
- `✅` Con el volcado limpio, scripts de arranque y configuración de sistema iguales en v1 y v2 (`cmp`):
  `pluginloader-gui-boot`, `the third-party framework-core-restart`, `pluginloader-lifecycle`, `-service-manager`,
  `-shim-manager`, `-module-manager`, `the third-party framework-upgrade-guard`, `the third-party framework-removal`,
  `modules.d/10-bulk.control`, `etc/boot-entry`, `etc/boot-permissive-pa`, `etc/security.conf`,
  `etc/pc-link-install.capability`.

## 1. Cadena de arranque v2  `✅`

- `✅ El camino activo es gui-v1, igual que en v1.` `tree/etc/boot-entry` = `gui-v1` (idéntico en v1).
  Con él, la entrada real es `libexec/pluginloader-gui-boot` (sha256 `2e7afd6d…`, **idéntico a v1**),
  invocado por la librería de `/vendor` cuando arranca `dji_glasses` (adopción de GUI). Evidencia de
  ejecución en nuestra unidad: `tree/var/log/gui-boot.log` → `runtime-prepare code=0` → `phase=begin
  t≈11.6` → `plans-ready t≈22.7` → `capture-ready` → `gui-adopted t≈23.8` → JSON de device-access
  `{"persistent":true,…,"authorized":true}` → `usb-ready t≈25.7`.
- `✅ Orden en pluginloader-gui-boot` (script, `set -eu`): lanza `pluginloaderd` si no corre →
  `pluginloader-lifecycle prepare-boot` (con `nice -n 10`) → `service-manager capture dji-glasses` →
  publica `run/gui-<boot>-<pid>.ready` y espera `.loaded` (≤10 s, 200×50 ms; lo crea el shim dentro de
  `dji_glasses`) → reinicia los servicios con `run/preload/<rol>.list` no vacío (para
  `dji-media-server` para antes `dji_camera3`) → **`the third-party framework-device-access boot`** → arranca los módulos de
  `run/preload/modules.list` → escribe **`run/gui-adopted`** (`<boot_id>\n<pid>`) → borra
  `var/recovery/boot-attempts` → limpia `var/state/reboot-required` si es de otro arranque → si
  existe `/blackbox/system/the third-party framework-update/active`, llama a `the third-party framework-update/recover health`.
- `✅ Consecuencia de orden para ADB:` `the third-party framework-device-access boot` corre **antes** de escribir
  `run/gui-adopted`, y el watchdog solo se activa cuando `gui-adopted` contiene el `boot_id` actual
  (§2). El flag de sesión ya está sellado cuando el watchdog empieza a vigilar.
- `🟡 Fallo silencioso posible:` con `set -e`, si `the third-party framework-device-access boot` (o cualquier paso previo)
  devuelve ≠0, el script sale **sin escribir `gui-adopted`** ⇒ el watchdog no se activa y los módulos
  (`bulk`, `log-tcp`) no arrancan. No observado en nuestra unidad (log completo hasta `usb-ready`).
- `✅ pluginloader-boot es el camino retirado.` El propio `pluginloader-gui-boot` lo dice
  ("This counter belongs only to the retired service-restart boot path") y nuestra unidad no tiene
  `var/log/handoff.log` (lo escribiría `the third-party framework-boot-handoff`) ni `var/recovery/{safe-mode,boot-attempts}`
  (`tree/var/recovery/` vacío). ⇒ En gui-v1 **no** aplica el contador `boot-attempts > 2 → safe-mode`
  de la receta v1 (`RE_WATCHDOG_BOOT_PERSISTENCIA.md` §5/§8); ese gate es del camino antiguo.
- `✅ Único cambio v1→v2 en pluginloader-boot` (diff completo, script retirado): función
  `aircraft_link_live()` — si el proceso del servicio tiene un hilo `WL_strm_to_vdec` o
  `WL_prot_recv_ta` (enlace con aeronave vivo), **no reinicia** el servicio para inyectar el preload,
  solo `start`, y lo registra en `boot.log` ("deferring preload restart"). Motivo en comentario: un
  restart con enlace vivo deja al media server con temporización por defecto (25 fps en vez de 50 en
  O4). Afecta al camino retirado; `pluginloader-gui-boot` (activo) **no** tiene ese guard.
- `✅ Upgrade-guard activo al arrancar:` `tree/var/log/boot.log` = `bind mount OK:
  …/libexec/the third-party framework-upgrade-launcher -> /system/bin/dji_upgrade` + `DJI update protection active;
  uninstall the third-party framework and reboot before updating DJI firmware`. Detalle en §4.

## 2. Watchdog ADB y persistencia en v2  `✅`

- `✅ pluginloaderd v2 = v1 en código.` Mismos 179 símbolos con **mismas direcciones y tamaños**
  (`llvm-nm -S`; única diferencia: el objeto de datos `pl_json_escape.hex` se desplaza 0x462e→0x4668).
  Desensamblado completo (`llvm-objdump -d`, 22 885 líneas) **idéntico** una vez normalizados los
  `lo12` de `adrp/add` que apuntan a cadenas; las cadenas solo cambian en `0.3.239`→`0.3.243` (y el
  JSON `{"protocol":1,"loader_abi":1,"version":…}`). ⇒ El watchdog `aw_run`, `va_read`, la caza de
  SSH y el servicio de comandos son **los de v1**. La diferencia de sha256 es solo de versión/layout.
- `✅ va_read (pluginloaderd @0x12098, Ghidra `out/pld_v2_aw.log` + `llvm-objdump`)` exige del flag
  `/dev/.the third-party framework_adb_authorized`: regular (`st_mode & 0xf000 == 0x8000`), **propietario uid 0**
  (`ldr w9,[sp,#32]; cbnz` = `st_uid` en el `struct stat` de bionic arm64, buffer en `sp+8`),
  **sin permisos de grupo/otros** (`st_mode & 0x3f == 0`), `st_size == 42` y contenido
  `VA1 <boot_id_actual> <0|1>`. Devuelve `-2` si no existe, `-1` si inválido, si no el estado.
  El `va_read` de `the third-party framework-device-access` (`@0x366c`) hace las mismas comprobaciones (`[sp,#24]`
  tipo, `[sp,#32]` uid). **Corrige** `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §2, que leyó el campo
  `st_mode==0` de Ghidra como "sin bits especiales": Ghidra aplica el layout de glibc y ese campo
  es en realidad `st_uid`.
- `✅ aw_run (@0x111210)`: bucle ~1 s; inactivo hasta que `run/gui-adopted` contenga el `boot_id`
  actual. Si ve el token `adb` en `sys.usb.config`/`sys.usb.state`, toma `/dev/.the third-party framework_usb_transition`
  (`flock(LOCK_EX|LOCK_NB)`, mismas exigencias uid 0/0600) y **solo si `va_read != 1`**: si
  `init.svc.setup_usb` ya está `running/restarting` espera; si no, `ctl.start setup_usb`
  ("unauthorized ADB restore attempt=%d"). Con `va_read == 1` no hace nada.
- `✅ Límite de intentos:` como mucho **3 restauraciones por ventana de 60 s** (contador reiniciado
  cuando `now - t0 > 59`); al 4.º en la misma ventana pasa a `aw_phase=4` y deja de actuar hasta que
  la ventana caduca. `🟡` Implica huecos de hasta ~60 s sin reversión tras 3 intentos seguidos; no
  verificado en vivo y no se propone como método.
- `✅ Una vez lanzada una restauración (bVar3=true)` el bucle ya **no vuelve a mirar el flag**: espera
  a ver stock (`rndis,mass_storage,bulk,acm` + `setup_usb stopped`) o 15 s ("restore failed").
- `✅ Por qué en nuestra unidad ADB persiste y en la del tercero "se cierra solo"` — es **estado, no
  código** (binarios idénticos):
  - Nuestra v2: `tree/etc/adb.conf` = `persistent=1` ⇒ `the third-party framework-device-access boot` (§1, flag ausente en
    tmpfs → `read_persistent()`=1) sella `VA1 <boot_id> 1` y aplica `…,acm,adb`; el watchdog, que se
    activa después, ve `va_read==1` y no actúa. Evidencia: `tree/var/log/device-access.log` (dos
    arranques `context=u:r:dji_services:s0` con `set sys.usb.config=rndis,mass_storage,bulk,acm,adb
    rc=0 … result=0`) y `gui-boot.log` (`"persistent":true,"authorized":true`).
  - Tercero (`framework-V2`): **no hay `etc/adb.conf`** ⇒ el boot sella `VA1 <boot_id> 0` y deja
    stock. Cualquier ADB abierto después por fuera de `the third-party framework-device-access` (ventana DUML de toolya)
    lo detecta el watchdog en ≤1 s y lo revierte con `ctl.start setup_usb`.
  - `✅ Explica el "flag válido no basta" de SESION_ADB_FRAMEWORK_V2_20261211.md §1` sin contradecir el
    código: para escribir el flag hace falta ADB, pero en ese ≤1 s el watchdog ya ha disparado la
    restauración, y en esa fase no vuelve a leer el flag ⇒ ADB cae a los ~2 s aunque el flag ya sea
    válido. Es una **carrera**, no una validación extra.
- `✅ the third-party framework-device-access` (sha256 `949b572c…`) es idéntico a v1: vale el análisis de
  `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §3 (rama `boot`, `read_persistent` con `strstr`, gate de
  capacidad USB por init.rc), con la corrección de uid de arriba.

## 3. En nuestra unidad el watchdog **no llega a armarse** (gui-boot aborta en `bulk`)  `✅`

- `✅ Falta run/gui-adopted.` `cv2/run/run-ls-RZ.txt` no lo lista (sí `control.sock`, `preload/`,
  `services/`, `upgrade-guard.*`, `bulk.status`). `tree/var/log/gui-boot.log` termina en
  `phase=usb-ready t=25.65`: **no** hay `module-bulk-ready`, `module-log-tcp-ready` ni `complete
  original GUI=…`. `cv2/meta/ps.txt` no tiene `pluginloader-bulk` ni `pluginloader-log-tcp`.
- `✅ Causa:` `cv2/run/bulk.status` = `state=token-error result=6`; `tree/var/log/bulk.log` = `bulk
  token is missing or too short` (dos arranques). `etc/bulk.token` no existe en nuestra unidad. Lo
  genera el `postinst` de `pluginloader-bulk` (`tree/var/opkg/info/pluginloader-bulk.postinst` l.8-12:
  24 B de `/dev/urandom` en base64, `chmod 0600`, solo si falta). Nuestra instalación por copia no
  ejecuta `postinst` ⇒ sin token. `10-bulk.control start` falla → `pluginloader-module-manager start
  bulk` ≠0 → `pluginloader-gui-boot` (`set -eu`) **sale** antes de escribir `run/gui-adopted`.
- `✅ Consecuencias en nuestra unidad` (todas derivadas del script, §1): el watchdog `aw_run` queda en
  espera indefinida (sin `gui-adopted` con el `boot_id` actual no vigila ADB **ni caza SSH**);
  `log-tcp` no arranca aunque esté en `var/state/enabled/` y `modules.list`; no se limpia
  `var/state/reboot-required`; no se llama a `the third-party framework-update/recover health`. Los preloads de
  `dji_glasses` sí están aplicados (pasos previos a `device-access boot`).
- `✅ Contraste tercero` (`framework-V2/.../the third-party framework/`): `run/gui-adopted` **existe**, `gui-boot.log` llega a
  `module-bulk-ready` → `module-log-tcp-ready` → `complete original GUI=978/979`, `run/bulk.status`
  `state=ready result=0`. ⇒ allí el watchdog **sí** está armado.
- `✅ Respuesta completa a "por qué allí se cierra solo y aquí no"` (corrige el matiz de §2):
  | | Nuestra v2 limpia | Tercero |
  |---|---|---|
  | `etc/adb.conf` | `persistent=1` → flag `VA1 … 1` | ausente → flag `VA1 … 0`, boot deja stock (`device-access.log`: `usb already target config=rndis,mass_storage,bulk,acm`) |
  | `etc/bulk.token` | ausente → gui-boot aborta | presente → gui-boot completo |
  | `run/gui-adopted` | **no** → watchdog inactivo | sí → watchdog armado |
  | ADB abierto fuera de device-access | no se revierte | se revierte en ≤1 s |
  Hay **dos** razones independientes en nuestra unidad. `🟡 Previsión:` si se corrige el token
  (frente v2-plugins), el watchdog se armará; ADB seguirá persistente por `adb.conf`, pero una
  entrada **temporal** por toolya sin pasar por `the third-party framework-device-access` volverá a cerrarse sola.

## 4. Gancho `/vendor` (gui-v1): carga y safe-boot  `✅`

- `✅ Carga:` `ro.boot.json=/vendor/lib64/the third-party framework-gui.json` (`framework-V2/vendor/default.prop` l.11); el
  JSON añade `self_lib` = `libthe third-party framework-gui-boot-1c163e69….so` a `dji_glasses` (l.657; mecanismo ya
  documentado en `02_CONOCIMIENTO_CONFIRMADO.md`). Maps vivos (`cv2/proc/978.maps`): `dji_glasses`
  mapea esa lib de `/vendor` + `libpluginloader-shim.so` y `libpluginloader.so` **desde
  `/blackbox/system/the third-party framework/lib/`** (no hay bind-mount sobre `/vendor/lib64/libpluginloader-shim.so`
  en `cv2/meta/mount.txt`) + goggles-ui, analog-video y font-engine (= `run/preload/dji-glasses.list`).
  `pluginloaderd` (2097) no mapea `.so` de the third-party framework; `the third-party framework-analog-host --serve` (3037) mapea
  `libpluginloader` + `libanalog_loader` + `libanalog_video` + `memfd:the third-party framework-session-control`.
- `✅ safe_boot() (@0x1039f0, Ghidra `out/guiboot.log`)`: al entrar `dji_glasses`, la lib lee el
  botón **Back**: primero `/sys/kernel/debug/gpio` (línea `|back_key) in lo … IRQ ACTIVE LOW` =
  pulsado), luego el dispositivo de entrada `gpio_keys` (`ioctl EVIOCGKEY`, bit 158 = `KEY_BACK`). Si
  está pulsado ⇒ **safe boot: GUI stock, sin cargar the third-party framework** ("safe boot selected before protected
  loading"). Solo si **no** se puede leer el botón, usa el fichero `THIRD-PARTY_SAFE_BOOT` en la raíz de la
  SD (`/mnt/media_rw/sdcard0` o `/storage/sdcard0`); si tampoco, "recovery input unavailable; skipping
  this boot".
- `✅ gui_entry:` `var/recovery/safe-mode`, si existe, es de **un solo uso** (`unlink` + "one-shot safe
  mode consumed"). Además respeta `/blackbox/system/bootstrap/recovery-active` y
  `/blackbox/system/the third-party framework-update/active` ("update recovery owns this startup; leaving stock GUI") y
  crea el marcador `/dev/.the third-party framework_update_guard_v1`.
- `✅ Implicación operativa:` mantener **Back pulsado al encender** arranca la GUI stock sin the third-party framework; en
  ese arranque no corre `pluginloader-gui-boot` ⇒ tampoco `the third-party framework-device-access boot` (USB stock,
  sin ADB persistente). Es la vía de recuperación sin herramientas si un plugin impide arrancar la
  GUI. El `/vendor` es idéntico en v1 y v2 (§0) ⇒ vale para ambas. `🟡` No probado en hardware.

## 5. Revisión de la evidencia previa (§3c del plan) — qué ya está respondido  `✅`

Revisadas **antes** de marcar pendientes (coordinador, §3c). Todo en `captures/` (ignorado); aquí
solo rutas y hechos.

- `✅ enter-adb-20261211-11*/` (unidad del tercero, fw 1600, sin `adb.conf`): `_enter.log` muestra el
  flag sellado correctamente (`[seal] size=42`, `flag=VA1 <boot_id> 1`) y ADB **caído en t=2s**
  (`[probe t=2s] no devices`), con `pluginloaderd` vivo. **Confirma la carrera de §2/§3**: sellar el
  flag no retiene ADB si el watchdog ya disparó la reversión; `enter-frozen-*` es la vía que sí
  retiene (congelar el watchdog). ⇒ Ya respondido, sin captura nueva.
- `✅ coldtest-persist-20261204-17*/` y `adb-persist-0*/` (v1, 2026-12-04): `device-access-log-tail.txt`
  registra varios `action=boot … set sys.usb.config=…,adb rc=0 … result=0` ⇒ `the third-party framework-device-access
  boot` **sí** aplica ADB persistente. El `verdict.txt=FAIL` es un **artefacto de medición** (el
  lector de composición del PC solo vio los nombres de interfaz WINUSB/libusb, no el token `adb`,
  pese a `adb devices` = `device` y `logShowsBootResult0=True`). Coincide con
  `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §7 (observación del host / re-enumeración, no lógica del
  firmware). `adb-persist-05/onsight.log` confirma el flag `VA1 … 1` escrito y persistido. ⇒ Ya
  respondido con evidencia; la receta de persistencia (`adb.conf=persistent=1`) está validada por el
  log del dispositivo, no solo por el host.
- `🟡 the third-party framework-opera-20261203-05/` (app de PC instalando: frida/mitm/procmon/pcap USB): pertenece a la
  cadena **crypto/install** de mi alcance; aún no abierta en detalle. La describe
  `RE_INSTALADOR_SELLADO.md`. Se deja para una pasada específica de install/sealed, no para Fase 2 de
  HW.
- `🟡 session-2026112*/`, `dji-originalfirm-install*/`: sesiones frida / instalación de firmware stock;
  tocan removal/upgrade-guard y la vía a stock, ya cubiertos estáticamente en §4 y en
  `dji-assistant-firmware-safe-stock`. No requieren captura nueva para los hallazgos actuales.

### Qué queda para Fase 2 (captura viva) — y qué NO
- `✅ Ya respondido con evidencia existente (NO necesita HW nuevo):` identidad de `pluginloaderd`
  v1/v2; lógica de `va_read`/`aw_run`/`the third-party framework-device-access boot`; por qué ADB persiste aquí y se
  cierra solo en el tercero (adb.conf + token + carrera); safe-boot por botón Back; cadena gui-v1.
- `🟡 Necesita captura viva (Fase 2), acotado:` (1) **confirmar** que al generar `etc/bulk.token` en
  la instalación limpia, `pluginloader-gui-boot` completa, escribe `run/gui-adopted` y el watchdog
  pasa a vigilar (y entonces una entrada temporal por toolya se cierra sola) — es una predicción, no
  observado; (2) rango temporal exacto en que el watchdog revierte una entrada temporal (los ~2s de
  `enter-adb-*` lo sugieren pero sin traza del propio `aw_run`); (3) opcional: log de `aw_run`
  (`adb-watchdog: …`) en vivo vía `log-tcp`/stderr, que hoy no se captura porque `log-tcp` tampoco
  arranca sin el token.

## Commits
| Hash | Asunto |
|---|---|
| `1833029` | docs(v2-system): bitacora del frente + diff v1->v2 de componentes de sistema |
| `0e22781` | docs(v2-system): cadena de arranque gui-v1 y watchdog ADB en v2 (volcado limpio) |
| `2d10c2b` | docs(v2-system): watchdog sin armar en nuestra v2 (gui-boot aborta por bulk.token) |
| `89d279c` | docs(v2): plan §6 con hallazgos cruzados de v2-system-adb-boot |
| `29045a7` | docs(v2-system): gancho /vendor gui-v1, carga del shim y safe-boot por boton Back |
| (este) | docs(v2-system): revision de evidencia previa; separado ya-respondido vs Fase 2 |
