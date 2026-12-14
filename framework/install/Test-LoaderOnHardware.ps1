<#
.SYNOPSIS
  Harness de prueba en hardware del loader ro.boot.json/self_lib en una G3 limpia.
  Automatiza el flujo PROBADO el 2026-12-09 (ver docs/temas/SESION_HW_LOADER_20261209.md),
  por FASES (el reboot es fisico y no se puede automatizar). Reutilizable cada vez que
  el perfil 8 entregue un loader corregido: recompilar -> correr fases.

.DESCRIPTION
  Gotchas incorporados (aprendidos en HW real):
   - Unidad limpia: ADB apagado de fabrica; toolya 0x64 lo enciende y en limpia NO hay
     watchdog -> queda estable la sesion. Tras CADA reboot hay que re-encenderlo.
   - SELinux: 'su' no puede setenforce; se usa 'toolya selinux permissive --yes'. Es de
     SESION: revierte en cada reboot -> re-aplicar antes de install/verify.
   - En Enforcing, 'su' NO puede leer /data/local/tmp (shell_data_file) -> verify necesita
     Permissive para leer loader.log.
   - Tras --revert, 'getprop ro.boot.json' sigue cacheado hasta reboot: verificar por
     /vendor/default.prop en disco, no por getprop.
   - Mods para dlopen en Enforcing van en /vendor/lib64/wtfg3-mods (vendor_file + chcon),
     no en /data/local/tmp (shell_data_file: posible fallo de execmod).
   - 'adb reboot' falla (su sin permiso) -> reinicio FISICO.

  Requiere PowerShell como Administrador para la fase enable-adb (cambia el driver USB).

.PARAMETER Phase
  status     : solo lectura (adb devices + device/build + getenforce).
  enable-adb : driver WinUSB MI_04 + toolya adb --yes (enciende ADB root).
  permissive : toolya selinux permissive --yes + verifica getenforce.
  install    : g3_boot_json_install.py --install --loader <Loader>.
  push-mods  : empuja -Mods a /vendor/lib64/wtfg3-mods (chcon vendor_file) + marcador enabled.
  preboot    : enable-adb -> permissive -> install [-> push-mods]; luego pide reboot FISICO.
  verify     : (POST-reboot) re-enable-adb -> permissive -> vuelca loader.log/maps/AVCs.
  revert     : g3_boot_json_install.py --revert + verifica /vendor/default.prop limpio.

.EXAMPLE
  # IMPORTANTE: la consola de Admin abre en C:\WINDOWS\system32; usa RUTAS ABSOLUTAS
  # (el script resuelve el repo via $PSScriptRoot, no necesitas 'cd').
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase preboot -Mods <REPO_ROOT>\framework\mods\build\mod_probe.so
  # ...reinicia fisicamente, observa la UI...
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase verify
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase revert

.EXAMPLE
  # Prueba del clic de "WTFG3 Analog" (cablea confirm -> menu.cmd=analog, cancel/stock -> close).
  # SIN daemon: el efecto esperado es que menu.cmd quede con "analog" tras confirmar; analog-on
  # solo aparece si el daemon corre (el daemon lo crea al consumir menu.cmd).
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase preboot -Mods <REPO_ROOT>\framework\mods\build\mod_analog_source.so -Flags analog-source-on
  # ...reinicia; abre Status > Switch; selecciona "WTFG3 Analog" al final; Confirm...
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase verify

.EXAMPLE
  # Diagnostico de teclas del panel (solo observa; no abre nada). Excluyente con control-panel-on.
  # En gafas: pulsa cada direccion del 5D, OK y Back, con la UI en FPV y con un drawer stock abierto.
  # El verify vuelca panel-keydiag.log: ew=<codigo> event=press/release stock_closed_250=...
  powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1 -Phase preboot -Mods <REPO_ROOT>\framework\mods\build\mod_panel_keydiag.so -Flags panel-keydiag-on
#>
[CmdletBinding()]
param(
  [ValidateSet('status','enable-adb','permissive','reset','install','push-mods','preboot','verify','revert')]
  [string]$Phase = 'status',
  [string]$Loader = '',
  [string[]]$Mods = @(),
  [string[]]$Flags = @(),
  [string]$ModsDir = '/vendor/lib64/wtfg3-mods',
  [string]$Adb    = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Toolya = '<REPO_ROOT>\env\toolya\toolya.exe',
  [string]$SetDrv = '<REPO_ROOT>\capture-kit\set-goggles-driver.ps1',
  [string]$DriverMi = '04'
)
$ErrorActionPreference = 'Stop'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$RepoRoot  = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Installer = Join-Path $RepoRoot 'framework\inject\g3_boot_json_install.py'
if (-not $Loader) { $Loader = Join-Path $RepoRoot 'framework\mods\build\libwtfg3_loader.so' }

function Say($m)  { Write-Host "[hwtest] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[hwtest] $m" -ForegroundColor Yellow }
function AdbSh($cmd) { & $Adb shell $cmd }
# PS 5.1 + $ErrorActionPreference='Stop' + 2>&1 sobre un .exe nativo convierte su
# stderr (p.ej. el banner de aviso de toolya) en un NativeCommandError terminante
# aunque el exe no haya fallado. Corremos los nativos con EAP relajado: su stderr
# se muestra pero no aborta el harness.
function Invoke-Native($exe, [string[]]$argv, [switch]$Quiet) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try {
    if ($Quiet) { & $exe @argv 2>&1 | Out-Null }
    else        { & $exe @argv 2>&1 | ForEach-Object { Write-Host "   $_" } }
  } finally { $ErrorActionPreference = $old }
}

function Enable-Adb {
  Say 'enable-adb: WinUSB MI_04 + toolya adb --yes'
  & powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi $DriverMi | Write-Host
  Invoke-Native $Toolya @('adb','--yes')
  & $Adb wait-for-device
  Say ('adb: ' + ((& $Adb devices) -join ' '))
}

function Set-Permissive {
  Say 'permissive: toolya selinux permissive --yes (su no puede setenforce)'
  Invoke-Native $Adb @('kill-server') -Quiet
  Invoke-Native $Toolya @('selinux','permissive','--yes')
  Invoke-Native $Adb @('start-server') -Quiet
  & $Adb wait-for-device
  $mode = (AdbSh 'getenforce 2>/dev/null').Trim()
  if ($mode -eq 'Permissive') { Say 'SELinux = Permissive OK' }
  else { Warn "SELinux = '$mode' (esperaba Permissive). Si ADB no reconecto, corre -Phase enable-adb y reintenta." }
}

# Borra el estado de pruebas anteriores (kill-switch DISABLED, crash-guard state,
# frames y loader.log) para que cada arranque empiece limpio. Conserva backup/.
# Requiere ADB + Permissive (su escribe shell_data_file solo en Permissive).
function Clear-State {
  Say 'clear-state: borrar DISABLED/state/frames/*.log/*.trace/main.lock/rt-probe + banderas de un solo uso (*-open) + IPC analogico (menu.cmd/analog-on/...) de pruebas previas (conserva backup/)'
  # *-open (p.ej. control-panel-open) es de un solo uso: preboot lo re-siembra solo si va en -Flags.
  AdbSh 'rm -f /data/local/tmp/wtfg3/*-open /data/local/tmp/wtfg3/DISABLED /data/local/tmp/wtfg3/state /data/local/tmp/wtfg3/frames /data/local/tmp/wtfg3/*.log /data/local/tmp/wtfg3/*.trace /data/local/tmp/wtfg3/main.lock /data/local/tmp/wtfg3/rt-probe-loaded /data/local/tmp/wtfg3/menu.cmd /data/local/tmp/wtfg3/menu.cmd.analog-source.* /data/local/tmp/wtfg3/analog-on /data/local/tmp/wtfg3/analog.cmd /data/local/tmp/wtfg3/analog.status /data/local/tmp/wtfg3/analog.status.tmp /data/local/tmp/wtfg3/sdr-canvas.bin /data/local/tmp/wtfg3/sdr-canvas.bin.tmp' | Out-Null
  $left = (AdbSh 'ls /data/local/tmp/wtfg3/ 2>/dev/null' | Out-String).Trim()
  Say ("estado restante: " + ($left -replace '\s+',' '))
}

function Phase-Status {
  Say 'status (solo lectura)'
  & $Adb devices | Write-Host
  Write-Host ('  device  : ' + (AdbSh 'getprop ro.product.device').Trim())
  Write-Host ('  build   : ' + (AdbSh 'getprop ro.build.version.incremental').Trim())
  Write-Host ('  id      : ' + (AdbSh 'id').Trim())
  Write-Host ('  enforce : ' + (AdbSh 'getenforce 2>/dev/null').Trim() + '  (denied = Enforcing)')
}

# Corre el instalador de Python capturando su salida (y mostrandola en vivo), con EAP
# relajado para que el stderr del exe no sea fatal; devuelve codigo de salida + lineas.
function Run-Installer([string[]]$argv) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try {
    $out = & python $Installer @argv 2>&1 | ForEach-Object { Write-Host $_; $_ }
    $code = $LASTEXITCODE
  } finally { $ErrorActionPreference = $old }
  [pscustomobject]@{ Code = $code; Out = $out }
}

# Extrae de la salida del instalador las lineas que explican el fallo.
function Installer-FailReason($out) {
  $hit = @($out | Where-Object { "$_" -match 'ERROR|Error|Traceback|Exception|WinError|denied|Permission|SELinux|No such|not found|Abort|Enforcing' }) | Select-Object -Last 4
  if (-not $hit) { $hit = @($out) | Select-Object -Last 4 }
  return ($hit -join "`n     ")
}

function Phase-Install {
  if (-not (Test-Path $Loader)) { throw "loader no encontrado: $Loader (compila con buildkit)" }
  Say "install: $Loader"
  $r = Run-Installer @('--install','--loader',$Loader,'--adb',$Adb,'--yes','--i-own-this-device')
  if ($r.Code -ne 0) {
    throw ("install FALLO (exit {0}). Que fallo:`n     {1}`n  >>> NO reinicies; corrige y reintenta." -f $r.Code, (Installer-FailReason $r.Out))
  }
  Say 'install OK'
}

function Phase-PushMods {
  # Flags opt-in por-mod (p.ej. menu-inject-on): van en el state dir, no en /vendor.
  if ($Flags.Count -gt 0) {
    Say "flags opt-in -> /data/local/tmp/wtfg3/: $($Flags -join ', ')"
    foreach ($f in $Flags) { AdbSh "mkdir -p /data/local/tmp/wtfg3; touch /data/local/tmp/wtfg3/$f" | Out-Null }
  }
  if ($Mods.Count -eq 0) { if ($Flags.Count -eq 0) { Warn 'push-mods: sin -Mods ni -Flags (nada que hacer)' }; return }
  Say "push-mods -> $ModsDir (vendor_file). Requiere Permissive."
  AdbSh "mount -o remount,rw /vendor" | Out-Null
  AdbSh "mkdir -p $ModsDir" | Out-Null
  foreach ($m in $Mods) {
    if (-not (Test-Path $m)) { Warn "mod no existe: $m"; continue }
    $name = Split-Path $m -Leaf
    & $Adb push $m "$ModsDir/" | Write-Host
    AdbSh "chmod 0644 $ModsDir/$name; chcon u:object_r:vendor_file:s0 $ModsDir/$name" | Out-Null
    AdbSh "mkdir -p /data/local/tmp/wtfg3/enabled; touch /data/local/tmp/wtfg3/enabled/$name" | Out-Null
    Say "  mod: $name (chcon vendor_file + enabled marker)"
  }
  AdbSh "mount -o remount,ro /vendor" | Out-Null
}

function Phase-Verify {
  Say 'verify (POST-reboot): re-enable ADB + Permissive, luego volcar estado'
  Enable-Adb
  Set-Permissive
  Write-Host '--- ro.boot.json (runtime; se fija en boot) ---'; AdbSh 'getprop ro.boot.json' | Write-Host
  Write-Host '--- /vendor/default.prop tiene ro.boot.json? ---'; AdbSh 'grep -c ro.boot.json /vendor/default.prop' | Write-Host
  Write-Host '--- ls /data/local/tmp/wtfg3/ ---'; AdbSh 'ls -la /data/local/tmp/wtfg3/ 2>/dev/null' | Write-Host
  Write-Host '--- loader.log ---'; AdbSh 'cat /data/local/tmp/wtfg3/loader.log 2>/dev/null' | Write-Host
  Write-Host '--- logs de mods (menu-inject.log, etc.) ---'
  AdbSh 'for l in /data/local/tmp/wtfg3/*.log; do [ "$l" = /data/local/tmp/wtfg3/loader.log ] && continue; [ -f "$l" ] && { echo "== $l =="; cat "$l"; }; done 2>/dev/null' | Write-Host
  Write-Host '--- trazas de fallo de los mods del panel (*.trace: etapa al morir) ---'
  AdbSh 'for f in /data/local/tmp/wtfg3/*.trace; do [ -f $f ] && { echo == $f; cat $f; }; done 2>/dev/null' | Write-Host
  Write-Host '--- tombstones recientes de dji_glasses y volcados EW_WDG ---'
  AdbSh 'for t in $(ls -t /data/tombstones/tombstone_* 2>/dev/null | head -3); do grep -q dji_glasses $t && { echo == $t; head -60 $t; }; done; ls -la /blackbox/system/ew_wdg_anr_* 2>/dev/null | tail -3' | Write-Host
  Write-Host '--- IPC analogico: efecto del clic "WTFG3 Analog" (menu.cmd / analog-on) ---'
  # Sin comillas dobles ni ( ) > en el texto: PowerShell 5.1 quita las comillas internas al pasar
  # argumentos a adb y el sh del dispositivo interpreta esos caracteres.
  AdbSh 'f=/data/local/tmp/wtfg3/menu.cmd; if [ -f $f ]; then echo menu.cmd contiene:; cat $f; else echo menu.cmd ausente - si el daemon corre ya lo consumio; fi; if [ -e /data/local/tmp/wtfg3/analog-on ]; then echo analog-on PRESENTE - lo crea el daemon; else echo analog-on ausente - normal sin daemon; fi' | Write-Host
  Write-Host '--- resultado del clic en analog-source.log (ipc published / selection) ---'
  AdbSh "grep -E 'ipc: menu.cmd|selection:' /data/local/tmp/wtfg3/analog-source.log 2>/dev/null | tail -12" | Write-Host
  Write-Host '--- proceso dji_glasses + loader mapeado ---'
  AdbSh 'ps -A 2>/dev/null | grep -i dji_glasses' | Write-Host
  AdbSh 'for p in $(pidof dji_glasses); do echo pid=$p; cat /proc/$p/maps 2>/dev/null | grep -i wtfg3; done' | Write-Host
  Write-Host '--- logcat de mods del panel (copia; el log fiable es panel-keydiag.log / control-panel.log arriba) ---'
  AdbSh 'logcat -d -v time -s wtfg3-panel-keydiag:V wtfg3-control-panel:V 2>/dev/null | tail -80' | Write-Host
  Write-Host '--- AVC denied (wtfg3/vendor_file/dji_services) ---'
  AdbSh "dmesg 2>/dev/null | grep -iE 'avc.*denied' | grep -iE 'wtfg3|libwtfg3|vendor_file|dji_services' | tail -40" | Write-Host
}

function Phase-Revert {
  Say 'revert'
  Enable-Adb        # revert necesita ADB arriba; en unidad limpia se cae tras un rato
  Set-Permissive    # y Permissive para reescribir /vendor
  $r = Run-Installer @('--revert','--adb',$Adb,'--yes','--i-own-this-device')
  if ($r.Code -ne 0) {
    Warn ("revert FALLO (exit {0}):`n     {1}" -f $r.Code, (Installer-FailReason $r.Out))
    return
  }
  # El instalador --revert quita el boot-hook (default.prop + wtfg3.json + loader.so)
  # pero NO los mods que empujamos ni el estado de runtime. Para dejar /vendor
  # pristino, borramos el dir de mods inerte y el estado (conservando backup/).
  Say "cleanup: quitar mods inertes ($ModsDir) + estado de /data/local/tmp/wtfg3 (stock pristino; conserva backup/)"
  AdbSh "mount -o remount,rw /vendor" | Out-Null
  AdbSh "rm -rf $ModsDir" | Out-Null
  AdbSh "mount -o remount,ro /vendor" | Out-Null
  AdbSh "rm -rf /data/local/tmp/wtfg3/enabled /data/local/tmp/wtfg3/loader.log /data/local/tmp/wtfg3/state /data/local/tmp/wtfg3/frames /data/local/tmp/wtfg3/main.lock /data/local/tmp/wtfg3/rt-probe-loaded /data/local/tmp/wtfg3/DISABLED /data/local/tmp/wtfg3/menu.cmd /data/local/tmp/wtfg3/analog-on /data/local/tmp/wtfg3/analog.cmd /data/local/tmp/wtfg3/analog.status /data/local/tmp/wtfg3/analog.status.tmp /data/local/tmp/wtfg3/sdr-canvas.bin /data/local/tmp/wtfg3/sdr-canvas.bin.tmp" | Out-Null
  # Banderas opt-in (*-on), configuracion del compositor y logs/trazas de mods: sin mods instalados
  # no hacen nada, pero una .conf olvidada contaminaria la siguiente prueba. preboot las re-siembra.
  # Tambien las banderas de un solo uso (*-open, p.ej. control-panel-open): una olvidada reabre
  # el panel en el siguiente arranque. Y los ajustes del panel (control-panel.settings, v0.3):
  # preboot los conserva a proposito; revert deja la unidad sin rastro.
  AdbSh "rm -f /data/local/tmp/wtfg3/*-on /data/local/tmp/wtfg3/*-open /data/local/tmp/wtfg3/analog-compositor.conf /data/local/tmp/wtfg3/*.log /data/local/tmp/wtfg3/*.trace /data/local/tmp/wtfg3/*.settings" | Out-Null
  Write-Host '--- verificacion en disco (getprop queda cacheado hasta reboot) ---'
  $cnt = (AdbSh 'grep -c ro.boot.json /vendor/default.prop 2>/dev/null' | Out-String).Trim()
  Write-Host ("  default.prop ro.boot.json count: " + $cnt)
  AdbSh 'ls -l /vendor/etc/wtfg3.json /vendor/lib64/libwtfg3_loader.so 2>&1' | Write-Host
  AdbSh "ls -d $ModsDir 2>&1" | Write-Host
}

switch ($Phase) {
  'status'     { Phase-Status }
  'enable-adb' { Enable-Adb }
  'permissive' { Set-Permissive }
  'reset'      { Enable-Adb; Set-Permissive; Clear-State }
  'install'    { Phase-Install }
  'push-mods'  { Phase-PushMods }
  'revert'     { Phase-Revert }
  'verify'     { Phase-Verify }
  'preboot'    {
    Enable-Adb; Set-Permissive; Clear-State; Phase-Install
    if ($Mods.Count -gt 0 -or $Flags.Count -gt 0) { Phase-PushMods }
    Write-Host ''
    Warn '>>> AHORA REINICIA FISICAMENTE las gafas (adb reboot no funciona). <<<'
    Warn '>>> Observa la UI (debe arrancar normal). Luego: -Phase verify      <<<'
  }
}
