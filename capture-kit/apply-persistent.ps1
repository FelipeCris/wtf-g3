# apply-persistent.ps1 - ACCION QUE MODIFICA EL DISPOSITIVO.
# Ejecuta el helper oficial thirdparty-device-access 'persistent' como root en la ventana del 0x64.
# Escribe /blackbox/system/thirdparty/etc/adb.conf (persistent=1), el flag runtime y sys.usb.config.
# Reversible:  thirdparty-device-access persistent-disable   (o  disable).
param(
  [ValidateSet('persistent','temporary','persistent-disable','disable','status')]
  [string]$Mode    = 'persistent',
  [string]$Session = ("apply-{0}-{1}" -f 'persistent',(Get-Date -Format "HHmmss")),
  [string]$Adb     = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya  = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv  = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1"
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$H = '/blackbox/system/thirdparty/libexec/thirdparty-device-access'
$out = "<REPO_ROOT>\captures\$Session"; New-Item -ItemType Directory -Force -Path $out | Out-Null
Write-Host "=== Salida: $out  (modo: $Mode) ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Write-Host
Write-Host "=== toolya adb --yes (0x64) ===" -ForegroundColor Cyan
Start-Job -ScriptBlock {
    param($t,$o)
    $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $OutputEncoding = $_utf8NoBom
    try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath "$o\toolya.log" -Encoding UTF8
} -ArgumentList $Toolya,$out | Out-Null
Write-Host "[apply] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[apply] >>> ejecutando helper (TODO en un shell, para que complete on-device) <<<" -ForegroundColor Green
# Todo en UNA invocacion de shell: status antes, accion, y lectura despues (sobrevive a re-enumeracion).
$cmd = "echo '##STATUS_BEFORE'; $H status 2>&1; echo '##ACTION'; $H $Mode 2>&1; echo rc=`$?; echo '##adb.conf'; cat /blackbox/system/thirdparty/etc/adb.conf 2>/dev/null; echo; echo '##flag'; cat /dev/.thirdparty_adb_authorized 2>/dev/null; echo; echo '##log'; tail -6 /blackbox/system/thirdparty/var/log/device-access.log 2>/dev/null; echo '##STATUS_AFTER'; $H status 2>&1; echo '##done'"
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\apply-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb (puede fallar si re-enumera) ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nGuardado en $out\apply-result.txt" -ForegroundColor Green
