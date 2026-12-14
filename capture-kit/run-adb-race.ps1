<#
.SYNOPSIS
  Experimento "correr la ventana de ADB": tras la verificacion (2026-12-04) sabemos que el
  cmd_id 0x64 SI enciende ADB en las gafas (re-enumeracion + interfaz vendor 0xff + CNXN con
  banner e3t_zv902), pero la interfaz se derriba en ~1 s. Este script busca DISTINGUIR por que:
    H-A (watchdog de ThirdParty): ADB cae por temporizador on-device, haga lo que haga el host.
    H-B (lease atado al host): ADB cae cuando el host suelta el handle / cliente ADB (toolya sale).
  Ver docs/temas/SESION_GAFAS_20261204.md (seccion EXPERIMENTO VENTANA ADB).

.DESCRIPTION
  REQUIERE PowerShell como Administrador (USBPcap + cambio de driver).
  Secuencia:
    1. WinUSB en MI_04 (toolya lo necesita).
    2. USBPcap en todas las interfaces (un .pcap por interfaz).
    3. Lanza toolya adb --yes --no-telemetry (envia 0x64; hace su CNXN y SALE).
    4. EN PARALELO, desde t=0, martillea adb (devices/shell) cada ~150 ms durante -HoldSec
       y muestrea PnP (interfaces VID_2CA3) cada ~200 ms, con marcas de tiempo.
    5. Guarda adb-timeline.csv y pnp-timeline.csv + logs.
    6. Detiene captura y (opcional) revierte MI_04 a libusb.
  NO ejecuta core-removal ni escribe en las gafas mas alla del 0x64 que envia toolya.

  Lectura de resultados:
    - adb ve el dispositivo solo ~1 s y cae pese al martilleo -> favorece H-A (watchdog).
    - adb NUNCA lo ve pero el pcap muestra ADB/CNXN vivo -> binding de driver, no ventana;
      la via seria un cliente ADB-sobre-WinUSB propio que mantenga el handle (prueba H-B).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-adb-race.ps1" -Session "adb-race-01" -RevertToLibusbAfter
#>
param(
    [string]$Session = "",
    [int]$HoldSec = 12,
    [switch]$RevertToLibusbAfter,
    [string]$Mi = '04',
    # Si se pasa, en lugar del recon de solo lectura, ESCRIBE el flag de autorizacion ADB de
    # ThirdParty cambiando su ultimo campo a '1' (VA1 <uuid> 1) via patron atomico .new+mv, para
    # intentar que ADB sea PERSISTENTE. Reversible (marcador en /dev tmpfs; se limpia al reiniciar).
    [switch]$MakePersistent,
    # Comando que se ejecuta por ADB la PRIMERA vez que se ve el dispositivo (recon con root
    # dentro de la ventana ~1.7s). Por defecto: diagnóstico SOLO LECTURA para identificar qué
    # revierte la composición USB (watchdog de ThirdParty / pluginloaderd / timer de sys.usb.config).
    [string]$OnSightCmd = "echo '##flag_adb'; cat /dev/.thirdparty_adb_authorized 2>/dev/null; echo '##/flag_adb'; echo '##flag_trans'; cat /dev/.thirdparty_usb_transition 2>/dev/null; echo '##/flag_trans'; echo '##tcpport'; getprop service.adb.tcp.port; echo '##netprops'; getprop | grep -iE 'dhcp|rndis|net.usb|usbnet|wlan0.*ip|gsm.*ip'; echo '##rndisip'; cat /sys/class/net/rndis0/address 2>/dev/null; getprop | grep -iE 'ip.address'; echo '##done'"
)

$ErrorActionPreference = "Continue"
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$Root = "<REPO_ROOT>"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { Write-Host "ERROR: ejecuta este script como Administrador (USBPcap + driver)." -ForegroundColor Red; exit 1 }

if ($Session -eq "") { $Session = "adb-race-" + (Get-Date -Format "yyyyMMdd-HHmmss") }
$SessionDir = Join-Path "$Root\captures" $Session
New-Item -ItemType Directory -Force -Path $SessionDir | Out-Null

$setDrv = "$Root\capture-kit\set-goggles-driver.ps1"
$toolya = "$Root\env\toolya\toolya.exe"
$adb    = "$Root\env\platform-tools\platform-tools\adb.exe"
$usbcmd = "C:\Program Files\USBPcap\USBPcapCMD.exe"

$NL = [regex]'\r?\n'   # separador de lineas para aplanar salidas a una celda CSV

if ($MakePersistent) {
    # Comando para la shell del dispositivo que reescribe el flag conservando el uuid y poniendo '1'.
    # IMPORTANTE (PS 5.1): NADA de comillas dobles aqui (PS las corrompe al pasar el arg a adb.exe).
    # Las variables de shell se escapan como `$ para que PS las deje literales; se usan comillas
    # simples solo donde la shell del dispositivo las necesita (printf y el delimitador de cut).
    # OJO: los marcadores van entre comillas simples. Sin comillas, '#' inicia un COMENTARIO en
    # la shell del dispositivo y anula el resto del comando (bug de adb-persist-02..04).
    $OnSightCmd = "F=/dev/.thirdparty_adb_authorized; echo '##persist_before'; cat `$F 2>/dev/null; echo; U=`$(cat `$F 2>/dev/null | cut -d' ' -f2); printf 'VA1 %s 1' `$U > `$F.new && mv -f `$F.new `$F && echo WRITE_OK || echo WRITE_FAIL; echo '##persist_after'; cat `$F 2>/dev/null; echo"
    Write-Host "[persist] MakePersistent ON: se reescribira /dev/.thirdparty_adb_authorized -> 'VA1 <uuid> 1'" -ForegroundColor Magenta
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  Experimento ventana ADB - Sesion: $Session" -ForegroundColor Cyan
Write-Host "  Salida: $SessionDir" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# --- 1. WinUSB en MI_04 ---
Write-Host "`n=== WinUSB en MI_$Mi (para toolya) ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $setDrv -Driver winusb -Mi $Mi
Start-Sleep -Seconds 3

# --- 2. USBPcap en todas las interfaces ---
$ifaces = @()
if (Test-Path $usbcmd) {
    $raw = & $usbcmd --extcap-interfaces 2>$null
    $ifaces = [regex]::Matches(($raw | Out-String), '\{value=([^}]+)\}') | ForEach-Object { $_.Groups[1].Value }
}
if ($ifaces.Count -eq 0) { $ifaces = @('\\.\USBPcap1') }
Write-Host "[usbpcap] interfaces: $($ifaces -join ', ')" -ForegroundColor Yellow
$caps = @()
$idx = 1
foreach ($if in $ifaces) {
    $out = Join-Path $SessionDir ("usb-bus-{0}.pcap" -f $idx)
    $p = Start-Process -FilePath $usbcmd -ArgumentList @("-d", $if, "-A", "--inject-descriptors", "-o", "`"$out`"") -PassThru -WindowStyle Minimized
    $caps += [PSCustomObject]@{ Proc = $p; Out = $out }
    $idx++
}
Start-Sleep -Seconds 2

# Asegura server adb arrancado (para que el primer 'devices' sea rapido)
& $adb start-server 2>&1 | Out-Null

$adbCsv = Join-Path $SessionDir "adb-timeline.csv"
$pnpCsv = Join-Path $SessionDir "pnp-timeline.csv"
"t_ms,devices_output,shell_probe" | Set-Content -Encoding utf8 $adbCsv
"t_ms,interfaces_vid2ca3" | Set-Content -Encoding utf8 $pnpCsv

$sw = [System.Diagnostics.Stopwatch]::StartNew()

# --- 3. toolya en background (envia 0x64 y sale) ---
Write-Host "`n=== toolya adb --yes (envia 0x64) + martilleo adb en paralelo ===" -ForegroundColor Green
$toolyaLog = Join-Path $SessionDir "toolya.log"
$pt = Start-Process -FilePath $toolya -ArgumentList @("adb", "--yes", "--no-telemetry") `
        -RedirectStandardOutput $toolyaLog -RedirectStandardError "$toolyaLog.err" -PassThru -NoNewWindow

# Persistencia: escribe el flag de forma SINCRONA en el instante en que adbd responde
# (adb wait-for-device shell), con acceso EXCLUSIVO a adb ANTES del bucle de observacion,
# para que no compita con los 'adb shell' del bucle (esa competencia causaba 'closed'/vacio).
if ($MakePersistent) {
    Write-Host "[persist] esperando adbd (wait-for-device) para escribir el flag al instante..." -ForegroundColor Magenta
    $jo = (& $adb wait-for-device shell $OnSightCmd 2>&1 | Out-String)
    Write-Host "----- escritura flag (persist) -----" -ForegroundColor Magenta
    Write-Host $jo
    Write-Host "------------------------------------" -ForegroundColor Magenta
    ("### persist write (wait-for-device shell)`r`n" + $jo) | Set-Content -Encoding utf8 (Join-Path $SessionDir "onsight.log")
}

# --- 4. Martilleo adb + muestreo PnP durante HoldSec ---
$deadline = $sw.Elapsed.TotalSeconds + $HoldSec
$lastPnp = 0.0
$seen = $false
while ($sw.Elapsed.TotalSeconds -lt $deadline) {
    $t = [int]$sw.Elapsed.TotalMilliseconds

    $rawDev = (& $adb devices 2>&1 | Out-String).Trim()
    $dev = $NL.Replace($rawDev, " | ")
    $probe = ""
    if ($dev -match '\bdevice\b' -and $dev -notmatch 'List of devices attached\s*\|?\s*$') {
        if (-not $seen) {
            $seen = $true
            if ($MakePersistent) {
                # La escritura la hace el job wait-for-device (timing optimo); aqui solo observamos.
                Write-Host "[adb] dispositivo VISIBLE a t=$t ms (la escritura del flag la hace el job)" -ForegroundColor Green
            } else {
                Write-Host "[adb] dispositivo VISIBLE a t=$t ms -> ejecutando recon OnSightCmd" -ForegroundColor Green
                $onSight = (& $adb shell $OnSightCmd 2>&1 | Out-String)
                $onSightFile = Join-Path $SessionDir "onsight.log"
                ("### t=$t ms  (OnSightCmd)`r`n" + $onSight) | Set-Content -Encoding utf8 $onSightFile
                Write-Host "----- OnSightCmd salida -----" -ForegroundColor DarkCyan
                Write-Host $onSight
                Write-Host "-----------------------------" -ForegroundColor DarkCyan
            }
        }
        $rawProbe = (& $adb shell "getprop sys.usb.config; id" 2>&1 | Out-String).Trim()
        $probe = $NL.Replace($rawProbe, " ; ")
    }
    $devCell = $dev -replace '"', "'"
    $probeCell = $probe -replace '"', "'"
    $line = '{0},"{1}","{2}"' -f $t, $devCell, $probeCell
    Add-Content -Encoding utf8 -Path $adbCsv -Value $line

    # Muestreo PnP mas espaciado (~200ms)
    if (($sw.Elapsed.TotalMilliseconds - $lastPnp) -ge 200) {
        $lastPnp = $sw.Elapsed.TotalMilliseconds
        $parts = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
                 Where-Object { $_.InstanceId -match 'VID_2CA3' } |
                 ForEach-Object { ($_.InstanceId -replace '.*(MI_\w\w).*', '$1') + ':' + $_.Class }
        $ifs = $parts -join ' '
        $pline = '{0},"{1}"' -f ([int]$sw.Elapsed.TotalMilliseconds), $ifs
        Add-Content -Encoding utf8 -Path $pnpCsv -Value $pline
    }
    Start-Sleep -Milliseconds 150
}

try { if (-not $pt.HasExited) { $pt.Kill() } } catch {}

Write-Host "`n=== toolya.log ===" -ForegroundColor DarkGray
Get-Content -Encoding UTF8 $toolyaLog -ErrorAction SilentlyContinue | Write-Host
Get-Content -Encoding UTF8 "$toolyaLog.err" -ErrorAction SilentlyContinue | Write-Host -ForegroundColor DarkYellow

# --- 5. Detener captura ---
Write-Host "`n=== Deteniendo USBPcap ===" -ForegroundColor Yellow
foreach ($c in $caps) { try { if (-not $c.Proc.HasExited) { Stop-Process -Id $c.Proc.Id -Force -ErrorAction SilentlyContinue } } catch {} }
Get-Process USBPcapCMD -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue

# --- Resumen ---
Write-Host "`n=== Resumen ($SessionDir) ===" -ForegroundColor Cyan
if ($seen) {
    Write-Host "  adb.exe SI vio el dispositivo en algun momento (revisa adb-timeline.csv para la ventana)." -ForegroundColor Green
} else {
    Write-Host "  adb.exe NUNCA vio el dispositivo. Revisa el pcap: si el bus muestra ADB/CNXN, el problema es" -ForegroundColor Yellow
    Write-Host "  binding de driver, no la ventana -> siguiente fase: cliente ADB-sobre-WinUSB propio." -ForegroundColor Yellow
}
foreach ($rel in @("adb-timeline.csv", "pnp-timeline.csv", "toolya.log")) {
    $pth = Join-Path $SessionDir $rel
    if (Test-Path $pth) { Write-Host ("  [OK] {0}" -f $rel) -ForegroundColor Green }
}
foreach ($c in $caps) {
    if (Test-Path $c.Out) {
        $sz = (Get-Item $c.Out).Length
        $tag = if ($sz -gt 24) { "OK" } else { "--" }
        Write-Host ("  [{0}] {1}  {2:N0} bytes" -f $tag, (Split-Path $c.Out -Leaf), $sz) -ForegroundColor Green
    }
}

# --- 6. Revertir driver ---
if ($RevertToLibusbAfter) {
    Write-Host "`n=== Revirtiendo MI_$Mi a libusb-win32 ===" -ForegroundColor Cyan
    & powershell -ExecutionPolicy Bypass -File $setDrv -Driver libusb -Mi $Mi
}
Write-Host "`nListo. Revisa $SessionDir (adb-timeline.csv, pnp-timeline.csv, usb-bus-*.pcap)." -ForegroundColor Green
