# Guía guiada de prueba en hardware — loader `ro.boot.json`/`self_lib` (Frente 3)

> **Para quién:** Felipe, con las gafas en la mano. **El asistente no toca hardware**; esto es el
> "haz exactamente esto y espera exactamente esto". Complementa el runbook técnico
> [`OPENDJI_FRENTE3_PRUEBA_HARDWARE.md`](OPENDJI_FRENTE3_PRUEBA_HARDWARE.md) y la base SELinux
> [`OPENDJI_B4_SELINUX_VENDOR_WRITE.md`](OPENDJI_B4_SELINUX_VENDOR_WRITE.md).
> **Estado:** nada ejecutado en gafas aún. Cada paso que **escribe** requiere tu OK.

## ¿Necesito gafas "stock"? ¿Tengo que reflashear firmware? → **NO hay que reflashear**
- **Usa la 2ª G3 de pruebas.** El test necesita la unidad en estado **stock** porque nuestro hook usa
  `ro.boot.json`, y si the third-party framework está instalado **ya usa ese mismo `ro.boot.json`** (apunta a su `the third-party framework-gui.json`):
  habría conflicto. Por eso se prueba sobre una unidad **sin the third-party framework**.
- **Para dejarla stock NO se reflashea.** Dos casos:
  1. **Tiene the third-party framework:** córrele `framework/install/uninstall-the third-party framework.ps1`. Dispara el **removedor oficial de
     the third-party framework** (`the third-party framework-removal`): restaura `/vendor/default.prop` (quita el hook `ro.boot.json`), restaura
     `the third-party framework-gui.json`, para servicios y borra `/blackbox/system/the third-party framework`. Tras reiniciar queda **100% stock,
     sin reflash**. (Ojo: tras desinstalar, el ADB se apaga en el siguiente arranque — era persistencia de
     the third-party framework; lo re-habilitas con toolya para el test.)
  2. **Ya está limpia:** no hay nada que hacer; arranca Enforcing y con ADB apagado.
- **¿Cuándo SÍ reflashearías?** Solo como **último recurso** si algo quedara irrecuperable (boot-loop que
  ni power-cycle, ni kill-switch, ni `--revert` arreglan, o `/vendor` corrupto). Nuestro instalador **solo
  toca `/vendor` (default.prop + 2 archivos) y `/data/local/tmp/wtfg3`, nunca `/system`** (dm-verity), y trae
  `--revert` + backup, así que para esta prueba **no debería hacer falta reflashear jamás**.

## Preparación (una vez)
1. Conecta la **2ª G3** por USB. Déjala stock (ver arriba).
2. Enciende **ADB root** (vía toolya, como en el flujo de `install-the third-party framework.ps1`). Verifica:
   ```
   adb devices                         # un device en estado 'device'
   adb shell id                        # uid=0 ... context=u:r:su:s0
   adb shell getprop ro.product.device # e3t_zv902
   adb shell getprop ro.build.version.incremental   # 32055 o 38460
   ```
3. Ten el loader compilado. Si no está, reconstrúyelo:
   ```
   powershell -ExecutionPolicy Bypass -File framework/buildkit/Build-Plugin.ps1 -Plugin loader   # -> framework/mods/build/libwtfg3_loader.so
   ```
   (o el `aarch64-linux-android28-clang ... -shared loader.c` del runbook técnico).

## Paso 0 — PRECONDICIÓN SELinux: poner **Permissive** (obligatorio)
En una unidad limpia SELinux arranca **Enforcing**, y en ese modo el dominio `su` (adb-root) **no puede
escribir `/vendor` ni `/data/local/tmp`** (B#4). Hay que pasarla a **Permissive** primero:
```
adb shell getenforce                 # probablemente 'Enforcing'
adb shell 'setenforce 0'             # intento directo
adb shell getenforce                 # ¿ya 'Permissive'? -> listo
```
Si sigue **Enforcing** (típico en unidad limpia; la policy bloquea `setenforce` a `su`), usa toolya
(escribe `selinux_state` por devmem, por la **interfaz ADB**):
```
adb kill-server                      # libera el handle del interfaz ANTES de toolya
toolya selinux permissive --yes      # (el mismo mecanismo que usa install-the third-party framework.ps1)
adb shell getenforce                 # -> 'Permissive'
```
> Es de sesión: tras reboot vuelve a Enforcing. El loader ya estará instalado, pero si quieres repetir el
> probe de escritura tras un reboot, vuelve a ponerla Permissive.

## Paso 1 — Dry-run (solo lectura, no escribe nada)
```
python framework/inject/g3_boot_json_install.py --dry-run
```
**Espera:** imprime el plan y el gate reconoce `e3t_zv902` + build `32055/38460`. No toca nada. Verás el
"Paso 0 PRECONDICIÓN" sobre Permissive en el plan.

## Paso 2 — Instalar (reversible, backup automático de `default.prop`) — **requiere tu OK**
```
python framework/inject/g3_boot_json_install.py --install \
    --loader framework/mods/build/libwtfg3_loader.so \
    --yes --i-own-this-device
```
**Espera:** "SELinux mode: Permissive" (si Enforcing, aborta — vuelve al Paso 0), remonta `/vendor` rw,
escribe `/vendor/etc/wtfg3.json` + `/vendor/lib64/libwtfg3_loader.so`, añade `ro.boot.json=...` a
`/vendor/default.prop` (con backup), crea `/data/local/tmp/wtfg3`, remonta `/vendor` ro.
Luego coloca un mod de prueba mínimo **antes** de reiniciar:
```
adb shell 'mkdir -p /data/local/tmp/wtfg3/mods'
adb push REA-QWEN/work/opendji-frente3-hwtest/mod_probe.so /data/local/tmp/wtfg3/mods/
```
(`mod_probe.so` exporta `wtfg3_mod_entry` y, al cargar, deja el marcador `rt-probe-loaded`. Si no lo tienes,
recompílalo desde `REA-QWEN/work/opendji-frente3-hwtest/mod_probe.c`.)

## Paso 3 — Reiniciar y verificar (gesto DJI de encendido)
Tras arrancar (la **UI stock debe verse normal, sin boot-loop**):
```
adb shell 'getprop ro.boot.json'                                  # -> /vendor/etc/wtfg3.json      (check #2)
adb shell 'P=$(pidof dji_glasses); cat /proc/$P/maps | grep libwtfg3_loader'   # .so mapeado          (check #2/3)
adb shell 'cat /data/local/tmp/wtfg3/loader.log'                   # mode=self_lib, "promoted RTLD_GLOBAL", mods loaded (check #3/4)
adb shell 'cat /data/local/tmp/wtfg3/rt-probe-loaded'              # existe -> el mod cargó            (check #3)
adb shell 'logcat -d | grep -iE "avc: *denied.*(wtfg3|vendor_configs|dji_glasses)"'   # VACÍO          (check #4)
adb shell 'logcat -d | grep -iE "dji_sys|dji_media|dji_blackbox|dji_camera" | grep -iE "error|abort|json"'   # limpio (check #6)
```

## Paso 4 — Kill-switch y revert (cerrar la prueba)
```
adb shell 'touch /data/local/tmp/wtfg3/DISABLED'    # el siguiente arranque ignora los mods (check #5)
python framework/inject/g3_boot_json_install.py --revert --yes --i-own-this-device
adb shell 'getprop ro.boot.json'                   # -> vacío
```
**Espera:** `/vendor/default.prop` **byte-idéntico** al backup y los archivos añadidos desaparecen.

## Red de seguridad (si algo sale mal, en orden)
1. **Power-cycle físico:** gesto DJI (toque corto + toque largo). 
2. **Kill-switch:** `adb shell 'touch /data/local/tmp/wtfg3/DISABLED'` → arranca stock.
3. **Revert total:** `--revert --yes --i-own-this-device` (restaura `default.prop` del backup).
4. **Último recurso:** `uninstall-the third-party framework.ps1` (si hubiera restos) / reflash (no debería hacer falta nunca).
`/system` nunca se toca (dm-verity).

## Matriz de éxito
| # | Qué prueba | Éxito |
|---|---|---|
| 1 | Permissive + escritura `/vendor` | `getenforce` = Permissive; install escribe sin `avc: denied` |
| 2 | Pickup de `ro.boot.json` | prop seteada + `libwtfg3_loader` en `maps` de `dji_glasses` |
| 3 | Yield 20 ms + `RTLD_GLOBAL` (sin deadlock bionic) | UI viva + log "promoted RTLD_GLOBAL" + `rt-probe-loaded` presente |
| 4 | State dir bajo SELinux | `loader.log` escrito, 0 AVC denials |
| 5 | Kill-switch + revert | arranque stock forzado / `default.prop` restaurado idéntico |
| 6 | Sanity 64 procesos | sin errores nuevos en logcat |

Si los 6 pasan en la 2ª G3, el arranque propio (#1 del programa de independencia) queda **probado en
hardware** y se puede pasar a la Vía B (dibujar en el menú).
