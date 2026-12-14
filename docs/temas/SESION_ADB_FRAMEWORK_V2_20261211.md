# Sesión 2026-12-11 — Reentrada ADB por watchdog y volcado `framework-V2`

> Rigor: `✅ Confirmado` (con evidencia) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.
> Hardware: G3 `e3t_zv902`, firmware `38460`. Evidencia pesada en `captures/` (ignorada).

## 0. Objetivo
Reentrar por ADB (se había perdido) con el método de congelar el watchdog, y hacer un
volcado completo del sistema de archivos de las gafas nombrado `framework-V2`.

## 1. Hallazgos nuevos (corrigen lo documentado)

- `✅ Un flag /dev/.the third-party framework_adb_authorized = "VA1 <boot_id> 1" válido NO basta para
  retener ADB con el watchdog corriendo.` Se escribió el flag correcto (42 bytes, modo
  0600, `boot_id` actual) y, con `pluginloaderd` **corriendo**, ADB **revirtió a los ~2 s**.
  Esto afina/contradice la lectura de [`RE_WATCHDOG_BOOT_PERSISTENCIA.md`](RE_WATCHDOG_BOOT_PERSISTENCIA.md)
  §2–3 (que suponía que `va_read==1` basta para que `aw_run` deje ADB en paz). El único
  freno efectivo observado hoy fue el **watchdog congelado**.
- `✅ Congelar el watchdog DENTRO de la misma ventana de toolya llega tarde.` La reversión
  de esa ventana ya está en vuelo cuando aterriza el `SIGSTOP` (~1–2 s). Pero **el `SIGSTOP`
  persiste** aunque la ventana se cierre, así que funciona en **dos ventanas**:
  1. Ventana 1: toolya abre ADB → `SIGSTOP pluginloaderd` (ADB cae, watchdog queda en `T`).
  2. Ventana 2: toolya reabre ADB con el watchdog **ya** congelado → ADB **estable**.
  Verificado: `pluginloaderd 2088` en estado `T`, probe 20 s a `device`, `uid=0 … context=u:r:su:s0`.
- `✅ Una vez adbd está arriba y el watchdog congelado, ADB NO depende de toolya.` toolya
  solo dispara el 0x64 que abre la ventana; cerrarlo no tira ADB mientras el watchdog esté `T`.
- `✅ adb shell se come las comillas dobles.` Rompía `printf "VA1 %s 1"` (escribía solo `VA1`,
  3 bytes), `sh -c "sleep N; …"` (→ `sleep: Needs 1 argument`) y `grep "a|b"` (→ ejecutaba el
  2º término como comando). Solución: escribir **sin comillas** — `echo -n VA1 $B 1` produce
  exactamente los 42 bytes; usar `$(...)` y `for p in …; do …; done` en vez de `sh -c "…"`.
- `🟡 pluginloaderd "bloqueado" = congelado a propósito.` No es un fallo: el watchdog del ADB
  (`aw_run`) vive en `pluginloaderd`; se congela adrede para que no revierta. Es el mismo estado
  que en el volcado del 2026-12-04 (`DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`).
  Mientras está `T`, the third-party framework queda en pausa; `SIGCONT` o reboot lo restauran.

## 2. Volcado `framework-V2`  `✅`
- Salida: `captures/framework-V2/` (ignorada). **Total: 5411 archivos, 5462.7 MB (~5.4 GB).**
- 25 entradas de nivel superior copiadas (todas salvo pseudo-FS del kernel: `proc sys dev acct
  config d storage mnt debug_ramdisk sys_fs sdcard tmp`). `/blackbox` 4293.8 MB (incluye the third-party framework),
  `/system` 750.5 MB, `/vendor` 86.7 MB, `/etc` 85.9 MB, `/data` 50.5 MB, `/bin` 172.2 MB.
- Sockets de dominio Unix de `.../the third-party framework/run/` (`analog-control.sock`, `control.sock`) **saltados**
  por `adb pull` (son endpoints IPC en tmpfs, sin contenido en reposo). Logs de vuelo rotados en
  `/blackbox/flyctrl/FLY-*.DAT` dieron `stat failed` (se borran/rotan en vivo): no afecta.
- Manifiesto pequeño versionado: [`framework-v2.manifest.txt`](framework-v2.manifest.txt)
  (tamaño+ruta por archivo; sha256 `ecc01ff1dc797f81e8c511c016b817fb43aabcb0820e84e8c37058b4c023ecc8`).

## 3. Scripts (en `capture-kit/`)
- `enter-adb-frozen.ps1` — reescrito a **dos ventanas**; `-AttachOnly` (watchdog ya congelado),
  `-SkipDriver`. Entrada temporal (no toca `adb.conf`).
- `enter-adb.ps1` — vía del flag (sella `VA1 <boot_id> 1` sin comillas; `-NoPersist`=temporary).
  Queda documentado que por sí sola **no** retiene ADB con el watchdog vivo.
- `seal-and-unfreeze.ps1` — sella flag=1 y hace `SIGCONT` (restaurar the third-party framework). Útil para descongelar.
- `dump-goggles.ps1` — volcado reanudable solo-lectura, asume ADB arriba; `-Session`.

## 3.1 Instalador del framework V2  `✅`
- `framework/install/install-the third-party framework-v2.ps1` — **nuevo, no sobreescribe** `install-the third-party framework.ps1`
  (son versiones distintas). Wrapper fino sobre el motor v1: fija las fuentes al dump
  `framework-V2` (`captures\framework-V2\blackbox\system\the third-party framework` + `…\vendor`) y reenvía el
  resto de parámetros al motor. Args del usuario por array-splat; rutas v2 por hashtable-splat
  (enlace por nombre, no se sobreescriben si el usuario pasa `-DumpRoot/-VendorDir`).
- `✅ Dry-run verificado contra la G3 conectada` (`REAL_EXIT=0`): pasa el gate de portabilidad
  (`dji_glasses sha256 79a38d1c…` = build 38460, ABI compatible), detecta Core ya presente
  (reinstala/actualiza) y lista el plan completo sin escribir nada.
- Nota: el árbol fuente vive en `captures/` (ignorada por git); el instalador solo corre donde
  exista ese dump local. Hereda todas las salvaguardas del motor (`-Serial`, `YES`, `-DryRun`,
  backup + `-Rollback`).

## 4. Estado al cierre
- `✅ ADB root arriba y estable` (watchdog `pluginloaderd 2088` en `T`).
- `✅ Volcado framework-V2 completo` (5.4 GB).
- 🟡 Pendiente de decisión del usuario: dejar el watchdog congelado para seguir trabajando, o
  `SIGCONT` para restaurar the third-party framework. **No** quedó timer de auto-SIGCONT en el dispositivo (el
  `adb shell` con subshell en background colgaba); un reboot restaura igualmente.
- Siguiente (estático, sin tocar HW): localizar en los binarios volcados qué proceso/plugin abre
  `analog-control.sock`/`control.sock` y su protocolo, de cara a una captura Frida del IPC en vivo.

## 5. Prueba de instalación V2 por sobreescritura  `✅`
- **Target: 2ª G3 de pruebas** (misma serie USB genérica que la #1; se confirmó físicamente
  con el usuario). **No estaba limpia**: ya tenía the third-party framework (`Core=True`, hook en `/vendor`, ADB
  persistente, build 38460). Por tanto la prueba fue un **upgrade/overwrite**, no un clean install.
- `install-the third-party framework-v2.ps1 -Mode core -Yes`: escribió todo (árbol 167 archivos en
  `/blackbox/system/the third-party framework` + libs/json/`ro.boot.json` en `/vendor`) y **abortó solo en el último
  paso** `mount -o remount,ro /vendor` → *Device or resource busy* (benigno: el fstab remonta ro
  al arrancar). Los artefactos quedaron correctos (contextos SELinux `vendor_file`/`system_file`,
  `adb.conf=persistent=1`).
- **Reinicio para activar:** `✅ tras reboot, V2 arranca sano.` Evidencia `gui-boot.log`:
  `runtime-prepare code=0` → `gui-adopted` → `usb-ready`; `pluginloaderd` pid nuevo estable,
  `dji_glasses` activo, `/vendor` ro; device-access = `{persistent:true, authorized:true,
  usb_config:"rndis,mass_storage,bulk,acm,adb"}`; `goggles-ui.log` = `command cache refreshed: 11
  entries`, `plugin cache refreshed: 2 entries` (sin errores). **ADB persistente sin congelar nada.**

### 5.1 Hallazgo: cómo reiniciar las gafas por software  `✅`/`❌`
- `❌ Bloqueadas en este firmware` (devuelven "éxito" pero NO reinician): `adb reboot`
  (servicio adbd), `svc power reboot` (no existe `svc`), `setprop sys.powerctl reboot`
  (property service lo rechaza aun con SELinux permissive), binario `/system/bin/reboot`
  ("reboot: Success" pero no reinicia).
- `🟡 toolya reboot` es un **planificador en seco**: imprime el plan (`svc power reboot ||
  setprop sys.powerctl reboot`) y NO ejecuta; no manda un DUML de reboot propio.
- `✅ Método que SÍ reinicia:` **sysrq hard** —
  `echo 1 > /proc/sys/kernel/sysrq; sync; sync; echo b > /proc/sysrq-trigger`.
  ADB vuelve solo en ~26 s por la persistencia (`adb.conf`). Es un reinicio sin apagado limpio;
  el `sync` previo flushea. Evita el power-cycle manual que preguntaba Felipe.
- `power off/on` y `tx off/on` siguen sin `cmd_id` reversado (pendiente, no bloquea esto).

## 6. Plugins v2 (analog-video + font-engine): no cargaban → provisioning  `✅`
- **Síntoma:** tras la instalación **core-only** (§5), los plugins v2 de analógico y font-engine
  no funcionaban en la 2ª G3.
- **Causa raíz (NO era la sobre-instalación):** core-only (a) no empuja los binarios v2 de esos
  plugins y (b) no los provisiona; además el `chmod -R go=rX` genérico dejó permisos que rompen
  sus *gates*: `etc/plugins/analog-video.s2.lock` en **0644** (debe ser **0600** — receiver-gate
  del loader S2) y `var/cache/resource-io` en **0755** (debe ser **0700** — font-engine).
  Evidencia: `var/log/analog-failures.log` → `source host-ready code=-2 errno=2 reason=start
  rejected before receiver transaction`.
- **Fix:** reinstalar con `install-the third-party framework-v2.ps1 -IncludeAnalog -IncludeFontEngine -Yes` (empuja
  binarios v2 + provisioning correcto en Phase 3: `.s2.lock`/state 0600, `resource-io` 0700, VFR
  0600, markers/list) + reboot sysrq.
- **Resultado `✅`:** tras reboot, permisos persistidos (`.s2.lock` 0600, `resource-io` 0700);
  ambos `.so` **cargados** en `dji_glasses` (`libanalog_video.so`, `libfont_engine.so`);
  **font-engine confirmado funcional** (`font-engine hook installation: 8/8 hooks installed`,
  `font-engine-active/slot-1.font`+`slot-2.font` 12.6 MB). El gate del analógico ya pasa (sin
  rechazos nuevos en el boot actual); la recepción de vídeo real requiere el VRX/modem analógico
  conectado para probarse.
- **Conclusión:** la sobre-instalación (overwrite sobre the third-party framework existente) es válida; **no hace
  falta clean install**. El fallo era provisioning de plugins, no el método de instalación.

## 7. "Saved runtime preference is unreadable" en el panel Analog VRX → carrera de arranque  `✅`
- **Síntoma (foto de Felipe):** panel *Plugins → Analog VRX* con toggle **Enabled OFF**,
  `Saved runtime preference is unreadable` y banner `PLUGIN CHANGE UNCONFIRMED / Refreshing status`.
  Reportado como "no cargan los plugins".
- **Descartado (con evidencia, no por suposición):**
  - El fichero `var/state/runtime/analog-video` **no** está corrupto: 8192 B, registro VFR
    `VFR1/VRT1` con payload `VRT1 1 1\n` (LF, value=1) y CRC `0x4ea5ba1d` —idéntico CRC que el de
    `font-engine` (es el CRC propio del loader). La falsa alarma de `\r\n`/8193 B fue un artefacto
    de `adb pull … || cat` por el PTY; con `adb exec-out` el fichero sale limpio (8192 B, LF).
    `cmp` analog↔font solo difiere en el byte del valor.
  - `etc/plugins/analog-video.state`: md5 `fe4534a9fcd7a3fbcc517eb9306d77f6` = **coincide** con el
    hash `Conffiles` de `var/opkg/status` → `.state` válido.
  - `pluginloaderd` **corriendo** (State: S, no congelado); ADB sostenido por flag válido
    `VA1 <boot_id> 1`, no por SIGSTOP.
  - Proceso UI = `dji_glasses -g -f` (PID 978) **root**; `pluginloaderd` root; sin problema de
    permisos/traspaso al socket. Versiones/deps OK (core 0.3.243, goggles-ui 0.3.193,
    analog 0.3.122, font 0.5.43).
- **Causa raíz `✅` (carrera de arranque UI↔loader):** `libgoggles_ui.so` consulta el inventario
  de plugins vía IPC `pluginloader_list_managed_plugins` sobre `run/control.sock`. En el boot
  actual: `boot_epoch=1797012248`; `run/control.sock` creado en **1797012259 (boot +11 s)**; la
  **última** línea `managed plugin inventory unavailable` fue **1797012258.98 (boot +10.98 s)**,
  ~1 s antes de existir el socket. Tras aparecer el socket: **0 fallos** en ~17 min; el log solo
  muestra `hook installation complete: 22/17` y `command cache refreshed: 11 entries`. Los 135
  fallos del log son acumulados de *boots previos* (goggles-ui.log se anexa entre arranques).
- **Estado en vivo (ahora):** `analog-video` y `font-engine` → `enabled_marker=yes`,
  `pref=VRT1 1 1` (habilitado, legible). font-engine con 8/8 hooks; analog `.so` cargado.
- **Conclusión:** no es un fallo de carga de plugins ni de la instalación. El panel muestra
  `preference unreadable / change unconfirmed` **solo durante los ~11 s iniciales** mientras
  `pluginloaderd` crea `run/control.sock`; se autorrecupera. La foto se tomó en esa ventana.
  Verificación: reabrir *Plugins → Analog VRX* con las gafas ya arrancadas (o esperar ~15 s tras
  encender). No requiere cambio de código (el arranque de `dji_glasses`/`pluginloaderd` no lo
  controla el instalador).

## 8. CORRECCIÓN de §7: el panel Analog VRX NO era transitorio — admisión de runtime requiere el receptor vivo  `✅ causa raíz`
- **Refutación de §7:** Felipe reinició las gafas y el panel *Analog VRX* siguió mostrando el error.
  Luego **no** era la carrera de arranque. (§7 queda como hallazgo parcial superado.)
- **Síntoma real y persistente:** `goggles-ui.log` registra, cada vez que se abre el panel,
  `plugin analog-video runtime result=-1:` (detalle vacío). font-engine falló `result=-1` una sola
  vez al arranque y se recuperó; **analog-video SIEMPRE da -1** (0 ocurrencias de `result=0` en todo
  el historial del log).
- **Lo que está sano (verificado, idéntico a font-engine):** `pluginloader-lifecycle list/status
  analog-video` → `enabled`, `type=preload`; `inventory` JSON → `kind:feature, state:enabled`;
  `preflight passed`; `libanalog_video.so` mapeado en `dji_glasses`; `.admit`
  (`share/plugins/analog-video/runtime-38460.admit` = `38460\n`) **presente e idéntico al dump**;
  `.s2.lock`/`.state` con perms correctos; VFR runtime pref byte-idéntico al de font-engine.
- **Causa raíz (decompilado, no suposición):** `G3AnalogReader::admit_live(freq, scale, now_ns)`
  (`_ZN14G3AnalogReader10admit_liveEjjm`, @0x170xxx) lee un **registro en memoria compartida** con
  patrón seqlock (`DataMemoryBarrier`) y **solo concede la admisión si el registro está fresco**:
  compara un timestamp `*(this+0x18)` contra `now_ns` con ventana ~1 s (`0x3b9aca01`≈1e9 ns,
  `1e8`); si está obsoleto/ausente limpia el flag admitido (`this[0x98]=0`). La admisión del runtime
  es **telemetría viva y reciente del lector analógico**, no un token estático del `.state`.
- **Nota de corrección (Felipe):** el VRX está **integrado en las gafas** (no hay receptor externo
  que conectar). Lo que falta es que el **host analógico** arranque y publique telemetría:
  `analog-failures.log` muestra `start rejected before receiver transaction` / `FM drain failed to
  start`. Por qué no arranca: **pendiente de diagnóstico**.
- **Conclusión:** sin el **host analógico activo y publicando**, el plugin nunca recibe
  telemetría fresca → nunca concede admisión → runtime `-1` → el panel muestra
  "Saved runtime preference is unreadable / PLUGIN CHANGE UNCONFIRMED". Encaja con que analog nunca
  dio `result=0` (el VRX nunca estuvo conectado en estas pruebas) y con `analog-failures.log`:
  `start rejected before receiver transaction`. **No es un fallo de instalación/provisioning ni de
  perms** (todo correcto e idéntico a font-engine, que sí funciona por no depender de hardware).
- **Pendiente (no probado):** (a) si un `.state` distinto permitiría al panel mostrar el toggle en
  estado INACTIVO sin receptor (requeriría decompilar el gate `installed runtime admission missing or
  invalid`); esto NO daría vídeo igualmente. (b) Diagnosticar por qué el host analógico no arranca
  (`start rejected before receiver transaction`) y comprobar `result=0` / admisión concedida.

## 9. Vuelta a stock con el firmware oficial de DJI (desinstalador `ambiguous`)  `✅ procedimiento`
- **Desinstalar falló:** `uninstall-the third-party framework.ps1` → `the third-party framework-removal remove` abortó en `restore-gui-selector`
  `code=5` (`the third-party framework-gui-files inspect` = `ambiguous`; `/vendor/etc/wtfg3.json` ausente; el backup stock
  `the third-party framework-default.prop.stock` apunta a él). Abortó sin daño (hook intacto, framework en marcha).
- **Decisión (Felipe):** reinstalar el firmware oficial con DJI Assistant 2. El volcado framework-V2
  **no** sirve de respaldo de esta unidad (salió de la otra G3).
- **DJI Assistant no veía las gafas:** MI_04 estaba en WinUSB → `set-goggles-driver.ps1 -Driver
  libusb -Mi 04` ✅ (ya documentado en `uninstall-the third-party framework.ps1`).
- **Update failed 1-214-2 / `0xd6bc00`** (V01.00.1500 y V01.00.1600): causa ✅ el
  `the third-party framework-upgrade-guard` hace bind-mount del launcher sobre `/system/bin/dji_upgrade`, y se rearma en
  cada boot si el launcher es `-x`. Fix ✅: `chmod 0644 …/the third-party framework-upgrade-launcher` + `the third-party framework-upgrade-guard
  restore` (rc=0; `boot` simulado rc=1 sin montar).
- **Resultado:** ❌ **no limpió nada.** Se verificó por ADB después del "Listo" (uptime 10 min, root):
  - `upgrade_report` indica `same version!` en CPLD, ZV902_E3T y ZV902_GFSK, todos omitidos,
    pero termina en `All upgrade success`.
  - El framework sigue completo: `pluginloaderd`, `ro.boot.json=the third-party framework-gui.json`,
    `/vendor/lib64/libthe third-party framework-*`, `/blackbox/system/the third-party framework`.
  - El launcher queda en 0644 (guard desarmado).
  - Siguiente paso: flashear una versión **distinta** (p. ej. 1500).
  - 🟡 No probado aún.
- **Segundo intento (Felipe): flash de 1500 y luego 1600.** Comprobación posterior desde el PC:
  - `adb devices` aparece vacío.
  - La interfaz USB `MI_08` (ADB Interface) ya no se enumera. Siguen MI_00 (RNDIS), MI_02
    (almacenamiento) y MI_03–07 (libusb).
  - 🟡 Esto es coherente con stock (sin ADB), pero **no lo prueba**: el framework también ha perdido
    ADB antes. Falta la verificación interna (`/vendor/lib64`, `ro.boot.json`, `/blackbox/system/the third-party framework`),
    que requiere habilitar ADB con toolya (MI_04 en WinUSB).
- ✅ **Verificación interna tras 1500 → 1600:** MI_04 pasó a WinUSB y `toolya adb --yes`
  (fw `01.00.1600`) devolvió ADB root. Resultado:
  - Sistema limpio: `ro.boot.json` vacío, sin `pluginloaderd`, sin montajes, sin `libthe third-party framework-*` ni
    `the third-party framework-gui.json`/`wtfg3.json` en `/vendor`, sin referencias en init/props.
  - Queda solo `/blackbox/system/the third-party framework` (113 MB), inerte.
- ✅ **Limpieza de `/blackbox` (pedida por Felipe):** pasó de 96 % a 8 %. Se borraron logs de vuelo
  antiguos, logs rotados y `the third-party framework`. Se conservaron el estado y los índices de nivel superior.
  Los 4 archivos `*_exec` restantes se borraron con `toolya selinux permissive` + `rm -r`:
  `/blackbox/system/the third-party framework` ya no existe.
- ✅ **Reinicio limpio (sysrq):** `adb reboot` falla en la G3; `echo b > /proc/sysrq-trigger`
  reinicia bien. Rearranque stock verificado: logs y vuelo nuevo (`flight0633`) e índices
  regenerados, SELinux Enforcing, sin framework. `/blackbox` al 10 %.
- **Procedimiento completo:** [`REINSTALAR_FIRMWARE_DJI_STOCK.md`](REINSTALAR_FIRMWARE_DJI_STOCK.md).

## 10. Referencia: unidad con v2 funcionando — analog-video SÍ da `result=0`  `✅ causa raíz confirmada`
- **Contexto:** se revisó la **otra** G3 (la que tiene v2 instalado y en uso). ADB se obtuvo con el
  congelado del watchdog (`capture-kit/enter-adb-frozen.ps1`, pluginloaderd 2105 `T`). Captura en
  `captures/v2-ref-working-20261211/` (hashes en `SHA256.txt`). Solo lectura.
- **Framework sano:** `dji_glasses`, `pluginloaderd`, `pluginloader-bulk`, `pluginloader-log-tcp`
  corriendo; `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`. `inventory`: analog-video 0.3.122 y
  font-engine 0.5.43 (`kind=feature`, ahora `disabled`).
- **analog-video llegó a `result=0`** (3 ocurrencias de `result=0` en `goggles-ui.log`):
  `{"supported":true,"desired":true,"actual":true,"status":"enabled","revision":"2","epoch":"2069-16256","reason":""}`.
  En la unidad de pruebas SIEMPRE fue `-1`.
- **Causa raíz confirmada (refina §8):** `analog-session.log` muestra la secuencia completa que en la
  unidad de pruebas nunca ocurrió:
  1. `component=source stage=start-request ... reason=explicit receiver selection` — el usuario
     seleccionó la **fuente analógica** en la UI.
  2. `component=host stage=session-start ... reason=Core receiver transaction accepted` — Core
     **aceptó la transacción de receptor** (en la unidad de pruebas: `start rejected before receiver
     transaction`).
  3. Pipeline del loader completo: `preflight → stop-agent → quiet-preflight → load-candidate →
     check-candidate → start-video → run-video (101 s) → retire-video → prepare-stock-boot →
     restore-agent → verify-stock → finish`.
  4. `component=reader stage=rx ... blocks=100449 skips=7 lost=787 age_max_ms=825 gain=238` — el
     lector **recibió bloques de RF analógica reales** (demodulación real; había transmisor en rango).
- **Conclusión:** el gate de `admit_live` (telemetría fresca, §8) es aguas abajo. El gate efectivo es
  la **transacción de receptor aceptada por Core**, que requiere: (a) seleccionar la fuente analógica
  en la UI y (b) una **señal/transmisor analógico presente** para que Core enganche el receptor. El
  `result=-1` de la unidad de pruebas = ese enganche nunca ocurrió (sin fuente seleccionada/sin señal).
  **No es defecto de instalación ni de provisioning.** Layout de estado idéntico más
  `var/state/runtime/analog-video` (VFR) poblado al correr.

## 11. ¿Congelar/ no tener `pluginloaderd` afecta a los plugins?  `✅ no, una vez inyectados`
- **Medido en la unidad v2 con `pluginloaderd` (2105) congelado (`T`):**
  - El código de los plugins vive **dentro de `dji_glasses` (978, `S`)**, no en `pluginloaderd`.
    `/proc/978/maps` mapea: `libgoggles_ui.so`, `libanalog_video.so`, `libfont_engine.so`,
    `libpluginloader-shim.so`, `libpluginloader.so`.
  - Procesos adicionales del framework, **todos hijos de init (PPID 1), todos `S`** (no se cuelgan del
    daemon): `pluginloader-bulk` (2791, transporte bulk/control + `run/control.sock`,
    `bulk-routing.json`) y `pluginloader-log-tcp` (2865, logging).
  - `pluginloader-lifecycle list/inventory` responde con el daemon congelado → **lee los archivos de
    estado directamente**, no depende de `pluginloaderd`.
- **Qué hace `pluginloaderd` (superthe third-party framework/watchdog):** inyecta/preload de los plugins **en el arranque**,
  atiende `enable/disable`, reapea a sus hijos y corre el watchdog que revierte ADB.
- **Efecto de congelarlo *después* del arranque:** los plugins ya inyectados **siguen funcionando**
  (UI/ajustes y libs en `dji_glasses`); ADB queda estable (no puede revertir); su hijo
  `pluginloader-lifecycle` (3296) queda **zombie** sin reapear (1 solo, no se acumula rápido).
- **Matiz:** **no tener** `pluginloaderd` en el **arranque** sí afectaría (no habría inyección/preload
  de los plugins). Congelarlo tras el boot es inocuo para inspección/captura. Se restaura con
  `kill -CONT $(pidof pluginloaderd)` o reiniciando.

## 11b. CORRECCIÓN de §11: la UI de plugins SÍ depende del command service vivo  `✅ observado`
- **Observado por Felipe:** con `pluginloaderd` congelado, la UI **no muestra los plugins**, solo la
  interfaz del framework, con el mensaje **"the third-party framework command service offline…"**.
- **Causa:** el **command service ES `pluginloaderd`**. El panel de la UI que **lista y gestiona**
  los plugins habla con él por `run/control.sock`; congelado → la UI lo ve offline y no enumera los
  plugins. (Las libs ya inyectadas en `dji_glasses` siguen cargadas, pero eso es el runtime del
  plugin, no el panel de gestión.)
- **Matiz correcto de §11:** congelar `pluginloaderd` **no mata** el runtime ya inyectado, pero **sí
  deja offline**: (a) el panel/menú de plugins de la UI, (b) `enable/disable`, (c) el reapeo de hijos.
  Para inspección por ADB es aceptable; para ver/usar el menú de plugins hay que **descongelarlo**
  (`kill -CONT $(pidof pluginloaderd)`), asumiendo que el watchdog revertirá ADB.
- **Restaurado:** `kill -CONT` → `pluginloaderd` `S`, zombie reapeado, command service online.

## 12. Experimento: ¿se cae el analógico al congelar `pluginloaderd`?  `✅ confirmado`
- **Condición:** modo analógico activo en las gafas + `pluginloaderd` (2105) congelado (`T`) por la
  ventana 1 del freeze. (La ventana 2 no reabrió ADB porque el analógico cambia la enumeración USB;
  se recuperó con un `toolya adb --yes` suelto, estable porque el watchdog ya estaba congelado.)
- **Observado por ADB:** `the third-party framework-analog-host` (pid 5396 + hilos, estados `S`/`R`) **sigue corriendo**,
  colgando de **`dji_glasses` (978)**, no de `pluginloaderd`. `analog-session.log` en
  `run-video (begin)` sin `retire` → sesión de vídeo **activa**.
- **Conclusión preliminar:** el **runtime** del analógico no depende de `pluginloaderd` (igual que el
  resto de plugins ya inyectados). `pluginloaderd` es el command service / superthe third-party framework. 🟡 Pendiente:
  confirmación visual de Felipe (imagen en pantalla) para cerrar el experimento.
- **Riesgo anotado:** con `pluginloaderd` congelado, **salir** del modo analógico podría bloquearse en
  las etapas finales del loader (`retire-video → restore-agent → prepare-stock-boot`), que sí pueden
  necesitar al command service. Descongelar (`kill -CONT`) antes de salir del analógico.

- **Confirmación visual (Felipe):** con `pluginloaderd` congelado, la **barra inferior de controles del
  analógico cambió y volvió la interfaz stock de DJI** con "command offline"; **pero el vídeo analógico
  se sigue recibiendo y mostrando**. ⇒ Dos capas distintas: (1) **runtime de vídeo** = `the third-party framework-analog-host`
  bajo `dji_glasses`, **independiente** de `pluginloaderd`; (2) **overlay de controles** (goggles-ui) que
  habla con el **command service** (`pluginloaderd`) y, congelado éste, revierte a la UI stock.

- **Volcado en vivo (Felipe pidió "otro volcado completo"):** con el analógico activo y `pluginloaderd`
  congelado se volcó el árbol completo `/blackbox/system/the third-party framework` (292 MB, 448 archivos; sockets
  `run/analog-control.sock` y `run/control.sock` omitidos) a `captures/v2-analog-live-20261211/` +
  instantánea de procesos (`analog_proc_maps.txt`, `meta_ps.txt`). Manifiesto y hashes en
  `docs/temas/v2-analog-live.manifest.txt`. Novedad: existe `run/analog-control.sock` durante la sesión.
- **Restaurado:** `kill -CONT pluginloaderd` → command service online; la UI de controles del analógico
  vuelve (ADB se cae al reactivarse el watchdog).
- **Confirmación de reversibilidad (Felipe):** al descongelar (`kill -CONT`) **volvió la UI de controles
  del analógico** en pantalla. Ciclo completo verificado: congelar → "command offline" + controles al
  stock; descongelar → command service online + UI de controles de vuelta. El vídeo analógico no se
  interrumpió en ningún momento.

## 13. Por qué los plugins "se muestran pero no activan" (pruebas) vs "ni se muestran" (buena)  `✅ con evidencia`
- **Observación de Felipe:** en la unidad con v2 **buena**, los plugins de feature **no se muestran**;
  en la de **pruebas** (antes de limpiarla) **sí se mostraban pero no dejaban activarlos**.
- **Evidencia (volcado `captures/v2-analog-live-20261211/the third-party framework`, unidad buena):**
  `var/state/enabled/` contiene **solo** `bulk`, `goggles-ui`, `log-tcp` (sistema). `analog-video` y
  `font-engine` **NO** están en `enabled/` → inventario `state=disabled`. Pero su provisión está
  completa (`var/state/font-engine-active/*` con fuentes publicadas, `var/state/runtime/analog-video`)
  y el analógico corre bajo demanda (`result=0`, §10).
- **Evidencia (unidad de pruebas, §8):** `analog-video`/`font-engine` estaban **`enabled`/`type=preload`**
  (`enabled_marker=yes`, inventario `state:enabled`). De ahí que **aparecieran** como toggle, en OFF,
  sin activarse, con `result=-1`.
- **Significado:** que un feature funcione **no** depende de estar "enabled" en el gestor.
  - **Instalación correcta (buena):** feature **disabled/gestionado**, sin toggle activo visible; se
    dispara por la **vía nativa** (selección de fuente analógica / sistema de fuentes) → funciona.
  - **Sobreescritura (pruebas):** se forzó **enabled/preload** → toggle visible pero **inerte**; la
    activación real necesita su compuerta nativa (transacción de receptor), que no se cumplía.
  - ⇒ "se muestran pero no activan" = **provisión forzada a enabled/preload**; "ni se muestran" =
    **disabled/on-demand**, el modelo correcto.
- **Implicación para la instalación limpia:** replicar el modelo de la unidad buena — instalar
  ficheros+metadatos de los plugins **sin** meterlos en `var/state/enabled` como preload; dejarlos
  disabled/on-demand. Revisar `install-the third-party framework-v2.ps1` y el enfoque de "marcador enabled" usado en la
  unidad de pruebas (fue el modelo equivocado: producía el toggle muerto).

## 14. Instalación limpia verificada + on-demand activado por sysrq (2026-12-11)  `✅`
- **Unidad limpia** (`e3t_zv902`, build 38460, sin `/blackbox/system/the third-party framework`): instalada con
  `install-the third-party framework-v2.ps1 -Mode core -IncludeAnalog -IncludeFontEngine -Yes` (exit 0). Las 3 libs
  (goggles-ui, analog-video, font-engine) quedaron en el payload y el post-paso on-demand aplicó
  `enabled/` sin markers de los features + `runtime/` seeds 0600/8192 + `.lock` 0600.
- **Activación on-demand por reinicio de kernel (sysrq), sin power-cycle manual:**
  `echo 1 > /proc/sys/kernel/sysrq ; sync ; sync ; echo b > /proc/sysrq-trigger` → ADB volvió solo
  en ~26 s por `adb.conf persistent=1`.
- **Verificación post-reinicio (ground truth):** `dji_glasses` (runtime) tiene **mapeadas las 3**
  `libanalog_video.so` + `libfont_engine.so` + `libgoggles_ui.so` (en `/proc/<pid>/maps`);
  `pluginloaderd` (command service) no mapea ninguna. `enabled/` solo bulk/goggles-ui/log-tcp
  (features **ausentes**), `runtime/` con seeds 0600 + `.lock`, `font-engine-active/`,
  `font-engine-metadata/`, `font-engine.conf` presentes. ⇒ **replica el estado de la unidad v2 que
  funciona**.
- **✅ Validado en pantalla (Felipe, 2026-12-11):** en la unidad limpia el menú de the third-party framework/plugins se
  ve bien y **el analógico funcionó** (no solo instalado: operativo en pantalla). Cierra el único
  punto 🟡 que quedaba: la instalación limpia con modelo disabled/on-demand activado por sysrq está
  validada de punta a punta, incluido analog-video.
- **Fix del instalador:** `Invoke-V2OnDemand` paso [3] usaba `adb reboot` (no-op vetado que
  `Wait-DeviceState` no detectaba); ahora usa **sysrq hard** (ver §5.1). Reinicio por software real.

## Commits
- `4192499` feat(adb): reentrada por watchdog en dos ventanas + volcado framework-V2.
- `a9e14e2` feat(install): `install-the third-party framework-v2.ps1` (wrapper del motor, fuentes del dump V2).
- `5cebac1` docs(install): prueba V2 por sobreescritura OK + reinicio por sysrq (§5).
- `3d6f1b9` docs(install): plugins v2 no cargaban por provisioning, no por overwrite (§6).
- `f7d7cc3` docs(install): panel Analog VRX "unreadable" = carrera de arranque (§7).
- `fe9e642` docs(install): backfill hash f7d7cc3 en la lista de commits.
- `07dc5d8` docs(install): CORRECCIÓN §8 — panel Analog VRX no era transitorio.
- `6472c59` docs(stock): procedimiento para reinstalar el firmware oficial DJI (nuevo doc).
- `aca7994` docs(stock): flashear la misma versión no limpia (`same version!` → no-op).
- `2be883b` docs(stock): tras flash 1500→1600 desaparece la interfaz ADB (MI_08).
- `39f33ac` docs(stock): verificado stock tras 1500→1600; queda `/blackbox/system/the third-party framework` inerte.
- `6b8df38` docs(stock): limpieza de `/blackbox` 96%→8%; 4 restos `*_exec` bloqueados por SELinux.
- `6c354ec` docs(stock): borrado total de the third-party framework (SELinux permissive) + reinicio limpio verificado.
- `2ab0d63` docs(v2): referencia unidad v2 OK — analog `result=0` por receiver transaction (§10).
- `e409e80` docs(v2): congelar `pluginloaderd` no afecta a los plugins ya inyectados (§11).
- `e8a93ff` docs(v2): corrección — la UI de plugins depende del command service vivo (§11b).
- `5672f22` docs(v2): analog host sigue vivo con `pluginloaderd` congelado (§12).
- `8637f9a` docs(v2): volcado en vivo del framework (analógico activo) + manifiesto.
- `76271a1` docs(v2): confirmada reversibilidad — descongelar devuelve la UI de controles.
- `5ebb58e` docs(v2): enabled/preload (toggle muerto) vs disabled/on-demand (funciona) (§13).
- `892cb82` tools(clean): `clean-goggles.ps1` — quita restos de the third-party framework + purga `/blackbox` + verifica.
