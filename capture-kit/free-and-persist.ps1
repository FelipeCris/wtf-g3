# free-and-persist.ps1 - MODIFICA/BORRA EN EL DISPOSITIVO.
# Libera espacio en /blackbox (logs de vuelo + coredumps/crash_log) y reintenta
# 'thirdparty-device-access persistent' (que fallaba por disco 100% lleno).
# NO toca /blackbox/system/{thirdparty,adb,bootstrap} ni /blackbox/upgrade.
param(
  [string]$Session = ("free-persist-{0}" -f (Get-Date -Format "HHmmss")),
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
$E = '/blackbox/system/thirdparty/etc'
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
Write-Host "[free] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[free] >>> liberando espacio + reintento persistent <<<" -ForegroundColor Green
$cmd = @"
echo '##df-before'; df -h /blackbox 2>&1
echo '##rm-flights'; rm -rf /blackbox/flight[0-9]* /blackbox/flight_record 2>&1; echo rm_flights_rc=`$?
echo '##rm-coredump'; rm -rf /blackbox/system/coredump/* 2>&1; echo rm_core_rc=`$?
echo '##rm-crashlog'; rm -rf /blackbox/system/crash_log/* 2>&1; echo rm_crash_rc=`$?
echo '##df-after'; df -h /blackbox 2>&1
echo '##retry'; $H persistent 2>&1; echo persist_rc=`$?
echo '##conf'; ls -l $E/adb.conf 2>&1; cat $E/adb.conf 2>&1
echo '##flag'; cat /dev/.thirdparty_adb_authorized 2>&1
echo '##status'; $H status
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\free-persist-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nGuardado en $out\free-persist-result.txt" -ForegroundColor Green
