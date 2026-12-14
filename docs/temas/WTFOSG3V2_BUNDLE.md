# WTFOSG3v2 — Paquete instalador autocontenido (bundle V2)

Bitácora del frente "bundle V2". Objetivo: crear `Build-InstallerBundle-v2.ps1`
análogo al v1 (`Build-InstallerBundle.ps1`, salida `dist\wtfosG3-full.zip`), que
produzca `dist\wtfosG3v2-<variante>.zip` (variante `full` = analog-video +
font-engine), cerrando 3 huecos. El instalador V2 ya funciona y está verificado
en hardware; aquí solo se empaqueta y se cierran los 3 huecos.

Alcance: solo cambios estructurales / en seco. El test real en hardware lo hace
el coordinador. No se toca hardware físico desde este frente.

## Estado actual

- ✅ Contexto leído: `framework/install/Build-InstallerBundle.ps1` (builder v1),
  `framework/install/install-the third-party framework.ps1` (motor; `Invoke-DeviceReboot` ~L428,
  `-StageOnly`, bundle mode ~L236), `framework/install/install-the third-party framework-v2.ps1`
  (wrapper; `Invoke-V2OnDemand`), `docs/temas/SESION_ADB_FRAMEWORK_V2_20261211.md`
  (§5.1 sysrq, §14 verificación on-demand).
- ✅ Dump V2 inspeccionado (`captures/framework-V2/`, git-ignored):
  - `var/state/runtime/analog-video` (8192 B) + `analog-video.lock` (0 B)
  - `var/state/runtime/font-engine` (8192 B) + `font-engine.lock` (0 B)
  - `var/state/enabled/`: solo `bulk`, `goggles-ui`, `log-tcp` (NO analog-video,
    NO font-engine → modelo on-demand confirmado)
  - `var/state/font-engine-active/` (dir), `var/state/font-engine-metadata/` (dir)
  - `var/state/font-engine.conf` (8192 B) + `font-engine.conf.lock` (0 B)
  - `vendor/lib64/`: libthe third-party framework-gui-boot-*.so, libthe third-party framework-boot-prep-*.so,
    the third-party framework-gui.json, the third-party framework-default.prop.stock → todos presentes.
- ✅ Hecho clave de staging (motor `Build-the third-party frameworkStage`): con -IncludeFontEngine se
  CONSERVAN `var/state/font-engine-active|metadata|.conf`; se PODAN los seeds
  `var/state/runtime/{analog-video,font-engine}` (L764/L780) y los `*.lock` (`$xf`).
  → el builder v2 debe REPONER los seeds runtime (+ .lock) en el payload para que
  el on-demand del wrapper los encuentre en modo bundle.

## Entregables (3 huecos)

1. ✅ Motor: `-SoftReboot` opt-in en `install-the third-party framework.ps1`. En `Invoke-DeviceReboot`,
   si está activo intenta PRIMERO el sysrq hard de kernel
   (`echo b > /proc/sysrq-trigger`) y detecta el reinicio con `Test-Rebooted`/
   `Dev-Uptime`; si no reinicia, cae a los 3 métodos actuales + prompt manual. Sin
   `-SoftReboot` el bloque sysrq se omite → comportamiento idéntico al v1 (verificado
   por lectura: el único cambio es el nuevo switch + un bloque `if ($SoftReboot)`).
   Cita `SESION_ADB_FRAMEWORK_V2_20261211.md §5.1`.
2. ✅ Wrapper v2 (`install-the third-party framework-v2.ps1`):
   - (a) Fuerza `-SoftReboot` al motor si el usuario no lo pasó (Fase 5 core
     reinicia por sysrq).
   - (b) Detección de modo bundle (`payload\the third-party framework` + `tools` junto al wrapper) →
     la fuente V2 es el PAYLOAD empaquetado, no `captures\framework-V2` (git-ignored,
     no viaja en el .zip). En modo repo sigue usando el dump.
   - (c) `Invoke-V2OnDemand` resuelve `var/state/runtime/<feature>` desde el
     `$DumpRoot` primario (payload en bundle / dump en repo) y, si falta, desde
     `$DumpFallback` (dump del repo). No rompe el modo repo.
3. ✅ `Build-InstallerBundle-v2.ps1` nuevo (refleja el v1) → `dist\wtfosG3v2-full.zip`.

## Verificación (sin hardware)

- ✅ Parse OK en los 3 .ps1 tocados (`[Parser]::ParseFile`, sin errores):
  `install-the third-party framework.ps1`, `install-the third-party framework-v2.ps1`, `Build-InstallerBundle-v2.ps1`.
- ✅ Builder ejecutado (`-IncludeAnalog -IncludeFontEngine`): produce
  `dist\wtfosG3v2-full.zip` (**90.3 MB**, 409 entradas). Prefijo de entradas
  `wtfosG3v2/...` correcto.
- ✅ Payload/tools/drivers presentes en el .zip:
  `payload/the third-party framework/lib/core/components/goggles-ui/libgoggles_ui.so`;
  seeds `payload/the third-party framework/var/state/runtime/{analog-video,font-engine}` (8192 B c/u)
  `+ .lock` vacío; `var/state/font-engine.conf` + dirs `font-engine-active` y
  `font-engine-metadata`; markers `var/state/enabled/{analog-video,font-engine}`;
  `payload/vendor/lib64/the third-party framework-gui.json` + 2 `.so`; `tools/{adb.exe,AdbWinApi.dll,
  AdbWinUsbApi.dll,toolya.exe,set-goggles-driver.ps1}`; `tools/drivers/{winusb,
  libusb}/*.inf`; `install-the third-party framework-v2.ps1`, `install-the third-party framework.ps1`, `uninstall-the third-party framework.ps1`,
  `INSTALL.cmd`, `UNINSTALL.cmd`, `README.txt`.
- ✅ Guarda de privacidad del builder PASA: "no trace of the builder user name
  (HOME~1, user) in 409 files". `Remove-BuildUserPaths` saneó `toolya.exe`.
- ✅ Sin fugas en el payload: no `bulk.token`, no `device.id`, no `var/log/`.
- ✅ Seeds runtime sin identificadores de unidad: `strings` solo muestra registros
  `VFR1VRT1`/`VRT1 n n` (ni seriales ni device-ids). Seguros para empaquetar.
- ✅ Resolución de seeds en MODO BUNDLE demostrada: extraído el .zip, la lógica
  exacta del wrapper (`$inBundle` por `payload\the third-party framework`+`tools`; `$v2Dump=payload\the third-party framework`;
  `Join-Path $DumpRoot var\state\runtime\$f`) resuelve ambos seeds (8192 B) desde el
  payload. El motor también auto-detecta bundle (payload\the third-party framework+tools junto a él).
  (Un `-DryRun` completo del wrapper exige dispositivo en Fase 0; por eso se validó
  la lógica de rutas sobre el payload extraído, no un -DryRun end-to-end.)
- ✅ `INSTALL.cmd` invoca:
  `install-the third-party framework-v2.ps1 -EnableAdb -SoftReboot -IncludeAnalog -IncludeFontEngine`.
- ✅ Motor sin `-SoftReboot` intacto: confirmado por lectura (bloque sysrq bajo
  `if ($SoftReboot)`; el resto de `Invoke-DeviceReboot` sin cambios).

## Hallazgos

- 🐞/✅ **Bug de ruta 8.3 en el builder (corregido en v2):** con `%TEMP%` en nombre
  corto 8.3 (`<HOME>\...`), `Resolve-Path` conservó la forma corta mientras
  `Get-ChildItem` devolvió la larga (`user`); `Substring($bundleFull.Length)`
  descontaba 2 caracteres e inyectaba un segmento espurio (`wtfosG3v2/v2/...`). Se
  reemplazó por `Resolve-Path -Relative` dentro de `Push-Location` (memoria
  `powershell-ruta-relativa-8.3`). Verificado: entradas ahora `wtfosG3v2/<rel>`.
- 🟡 **Nota para el coordinador (fuera de alcance):** el builder v1
  (`Build-InstallerBundle.ps1`) usa el mismo patrón `Substring` y tiene el mismo bug
  latente cuando `%TEMP%` es 8.3. No se modificó (alcance = v2). Se sugiere portar el
  arreglo `Resolve-Path -Relative` al v1 en una tarea aparte.

## Validación en hardware (Felipe, 2026-12-11)  `✅`

- ✅ V2 instalada en las unidades limpias.
- ✅ **Desinstalador probado entre versiones** (interversión v1/v2): funciona en todos los
  casos probados y deja las gafas stock.
- ✅ **DJI Assistant 2 reconoce las gafas y actualiza el firmware** después de desinstalar
  (sin el bloqueo `1-214-2`).
- Fuente: reporte de Felipe tras sus pruebas; no hay log de esa sesión en el repo.

### Cambios del coordinador después del informe del subagente
- `d76c441`: el desinstalador ya no asume el driver USB. Detecta el driver de MI_04
  (`Get-Mi04Service`) y pasa a WinUSB solo cuando va a usar toolya
  (`Ensure-WinUsbForToolya`); al terminar deja libusb.
- `d32ab11`: el bundle v1 pasa `-SoftReboot` en `INSTALL.cmd`, así que sus 4 variantes
  reinician por software.
- `8cefdfd`: el builder v1 tenía el mismo bug 8.3 que el v2 (las entradas quedaban bajo
  `the third-party frameworkInstaller/er/…`). Se corrigió con `Resolve-Path -Relative`, se recompilaron las 4
  variantes y se verificaron con 0 entradas fuera de estructura.
- Lección: para verificar un zip hay que revisar los **prefijos** de las entradas, no
  buscar archivos por el final del nombre (así se coló el `er/`).

## Ampliación: desinstalador universal (requisito nuevo de Felipe)

Endurecer EN SITIO `framework/install/uninstall-the third-party framework.ps1` (el que empaqueta el
bundle v2) para que sea agnóstico a lo instalado (v1 full/analog/font, v2 full/analog,
parcial/inconsistente) y deje las gafas (1) 100% stock y (2) reinstalables sin restos.
Bug reportado en v1: tras instalar solo-analógico, desinstalar con otra variante daba
error y bloqueaba instalar/desinstalar. NO se crea duplicado: el actual es superset
compatible.

Hechos confirmados (lectura de binarios/fuentes):
- ✅ El `the third-party framework-removal` v2 auto-detecta layout GUI: `GUI_LAYOUT=1` si
  `THIRD-PARTY_REMOVAL_LAYOUT=gui`, o si existe `$ROOT/etc/boot-entry` (el v2 lo tiene), o
  `$WORK_ROOT/gui-layout`. Evidencia: `strings .../the third-party framework/libexec/the third-party framework-removal`.
- ✅ Mismo set de libexec en v1 y v2 (the third-party framework-removal, the third-party framework-gui-files, ...). Formato de
  resultado igual: `RESULT=$WORK_ROOT/result.json`, `"state":"removed"`, recibo en
  `/blackbox/export_tmp/the third-party framework-removal-$TOKEN.json`.
- ✅ `the third-party framework-removal` NO limpia `export_tmp`/`the third-party framework-bootstrap-*` ni ajuste PC-Link
  (`THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md` §6.2). Todo el estado de plugins (enabled/runtime/
  cache/font-engine*/analog-video.state/*.s2.lock) vive DENTRO de `/blackbox/system/
  the third-party framework`, así que borrar ese árbol lo cubre; se verifica explícitamente.
- ✅ `clean-goggles.ps1`: borra `/blackbox/system/the third-party framework` incl. ficheros `*_exec`
  poniendo SELinux permissive (toolya) y reintentando; NO restaura /vendor.

Diseño aplicado (ver "## Commits"): detección de layout (gui → auto-detect) +
fallback de limpieza forzada SIN `Die` + idempotencia + reinicio por sysrq + verificación.

### Resultado (hardening aplicado en `framework/install/uninstall-the third-party framework.ps1`) `✅`

- ✅ CAMINO PRIMARIO con detección de layout: intenta `THIRD-PARTY_REMOVAL_LAYOUT=gui`; si no
  reporta `"state":"removed"`+`REMOVAL_RC=0`, reintenta con auto-detección (sin env var;
  el v2 pone `GUI_LAYOUT=1` por `etc/boot-entry`). Camino actual INTACTO cuando el remover
  está presente y tiene éxito.
- ✅ FALLBACK sin `Die`: si el remover falta (install parcial/variante sin libexec) o
  falla, ejecuta limpieza forzada (restaura /vendor desde `.prop.stock` o quita la línea
  `ro.boot.json=`; borra el árbol incl. `*_exec` con SELinux permissive vía toolya;
  `the third-party framework-update`; `/dev/.the third-party framework_*`). Reintento de borrado bajo permissive si quedan `*_exec`.
- ✅ PURGA DE ESTADO: todo el estado de plugins (`var/state/{enabled,runtime}`,
  `var/cache/resource-io`, `font-engine-active|metadata|.conf`, `analog-video.state`,
  `*.s2.lock`) vive dentro de `/blackbox/system/the third-party framework` → el borrado del árbol lo cubre;
  se verifica que el árbol quedó ausente.
- ✅ IDEMPOTENTE: ya-stock (sin the third-party framework, sin `ro.boot.json` en default.prop, sin bind de
  dji_upgrade) → asegura driver libusb y sale 0 con "nothing to do". Nunca error.
- ✅ REINICIO por sysrq hard (no `adb reboot`, vetado) con fallback a power-cycle manual.

### DJI-Assistant-ready (2ª ampliación) — cómo se cumple cada punto `✅`

1. ✅ DRIVER USB: `Restore-LibusbDriver` ejecuta `set-goggles-driver.ps1 -Driver libusb
   -Mi 04` (con `-BundledDrivers tools\drivers\libusb` para PC nuevo) ANTES del reinicio y
   VERIFICA el servicio enlazado vía `Get-PnpDevice`/`DEVPKEY_Device_Service` (`libusb*`
   = OK). `-SkipDriver` lo omite.
2. ✅ DESBLOQUEO DE UPDATES (upgrade-guard): finish universal desmonta el bind (posiblemente
   apilado) sobre `/system/bin/dji_upgrade` (`while grep ' /system/bin/dji_upgrade ' /proc/
   mounts; umount ...`) y lo VERIFICA (`Dev-UpgradeGuardMounts`=0). Es mount runtime; /system
   es dm-verity ro, así que el reinicio también lo limpia.
3. ✅ PROCESOS STOCK: verifica `pluginloader*` ausentes (`Dev-FrameworkProcs`=0) y
   `dji_glasses` stock corriendo; reinicio los deja limpios.
4. ✅ NO toca `gps.default.so`: la limpieza de /vendor solo quita `default.prop`
   (ro.boot.json), `the third-party framework-gui.json`, `the third-party framework-default.prop.stock` y `*the third-party framework*/*pluginloader*.so`.
5. ✅ VERIFICACIÓN DJI-Assistant-ready (antes del reinicio, con ADB vivo): the third-party framework ausente,
   sin ro.boot.json en default.prop, /vendor/lib64 sin the third-party framework/pluginloader, dji_upgrade sin
   bind, MI_04 en libusb, sin procesos de framework. Reporta ✅/🟡.

### Verificación en seco del desinstalador `✅`

- ✅ Parse OK (`[Parser]::ParseFile`).
- ✅ Los 4 one-liners sh que arma para `adb shell` pasan `sh -n` (sintaxis válida):
  limpieza forzada, umount del guard dji_upgrade, remover oficial, finish de /vendor.
- ✅ Lógica de decisión (harness de mock, sin dispositivo): regex de éxito
  (removed/RC=0 → True; failed/RC=3 → False); idempotencia (solo True con todo limpio);
  selección de camino: v2 full remover-gui → primario intacto; gui-falla → auto; ambos
  fallan → forzado; sin remover (parcial) → forzado; `-ForceClean` → forzado. En ningún
  caso `Die`.
- ✅ Builder re-ejecutado: empaqueta el desinstalador endurecido (`uninstall-the third-party framework.ps1` +
  `UNINSTALL.cmd`), guarda de privacidad PASA (409 archivos, sin nombre de usuario).

### Pendiente de validación MANUAL post-reinicio (sin ADB; lo hace el coordinador)

- Tras el reinicio stock (ADB OFF por diseño): abrir DJI Assistant 2 → debe ver las gafas
  y permitir actualizar (sin error 1-214-2). Confirmar que `/system/bin/dji_upgrade` arranca
  limpio y que no quedan restos que impidan reinstalar la V2.

## Fix: ruta absoluta de dev filtrada en el .zip (2026-12-12) `✅`

**Síntoma (Felipe, otro PC):** al correr `wtfosG3v2-full\install-the third-party framework-v2.ps1` el instalador
reventaba con `& : '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' no se reconoce...`
(`CommandNotFoundException`). El motor instalaba bien (resuelve su adb en bundle), pero el
re-chequeo `$devs` del wrapper usaba una ruta ABSOLUTA de la máquina de compilación.

**Causa raíz:**
- `install-the third-party framework-v2.ps1:102` tenía `$ADB_DEFAULT = 'D:\repo\...\adb.exe'` (literal). El
  post-paso on-demand caía a ese default cuando `INSTALL.cmd` no pasaba `-AdbPath`.
- `install-the third-party framework.ps1` tenía 4 defaults de `param()` y un último recurso de adb con literales
  `D:\repo\...` (en bundle se sobreescriben, pero igual viajaban como TEXTO en el .zip).
- El *privacy guard* del builder solo buscaba el NOMBRE DE USUARIO (`user`), no la raíz
  del repo (`<REPO_ROOT>`), por eso la fuga pasó.

**Arreglo:**
1. `install-the third-party framework-v2.ps1`: `Resolve-AdbExe` portable (bundle `tools\adb.exe` → repo
   `env\platform-tools` → `adb` del PATH), sin literal; guard si no se encuentra adb.
2. `install-the third-party framework.ps1`: adb último recurso relativo al script; los 4 defaults de ruta
   (`ToolyaPath/DumpRoot/VendorDir/BackupDir`) pasan a `''` y se resuelven EN EL CUERPO
   relativo a `$PSScriptRoot` (un default de `param()` con `$PSScriptRoot` no es fiable y
   rompía el `-StageOnly` del builder: `Join-Path` con Path vacío). Comentarios sin el literal.
3. **Dev-path guard §8b en ambos builders**: tras ensamblar, escanea los textos embarcados
   (`.ps1/.cmd/.bat/.txt/.md/.json`) y ABORTA el build si aparece la raíz del repo
   (`$RepoRoot`) o un `*:\Users\<nombre>\`. Red sistémica para que no se vuelva a filtrar.

**Verificado:** las 8 variantes (4 v2 + 4 v1) reconstruidas; Dev-path guard en verde en todas.
Escaneo del `wtfosG3v2-full.zip`: 10 scripts/text, **cero** rutas de dev; el wrapper
resuelve adb vía `Resolve-AdbExe -InBundle` → `tools\adb.exe`. Drivers winusb+libusb incluidos.

### Test automatizado `framework/install/Test-InstallerBundles.ps1` `✅`

Faltaba un test runnable (la única barrera era el guard de build, que solo miraba el nombre
de usuario). Suite PowerShell plana (sin Pester, sin hardware) con 6 grupos: [1] parseo,
[2] cero rutas de dev en los scripts embarcados, [3] adb portable (wrapper `Resolve-AdbExe`,
sin literal; motor idem), [4] Dev-path guard presente + builders sin identidad de dev,
[5] desinstalador agnóstico (`Get-Mi04Service`/`Ensure-WinUsbForToolya`/`Restore-LibusbDriver`/
`Invoke-ForcedClean`/`-ForceClean`), [6] cada `wtfosG3*.zip` autocontenido (sin rutas de dev,
trae `tools\adb.exe` + desinstalador; v1 = motor apunta a `tools\adb.exe`, v2 = wrapper
`Resolve-AdbExe`). En su 1ª corrida **cazó** un leak real: el builder v2 tenía el usuario
literal (`HOME~1`/`user`) en un comentario del scrubber (el v1 ya usaba placeholders);
saneado a `<name>`/`XXXXXX~1`. Resultado final: **56 PASS, 0 FAIL, exit 0**. Regla en `AGENTS.md`
(sección "Paquetes instaladores (bundles) — portabilidad obligatoria").

## Commits

- `d8e8e21` docs(v2-bundle): abre bitacora del frente bundle WTFOSG3v2
- `6e2006d` feat(install): -SoftReboot opt-in reinicia por sysrq hard de kernel
- `8f9f409` feat(install): wrapper v2 soporta modo bundle + -SoftReboot al motor
- `a235072` feat(install): Build-InstallerBundle-v2 empaqueta el framework V2
- `bca2937` fix(install): builder v2 usa Resolve-Path -Relative (bug ruta 8.3)
- (bitácora) docs(v2-bundle): resultados de verificacion + hallazgo bug 8.3 + commits
- (bitácora) docs(v2-bundle): plan del desinstalador universal (hechos de layout v2)
- (uninstaller) feat(install): desinstalador universal, agnostico y DJI-Assistant-ready
- (builder) docs(install): UNINSTALL.cmd/README v2 reflejan desinstalador universal
- (este commit de bitácora)
- `2d40f85` fix(install): bundle 100% autocontenido; sin rutas absolutas de dev
- (bitácora) docs(v2-bundle): fix de la ruta absoluta de dev filtrada en el .zip
