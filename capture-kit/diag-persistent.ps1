# diag-persistent.ps1 - diagnostica por que thirdparty-device-access persistent dio rc=1
# y prueba el arreglo (setenforce 0 + reintento). MODIFICA si el fix funciona (escribe adb.conf).
# Probe de escritura usa un archivo descartable (.wtest, se borra). setenforce 0 se revierte en reboot.
param(
  [string]$Session = ("diag-persist-{0}" -f (Get-Date -Format "HHmmss")),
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
Write-Host "[diag] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[diag] >>> ejecutando probe (un solo shell) <<<" -ForegroundColor Green
$cmd = @"
echo '##enforce'; getenforce; echo '##idz'; id -Z
echo '##labels'; ls -Zd $E $E/adb.conf /blackbox/system/thirdparty/var/log 2>&1
echo '##mount'; (mount 2>/dev/null | grep -iE 'blackbox|thirdparty') 2>&1
echo '##writetest-su'; (echo probe > $E/.wtest) 2>&1; echo wtest_rc=`$?; ls -Z $E/.wtest 2>&1; rm -f $E/.wtest 2>&1
echo '##dmesg-avc'; (dmesg 2>/dev/null | grep -i 'avc.*thirdparty' | tail -5) 2>&1
echo '##setenforce'; setenforce 0 2>&1; echo setenforce_rc=`$?; getenforce
echo '##retry-persistent'; $H persistent 2>&1; echo persist_rc=`$?
echo '##adb.conf'; cat $E/adb.conf 2>/dev/null; echo
echo '##status'; $H status
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\diag-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb (puede fallar si re-enumera) ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nGuardado en $out\diag-result.txt" -ForegroundColor Green
