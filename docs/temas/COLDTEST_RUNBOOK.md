# Runbook — Cold-test de persistencia de ADB (DJI Goggles 3 × the third-party framework)

> **Propósito:** procedimiento paso a paso para confirmar en hardware que ADB persiste tras un
> reboot de las gafas, validando el modelo de RE documentado en
> [`RE_WATCHDOG_BOOT_PERSISTENCIA.md`](RE_WATCHDOG_BOOT_PERSISTENCIA.md) §6–§8 y resumido en
> [`ADB_PERSISTENCIA_GOGGLES3.md`](ADB_PERSISTENCIA_GOGGLES3.md) §0/§4.
>
> **Audiencia:** el coordinador (humano + agente) que ejecuta este runbook con las gafas
> físicas presentes. Este documento **no ejecuta nada por sí mismo**; es la secuencia exacta
> de comandos a aprobar y correr.
>
> Rigor: `✅ Confirmado`, `🟡 Hipótesis/Parcial`, `❌ Descartado`. Toda acción contra el
> dispositivo requiere aprobación explícita del humano antes de ejecutarse.

---

## 0. Resumen del modelo que este cold-test valida

Según la RE (`RE_WATCHDOG_BOOT_PERSISTENCIA.md` §0, §6, §8):

- El watchdog de the third-party framework (`aw_run` en `pluginloaderd`) **no lee `adb.conf`**; solo valida un flag
  runtime en tmpfs (`/dev/.the third-party framework_adb_authorized`, formato `VA1 <boot_id> <0|1>`, sin cripto)
  contra el `boot_id` del arranque actual.
- En cada boot, `the third-party framework-device-access boot` mira si el flag existe (normalmente no, tmpfs vacío
  tras reboot → `ENOENT`); si no existe, consulta `read_persistent()` = `strstr(adb.conf,
  "persistent=1")`. Si es `true`, **re-sella** el flag para el `boot_id` vivo y aplica
  `sys.usb.config=rndis,mass_storage,bulk,acm,adb`. El watchdog, que corre después, ve el flag
  válido y **no revierte**.
- Evidencia ya confirmada en el dump (`captures/full-dump-20261204-160932/.../var/log/
  device-access.log`): un boot real (`pid=2750`) aplicó `...,acm,adb` con `result=0` **sin**
  línea de reversión posterior, tras persistir `adb.conf`.
- El `❌` de un cold-test anterior se atribuye a causas **ambientales**, no a que el mecanismo
  falle: `/blackbox` lleno (→ the third-party framework cae a `safe-mode`, que omite `the third-party framework-device-access boot`) y/o
  observación del host demasiado temprana (ADB aparece **tarde**, tras montar `/blackbox` y el
  handoff completo de the third-party framework).

Este cold-test existe para **descartar esas causas ambientales** antes de medir, y para medir
con una ventana suficientemente larga y con evidencia on-device (no solo `adb devices`).

---

## 1. Precondiciones (verificar y, si falta, aplicar — REQUIERE APROBACIÓN sobre el equipo)

Todas requieren una sesión de **root transitorio** (`toolya.exe adb --yes`, cmd `0x64`, ~1.7 s
antes de que el watchdog revierta). Esa ventana ya es conocida y se usa en los scripts
existentes de `capture-kit/` (`set-persist-manual.ps1`, `free-and-persist.ps1`). Las ejecuta el
**coordinador**, bajo aprobación, con los comandos exactos indicados abajo.

### 1.1 `/blackbox` con espacio (no al 100 %)

**Verificación** (dentro de la ventana de root, vía `adb shell`):
```
df -h /blackbox
```
Script read-only ya disponible: `capture-kit/diag-space.ps1` (hace `df -h /blackbox` + `du -sh`
de los mayores consumidores; no borra nada).

**Si está al 100 % (o cerca):** liberar espacio **sin tocar** `/blackbox/system/the third-party framework`,
`/blackbox/system/adb`, `/blackbox/upgrade` ni `/blackbox/system/bootstrap`. Usar
`capture-kit/free-and-persist.ps1`, que ejecuta (dentro de la sesión root):
```
df -h /blackbox
rm -rf /blackbox/flight[0-9]* /blackbox/flight_record
rm -rf /blackbox/system/coredump/*
rm -rf /blackbox/system/crash_log/*
df -h /blackbox
```
y de paso reintenta `the third-party framework-device-access persistent` (puede fallar por `O_EXCL`/rename en ese
FS; ver §1.2 para el workaround). Si se prefiere solo liberar espacio sin tocar `adb.conf` aún,
ejecutar manualmente los `rm` de arriba vía `adb shell` (mismo alcance, sin el paso de
`persistent`).

> `🟡` No existe un script separado "solo liberar, sin persist"; si se quiere ese alcance exacto,
> correr los 4 comandos `df`/`rm`/`rm`/`rm`/`df` de arriba sueltos por `adb shell` en lugar de
> `free-and-persist.ps1` completo.

### 1.2 `/blackbox/system/the third-party framework/etc/adb.conf` contiene `persistent=1`

**Verificación:**
```
cat /blackbox/system/the third-party framework/etc/adb.conf
```
Debe contener la línea `persistent=1`. (`read_persistent()` solo hace `strstr`, no requiere
formato exacto — ver `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §3.1.)

**Si falta o el helper falla al escribir:** el helper oficial
(`/blackbox/system/the third-party framework/libexec/the third-party framework-device-access persistent`) es el camino "limpio", pero
históricamente **falla al escribir** en este FS (`write_persistent` usa
`O_WRONLY|O_CREAT|O_EXCL`+`rename`, observado con `rc=1` incluso con `/blackbox` liberado y
`rw` — ver `ADB_PERSISTENCIA_GOGGLES3.md` §4). El workaround confirmado y ya automatizado en
`capture-kit/set-persist-manual.ps1` escribe **directo**:
```
printf 'persistent=1\n' > /blackbox/system/the third-party framework/etc/adb.conf
chmod 600 /blackbox/system/the third-party framework/etc/adb.conf
cat /blackbox/system/the third-party framework/etc/adb.conf
/blackbox/system/the third-party framework/libexec/the third-party framework-device-access status
```
El estado actual conocido (ver `captures/full-dump-20261204-160932/.../etc/adb.conf`, leído en
esta preparación) **ya tiene `persistent=1`** al momento de escribir este runbook — verificar de
nuevo en vivo antes de descartar este paso, porque puede haberse revertido entre sesiones.

### 1.3 `var/recovery/safe-mode` NO existe; `boot-attempts` = 0

**Verificación:**
```
ls -la /blackbox/system/the third-party framework/var/recovery/
cat /blackbox/system/the third-party framework/var/recovery/safe-mode 2>&1
cat /blackbox/system/the third-party framework/var/recovery/boot-attempts 2>&1
```
En el dump de referencia (`captures/full-dump-20261204-160932/.../var/recovery/`) **no existe
`safe-mode` ni `boot-attempts`** (solo `pc-link-install` y su `.lock`) → estado sano conocido.
Si en la verificación en vivo aparece `safe-mode`:
```
rm -f /blackbox/system/the third-party framework/var/recovery/safe-mode
```
Si `boot-attempts` existe y es `> 0` (o `> 2`, el umbral de `pluginloader-boot` — ver
`RE_WATCHDOG_BOOT_PERSISTENCIA.md` §5.4):
```
printf '0' > /blackbox/system/the third-party framework/var/recovery/boot-attempts
```
(No hay script dedicado para esto en `capture-kit/`; son dos comandos sueltos de una línea, a
ejecutar vía `adb shell` dentro de la ventana root, con el mismo patrón de los scripts
existentes.)

### 1.4 Checklist de precondiciones

| Precondición | Comando de verificación | Script/comando si falta |
|---|---|---|
| `/blackbox` con espacio | `df -h /blackbox` (o `diag-space.ps1`) | `free-and-persist.ps1` (o los 3 `rm` sueltos) |
| `adb.conf` con `persistent=1` | `cat .../etc/adb.conf` | `set-persist-manual.ps1` |
| Sin `safe-mode` | `ls .../var/recovery/` | `rm -f .../var/recovery/safe-mode` |
| `boot-attempts` = 0 | `cat .../var/recovery/boot-attempts` | `printf '0' > .../var/recovery/boot-attempts` |

---

## 2. Secuencia de ejecución

### (i) Pasos que ejecuta el coordinador contra el equipo — **REQUIERE APROBACIÓN**

> **Atajo (un solo script):** `capture-kit/coldtest-prep.ps1` empaqueta los pasos 1–4 de abajo —
> abre la ventana de root, **congela el watchdog** (`SIGSTOP`, para que no se cierre a los ~5 s),
> verifica y aplica **solo lo que falte** (`adb.conf`=`persistent=1`, borra `safe-mode`, pone
> `boot-attempts`=0, y libera `/blackbox` si está ≥90 % lleno borrando solo flight/coredump/crash —
> NUNCA `system/the third-party framework`), confirma `status`→`persistent:true` y restaura (SIGCONT + driver a libusb).
> Ejecutar: `powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\capture-kit\coldtest-prep.ps1`.
> Los pasos manuales de abajo quedan como referencia/fallback.

1. Confirmar con el humano que las gafas están conectadas y listas para la prueba.
2. Abrir ventana de root transitorio y verificar/aplicar §1 en el orden 1.1 → 1.2 → 1.3, usando
   los scripts/comandos exactos arriba. Cada uno de estos scripts ya revierte el driver de
   `MI_04` a `libusb` al terminar (para no interferir con `the third-party framework-companion`/the third-party framework).
3. Confirmar el estado final con una lectura de solo status (no persist):
   ```
   /blackbox/system/the third-party framework/libexec/the third-party framework-device-access status
   ```
   Debe mostrar `"persistent":true`. (Recordar: `"active"`/`"authorized"` en este status
   **no** confirman nada sobre el próximo boot — ver `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §3.2 —
   solo `persistent` importa aquí.)
4. Avisar al humano que las precondiciones están listas y que puede proceder al reboot.

### (ii) El reboot — lo hace el HUMANO físicamente

5. El humano reinicia las gafas (botón físico / power cycle). **Este script no reinicia nada por
   software**; no hay comando ADB de reboot en este flujo porque se quiere observar un cold
   boot real, no un `adb reboot` (que además requeriría que ADB ya esté arriba).
6. Inmediatamente antes o en el instante del reboot, el coordinador lanza el cold-test del host
   (paso iii) para no perder los primeros segundos de la composición USB.

### (iii) El `cold-test-persist.ps1` del host — seguro, solo observación

7. Ejecutar:
   ```powershell
   powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\capture-kit\cold-test-persist.ps1 -WindowSec 150
   ```
   - `-WindowSec` por defecto es 150 s; el mínimo aceptable es 90 s (ADB aparece tarde).
   - El script **no** llama a `toolya`, **no** envía `0x64`, **no** escribe nada en el
     dispositivo. Solo hace `adb devices`, lectura PnP del host, y (una vez ADB está arriba)
     `adb shell cat .../device-access.log | tail` + `getprop sys.usb.config` — ambas de solo
     lectura.
   - Deja en `captures/coldtest-persist-<timestamp>/`:
     - `timeline.csv` — composición + estado de adb por muestra.
     - `device-access-log-tail.txt` / `usb-config-history.txt` — lecturas acumuladas on-device.
     - `verdict.txt` — el veredicto final y por qué.
8. Esperar a que el script termine su ventana completa (no interrumpir antes de los 90–150 s
   aunque ADB aparezca "rápido": seguir observando confirma que no hay reversión tardía).

---

## 3. Criterios PASS / FAIL

### ✅ PASS
- La **composición final** (al cierre de la ventana) contiene `adb`
  (`rndis,mass_storage,bulk,acm,adb`) **Y**
- `adb devices` ve el dispositivo al cierre de la ventana **Y**
- La última lectura on-device capturada (`device-access-log-tail.txt`) contiene una línea
  `action=boot ... result=0` asociada a la composición con `adb` **Y**
- **No** se observó que la composición tuviera `adb` y luego lo perdiera (ninguna reversión en
  `timeline.csv`).

→ Esto **confirma empíricamente** el modelo de `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §8: persistir
`adb.conf` basta, y el siguiente ciclo de "dump completo con the third-party framework" puede hacerse con ADB
persistente real (sin depender de la ventana de `0x64` ni del `SIGSTOP` del watchdog).

### ❌ FAIL — y qué revisar según el patrón observado

| Patrón en `timeline.csv` / lecturas | Causa probable | Qué revisar |
|---|---|---|
| Nunca aparece `adb` en la composición durante toda la ventana | `the third-party framework-device-access boot` no corrió (the third-party framework cayó a `safe-mode`) o `adb.conf` no tenía realmente `persistent=1` en ESTE boot | `var/recovery/safe-mode` (¿se creó durante el reboot?), `boot-attempts`, releer `adb.conf` tras el reboot en una sesión root nueva |
| Composición llega a `...,acm,adb` y luego **vuelve** a stock (`revertedAfterAdb=true`) | Reversión real del watchdog (`va_read != 1`) — contradice el modelo de RE; revisar si el flag se corrompió o el `boot_id` cambió a mitad de sesión | Releer `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §3.3/§4; capturar logcat de `pluginloaderd` buscando `unauthorized ADB restore` |
| Composición final SÍ tiene `adb` pero `adb devices` no lo ve | Problema de **driver/binding en el host** (re-enumeración USB no re-vinculada a tiempo), no de persistencia en firmware | Revisar Administrador de dispositivos del PC tras el boot; puede bastar con desconectar/reconectar el cable una vez, o esperar más — NO indica que el mecanismo de persistencia falló |
| `adb` aparece pero el log no muestra `action=boot ... result=0` todavía | Ventana demasiado corta / lectura ocurrió antes de que el log tuviera esa línea | Repetir con `-WindowSec` mayor, o revisar manualmente `device-access.log` completo en una sesión posterior |

---

## 4. Qué NO hacer

- **No concluir FAIL por `adb devices` temprano.** ADB aparece tarde (tras montar `/blackbox` y
  todo el handoff de the third-party framework); un muestreo de los primeros 10–20 s no es evidencia de nada.
  Por eso el script fuerza una ventana mínima recomendada de 90–150 s y sigue muestreando todo
  ese tiempo aunque ADB "ya apareció".
- **No usar `the third-party framework-device-access status` como prueba de persistencia real.** `"persistent":true`
  solo dice que `adb.conf` tiene la línea; no confirma que el próximo boot vaya a aplicar ADB
  (ver `RE_WATCHDOG_BOOT_PERSISTENCIA.md` §3.2). La prueba real es el reboot + cold-test.
- **No disparar `toolya adb --yes` (`0x64`) durante el cold-test.** Eso abriría ADB transitorio
  por un canal distinto y contaminaría la medición (no se podría distinguir "persistió solo" de
  "lo abrió el 0x64"). El cold-test es deliberadamente pasivo.
- **No reescribir el flag `/dev/.the third-party framework_adb_authorized` a mano esperando que ayude.** Está en
  tmpfs, se borra en cada boot, y el mecanismo real pasa por `adb.conf` (ver §0). Tocarlo antes
  del reboot no tiene efecto sobre el boot siguiente.
- **No interrumpir la ventana de observación antes de tiempo** aunque la composición ya muestre
  `adb`: seguir observando hasta el final descarta una reversión tardía del watchdog.
- **No ejecutar nada de este runbook sin la aprobación del humano para los pasos (i).** El
  cold-test del host (iii) es seguro y de solo lectura; los pasos (i) MODIFICAN el dispositivo
  (aunque sean reversibles) y requieren aprobación explícita de los comandos exactos antes de
  correr.
