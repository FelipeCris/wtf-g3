# Frente 3 (OpenDJI `ro.boot.json`) — Runbook de prueba en hardware

> **Estado:** procedimiento listo; **nada ejecutado en gafas todavía**. Ejecutar en la
> **2ª G3 de pruebas** (`e3t_zv902`, build `32055`/`38460`) con ADB root encendido.
> Cada paso que **escribe** en las gafas requiere autorización explícita de Felipe.
> Relacionado: [`OPENDJI_FRENTE3_BOOT_JSON.md`](OPENDJI_FRENTE3_BOOT_JSON.md) y el borrador
> de PR `REA-QWEN/work/opendji-wt-boot-json.PR.md`.

## Artefactos ya compilados (en el PC)

Carpeta: `REA-QWEN/work/opendji-frente3-hwtest/` (ignorada; binarios, no se versionan):
- `libwtfg3_loader.so` — loader aarch64 (ELF64 DYN, 0 warnings `-Werror`; exporta solo
  `wtfg3_frames_flowed`/`wtfg3_health_active`/`wtfg3_health_signal`).
- `mod_probe.so` — mod mínimo de prueba (exporta `wtfg3_mod_entry`; en `init()` deja el
  marcador `/data/local/tmp/wtfg3/rt-probe-loaded` y llama `wtfg3_health_frame()`).
- Fuente del mod: `REA-QWEN/work/opendji-frente3-hwtest/mod_probe.c`.
- Instalador: `REA-QWEN/work/opendji-wt-boot-json/tools/root/g3_boot_json_install.py`.

Recompilar si hace falta (NDK r25c en `C:\Android\ndk\android-ndk-r25c`):
```
aarch64-linux-android28-clang -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden \
    -I <worktree>/mods -shared -o libwtfg3_loader.so <worktree>/mods/loader/loader.c
```

## Red de seguridad (siempre disponible)

- **Power-cycle físico**: gesto DJI (toque corto + toque largo en encendido).
- **Kill-switch**: `adb shell 'touch /data/local/tmp/wtfg3/DISABLED'` -> el loader corre stock.
- **Revert total**: `g3_boot_json_install.py --revert --yes --i-own-this-device`.
- `/system` **nunca** se toca (dm-verity). Solo se escribe `/vendor` + `/data/local/tmp/wtfg3`.

---

## Paso 1 — Dry-run (solo lectura, no escribe)
```
python tools/root/g3_boot_json_install.py --dry-run
```
Confirma que el gate reconoce la G3 (`e3t_zv902`, `32055`/`38460`) e imprime el plan. No toca nada.

## Paso 2 — Check #1: modo SELinux + escritura `/vendor` (incógnita RESUELTA off-device)

**Resuelto por B#4 + cross-check SELinux (2026-12-09):** la política stock **no declara dominios
permissive** ⇒ `su` (adb-root) es **enforcing** y **no** puede crear/escribir/relabel
`vendor_file`/`vendor_configs_file` ni escribir `/data/local/tmp` (`shell_data_file`). ⇒ en Enforcing
el probe de abajo dará `avc: denied` y `--install` **aborta** (gate `getenforce`). **Precondición:
poner el device en Permissive primero** (ruta ADB/toolya — `adb kill-server` antes; `setenforce`
adb-root NO sirve en unidad limpia). Comprobar modo con `adb shell getenforce`.
```
adb shell 'mount -o remount,rw /vendor && echo ok > /vendor/.wtfg3_probe && \
  ls -Z /vendor/.wtfg3_probe && rm -f /vendor/.wtfg3_probe && mount -o remount,ro /vendor'
```
- En **Permissive**: escribe/borra sin `Permission denied` (AVC auditados pero permitidos) -> el instalador sirve. OK
- En **Enforcing**: fallará (`avc: denied`) y `--install` aborta salvo `--allow-enforcing`; alternativa dura = escritor en dominio `dji_services` (como the third-party framework).

## Paso 3 — Instalar (reversible, backup automático) — **requiere autorización**
```
python tools/root/g3_boot_json_install.py --install \
    --loader REA-QWEN/work/opendji-frente3-hwtest/libwtfg3_loader.so \
    --yes --i-own-this-device
```
Luego, **antes** de reiniciar, coloca el mod de prueba y (opcional) arma el kill-switch:
```
adb shell 'mkdir -p /data/local/tmp/wtfg3/mods'
adb push REA-QWEN/work/opendji-frente3-hwtest/mod_probe.so /data/local/tmp/wtfg3/mods/
# si el mods_dir efectivo es /vendor/lib64/wtfg3-mods, empujar ahi en su lugar (ver loader.log)
```

## Paso 4 — Reiniciar y verificar (checks #2, #3, #4)
Reinicia con el gesto DJI. Tras arrancar:
```
adb shell 'getprop ro.boot.json'                         # -> /vendor/etc/wtfg3.json (check #2)
adb shell 'P=$(pidof dji_glasses); cat /proc/$P/maps | grep libwtfg3_loader'   # .so mapeado (check #2/3)
adb shell 'cat /data/local/tmp/wtfg3/loader.log'          # mode=self_lib, "promoted...RTLD_GLOBAL", mods loaded (check #3/4)
adb shell 'cat /data/local/tmp/wtfg3/rt-probe-loaded'     # prueba de que mod_probe cargo
adb shell 'logcat -d | grep -iE "avc: *denied.*(wtfg3|vendor_configs|dji_glasses)"'   # debe estar VACIO
```
**Critico:** la UI stock debe seguir viva (sin boot-loop). Si no arranca, power-cycle y/o kill-switch.

## Paso 5 — Check #5: kill-switch y revert
```
adb shell 'touch /data/local/tmp/wtfg3/DISABLED'   # siguiente arranque ignora mods
python tools/root/g3_boot_json_install.py --revert --yes --i-own-this-device
adb shell 'getprop ro.boot.json'                  # -> vacio
```
Verifica que `/vendor/default.prop` quede **byte-identico** al backup y que los archivos añadidos desaparezcan.

## Paso 6 — Check #6: sanity de los 64 procesos
```
adb shell 'logcat -d | grep -iE "dji_sys|dji_media|dji_blackbox|dji_camera" | grep -iE "error|abort|json"'
```
Debe estar limpio (el JSON custom es superset integro del stock).

---

## Matriz de validacion

| # | Que prueba | Exito |
|---|---|---|
| 1 | Modo SELinux + escritura `/vendor` via `su` | device en **Permissive** (B#4: en Enforcing `su` no escribe `vendor_file`); escribe/borra |
| 2 | Pickup de `ro.boot.json` en arranque | prop seteada + `.so` en `maps` de `dji_glasses` |
| 3 | Yield 20 ms + `RTLD_GLOBAL` (sin deadlock bionic) | UI viva + log "promoted RTLD_GLOBAL" + `rt-probe-loaded` presente |
| 4 | Acceso al state dir bajo SELinux | `loader.log` escrito, 0 AVC denials |
| 5 | Kill-switch + revert | arranque stock forzado / `default.prop` restaurado identico |
| 6 | Sanity 64 procesos | sin errores nuevos en logcat |

**Nota SELinux:** `/data/local/tmp` esta etiquetado `shell_data_file`; si `dji_glasses`
(`u:r:dji_services:s0`) no puede leer/escribir ahi, el loader quedara en modo stock sin
cargar mods (fail-safe) y habra que soportar un state dir alterno (`/data/dji/wtfg3`,
`system_data_file`) en un follow-up — es el check #4.
