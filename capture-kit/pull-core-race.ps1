# pull-core-race.ps1 - en la ventana de root (0x64) hace adb pull de los binarios/token de ThirdParty.
# Lectura del dispositivo (adb pull / getprop). No escribe nada en el dispositivo.
param(
  [string]$Session = ("pull-core-{0}" -f (Get-Date -Format "HHmmss")),
  [string]$Adb     = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya  = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv  = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1"
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
Write-Host "=== Salida: $out ===" -ForegroundColor Cyan

# 1) WinUSB en MI_04 (toolya lo necesita para enviar 0x64)
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Write-Host

# 2) lanzar toolya (dispara 0x64) en 2o plano
Write-Host "=== toolya adb --yes (0x64) ===" -ForegroundColor Cyan
$tj = Start-Job -ScriptBlock {
    param($t,$o)
    $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $OutputEncoding = $_utf8NoBom
    try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath "$o\toolya.log" -Encoding UTF8
} -ArgumentList $Toolya,$out

# 3) esperar al dispositivo y PULL en orden de prioridad (sincrono, acceso exclusivo)
Write-Host "[pull] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[pull] >>> dispositivo listo, tirando de los directorios <<<" -ForegroundColor Green
$t0 = Get-Date
function Step($msg,$blk){ $ms=[int]((Get-Date)-$t0).TotalMilliseconds; Write-Host ("[{0} ms] {1}" -f $ms,$msg) -ForegroundColor Cyan; & $blk }

Step "pull sbin (binarios, incl. pluginloader-core)" { & $Adb pull /blackbox/system/thirdparty/sbin "$out\sbin" 2>&1 | Write-Host }
Step "pull etc (bulk.token + conf)"                  { & $Adb pull /blackbox/system/thirdparty/etc  "$out\etc"  2>&1 | Write-Host }
Step "getprop completo"                              { (& $Adb shell getprop 2>&1 | Out-String) | Out-File "$out\getprop.txt" }
Step "ls /blackbox/system/adb + estado access"       { (& $Adb shell "echo '##adbdir'; ls -la /blackbox/system/adb/ 2>/dev/null; echo '##persistprops'; getprop | grep -iE 'adb|persist.sys.usb|usb.config'; echo '##done'" 2>&1 | Out-String) | Out-File "$out\adb-state.txt" }

Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 | Write-Host

Write-Host "`n=== Resumen de lo recuperado ===" -ForegroundColor Green
Get-ChildItem -Recurse $out -File -ErrorAction SilentlyContinue | Select-Object FullName,Length | Format-Table -AutoSize
Write-Host "Revisa $out  (sbin\pluginloader-core, etc\bulk.token, getprop.txt, adb-state.txt)"
