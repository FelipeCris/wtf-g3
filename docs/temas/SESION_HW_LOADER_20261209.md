# Sesión HW — loader `ro.boot.json` en G3 stock (bitácora para reproducir con script)

> **Objetivo:** probar en una 2ª G3 **limpia (sin the third-party framework)** nuestro loader `self_lib` y documentar
> **cada paso real** para luego hacer un script de reproducción. Guía base:
> `OPENDJI_FRENTE3_GUIA_HW_GUIADA.md`. **El asistente NO toca el hardware**; Felipe ejecuta, pega salida.

## Estado inicial (2026-12-09)
- 2ª G3 **limpia** conectada por USB. `adb devices` → **vacío** ⇒ ADB apagado (esperado en limpia).
- `adb.exe` del repo: `env\platform-tools\platform-tools\adb.exe`.

## Pregunta abierta #0 (bloqueante): ¿ADB estable en unidad LIMPIA?
- Persistencia probada (`adb.conf` + `the third-party framework-device-access`) **requiere the third-party framework instalado** ⇒ no aplica en limpia.
- `toolya 0x64` dio root **~1.7 s** y revirtió, pero **en unidad CON the third-party framework** (su watchdog). En limpia (sin
  watchdog) **no se ha probado**: puede quedarse arriba o el stock puede revertir. **Hay que medirlo.**

## Paso 1 — medir ADB en limpia (reutiliza `run-adb-race.ps1`, auto-documenta)
**Comando (PowerShell como Administrador):**
```
powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-adb-race.ps1" -Session "adb-clean-01"
```
Hace: WinUSB en MI_04 → `toolya adb --yes` (0x64) → martillea `adb devices/shell` y muestrea PnP durante la
ventana → guarda `captures\adb-clean-01\{adb-timeline.csv,pnp-timeline.csv,logs}`.
**Qué observar / pegar:** ¿`adb` ve el device? ¿por cuántos segundos? ¿se cae o se queda?
- **Se queda arriba (varios s / estable)** ⇒ en limpia NO hay watchdog → tenemos sesión para instalar. ✅
- **Cae en ~1 s** ⇒ el stock también revierte → necesitamos un cliente ADB-sobre-WinUSB que retenga el
  handle (H-B), o vía alterna. Documentar y regrupar.

## Resultado Paso 1 — ✅ ADB ESTABLE EN LIMPIA (pregunta #0 RESUELTA)
Corrida `adb-clean-01` (2026-12-09): `set-goggles-driver winusb MI_04` OK → `toolya adb --yes` (0x64) →
device visible a t≈3.75 s. **Y se QUEDÓ arriba:** `adb devices` posterior muestra el device en estado
`device`. ⇒ **en unidad limpia NO hay watchdog que revierta** (a diferencia de la unidad con the third-party framework, que
caía en ~1.7 s) → **ADB estable toda la sesión** (hasta reboot). Datos: `zv902 fw 01.00.1600` (build 38460,
soportado); `adbd` también en **TCP 5555** (vía alterna por RNDIS si hiciera falta). CSVs/pcap en
`captures/adb-clean-01/`.
**Consecuencia:** podemos instalar el loader **directo por adb**, sin the third-party framework. Tras el reboot del test, se
re-enciende ADB con el mismo `run-adb-race`/`toolya adb --yes`. (La persistencia "de verdad" sin the third-party framework queda
como mod futuro del framework.)

## Pasos siguientes (tras ADB estable) — de la guía
2. Permissive (`setenforce 0`; si bloquea, `toolya selinux permissive --yes`).
3. `g3_boot_json_install.py --dry-run` → `--install --loader ... --yes --i-own-this-device` (con OK explícito).
4. push `mod_probe.so` + `mod_toggle --all-on` → reboot → 6 checks.

## Paso 2 — Permissive ✅ (2026-12-09)
- `adb shell id` → `uid=0(root) … context=u:r:su:s0`. device `e3t_zv902`, build `38460` (fw1600).
- `getenforce` (su) → **"Permission denied"** ⇒ señal de que estamos en **Enforcing** (en Permissive imprime
  el modo; el denied confirma enforcing). `su` NO puede `setenforce` (confirmado).
- **Vía que funcionó:** `adb kill-server` → `env\toolya\toolya.exe selinux permissive --yes` (devmem por la
  interfaz ADB) → `adb start-server; wait-for-device` → `getenforce` → **`Permissive`** ✅. ADB reconectó solo.
- De sesión (revierte en reboot). Es la precondición #0 cumplida.

## Paso 3-4 — dry-run + INSTALL ✅ EN HARDWARE (2026-12-09)
- `--dry-run`: plan correcto (gate e3t_zv902 + [32055,38460]; escribe wtfg3.json + loader.so + ro.boot.json; backup; nunca /system).
- `--install --loader framework\modsuild\libwtfg3_loader.so --yes --i-own-this-device`: **OK en vivo.**
  - `SELinux mode: Permissive`; `Verified target: e3t_zv902 fw 01.00.1600 (38460)`.
  - backup `default.prop.stock` (sha `4f9f2793…`); default.prop stock = 120 B, `u:object_r:vendor_file:s0`.
  - escribió `/vendor/etc/wtfg3.json` (sha `6593a606…`) y `/vendor/lib64/libwtfg3_loader.so`
    (sha `a22dfcaa1a031755…` = **byte-idéntico al build**); añadió `ro.boot.json=/vendor/etc/wtfg3.json`;
    remontó `/vendor` ro. **Escritura a /vendor por su+Permissive CONFIRMADA en HW.**
- **Nota SELinux post-reboot:** Permissive revierte en reboot → al arrancar el loader corre en Enforcing;
  por eso el mod debe ir en `/vendor/lib64/wtfg3-mods` (vendor_file, mapeable+ejecutable), no en
  /data/local/tmp (shell_data_file, dlopen podría fallar por execmod en Enforcing).

## Paso 5 — PRIMER ARRANQUE CON EL LOADER (2026-12-09) — resultado clave
**Arranque observado:** logo DJI → negro (normal) → UI aparece ~2 s sin responder → negro → UI final
funcional. (= `dji_glasses` reiniciándose varias veces y asentando en stock.)

**`adb reboot` falló** (su sin permiso) → **reinicio físico** (sirve igual, es arranque real).
Tras reboot: Permissive revierte → en Enforcing `su` NO lee `/data/local/tmp` (shell_data_file) ⇒ para
inspeccionar hubo que re-poner Permissive (`toolya selinux permissive`).

**Evidencia (`/data/local/tmp/wtfg3/loader.log`):**
```
loader start pid 977 mode=self_lib → promoted RTLD_GLOBAL → mods dir /vendor (fallback) → mods loaded: 0
… crash-guard: unclean previous boot crashes=1 … 2 … 3 … 4 … 5
crashes=5 → crash-guard LIMIT reached → DISABLED written, running stock
```
Archivos: `loader.log` (1602 B), `DISABLED`, `frames`, `state`, `main.lock`, `backup/`.

**Veredictos (checks):**
- ✅ **#2 pickup `ro.boot.json`** = `/vendor/etc/wtfg3.json` (confirmado) + loader `dlopen`-eado en `dji_glasses`.
- ✅ **RTLD_GLOBAL self-promotion** funciona en HW.
- ✅✅ **#5-safety: CRASH-GUARD funciona en HW** — 5 strikes → `DISABLED` → stock. **No brick.** Red de
  seguridad validada en hardware real.
- ❌ **#3 estabilidad: el loader hace que `dji_glasses` reinicie** (arranque sucio x5). El hilo del loader
  completa su log, así que NO es un cuelgue del hilo: es que **la carga/promoción durante el init de
  `dji_glasses` dispara el reinicio del proceso** (watchdog de DJI / interposición de linker). **Bug a
  corregir — código de hook (perfil 8).**
- 📝 `mods dir` resolvió a `/vendor` (fallback), no `/vendor/lib64/wtfg3-mods`; `mods loaded: 0` (no pusimos
  mod aún). Para mods: colocar en `/vendor/lib64/wtfg3-mods` (vendor_file) + marcador `enabled/`, o fijar
  `<state>/mods_dir`.
- AVC: las denegaciones de nuestro `ls` como `su` sobre `/data/local/tmp` son `permissive=1` (auditadas,
  benignas, ya en Permissive). Hay un `avc denied setenforce` de un `dji_services` stock (no es nuestro).

**Estado del equipo:** corriendo **stock** (loader DISABLED por crash-guard). Pendiente: `--revert` para
dejar la unidad pristina, y pasar el bug al perfil 8 (estabilizar la carga: diferir/no bloquear el init de
`dji_glasses`).

## Paso 6 — Revert ✅ (unidad devuelta a stock)
`g3_boot_json_install.py --revert --yes --i-own-this-device` (en Permissive):
"Restored /vendor/default.prop in-place from backup. Revert complete (/vendor remounted ro)."
Verificación en disco: `grep -c ro.boot.json /vendor/default.prop` → **0**; `ls` de `wtfg3.json` y
`libwtfg3_loader.so` → **No such file**. Unidad limpia.
**Gotcha documentado (para el script):** tras `--revert`, `getprop ro.boot.json` **sigue mostrando el
valor viejo** porque las props `ro.*` se fijan en boot y se cachean hasta reboot; el revert en **disco** es
correcto (verificar por `default.prop`, no por `getprop`). El loader no cargará aunque la prop persista
porque sus archivos ya no existen.

## Veredicto de la sesión
Primer test en HW real: **instalador + gancho `ro.boot.json` + `RTLD_GLOBAL` + crash-guard + revert =
probados y funcionando (sin brick).** Único bug: el loader desestabiliza `dji_glasses` al cargar (0 mods)
→ crash-guard lo neutraliza. **Fix en manos del perfil 8 (prioridad #1).** Flujo probado, listo para
derivar un **script de reproducción** del lado PC.

## Harness de reproducción (script)
`framework/install/Test-LoaderOnHardware.ps1` — automatiza este flujo por FASES (el reboot es físico):
`-Phase status | enable-adb | permissive | install | push-mods | preboot | verify | revert`.
Uso típico: `… -Phase preboot` (enable-adb→permissive→install) → reinicio físico → `… -Phase verify` →
`… -Phase revert`. Incorpora los gotchas (Permissive de sesión, re-ADB tras reboot, leer loader.log solo
en Permissive, verificar revert por `default.prop`, mods a `/vendor/lib64/wtfg3-mods`). Se irá actualizando.

## Paso 7 — 2ª vuelta: loader CORREGIDO, VALIDADO en HW ✅ (2026-12-09, tarde)
Loader corregido (rama Gemini `experiment/loader-stability-gemini`, en `main` `504b04c`):
`RTLD_GLOBAL` **estático** (`-Wl,-z,global -Wl,-z,nodelete`, elimina el `dlopen`/`dlclose` runtime que
corría `soinfo_unload` a 20 ms), asentamiento en **2 fases** (500 ms arma crash-guard / 5000 ms antes de
escanear mods), guarda de identidad `/proc/self/exe==dji_glasses`, y camino self_lib migrado a **syscalls
POSIX puras** (sin `FILE*`/heap durante el init). sha256 `d7910b02…`.

Asperezas del harness corregidas esta vuelta (todas en `main`): ejemplos `pwsh`→`powershell` (PS 5.1);
instalador resuelve `adb` sin asumir PATH (corrige `WinError 2`); `preboot` aborta y **reporta la causa**
si el install falla; nueva fase **`reset`** + `preboot` auto-limpia el estado previo (un `DISABLED` viejo
de la 1ª vuelta había dejado inerte al loader en el 1er arranque de la tarde).

**Resultado (loader.log fresco, tras `reset` + reboot):**
```
[<epoch> +507ms]  === wtfg3-mods loader start, pid 980, mode=self_lib ===
[<epoch> +5072ms] self-lib: post-init settle complete, scanning mods
[<epoch> +5074ms] mods dir: /vendor (source=fallback)
[<epoch> +5074ms] mods loaded: 0
```
- **UN solo arranque del loader, CERO `crashes=1..5`** → el ciclo de reinicios de `dji_glasses` desapareció.
- `dji_glasses` **pid 980 estable** (`hrtimer_nanosleep`), `libwtfg3_loader.so` mapeado; verify a +37 s seguía vivo.
- **AVCs limpios** (nada `wtfg3`/`vendor_file`/`libwtfg3`; `setenforce dji_services permissive=0` es servicio stock ajeno; `su shell_data_file permissive=1` son nuestras lecturas).

**Veredicto:** el **arranque propio (#1 del programa de independencia) queda PROBADO EN HARDWARE.** El fix
resolvió la desestabilización. Pendiente: confirmación visual de UI por el operador y revert de cierre.

## Paso 8 — Carga de un mod real por el loader (hito #2 del camino crítico) ✅

Tras validar el arranque propio (Paso 7), se probó que la cadena `ro.boot.json`/`self_lib`
realmente **`dlopen()` un mod dentro de `dji_glasses`** y ejecuta su `init()`. Mod de prueba:
`mod_probe.so` (deja marcador `rt-probe-loaded` + bumpea el health counter vía `wtfg3_health_frame()`),
recompilado fresco contra el `api.h` vigente (aarch64 API28, API v1, sha256 `9866c918…`).

Flujo (unidad revertida a stock → re-instalada): `preboot -Mods mod_probe.so` (enable-adb → permissive →
reset → install → push-mods a `/vendor/lib64/wtfg3-mods` con `chcon vendor_file` + marcador `enabled/`) →
reboot físico → `verify`. Build fw `01.00.1600` (38460).

**Resultado (loader.log, tras reboot):**
```
[1796848162 +512ms]  === wtfg3-mods loader start, pid 980, mode=self_lib ===
[1796848167 +5053ms] self-lib: post-init settle complete, scanning mods
[1796848167 +5164ms] mods dir: /vendor/lib64/wtfg3-mods (source=fallback)
[1796848167 +5658ms] mod loaded: probe v0.1.0 (mod_probe.so)
[1796848167 +5658ms] mods loaded: 1
```
- **`mods loaded: 1`** y `mod loaded: probe v0.1.0` → el mod cargó y su `init()` corrió. ✅
- `/data/local/tmp/wtfg3/rt-probe-loaded` (31 B) presente → `init()` escribió el marcador. ✅
- `/data/local/tmp/wtfg3/frames` (18 B) → `wtfg3_health_frame()` resolvió `wtfg3_health_signal` por
  `RTLD_DEFAULT` → la **auto-promoción estática a RTLD_GLOBAL del loader funciona end-to-end**. ✅
- `mod_probe.so` **mapeado en `dji_glasses`** (pid 980, estable) desde `/vendor/lib64/wtfg3-mods`
  (contexto `vendor_file`) **sin ningún AVC denial** en el `dlopen`. ✅
- `mods dir ... (source=fallback)` = el primer fallback `/vendor/lib64/wtfg3-mods` (no hay cfg `mods_dir`),
  coincide con donde `push-mods` deja el `.so`. ✅
- AVCs: `setenforce`/`dji_services` (`permissive=0`) es servicio stock ajeno; `ls` sobre
  `/data/local/tmp/wtfg3` (`permissive=1`) son las lecturas del propio `verify` bajo `su`. Ninguno bloquea.

**Veredicto:** un mod propio **carga y ejecuta dentro de `dji_glasses` por el loader en HW**. El camino
`ro.boot.json → self_lib → RTLD_GLOBAL → dlopen mod → init()` está **probado extremo a extremo**.
Pendiente: confirmación visual de UI por el operador y revert de cierre.
