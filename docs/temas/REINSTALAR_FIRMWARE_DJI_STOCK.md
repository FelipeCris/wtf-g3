# Reinstalar el firmware original de DJI (volver a stock) en una G3 con el framework

> **Aplica a:** DJI Goggles 3 (`e3t_zv902`) con el framework de terceros (the third-party framework / WTF-G3) instalado.
> **Ejecutado y validado:** 2026-12-11, 2ª G3 de pruebas (build 38460). DJI Assistant ofreció
> `V01.00.1500` / `V01.00.1600`. Bitácora: [`SESION_ADB_FRAMEWORK_V2_20261211.md`](SESION_ADB_FRAMEWORK_V2_20261211.md) §9.

## 1. Cuándo usar este procedimiento

Usarlo cuando hay que dejar las gafas en stock y el desinstalador del framework no lo consigue de
forma limpia. La vía normal sigue siendo [`framework/install/uninstall-the third-party framework.ps1`](../../framework/install/uninstall-the third-party framework.ps1)
o `UNINSTALL.cmd`. Si esa vía falla, esta es la alternativa.

- ✅ **Caso visto (2026-12-11):** `the third-party framework-removal remove` falló en la etapa `restore-gui-selector`
  con `code=5`.
  - `the third-party framework-gui-files inspect` devolvía `ambiguous`.
  - Faltaba `/vendor/etc/wtfg3.json`.
  - El backup stock `/vendor/lib64/the third-party framework-default.prop.stock` apunta a `ro.boot.json=/vendor/etc/wtfg3.json`.
  - Un desinstalado manual habría dejado el arranque stock colgando.
  - El removedor abortó sin tocar nada: el hook seguía intacto y el framework, en marcha.
- ✅ **Por qué es seguro:** DJI Assistant 2 flashea **firmware oficial firmado por DJI**, que el
  bootloader acepta. El riesgo de brick documentado (clave TBIE en OTP) aplica **solo** al reflash
  de bajo nivel con imágenes **no** stock, que aquí no se usa. **Nunca** hacer OTP ni reflash custom.
- 🟡 **El volcado `captures/framework-V2` NO es un respaldo de esta unidad:** se sacó de la **otra**
  G3. Sirve como fuente para reinstalar el framework (`install-the third-party framework-v2.ps1`), no para restaurar esta.

## 2. Requisitos

- PC Windows con **PowerShell como Administrador**, para cambiar el driver USB.
- **DJI Assistant 2 (Consumer Drones Series)** instalado.
- Gafas conectadas por USB y con batería suficiente.
- **ADB root funcionando** contra el framework, necesario para el paso 2 (§4). Si no hay ADB, ver §6.

## 3. Paso 1: driver de la interfaz MI_04 a libusb (para que DJI Assistant vea las gafas)

DJI Assistant habla con las gafas mediante **libusb en la interfaz MI_04**. toolya, en cambio, usa
**WinUSB** en esa misma interfaz. Si MI_04 quedó en WinUSB, DJI Assistant **no muestra las gafas**.
El desinstalador v1 ya hacía este cambio ("Restore the MI_04 USB driver to libusb (for DJI Assistant)").

```powershell
# PowerShell como Administrador, en <REPO_ROOT>
.\capture-kit\set-goggles-driver.ps1 -Driver libusb -Mi 04
```

✅ Resultado esperado: `service=libusb0_device` (INF `oem*.inf`), sin necesidad de reiniciar.

## 4. Paso 2: neutralizar el "upgrade guard" del framework (OBLIGATORIO)

**Qué pasa si se omite:** DJI Assistant detecta las gafas, empieza a actualizar y falla al 0 % con
**`Update failed 1-214-2`** y el detalle **`0xd6bc00`**. Ocurre igual con `V01.00.1500` y con
`V01.00.1600`.

✅ **Causa:** `libexec/the third-party framework-upgrade-guard` hace un bind-mount de `libexec/the third-party framework-upgrade-launcher`
sobre **`/system/bin/dji_upgrade`**, el actualizador stock que usa DJI Assistant. Así bloquea las
actualizaciones oficiales mientras el framework está instalado (mensaje interno:
`DJI update protection active; uninstall the third-party framework and reboot before updating DJI firmware`).

✅ **El guard se rearma en cada arranque:**
- En la etapa `boot`, `activate()` monta el launcher, pero solo si es ejecutable (`[ -x "$LAUNCHER" ]`).
- Un `restore` aislado **no alcanza**: las gafas se reinician durante el intento de actualización
  y el guard vuelve a montarse.
- La solución **persistente** es quitar el bit de ejecución al launcher y después desmontar.

```sh
# adb shell (root), en las gafas
V=/blackbox/system/the third-party framework
chmod 0644 $V/libexec/the third-party framework-upgrade-launcher      # activate() deja de rearmarlo al arrancar
$V/libexec/the third-party framework-upgrade-guard restore            # desmonta el bind y arranca el dji_upgrade stock
```

Verificación:

```sh
grep dji_upgrade /proc/mounts                     # sin salida = /system/bin/dji_upgrade es el stock
$V/libexec/the third-party framework-upgrade-guard status             # ya no reporta protección activa
ls -l $V/libexec/the third-party framework-upgrade-launcher           # -rw-r--r--
```

✅ Probado el 2026-12-11:
- `restore` devolvió rc=0.
- Una ejecución simulada de `the third-party framework-upgrade-guard boot` con el launcher en 0644 devolvió rc=1 y
  **no montó nada**. Es decir, el guard no se rearma al reiniciar.

**Reversión** (si finalmente **no** se actualiza): `chmod 0755 $V/libexec/the third-party framework-upgrade-launcher`
y reiniciar. El guard vuelve a activarse.

## 5. Paso 3: actualizar con DJI Assistant 2

1. Abrir DJI Assistant 2 (Consumer Drones Series) con las gafas conectadas y seleccionarlas.
2. Ir a **Firmware Update** y elegir una versión **distinta de la instalada** (ver abajo: con la misma versión el actualizador no escribe nada).
3. No desconectar durante el proceso; las gafas se reinician solas.

- ❌ **Flashear la MISMA versión no limpia nada (verificado 2026-12-11 por ADB):** DJI Assistant
  dio "éxito", pero `/blackbox/system/upgrade_report` muestra que el actualizador **omitió todos los
  módulos** por versión idéntica:
  `CPLD: same version! 22.11.11.52`, `ZV902_E3T: same version! 10.00.67.17`,
  `ZV902_GFSK: same version! 48.00.00.84` → `All upgrade success` sin escribir nada.
  Después del "éxito" el framework seguía completo:
  - `pluginloaderd` en marcha.
  - `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`.
  - `libthe third-party framework-*.so` en `/vendor/lib64`.
  - `/blackbox/system/the third-party framework` presente.

  👉 Para que el flash reescriba de verdad hay que **elegir en DJI Assistant una versión distinta a
  la instalada** (p. ej. `V01.00.1500` si está en `1600`; `antirollback="0"`) y después subir a la
  última.
- ✅ **Verificado 2026-12-11 (flash 1500 → 1600):** la interfaz ADB (MI_08) desapareció. Se reactivó
  ADB con el flujo stock (MI_04 en **WinUSB** + `env\toolya\toolya.exe adb --yes`) y se inspeccionó
  como root:
  - `ro.boot.json` vacío.
  - Ningún proceso ni montaje del framework (`pluginloaderd` ya no existe; no hay bind sobre `dji_upgrade`).
  - `/vendor/lib64` y `/vendor/etc` sin `libthe third-party framework-*`, `the third-party framework-gui.json`, `the third-party framework-default.prop.stock`
    ni `wtfg3.json`.
  - Ninguna referencia a the third-party framework/wtfg3 en `init*.rc`, `/system/etc/init`, `/vendor/etc/init` ni en los
    `build.prop`/`default.prop`.
  - Ningún proceso mapea archivos de `/blackbox/system/the third-party framework`.
  - `/system/etc/dji.json` sha1 `99e70724…`.
  - `ro.dji.build.version=10.00.67.17`, fw `01.00.1600`.
  - **Única huella:** `/blackbox/system/the third-party framework` (113 MB), datos inertes que el flash no toca porque
    `/blackbox` es una partición aparte. Ver §6.
- Verificación sugerida:
  - La versión que muestran el menú de las gafas o DJI Assistant coincide con la flasheada.
  - Ya no aparecen los menús ni los ajustes del framework.

## 6. Notas y casos límite

- **Sin ADB:** el paso 2 necesita ADB root. Si el framework no levanta ADB, recuperarlo primero
  según [`ADB_LOSS_DECISION.md`](ADB_LOSS_DECISION.md) y [`CAPTURE_KIT_SCRIPTS_BITACORA.md`](CAPTURE_KIT_SCRIPTS_BITACORA.md).
  No intentar actualizar sin desarmar el guard: siempre falla con `1-214-2`.
- **Espacio (2026-12-11):** `/blackbox` estaba al 97 % (139 MB libres) y `/blackbox/upgrade`
  (`mmcblk0p23`) tenía 311 MB libres. Fue suficiente para la actualización.
- **Logs del actualizador stock**, útiles si vuelve a fallar:
  - Módulos `CPLD`, `ZV902_E3T` y `ZV902_GFSK`.
  - `diff flag 1, base_sha1 …`.
  - `register to pc sucessful, register to app failed` (lo último no impidió nada).
- ✅ **Restos en `/blackbox`:** el flash oficial **no** borra `/blackbox/system/the third-party framework` (113 MB),
  pero nada lo carga (verificado).
- 🧰 **Script reutilizable:** `capture-kit/clean-goggles.ps1` hace la parte por ADB (quitar
  `/blackbox/system/the third-party framework` incl. ficheros `*_exec` con SELinux permissive, purgar logs/vuelos
  antiguos) y **verifica** el estado limpio. Arranca en modo **informe**; borra solo con `-Execute`.
  No reflashea (eso es DJI Assistant, §5). En unidad con framework, entrar antes con
  `enter-adb-frozen.ps1` y usar `-SkipAdb`.
- ✅ **Limpieza de `/blackbox` hecha el 2026-12-11** (ADB root en stock, pedida por Felipe). Pasó
  de **96 % a 8 %** (~3,4 GB liberados). Se borró:
  - `/blackbox/system/the third-party framework`.
  - Todos los archivos de `flight0621`–`flight0631` (logs de vuelo, sdrs, dsp, gfsk; se conservan las
    carpetas). `flight0632` es el vuelo activo y no se tocó.
  - Los archivos de `system/{tombstones,crash_log,coredump,event_track,hms,pstore,dontpanic,memleak,
    sys_perf,storage_auto_analysis}`.
  - Los logs rotados de `system/` (`system.log.*`, `kmsg.log.*`, `upgrade.log.*`, `lvmonitor_*.bin`,
    `lk_log_*`, `teec.log.*`, `*.trace.bin.*`, `df01`/`dfall01`, `upgrade_report.*`).
  - `camera/log/*_N.dat`.

  También se truncaron los logs activos de `system/`.
  **No se tocó:**
  - `info/`, `tags/`, `wl/`, `wlm_persistent/`, `last_drone_info`, `flight_latest`/`flight_oldest`
    y `lost+found`, que pueden guardar estado del sistema o del enlace.
  - `system/adb`, `system/.lvmoncfg` y `/blackbox/upgrade`, que es otra partición.

  🟡 Algunos índices de rotación (`idx/*_latest`, `ET_*_latest_index`, `sys_perf/emmc_index`) se
  borraron con los logs. Se espera que los loggers los recreen; queda pendiente verificarlo tras un
  reinicio.
- 🟡 **Quedan 4 archivos (452 KB)** en `/blackbox/system/the third-party framework`:
  - `var/originals/dji_glasses` y `var/originals/dji_upgrade`.
  - `libexec/pluginloader-service-wrapper` y `libexec/the third-party framework-upgrade-launcher`.

  Tienen etiquetas SELinux `dji_services_exec`/`dji_upgrade_exec`, así que con Enforcing ni `rm` ni
  `chcon` funcionan desde `su`. Son inertes.
- ✅ **Borrado completo (2026-12-11):** con `toolya selinux permissive --yes` (requiere
  `adb kill-server` antes; va por la interfaz ADB), `rm -r /blackbox/system/the third-party framework` eliminó también
  esos 4 archivos. `/blackbox/system/the third-party framework` ya no existe.
- ✅ **Reinicio limpio verificado (2026-12-11):** `adb reboot` falla en la G3; se reinició con
  `echo b > /proc/sysrq-trigger` (tras `sync`). Al rearrancar (uptime 0 min, SELinux Enforcing de
  nuevo, `ro.boot.json` vacío, sin procesos de framework):
  - Se regeneraron los logs: `system.log`, `kmsg.log`, `boot_list.json`, `lk_log_0`, `teec.log`,
    `df00`/`dfall00`, `pinmux_check`, `alps_adjust`.
  - Nuevo vuelo `flight0633` (`flight_latest=633`).
  - Índices recreados: `event_track/ET_*_latest_index`, `sys_perf/{0,1,2,3,emmc_index,cur_flight_is_0}`.
  - `/blackbox` al 10 %.
- **ADB en stock:** necesita **MI_04 en WinUSB** (toolya); con libusb no funciona. DJI Assistant
  necesita **libusb** en MI_04. Hay que alternar el driver según la herramienta.

## 7. Después: reinstalar el framework (opcional)

1. Para habilitar ADB en stock hace falta toolya, que usa **WinUSB en MI_04**:
   `.\capture-kit\set-goggles-driver.ps1 -Driver winusb -Mi 04`.
   En un PC nuevo, antes hay que pre-confiar el certificado del `.cat` (ver `framework/install/`).
2. Instalar con `framework/install/install-the third-party framework-v2.ps1` (fuentes del dump V2) o con el instalador v1.
3. Para volver a usar DJI Assistant, repetir este documento desde el paso 1.
