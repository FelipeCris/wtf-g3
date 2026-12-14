# set-persist-manual.ps1 - MODIFICA EL DISPOSITIVO.
# Escribe /blackbox/system/thirdparty/etc/adb.conf = "persistent=1" DIRECTAMENTE (como root),
# equivalente a lo que produce 'thirdparty-device-access persistent' pero sin el helper
# (que falla por O_EXCL/rename en write_persistent). boot usa read_persistent = strstr(conf,"persistent=1").
# Reversible: borrar adb.conf  o  thirdparty-device-access persistent-disable.
param(
  [string]$Session = ("setpersist-{0}" -f (Get-Date -Format "HHmmss")),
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
$C = '/blackbox/system/thirdparty/etc/adb.conf'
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
Write-Host "[setpersist] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[setpersist] >>> escribiendo adb.conf directo <<<" -ForegroundColor Green
$cmd = @"
echo '##before'; $H status 2>&1
echo '##stale-tmp'; ls -la /blackbox/system/thirdparty/etc/ 2>&1 | grep -i adb
echo '##write'; printf 'persistent=1\n' > $C; echo write_rc=`$?; chmod 600 $C 2>&1
echo '##conf'; ls -l $C 2>&1; cat $C 2>&1
echo '##flag'; cat /dev/.thirdparty_adb_authorized 2>&1
echo '##after'; $H status 2>&1
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\setpersist-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nSi '##after' muestra persistent:true -> reinicia y corre cold-test-adb.ps1" -ForegroundColor Yellow
