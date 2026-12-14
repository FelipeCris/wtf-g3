<#
.SYNOPSIS
  Captura el bus USB mientras se intenta habilitar ADB con toolya (cmd_id 0x64) y prueba ADB.
  Objetivo: evidenciar en el bus si el comando sale del PC y si las gafas responden o se
  re-enumeran, para localizar donde se bloquea ADB tras ThirdParty (ver docs/temas/ADB_LOSS_DECISION.md).

.DESCRIPTION
  REQUIERE PowerShell como Administrador (USBPcap).
  Pasos:
    1. Enumeracion PnP VID_2CA3 ANTES (snapshot pre).
    2. USBPcap en TODAS las interfaces disponibles (un .pcap por interfaz).
    3. toolya adb --yes --no-telemetry  (handshake + cmd_id 0x64 + 16 fallbacks).
    4. adb devices + adb shell (id / sys.usb.config / /blackbox/system/thirdparty).
    5. Enumeracion PnP VID_2CA3 DESPUES (snapshot post).
    6. Detiene USBPcap y resume artefactos.
  NO ejecuta core-removal ni escribe en las gafas mas alla del comando ADB solicitado.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-adb-attempt.ps1" -Session "adb-thirdparty-01"
#>
param(
    [string]$Session = "",
    [int]$ToolyaTimeoutSec = 150,
    [switch]$SkipToolya,       # solo captura + prueba adb (sin reenviar el comando)
    [switch]$EnsureWinusb,     # poner WinUSB en MI_04 antes (toolya lo necesita)
    [switch]$RevertToLibusbAfter,  # al terminar, devolver MI_04 a libusb-win32 (para thirdparty-companion)
    [string]$DumlMi = '04'
)

$ErrorActionPreference = "Continue"
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$Root = "<REPO_ROOT>"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { Write-Host "ERROR: ejecuta este script como Administrador." -ForegroundColor Red; exit 1 }

if ($Session -eq "") { $Session = "adb-thirdparty-" + (Get-Date -Format "yyyyMMdd-HHmmss") }
$SessionDir = Join-Path "$Root\captures" $Session
New-Item -ItemType Directory -Force -Path $SessionDir | Out-Null
$setDrv = "$Root\capture-kit\set-goggles-driver.ps1"

if ($EnsureWinusb) {
    Write-Host "`n=== Poniendo WinUSB en MI_$DumlMi (para toolya) ===" -ForegroundColor Cyan
    powershell -ExecutionPolicy Bypass -File $setDrv -Driver winusb -Mi $DumlMi
    Start-Sleep -Seconds 3
}
$toolya = "$Root\env\toolya\toolya.exe"
$adb    = "$Root\env\platform-tools\platform-tools\adb.exe"
$usbcmd = "C:\Program Files\USBPcap\USBPcapCMD.exe"

function Snap-Usb([string]$tag) {
    $f = Join-Path $SessionDir "pnp-$tag.txt"
    $txt = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_2CA3' } |
        Select-Object Status, Class, FriendlyName, InstanceId |
        Format-Table -AutoSize -Wrap | Out-String -Width 250
    $txt | Set-Content -Encoding utf8 $f
    Write-Host "=== Enumeracion USB ($tag) ===" -ForegroundColor Cyan
    Write-Host $txt
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  Sesion: $Session" -ForegroundColor Cyan
Write-Host "  Salida: $SessionDir" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

Snap-Usb "pre"

# --- Arrancar USBPcap en todas las interfaces ---
$ifaces = @()
if (Test-Path $usbcmd) {
    $raw = & $usbcmd --extcap-interfaces 2>$null
    $ifaces = [regex]::Matches(($raw | Out-String), '\{value=([^}]+)\}') | ForEach-Object { $_.Groups[1].Value }
}
if ($ifaces.Count -eq 0) { $ifaces = @('\\.\USBPcap1') }
Write-Host "[usbpcap] interfaces: $($ifaces -join ', ')" -ForegroundColor Yellow

$caps = @()
$i = 1
foreach ($if in $ifaces) {
    $out = Join-Path $SessionDir ("usb-bus-{0}.pcap" -f $i)
    $p = Start-Process -FilePath $usbcmd -ArgumentList @("-d", $if, "-A", "--inject-descriptors", "-o", "`"$out`"") -PassThru -WindowStyle Minimized
    $caps += [PSCustomObject]@{ Proc = $p; Out = $out; Iface = $if }
    $i++
}
Start-Sleep -Seconds 3

# --- toolya adb --yes ---
if (-not $SkipToolya) {
    Write-Host "`n=== toolya adb --yes --no-telemetry ===" -ForegroundColor Green
    $toolyaLog = Join-Path $SessionDir "toolya.log"
    $pt = Start-Process -FilePath $toolya -ArgumentList @("adb", "--yes", "--no-telemetry") `
            -RedirectStandardOutput $toolyaLog -RedirectStandardError "$toolyaLog.err" -PassThru -NoNewWindow
    if (-not $pt.WaitForExit($ToolyaTimeoutSec * 1000)) {
        Write-Host "[toolya] timeout ${ToolyaTimeoutSec}s; terminando (fallback scan puede quedarse esperando desconexion)." -ForegroundColor Yellow
        try { $pt.Kill() } catch {}
    }
    Get-Content -Encoding UTF8 $toolyaLog -ErrorAction SilentlyContinue | Write-Host
    Get-Content -Encoding UTF8 "$toolyaLog.err" -ErrorAction SilentlyContinue | Write-Host -ForegroundColor DarkYellow
} else {
    Write-Host "[skip] -SkipToolya: no se reenvia el comando ADB." -ForegroundColor DarkGray
}

Start-Sleep -Seconds 3

# --- Probar ADB (sin matar el server) ---
Write-Host "`n=== adb devices / shell ===" -ForegroundColor Green
$adbLog = Join-Path $SessionDir "adb.log"
"### adb devices" | Set-Content -Encoding utf8 $adbLog
(& $adb devices 2>&1 | Out-String) | Add-Content -Encoding utf8 $adbLog
"### adb shell id; getprop sys.usb.config; ls /blackbox/system/thirdparty" | Add-Content -Encoding utf8 $adbLog
(& $adb shell "id; getprop sys.usb.config; ls -la /blackbox/system/thirdparty 2>/dev/null; ls /vendor/lib64 2>/dev/null | head" 2>&1 | Out-String) | Add-Content -Encoding utf8 $adbLog
Get-Content -Encoding UTF8 $adbLog | Write-Host

Start-Sleep -Seconds 2
Snap-Usb "post"

# --- Detener captura ---
Write-Host "`n=== Deteniendo USBPcap ===" -ForegroundColor Yellow
foreach ($c in $caps) { try { if (-not $c.Proc.HasExited) { Stop-Process -Id $c.Proc.Id -Force -ErrorAction SilentlyContinue } } catch {} }
Get-Process USBPcapCMD -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue

Write-Host "`n=== Artefactos ($SessionDir) ===" -ForegroundColor Cyan
foreach ($c in $caps) {
    if (Test-Path $c.Out) {
        $sz = (Get-Item $c.Out).Length
        Write-Host ("  [{0}] {1}  {2:N0} bytes" -f $(if ($sz -gt 24) {"OK"} else {"--"}), (Split-Path $c.Out -Leaf), $sz) -ForegroundColor Green
    }
}
foreach ($rel in @("toolya.log", "adb.log", "pnp-pre.txt", "pnp-post.txt")) {
    $p = Join-Path $SessionDir $rel
    if (Test-Path $p) { Write-Host ("  [OK] {0}" -f $rel) -ForegroundColor Green }
}

if ($RevertToLibusbAfter) {
    Write-Host "`n=== Revirtiendo MI_$DumlMi a libusb-win32 (para thirdparty-companion) ===" -ForegroundColor Cyan
    powershell -ExecutionPolicy Bypass -File $setDrv -Driver libusb -Mi $DumlMi
}

Write-Host "`nListo. Revisa $SessionDir" -ForegroundColor Green
