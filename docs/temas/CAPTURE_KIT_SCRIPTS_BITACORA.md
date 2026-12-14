# Bitácora de scripts de `capture-kit/` (sesión ADB Goggles 3, 2026-12-04)

> **Propósito:** historia de **cada script** de `capture-kit/` relacionado con la recuperación
> de ADB en las Goggles 3 CON the third-party framework: qué hace, cómo evolucionó (iteraciones/fixes con su commit
> y el porqué) y su estado actual. Complementa el catálogo rápido de
> [`ADB_PERSISTENCIA_GOGGLES3.md`](ADB_PERSISTENCIA_GOGGLES3.md) §5 (que solo dice qué hace cada uno).
>
> Fuente: `git log -- capture-kit/*.ps1`. Hashes citados son reales. Orden ≈ cronológico.

---

## Flujo general (cómo encajan)

`set-goggles-driver` (WinUSB en MI_04) → `toolya adb --yes` (dispara `0x64`, ventana de root
~1.7 s) → el script hace su trabajo en esa ventana → revierte driver a libusb. Casi todos
comparten ese esqueleto; se diferencian en **qué hacen dentro de la ventana**.

---

## 1. `set-goggles-driver.ps1` — alternar driver de MI_04
- **Propósito:** poner MI_04 en `winusb` (para que toolya envíe DUML) o `libusb` (companion), vía
  `UpdateDriverForPlugAndPlayDevicesW` + DriverStore. Reversible, sin Zadig.
- **Evolución:** `4715fe4` (creado, tras descubrir en `c9f0fb2` que toolya no transmitía DUML por
  tener el driver equivocado en MI_04). Estable desde entonces.
- **Estado:** estable. Lo invocan casi todos los demás scripts.

## 2. `run-adb-attempt.ps1` — intento ADB + captura (pre-existente)
- **Propósito:** lanzar toolya + captura USB.
- **Evolución:** `4715fe4` integró el toggle de driver automático.

## 3. `run-adb-race.ps1` — experimento "ventana ADB" (el más iterado)
- **Propósito:** poner WinUSB, disparar `0x64`, **martillear** `adb`/PnP cada ~150 ms durante la
  ventana y registrar `adb-timeline.csv` / `pnp-timeline.csv` / pcap. Sirvió para probar que
  `0x64` da ROOT transitorio y medir el revert del watchdog.
- **Evolución (muchos fixes, casi todos de PowerShell 5.1 y del shell del dispositivo):**
  - `0eb9478` creado (distinguir watchdog H-A vs lease H-B).
  - `af7afb6` fix parseo PS 5.1 (el string de salto de línea con backticks rompía el parser → `[regex]` + `.Replace()`).
  - `c24550d` añade recon on-sight + confirma ROOT (adb-race-01).
  - `1cf204f` recon v2 (red RNDIS + flags the third-party framework, tras hallar adbd TCP 5555).
  - `d903180` front-load de lecturas instantáneas (adb-race-03 se cortaba en comandos lentos).
  - `24ebc83` añade `-MakePersistent` (test empírico: reescribe flag `VA1 <uuid> 1`).
  - `d606ad6` fix: comillas dobles corrompidas por PS 5.1 → `OnSightCmd` vacío.
  - `2a63a67` fix: escritura del flag vía job `adb wait-for-device shell` (timing).
  - `1e105da` fix: escritura SÍNCRONA con acceso exclusivo (el job competía con el martilleo).
  - `9bbdb35` fix: **comillas en los marcadores `##`** — el `#` sin comillas iniciaba comentario
    en el shell del dispositivo y anulaba toda la escritura (bug de fondo que vació 4 corridas).
- **Resultado/estado:** cumplió su objetivo (ROOT confirmado, revert medido). El test del flag
  (`-MakePersistent`) **se descartó** después: el flag en tmpfs no persiste (ver cold-test).

## 4. `cold-test-adb.ps1` — ¿ADB sube solo tras reboot/replug?
- **Propósito:** sin toolya, vigilar `adb devices` tras reconexión/reboot para ver si ADB es
  persistente.
- **Evolución:** `2d3ec2d` creado; `143f7ee` lo mejoró para vigilar **también la composición USB**
  (distinguir "flag funcionó pero falta driver" vs "arrancó en composición normal").
- **Resultado:** probó que el flag `VA1 …1` **NO** persiste (arranca en composición stock).

## 5. `pull-core-race.ps1` — primer pull de binarios del dispositivo
- **Propósito:** en la ventana de root, `adb pull` de `sbin`+`etc` + `getprop`.
- **Evolución:** `505e990` creado. Trajo `pluginloaderd` (135K), `bulk.token`, configs. Reveló
  que la ventana es amplia (pulls en decenas de ms) → habilitó la idea del espejo completo.

## 6. `pull-the third-party framework-mirror.ps1` — espejo organizado de `/blackbox/system/the third-party framework`
- **Propósito:** pull priorizado (libexec→var→árbol completo→adb) del árbol de the third-party framework.
- **Evolución:** `1f63f9c` creado (tras confirmar watchdog/handler en `pluginloaderd`).
- **Estado:** disponible para la extracción completa posterior.

## 7. `pull-device-access.ps1` — pull mínimo del helper
- **Propósito:** traer solo `libexec/the third-party framework-device-access` + `var/state` + `/blackbox/system/adb`
  para crackear la persistencia sin bajar el árbol entero.
- **Evolución:** `e69681f` creado. Trajo `the third-party framework-device-access` (27K) → RE del mecanismo.

## 8. `apply-persistent.ps1` — ejecutar el helper oficial `persistent`
- **Propósito:** correr `the third-party framework-device-access <modo>` (`persistent` por defecto) como root y leer
  de vuelta `adb.conf`/flag/log/status. Reversible con `-Mode persistent-disable`.
- **Evolución:** `8970fc7` creado (tras RE final del helper).
- **Resultado:** `rc=1` — no era autorización; `write_persistent` fallaba. Disparó los diag-*.

## 9–11. `diag-persistent.ps1` → `diag-persistent2.ps1` → `diag-space.ps1` — diagnóstico del rc=1
- **`diag-persistent.ps1`** (`329199c`): probe SELinux/mount + intento `setenforce 0`. Reveló
  SELinux **Permissive** y `/blackbox` **rw** (descartó ambas hipótesis); se cortó en `mount`/`dmesg`.
- **`diag-persistent2.ps1`** (`c9db6ab`): probe **corto** (sin `mount`/`dmesg`) con `df`.
  **Confirmó la causa: `/blackbox` al 100%** (3.8G/16M libres) → ENOSPC al escribir `adb.conf`.
- **`diag-space.ps1`** (`e371bb1`): probe read-only (`du`) para ver qué llena `/blackbox`.

## 12. `free-and-persist.ps1` — liberar `/blackbox` y reintentar
- **Propósito:** borrar datos descartables (`flight*`, `coredump`, `crash_log` — logs de vuelo
  irrelevantes para Felipe) SIN tocar `/blackbox/system/{the third-party framework,adb,bootstrap}` ni `/blackbox/upgrade`,
  y reintentar `the third-party framework-device-access persistent`.
- **Evolución:** `0e2efcf` creado.
- **Estado:** superado por `free-blackbox-bg.ps1` (foreground se cortaba a mitad del `rm`).

## 13. `free-blackbox-bg.ps1` — liberar `/blackbox` en segundo plano
- **Propósito:** borrar `flight*`/`coredump`/`crash_log` con `nohup … &` para que el borrado
  (GB, más largo que la ventana ADB) sobreviva al cierre de la ventana; marca fin en
  `/data/local/tmp/.rmdone`. No toca `the third-party framework`/`adb`/`bootstrap`/`upgrade`.
- **Evolución:** `af1439f` creado (tras que `free-and-persist.ps1` en foreground se cortara a
  mitad del `rm`). Dejó `/blackbox` al 29% (2.7G libres).
- **Estado:** cumplió (desbloqueó la escritura). El `rc=1` persistió pese al espacio → motivó
  el análisis de `write_persistent` (O_EXCL/rename) y `set-persist-manual.ps1`.

## 14. `set-persist-manual.ps1` — escribir `adb.conf` directo (el que funcionó)
- **Propósito:** en la ventana de root, escribir `/blackbox/system/the third-party framework/etc/adb.conf`=
  `persistent=1` DIRECTAMENTE (`printf > ; chmod 600`), saltando el `write_persistent` del helper
  (que falla por `O_EXCL`+rename). Lee `status`/`conf`/`flag`/`stale-tmp` antes y después.
- **Fundamento (RE):** `read_persistent` (0x3514), lo que el watchdog lee en boot, solo hace
  `strstr(adb.conf,"persistent=1")` → no necesita el `.tmp`+rename del helper.
- **Evolución:** `bd3d361` creado.
- **Resultado ✅:** `write_rc=0`, `adb.conf` (13 B) escrito, `status` → `"persistent":true`
  (`captures/setpersist-154552/`). **Pendiente:** reboot + `cold-test-adb.ps1` para confirmar
  que ADB sube solo. Reversible: `rm adb.conf` o `the third-party framework-device-access persistent-disable`.

## 15. `dump-all-frozen.ps1` — dump COMPLETO congelando el watchdog
- **Propósito:** como el cold-test probó que la persistencia-tras-reboot `❌` no se logra y la
  ventana de root dura ~5 s, este script hace el **backup completo de las gafas-con-the third-party framework** sin
  depender de persistencia: en la ventana de root hace **`SIGSTOP` a `pluginloaderd`** (congela el
  watchdog, que deja de revertir) → ADB queda estable → `adb pull -a` por carpeta de nivel
  superior (orden alfabético, excluye `/proc /sys /dev /acct /config /d /storage /mnt`),
  reanudable vía `_done.txt`. Restaura con **`SIGCONT`** + timer `nohup` de seguridad (auto-SIGCONT
  a `-MaxFreezeSec`, 45 min por defecto) y sonda previa que **aborta** si el freeze no aguanta.
- **Fundamento:** el watchdog ADB vive en `pluginloaderd` (RE confirmado); `SIGSTOP` lo detiene sin
  matarlo (init no lo respawnea), reversible. No borra/modifica datos.
- **Evolución:** creado esta sesión (tras cold-test `❌` y decisión de Felipe de priorizar el dump).
- **Estado:** **✅ ejecutado con éxito (full-dump-160932).** Freeze aguantó (sonda estable 26 s);
  dump de **3.9 GB / 5344 archivos** con the third-party framework; restauración OK (`SIGCONT`+driver). Salida en
  `captures/full-dump-20261204-160932/` (ignorada). Fix aplicado tras 1ª corrida: quitar `2>&1 | Out-Host`
  (convertía la salida normal de adb en errores rojos `NativeCommandError`) + resumen por carpeta/total.

---

## Scripts pre-existentes (contexto, no de esta sesión ADB)
- `run-session.ps1` / `stop-session.ps1` — orquestación de captura multicapa (Frida/USBPcap/mitm).
- `run-the third-party framework-opera.ps1` — captura de the third-party framework en Opera (`d321b90`, `bf24100`: `-KeepAdb`,
  `-RemoveMitmCertOnExit`).
- `clean-failed-captures.ps1` — cuarentena de capturas fallidas (`bf24100`).
- `frida/master.js` y `mitm/` — correcciones en `d321b90`, `fe1e30a` (LOGH, `DeviceIoControl`,
  `CloseHandle`). Ver `01_ESTADO_ACTUAL.md` (semáforo `capture-kit`).
