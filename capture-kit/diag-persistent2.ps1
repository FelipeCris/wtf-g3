# diag-persistent2.ps1 - probe CORTO: por que falla la escritura de adb.conf (hipotesis ENOSPC).
# Front-load df + escritura con error visible + reintento del helper. Rapido (no mount/dmesg).
param(
  [string]$Session = ("diag2-{0}" -f (Get-Date -Format "HHmmss")),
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
Write-Host "[diag2] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[diag2] >>> probe corto <<<" -ForegroundColor Green
$cmd = @"
echo '##df'; df /blackbox 2>&1; df -h /blackbox 2>&1
echo '##inodes'; df -i /blackbox 2>&1
echo '##w'; echo probe > $E/.wtest; echo wtest_rc=`$?
echo '##ls'; ls -l $E/.wtest 2>&1
echo '##cat'; cat $E/.wtest 2>&1; rm -f $E/.wtest 2>&1
echo '##retry'; $H persistent 2>&1; echo persist_rc=`$?
echo '##conf'; ls -l $E/adb.conf 2>&1; cat $E/adb.conf 2>&1
echo '##status'; $H status
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\diag2-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nGuardado en $out\diag2-result.txt" -ForegroundColor Green
