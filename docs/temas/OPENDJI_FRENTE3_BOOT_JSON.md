# Bitácora del Frente 3 de OpenDJI

## 2026-12-07 — Verificación local del relevo

- ✅ **Confirmado.** La rama `contrib/g3-ro-boot-json-loader`, en
  `REA-QWEN/work/opendji-wt-boot-json/`, apunta a `c140dbf`. `git status --porcelain=v1`
  no muestra cambios versionados y `git rev-list --left-right --count upstream/main...HEAD`
  devuelve `0 0` frente a la referencia local de `upstream/main`.
- ✅ **Confirmado.** Existen `snapshots/baseline-20261124/`,
  `REA-QWEN/work/ota_rootfs/01.00.1400/`, `captures/full-dump-20261204-160932/`
  y `REA-QWEN/work/opendji-wt-boot-json/analysis/`. El inventario comprueba presencia en disco.
  El [relevo](OPENDJI_HANDOFF_FRENTE3_BOOT_JSON.md) identifica el volcado como procedente de
  un dispositivo modificado.
- 🟡 **Sin verificar.** La hipótesis del relevo sobre `libduml_frwk.so` sigue abierta en
  `01.00.1400` y `01.00.1600`. Esta revisión no analizó binarios ni ejecutó pruebas de host,
  compilaciones o pruebas de hardware. *(Resuelta más abajo: RE profunda de `libduml_frwk.so`
  en ambas versiones.)*
- ⛔ **Bloqueado.** El diseño y la implementación de la carga persistente de código al
  arranque, junto con su instalador, quedaron pendientes. No existe el borrador
  `REA-QWEN/work/opendji-wt-boot-json.PR.md` en el checkout local.

## 2026-12-07 — RE profunda del mecanismo `ro.boot.json` / `self_lib` (sesión Qwen local)

Evidencia: descompilación Ghidra headless de `libduml_frwk.so` 1600
(`REA-QWEN/work/opendji-wt-boot-json/analysis/frwk1600.so`, sha256
`917F9FBFDAF977D7B323A577E8EDD27272112D96152AA435DF64597323A11C36`, idéntico al de
`snapshots/baseline-20261124/files/system/lib64/`) y de 1400
(`analysis/1400/lib64/libduml_frwk.so`). Logs: `analysis/ghidra-decomp-f3.log`,
`ghidra-decomp-f3b.log`, `ghidra-decomp-f3-parity1400.log` (UTF-16LE; leer con
`Get-Content`). Fuentes DJI: `hardware/dji/duml/framework/sketch/sketch_json.c` y
`sketch_init.c` (rutas embebidas en los logs).

### 1. Cadena de resolución del JSON — ✅ Confirmado

`duss_sketch_update_attrib` (1600 @0x139450, 1400 @0x1391fc):

1. `prctl(PR_GET_NAME)` → nombre del proceso (≤15 chars).
2. Orden de candidatos (cada uno con `access(R_OK)` vía `duss_access_file`):
   `/system/etc/<nombre>.json` → `$DJI_JSON` → `ro.boot.json` → `attrib[0xA8]`
   (fallback del llamador).
3. `duss_get_json_name_from_cmdline` (@0x1386ec): `property_get("ro.boot.json")` →
   buffer global de 32 B (`strncpy 0x1f`) → **la ruta del JSON debe medir ≤31 chars**.
4. `duss_sketch_get_config_file_name` (@0x138784): `$DJI_JSON` → `ro.boot.json` →
   `/system/etc/dji.json`. Es lo que `dji_glasses` pasa en `attrib[0xA8]`
   (main @0xf720: `memset(attrib,0,208)`; `attrib[0xA8] =
   duss_sketch_get_config_file_name()`; `duss_sketch_initialize(attrib)`).
5. Stock 1600: no existe `/system/etc/dji_glasses.json`; `DJI_JSON` sin definir;
   `ro.boot.json` sin definir (`snapshots/baseline-20261124/files/vendor/default.prop`
   = 8 líneas, sin `ro.boot.json`) → el stock resuelve `/system/etc/dji.json`
   (existe, 218114 B).
6. Extra: `dji_glasses` hace `property_get("ro.boot.mode","",0)` +
   `strcasecmp(_, "Charger")`; si coincide salta a 0xf834 (rama modo cargador,
   omite esta inicialización). 🟡 Rama no analizada a fondo.

### 2. Dominio por proceso y claves — ✅ Confirmado

- Dominio = `root["process"][nombre_prctl]`. Si falta → warn
  `Can't find process of %s domain!` y se omite `log`/`self_lib` (la sección `hal`
  es global e independiente del dominio).
- Stock 1600 `dji.json`: **ya existe** el dominio `process.dji_glasses` (línea 619,
  con `log`, `blackbox`, `gls_battery`, `perf_test`). También
  `process.dji_media_serve` y `process.dji_media_playe` con
  `self_lib:[{"name":"libduml_vcodec.so"}]` (líneas 868-916).
- `self_lib`: arreglo por dominio; cada ítem usa la clave `"name"`; se `strdup`-an a
  una tabla global de **máx. 8** (`DAT_002c5a60`, tabla `0x271690`); log
  `Add self_lib %s result %d`. API runtime: `duss_sketch_add_hal_lib` (mismos
  límites) / `duss_sketch_remove_hal_lib` / `duss_sketch_close_hal_lib` (dlclose).
- Clave ausente → warn `Can't find self_lib domain!` (no es error fatal).

### 3. Sección `hal` y fallback `self_lib` — ✅ Confirmado

`json_parse_hal` (dentro de `update_attrib`, gated por `DAT_002c5a64==0`):

- `root["hal"]["device_list"]` (global). Stock: **82 dispositivos**.
- Librería principal: `dlopen(getenv("HAL_LIB") ?? "libduml_hal.so", RTLD_LAZY=2)`;
  el handle se guarda en `on_hal_lib_opened` (@0x13a740; arreglo de **máx. 9**
  handles, `DAT_002c5a64/0x2c5a68`).
- Por entrada: `json_parse_hal_item` (@0x13a894) hace `dlsym` de `attach` y
  `detach` en la librería principal; "éxito" = **ambos** símbolos resueltos
  (entrada de 32 B: nombre, attach, detach).
- **Fallback**: solo si la entrada falla y hay `self_lib`, itera cada `self_lib`:
  `dlopen(name, 2)` → `on_hal_lib_opened` → `json_parse_hal_item`; éxito →
  `Find symbol in self_lib %s success` + break; fallo →
  `Can't find symbol in self_lib %s` + siguiente. Arreglo de handles lleno → break.
- Stock 1600 `libduml_hal.so` (baseline) exporta 63 `duss_hal_attach/detach_*`;
  faltan exactamente 4: `duss_hal_attach_vdec`/`detach_vdec`
  (`/dev/wl_vdec0-3`) y `duss_hal_attach_dji_venc`/`detach_dji_venc`
  (`/dev/wl_venc0-3`). Los提供e `libduml_vcodec.so` (8 símbolos: attach/detach
  vdec, idec, dji_venc, verislcon_ienc) → de ahí el `self_lib` stock en los
  dominios media.
- **Punto clave para OpenDJI**: una librería que NO exporta attach/detach también
  se `dlopen`-ea (su constructor corre) cuando alguna entrada falla; el fallo de
  resolución es benigno. Ese es el patrón the third-party framework.

### 4. `duss_sketch_initialize` — ✅ Confirmado

- Una vez por proceso (si ya inicializado → warn + `exit(-1)`).
- `calloc(1,0xd0)` attrib; máscara de señales; `duss_log_initialize`;
  **`duss_sketch_update_attrib(attrib)` con el retorno IGNORADO** → un JSON
  malformado degrada (sin dispositivos ni self_libs, con logs de error) pero no
  aborta el proceso. Luego `duss_log_control`/`duss_dump_initialize`/
  `duss_osal_initialize`/`duss_tm_initialize`.
- **64 binarios** de `system/bin` referencian `duss_sketch_initialize`
  (`dji_glasses`, `dji_media_server`, `dji_media_player`, `dji_sys`, `dji_arhome`,
  `dji_camera3`, …): `ro.boot.json` afecta a **todos** los procesos DJI → el JSON
  custom debe ser copia íntegra del stock (superset), no un mínimo.
- `bb_json_initialize` (@0x1a4f8c, subsystem blackbox-dls) usa la **misma cadena**
  (`/system/etc/<nombre>.json` → `DJI_JSON` → `ro.boot.json` →
  `/system/etc/dji.json`) y además lee `/system/etc/dji_bb_dls.json` por separado;
  consume `root["blackbox"]` (`flow_stat_info`, `cache_flush_*`, `storage.partitions`
  etc.) → refuerza la copia íntegra. 🟡 Lógica completa de bb_json no volcada
  línea a línea.

### 5. Paridad 1400 ≡ 1600 — ✅ Confirmado

- Las 8 funciones compartidas son **idénticas** tras normalizar direcciones/globales
  (`duss_sketch_update_attrib`, `duss_sketch_get_config_file_name`,
  `duss_get_json_name_from_cmdline`, `duss_sketch_initialize`,
  `duss_sketch_deinitialize`, `duss_sketch_add_hal_lib`, `duss_sketch_get_dji_json`,
  `duss_get_device_type_from_cmdline`); solo cambian las direcciones (1400 ≈
  -0x254). Diff normalizado con python (logs `ghidra-decomp-f3*.log`).
- `dji.json` 1400 vs 1600: `device_list` 82≡82 idéntico; bloques `self_lib`
  idénticos; dominios `process` idénticos. Las 74 líneas que difieren son
  blackbox/interconnect (1600 agrega `interconnect_service`, `optee_log`, etc.).
- `libduml_frwk.so` 1400: `analysis/1400/lib64/libduml_frwk.so` (mismas cadenas
  `ro.boot.json`/`self_lib`/mensajes, distintos offsets).

### 6. Receta the third-party framework en el dispositivo real (dump 1600 con mod) — ✅ Confirmado

Fuente: `captures/full-dump-20261204-160932/` (dispositivo modificado; el handoff
lo documenta).

- `/vendor/default.prop`: **+1 línea** vs stock:
  `ro.boot.json=/vendor/lib64/the third-party framework-gui.json` (28 chars ≤31 ✓).
- `/vendor/lib64/the third-party framework-gui.json` (218238 B) = `dji.json` stock + **exactamente una
  línea** (diff `Compare-Object` = 2 líneas): el `},` que cierra
  `process.dji_glasses` se reemplaza por
  `,"self_lib":[{"name":"/vendor/lib64/libthe third-party framework-gui-boot-<sha256>.so"}]}`.
- `libthe third-party framework-gui-boot-*.so` (31176 B, 55 FUNC): exporta `the third-party framework_gui_manager_prepare`,
  `log_append`, `log_appendf` + imports libc; **cero `duss_hal_attach/detach`** →
  se usa como disparador de `dlopen` (constructor), no como proveedor de símbolos.
- **SELinux sin cambios**: `plat_property_contexts` del dump tiene catch-all
  `* → u:object_r:default_prop:s0` (ninguna entrada explícita `ro.boot.json`);
  ningún `*_contexts` del dump menciona "the third-party framework"; el `/init` del dump (2213456 B)
  contiene las cadenas `/system/etc/prop.default`, `/default.prop`,
  `/vendor/default.prop`, `/vendor/build.prop` y las rutas de
  `plat/vendor_property_contexts` → init importa `/vendor/default.prop` y etiqueta
  las propiedades. `dji_glasses.rc`: servicio sin `seclabel` (dominio por
  transición automática; consistente con `dji_services` según
  `findings/mods-and-ui/mod-framework-and-bionic.md` §2.3).
- the third-party framework además trae `libthe third-party framework-boot-prep-*.so` (2272080 B) — presuntamente el shim
  `LD_PRELOAD` (no analizado en este frente).

### 7. Implicaciones para el PR #3 de OpenDJI — 🟡 Diseño, pendiente de implementación

- Receta mínima (patrón the third-party framework, verificado en dispositivo real):
  1. Copiar `dji.json` stock → `/vendor/etc/wtfg3.json` (ruta ≤31 chars).
  2. Agregar a `process.dji_glasses`:
     `"self_lib":[{"name":"/vendor/lib64/libwtfg3_loader.so"}]`.
  3. Agregar `ro.boot.json=/vendor/etc/wtfg3.json` a `/vendor/default.prop`.
  4. Sin cambios SELinux; sin `LD_PRELOAD` para el loader.
- El loader pasa a ser `dlopen`-eado por frwk durante `duss_sketch_initialize`
  (main temprano) → **la trampa de deadlock bionic de `LD_PRELOAD` no aplica**
  (dlopen después de la configuración del linker); `display-hook` sigue necesitando
  `LD_PRELOAD` (interposición de PLT del host, findings §2.2).
- Un JSON único rige los 64 procesos → debe ser superset íntegro del stock; un JSON
  malformado degrada (sin devices attach) pero no aborta.
- `dji_glasses` se re-ejecuta (findings §1) → el constructor del loader corre en
  cada exec; el crash-guard `flock` vigente sigue siendo válido.
- OTA reescribe `/vendor/default.prop` y `/vendor/lib64` → reinstalación post-OTA
  (igual que cualquier mod).
- Límites duros: ruta ≤31 chars; `self_lib` ≤8; handles hal ≤9; nombre de dominio
  ≤15 chars (prctl).

### 8. Pendientes / siguientes pasos

- 🟡 Verificar a nivel de política (sesearch sobre `precompiled_sepolicy` del dump)
  la regla de lectura de `default_prop` desde el dominio de `dji_glasses`
  (empíricamente funciona: the third-party framework corre en el dispositivo).
- 🟡 Volcar la lógica completa de `bb_json_initialize` si el frente lo requiere.
- 🟡 Analizar la rama `ro.boot.mode=Charger` de `dji_glasses` (0xf834).
- ❌ Nada ejecutado en hardware aún (sin autorización).
- Siguiente: borrador del PR #3 en el worktree (adaptar `loader.c` a la ruta
  `dlopen`, generador de JSON template, `install_mods.py`, tests host), con commits
  incrementales y bitácora en el worktree de OpenDJI.

## 2026-12-08 — Implementación Frente 3: arranque, auditoría del borrador y plan

### Auditoría del borrador previo (`opendji-pr-boot-json`) frente a upstream (`c140dbf`) y la RE

- ✅ **Confirmado (NDK r25c `dlfcn.h:59-64`, LP64 aarch64).** En Android 9 API 28 (64-bit), `RTLD_LOCAL=0`, `RTLD_LAZY=0x1`, `RTLD_NOW=0x2`, `RTLD_NOLOAD=0x4`, `RTLD_GLOBAL=0x100`. La llamada de `libduml_frwk.so` stock `dlopen(name, 0x2)` corresponde a `RTLD_NOW | RTLD_LOCAL` en aarch64, lo que confirma que la auto-promoción a `RTLD_GLOBAL` (`dlopen(self_path, RTLD_NOW | RTLD_NOLOAD | RTLD_GLOBAL)`) es necesaria en modo `self_lib` para que los mods resuelvan `wtfg3_health_signal` con `dlsym(RTLD_DEFAULT, ...)`.
- ✅ **Confirmado (identidades stock G3 `1400`/`1600`).** `snapshots/baseline-20261124/files/system/build.prop` y `vendor/default.prop` confirman `ro.product.device=e3t_zv902`, `ro.build.version.incremental=38460` (`01.00.1600`, `ro.dji.build.version=10.00.67.17`). `findings/root-and-security/g3-root-and-comparison.md` y `docs/02_CONOCIMIENTO_CONFIRMADO.md` confirman `32055` para `01.00.1400`. `snapshots/baseline-20261124/files/vendor/etc/file_contexts` confirma `/vendor(/.*)?` → `u:object_r:vendor_file:s0`, `/vendor/etc(/.*)?` → `u:object_r:vendor_configs_file:s0`, `/system/bin/dji_glasses` → `u:object_r:dji_services_exec:s0`.
- ❌ **Regresiones detectadas en el borrador no confiable (`REA-QWEN/work/opendji-pr-boot-json/mods/loader/`):** no se copia a ciegas porque viola `CONTRIBUTING.md` §9 (altera la ruta compartida `LD_PRELOAD` usada en N3+G3):
  1. `wtfg3_resolve_mods_dir()` cambiaba el fallback sin `WTF-G3_MODS_DIR` de `/vendor/wtfg3/mods` a `/vendor` también en modo `LD_PRELOAD` (cambia el comportamiento de upstream).
  2. `early_disabled_present()` retornaba silenciosamente antes de abrir `loader.log` y antes de `clear_runtime_flags()` también en `LD_PRELOAD` (upstream abre el log, limpia `rt-*` y registra `DISABLED present`).
  3. El comentario citaba `/vendor/lib64/wtfg3-boot.json` en lugar de `/vendor/etc/wtfg3.json` (21 chars ≤ 31).
  4. `wtfg3_loader_ctor()` invocaba `dladdr()` incluso cuando `LD_PRELOAD` está ausente (no hace falta tocar el linker dentro de `.init_array` en la ruta `self_lib`).

### Plan de implementación (commits incrementales en `contrib/g3-ro-boot-json-loader`)

1. `mods/loader/loader_config.h` + `mods/loader/test_loader.c` — lógica pura header-only (detección de modo `LD_PRELOAD` vs `self_lib`, resolución `mods_dir` con separación estricta de modo, filtro de candidatos `mod_`/`wtfg3_` en dirs compartidos `/vendor/lib64`/`/vendor/lib`, parser de estado y paso `crash_guard_step`, limpieza `rt-*`) + tests host demostrando equivalencia exacta de `LD_PRELOAD`.
2. `mods/loader/loader.c` — partir del upstream `c140dbf`, conservar la ruta `LD_PRELOAD` 100 % idéntica (diff función por función), y añadir la ruta `self_lib` aditiva (kill-switch temprano por syscall, hilo detached con espera para liberar el lock del linker bionic, auto-promoción `RTLD_GLOBAL`, `mods_dir` fallback `/vendor`, crash-guard `flock`+watchdog). Cero símbolos exportados nuevos.
3. `tools/root/g3_boot_json_install.py` — instalador/reversor Python 3 stdlib, `--dry-run` por defecto, `--check`/`--selftest` offline (límites RE: ruta ≤31, `self_lib` ≤8, dominio ≤15, handles ≤9, JSON superset válido), `--install` y `--revert`, gate fail-closed `e3t_zv902` + `{32055, 38460}`, lectura en vivo de `/system/etc/dji.json` (cero firmware embebido), preservación de inodo/modo/contexto de `/vendor/default.prop`.
4. `mods/loader/test_host.sh` + `mods/Makefile` + verificación cross-compile aarch64 con NDK r25c API 28 (`-Wall -Wextra`, 0 warnings, `llvm-nm -u`).
5. Borrador de PR en `REA-QWEN/work/opendji-wt-boot-json.PR.md` y cierre de bitácora.

### Avance incremental (2026-12-08)

- ✅ **Paso 2 (`0deda22` en OpenDJI) — `mods/loader/loader_config.h` + `mods/loader/test_loader.c`:**
  - Compilado en host con `gcc 16.2.0 -O2 -Wall -Wextra -Werror` (0 warnings).
  - Ejecutado: `test_loader: OK (39 checks passed)`, incluyendo tests explícitos de equivalencia `LD_PRELOAD` (ignora `<state>/mods_dir`, ignora fallbacks `/vendor`, mantiene `/vendor/wtfg3/mods` por defecto y escaneo `*.so` sin prefijo) y tests `self_lib` (detección exacta por token basename, cadena `env -> file -> /vendor fallbacks`, protección de `/vendor/lib64` y `/vendor/lib` con prefijo `mod_`/`wtfg3_`, parser resiliente de estado + máquina de estados `crash_guard_step`, limpieza `rt-*`).
  - Verificado con `check_repo.py staged --strict` (`OK`) y `git ls-files --eol` (`i/lf`).
- ✅ **Paso 3 (`783e90c` en OpenDJI) — `mods/loader/loader.c`:**
  - Partiendo de upstream `c140dbf`, la ruta `LD_PRELOAD` (N3+G3) conserva idéntico flujo, logs, `clear_runtime_flags_ld_preload`, `crash_guard_allows`, resolución `mods_dir`, escaneo de candidatos y threads `watchdog`/`health_writer`.
  - Modo `self_lib` aditivo: kill-switch temprano por syscall `access(<state>/DISABLED)`, hilo detached `loader_self_lib_worker` con `usleep(20 ms)` para liberar el lock del linker bionic (fail-closed si `pthread_create` falla), `promote_self_global` (`RTLD_NOW|RTLD_NOLOAD|RTLD_GLOBAL`), resolución `mods_dir` con fallback `/vendor` y filtro `mod_`/`wtfg3_` en `/vendor/lib{,64}`.
  - Cross-compile verificado con Android NDK r25c `aarch64-linux-android28-clang -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -shared`: **0 warnings**, `DT_NEEDED` = `[libdl.so, libc.so]` solamente, símbolos exportados (`llvm-nm -D --defined-only`) = exactamente los 3 de upstream (`wtfg3_frames_flowed`, `wtfg3_health_active`, `wtfg3_health_signal`; cero símbolos nuevos), `llvm-nm -u` solo símbolos estándar bionic/libdl.
  - Verificado con `check_repo.py staged --strict` (`OK`) y `git ls-files --eol` (`i/lf`).
  - 🟡 **Pendiente de hardware:** ejecución en vivo en G3 `1400`/`1600` bajo `u:r:dji_services:s0` (espera 20 ms, promoción `RTLD_GLOBAL`, escritura de `loader.log`/`state` bajo `/data/local/tmp/wtfg3`).
- ✅ **Paso 4 (`f7bcf6c` en OpenDJI) — `tools/root/g3_boot_json_install.py`:**
  - Python 3 stdlib únicamente; `--dry-run` por defecto (read-only); `--install`/`--revert` exigen `--yes --i-own-this-device` (aplicación manual en hardware).
  - Gate fail-closed: `ro.product.device == "e3t_zv902"` y `ro.build.version.incremental in {"32055", "38460"}` (rechaza N3 y builds desconocidos).
  - Lee `/system/etc/dji.json` del dispositivo en vivo (cero firmware embebido), valida todos los límites de la RE (ruta ≤31, dominio ≤15, `self_lib` ≤8, handles ≤9, JSON superset válido), escribe `/vendor/etc/wtfg3.json` + `/vendor/lib64/libwtfg3_loader.so`, respalda `/vendor/default.prop` (+ SHA-256), actualiza `default.prop` in-place preservando inodo/modo/SELinux, y remonta `/vendor` a `ro` en bloque `finally`.
  - Ejecutado offline: `--selftest` → `OK (30 checks passed)`; `--check --input-json snapshots/baseline-20261124/files/system/etc/dji.json --loader <libwtfg3_loader.so>` → `OK: loader ELF aarch64 verified` + `OK: offline JSON check passed (domains=25, hal_devices=82, self_lib=1, out_bytes=329791)`.
  - Verificado con `check_repo.py staged --strict` (`OK`) y `git ls-files --eol` (`i/lf`).
  - 🟡 **Pendiente de hardware:** ejecución real de `--install` y `--revert` en G3 `1400`/`1600` (y confirmar si `/vendor` en G3 permite escritura directa vía `su` tras `mount -o remount,rw /vendor` o requiere ruta `dji_services` como en N3).
- ✅ **Paso 5 (`7b75b89` en OpenDJI) — `mods/loader/test_host.sh` + `mods/Makefile`:**
  - Cableado `test_loader.c` en `mods/loader/test_host.sh`, dependencias `loader_config.h`/`marker.h` en `$(LOADER)` de `mods/Makefile` y `tools/root/g3_boot_json_install.py --selftest` en `make test-health`.
  - Verificación completa en host/NDK: `test_loader.c` (39/39 checks con `gcc 16.2.0 -Wall -Wextra -Werror` + compila 0 warnings con `aarch64-linux-android28-clang -Wall -Wextra -Werror`), `loader.c` (NDK r25c aarch64 API 28, 0 warnings), `test_field_health.py` (`OK`), `mod_toggle.py --self-test` (`OK`), `g3_boot_json_install.py --selftest` (30/30 `OK`), `check_repo.py tree --strict` (`OK`).
  - 🟡 **No ejecutado en host Windows (POSIX-only):** `test_health.c` y `test_hookkit.c` requieren `<dlfcn.h>`/`-rdynamic` de Linux/WSL2 (sin cambios en este PR; validar en Linux/WSL2 con `sh mods/loader/test_host.sh`).
- ✅ **Paso 6 — Borrador de PR (`REA-QWEN/work/opendji-wt-boot-json.PR.md`) y cierre:**
  - Escrito siguiendo `.github/pull_request_template.md` y `CONTRIBUTING.md` §§1–9: tabla de evidencia ✅/⚠️/❌, pruebas ejecutadas vs no ejecutadas, checklist de *pending hardware checks*, auditoría función-por-función de equivalencia N3 + *Notes for N3 maintainers (unverified)*, y confirmación de cero símbolos exportados nuevos.
  - Grep de higiene sobre los 5 archivos nuevos/editados + borrador de PR: 0 coincidencias de datos personales, rutas locales, seriales, claves o términos ajenos al clean-room.
  - ❌ **Sin push, sin PR abierto, sin comandos contra hardware** (entrega lista para revisión y publicación por el coordinador).

## Cross-check SELinux con B#4 — precondición de modo (hallazgo 2026-12-09)

**Verificado off-device** (política CIL stock, sin hardware). El instalador escribe, como
**adb-root (dominio `su`)**, `/vendor/lib64/libwtfg3_loader.so` (`vendor_file`),
`/vendor/etc/wtfg3.json` (`vendor_configs_file`), modifica `/vendor/default.prop` (`vendor_file`)
y crea `/data/local/tmp/wtfg3` (`shell_data_file`). Según `OPENDJI_B4_SELINUX_VENDOR_WRITE.md`:

- `su` **no** tiene allow para `create`/`write`/`relabelto` sobre `vendor_file`/`vendor_configs_file`
  (solo `dji_services` crea `vendor_file`, `vendor_sepolicy.cil:1729`).
- `su` **no** puede escribir `shell_data_file` (`/data/local/tmp`) — solo `shell` (B#4 §2.3).
- ✅ **La política stock declara CERO dominios permissive** (`grep -i permissive` sobre
  `plat_sepolicy.cil`+`vendor_sepolicy.cil` → vacío; `(type su)` existe con 260 reglas, ninguna
  permissive) ⇒ `su` es **enforcing**.

**Consecuencia:** en un device stock (Enforcing) los pasos 7-10 del instalador **serían DENEGADOS**
por SELinux ⇒ `/vendor` podría quedar a medias. the third-party framework evita esto escribiendo desde un proceso en
dominio `dji_services` (vía su instalador sellado/TEE), ruta que un instalador por adb-root no puede
replicar directamente.

**Resolución (precondición, no bug del loader):** el device debe estar en **Permissive** antes del
`--install` (vía la ruta de la interfaz ADB tipo toolya; `setenforce` por adb-root no funciona en
unidad limpia — memoria `gafas-limpias-selinux-permissive`). Alternativas: (b) un escritor en dominio
`dji_services`; (c) el `.so` no se puede mover fuera de `/vendor/lib64` (dji_services solo mapea ahí,
B#4 §2.4).

**Cambio aplicado** (`framework/inject/g3_boot_json_install.py`): `check_live_preconditions` ejecuta
`getenforce` y **aborta fail-closed si `Enforcing`** salvo `--allow-enforcing`; el plan `--dry-run`
imprime la precondición (paso 0). selftest **30/30**. **Nada probado en gafas.**

## Commits

- `772296c` (visualRea) — `docs(opendji): RE profunda del mecanismo ro.boot.json/self_lib en libduml_frwk (Frente 3)`.
- `7eea5e8` (visualRea) — `docs(opendji): handoff Frente 3 y reanudacion Frentes 2/4`.
- `fdaf63d` (visualRea) — `docs(opendji,g3): arranque Frente 3, auditoria borrador y plan de implementacion`.
- `d7653bb` (visualRea) — `docs(opendji,g3): registra Paso 2 (loader_config.h + test_loader.c, 0deda22)`.
- `65d941c` (visualRea) — `docs(opendji,g3): registra Paso 3 (loader.c self_lib + cross-compile NDK r25c, 783e90c)`.
- `ee0bb74` (visualRea) — `docs(opendji,g3): registra Paso 4 (g3_boot_json_install.py + selftest 30/30, f7bcf6c)`.
- `c140dbf` (OpenDJI) — `feat(sdr): live-verify over-the-air 5.8 GHz NTSC VTX decode in s2_sdr_daemon and 25.5 MB/s streamraw on G3`.
- `0deda22` (OpenDJI) — `feat(mods,g3): add loader_config.h pure helpers and host unit tests`.
- `783e90c` (OpenDJI) — `feat(mods,g3): add additive self_lib boot-persistent mode to loader.c`.
- `f7bcf6c` (OpenDJI) — `feat(root,g3): add safe ro.boot.json installer/reverter for G3 1400/1600`.
- `7b75b89` (OpenDJI) — `test(mods,g3): wire test_loader.c and g3_boot_json_install selftest into test_host.sh and Makefile`.