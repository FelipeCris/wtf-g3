# pull-device-access.ps1 - pull MINIMO para crackear la persistencia de ADB.
# Solo trae el helper thirdparty-device-access + var/state + /blackbox/system/adb. Read-only en el dispositivo.
param(
  [string]$Session = ("devaccess-{0}" -f (Get-Date -Format "HHmmss")),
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
Write-Host "[pull] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[pull] >>> listo <<<" -ForegroundColor Green
$t0 = Get-Date
function Step($msg,$blk){ $ms=[int]((Get-Date)-$t0).TotalMilliseconds; Write-Host ("[{0} ms] {1}" -f $ms,$msg) -ForegroundColor Cyan; & $blk }
Step "pull libexec (thirdparty-device-access + resto de helpers)" { & $Adb pull /blackbox/system/thirdparty/libexec "$out\libexec" 2>&1 | Write-Host }
Step "pull var/state"                                        { & $Adb pull /blackbox/system/thirdparty/var/state "$out\var-state" 2>&1 | Write-Host }
Step "pull /blackbox/system/adb"                             { & $Adb pull /blackbox/system/adb "$out\blackbox-adb" 2>&1 | Write-Host }
Step "estado (ls + props)"                                   { (& $Adb shell "echo '##adbdir'; ls -la /blackbox/system/adb/; echo '##var-state'; ls -la /blackbox/system/thirdparty/var/state/; echo '##props'; getprop | grep -iE 'adb|usb.config'; echo '##done'" 2>&1 | Out-String) | Out-File "$out\state.txt" }
Write-Host "=== Revirtiendo MI_04 a libusb (puede fallar si re-enumera) ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`n=== Resumen ===" -ForegroundColor Green
Get-ChildItem -Recurse $out -File -ErrorAction SilentlyContinue | Select-Object FullName,Length | Format-Table -AutoSize
