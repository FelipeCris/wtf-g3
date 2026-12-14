# free-blackbox-bg.ps1 - MODIFICA/BORRA EN EL DISPOSITIVO (en segundo plano).
# Lanza el borrado de /blackbox (logs de vuelo + coredumps/crash_log) con nohup & para que
# SIGA corriendo aunque la ventana de ADB se cierre (borrar GB tarda mas que la ventana).
# NO toca /blackbox/system/{thirdparty,adb,bootstrap} ni /blackbox/upgrade.
# Despues: esperar ~90 s y correr diag-persistent2.ps1 (df + reintento persistent).
param(
  [string]$Session = ("free-bg-{0}" -f (Get-Date -Format "HHmmss")),
  [string]$Adb     = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya  = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv  = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1"
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"; New-Item -ItemType Directory -Force -Path $out | Out-Null
Write-Host "=== Salida: $out ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Write-Host
Write-Host "=== toolya adb --yes (0x64) ===" -ForegroundColor Cyan
Start-Job -ScriptBlock {
    param($t,$o)
    $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $OutputEncoding = $_utf8NoBom
    try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath "$o\toolya.log" -Encoding UTF8
} -ArgumentList $Toolya,$out | Out-Null
Write-Host "[free-bg] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[free-bg] >>> lanzando borrado en BACKGROUND (sobrevive al cierre de la ventana) <<<" -ForegroundColor Green
# nohup + & : el rm se desprende del shell; al reparentar a init sigue aunque adbd/USB se caiga.
# Marca de fin en /data/local/tmp (tmpfs, siempre escribible) para confirmar luego.
$rm = "rm -rf /blackbox/flight[0-9]* /blackbox/flight_record /blackbox/system/coredump/* /blackbox/system/crash_log/*"
$cmd = "echo '##df-before'; df -h /blackbox 2>&1; rm -f /data/local/tmp/.rmdone 2>/dev/null; nohup sh -c '$rm; sync; echo DONE > /data/local/tmp/.rmdone' >/dev/null 2>&1 & echo '##launched pid='`$!"
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\free-bg-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`n>>> El dispositivo sigue borrando en segundo plano. Espera ~90 s y corre:" -ForegroundColor Yellow
Write-Host "    powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\capture-kit\diag-persistent2.ps1" -ForegroundColor Yellow
Write-Host "(df mostrara el espacio liberado y reintentara 'persistent')." -ForegroundColor Yellow
