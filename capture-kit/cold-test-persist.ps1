<#
.SYNOPSIS
  Cold-test de PERSISTENCIA de ADB tras reboot de las DJI Goggles 3 (ThirdParty) - SOLO OBSERVACION.
  Implementa la verificacion robusta de docs/temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md §8:
  ADB tras un reboot con 'adb.conf'=persistent=1 aparece TARDE (tras montar /blackbox y el
  handoff de ThirdParty); un cold-test que mira 'adb devices' muy pronto concluye FAIL falso.

.DESCRIPTION
  ESTE SCRIPT NO TOCA EL DISPOSITIVO. No llama a toolya, no envia 0x64, no escribe nada en
  las gafas. Es un observador puramente de lado host:
    - Hace polling de 'adb devices' y de la composicion USB (PnP/Win32, informativo).
    - La SENAL AUTORITATIVA de "ADB persistente activo" es 'getprop sys.usb.config' leido por
      'adb shell' (debe contener el token 'adb'), NO el string de drivers de PnP (que lista
      nombres como WINUSB/libusb0_device y nunca contiene la palabra 'adb').
    - Cada ~5 s imprime un HEARTBEAT (aunque nada cambie) para evidenciar que sigue observando.
    - En cuanto adb ve el dispositivo, hace DOS LECTURAS read-only via 'adb shell':
        1. getprop sys.usb.config
        2. tail de /blackbox/system/thirdparty/var/log/device-access.log  (busca 'action=boot ... result=0')
      Se repiten mientras adb este arriba, para captar una reversion tardia del watchdog.
    - Al final del -WindowSec imprime un veredicto PASS/FAIL segun la receta del §8.

  Lo que el HUMANO hace en paralelo (fuera de este script): reiniciar fisicamente las gafas
  justo antes o al lanzar el script. El script NO reinicia nada.

  Precondiciones (ver docs/temas/COLDTEST_RUNBOOK.md, o correr capture-kit/coldtest-prep.ps1):
  /blackbox con espacio, adb.conf con 'persistent=1', sin safe-mode y boot-attempts=0. Este
  script ASUME que ya se cumplieron; no las verifica ni las corrige.

.PARAMETER WindowSec
  Duracion total de la observacion (s). Minimo recomendado 90 (ADB aparece tarde). Default 150.

.PARAMETER PollMs
  Intervalo de muestreo (ms). Default 1000.

.PARAMETER Adb
  Ruta a adb.exe.

.PARAMETER Session
  Nombre de sesion (carpeta de salida bajo captures/). Por defecto, timestamp.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File capture-kit\cold-test-persist.ps1 -WindowSec 150
#>
param(
  [int]$WindowSec = 150,
  [int]$PollMs = 1000,
  [string]$Adb = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Session = ("coldtest-persist-{0}" -f (Get-Date -Format "yyyyMMdd-HHmmss"))
)

$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}

if ($WindowSec -lt 90) {
  Write-Host "AVISO: -WindowSec $WindowSec < 90s. ADB aparece TARDE tras el handoff de ThirdParty;" -ForegroundColor Yellow
  Write-Host "       una ventana corta puede dar FAIL falso. Se recomienda >= 90s (ideal 150s)." -ForegroundColor Yellow
}
if (-not (Test-Path $Adb)) { Write-Host "No existe adb.exe en $Adb" -ForegroundColor Red; exit 1 }

$Root = "<REPO_ROOT>"
$OutDir = Join-Path "$Root\captures" $Session
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$TimelineCsv = Join-Path $OutDir "timeline.csv"
$LogTailFile = Join-Path $OutDir "device-access-log-tail.txt"
$UsbConfigFile = Join-Path $OutDir "usb-config-history.txt"
$VerdictFile = Join-Path $OutDir "verdict.txt"

Write-Host "=== Salida: $OutDir ===" -ForegroundColor Cyan
Write-Host "SOLO LECTURA: este script no escribe nada en el dispositivo y no ejecuta toolya." -ForegroundColor Cyan

# --- adb kill-server: solo reinicia el SERVIDOR HOST de adb (no toca el dispositivo). ---
& $Adb kill-server 2>$null | Out-Null

function Get-Comp {
  # Lectura PnP/Win32 (host), INFORMATIVA. No envia nada al dispositivo. OJO: lista nombres de
  # driver (WINUSB, libusb0_device, usbrndis6...), NO contiene la palabra 'adb'. La interfaz adb
  # aparece como una interfaz EXTRA (p.ej. MI_08). Para el veredicto se usa getprop, no esto.
  $items = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -match 'VID_2CA3&PID_0020' }
  if (-not $items) { return '(sin dispositivo 2CA3)' }
  ($items | ForEach-Object {
    $svc = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction SilentlyContinue).Data
    $mi  = if ($_.InstanceId -match 'MI_(\w+)') { $Matches[1] } else { 'xx' }
    "MI_${mi}:$svc"
  } | Sort-Object) -join ' '
}

function Get-AdbState {
  # Lectura: 'adb devices' contra el server host. No escribe nada en el dispositivo.
  $out = (& $Adb devices 2>&1 | Out-String)
  $up = ($out -match '\tdevice\b')
  [PSCustomObject]@{ Up = $up; Raw = $out.Trim() }
}

function Read-DeviceOnly {
  # LECTURA SOLAMENTE sobre el dispositivo (adb shell cat / getprop). NO escribe, NO reinicia,
  # NO envia 0x64, NO llama a toolya. Seguro de ejecutar cuando adb este arriba.
  $cmd = @'
echo '##usb_config'; getprop sys.usb.config 2>&1
echo '##log_tail'; cat /blackbox/system/thirdparty/var/log/device-access.log 2>&1 | tail -n 20
echo '##done'
'@
  return (& $Adb shell $cmd 2>&1 | Out-String)
}

function Get-UsbConfigFromReadout {
  # Extrae el valor de 'sys.usb.config' del readout (linea tras '##usb_config').
  param([string]$Readout)
  if ($Readout -match '##usb_config\s*\r?\n\s*([^\r\n]+)') { return $Matches[1].Trim() }
  return ''
}

"timestamp_iso,t_ms,composition,adb_up,usb_config,adb_raw" | Set-Content -Encoding utf8 $TimelineCsv
"" | Set-Content -Encoding utf8 $UsbConfigFile
"" | Set-Content -Encoding utf8 $LogTailFile

Write-Host ""
Write-Host "==================================================================" -ForegroundColor Cyan
Write-Host " COLD-TEST PERSISTENCIA ADB ($WindowSec s)" -ForegroundColor Cyan
Write-Host " El HUMANO reinicia las gafas fisicamente AHORA (fuera de este script)." -ForegroundColor Cyan
Write-Host " Observa: adb devices + getprop sys.usb.config (autoritativo) + log del equipo." -ForegroundColor Cyan
Write-Host " Heartbeat cada ~5s; el detalle completo va a timeline.csv." -ForegroundColor Cyan
Write-Host "==================================================================" -ForegroundColor Cyan

$t0 = Get-Date
$prevComp = ''
$prevAdbUp = $false
$sawAdbUp = $false             # adb.exe vio el dispositivo en algun momento
$usbConfigHadAdb = $false      # getprop sys.usb.config contuvo 'adb' en algun momento
$revertedAfterAdb = $false     # tuvo adb y luego lo perdio (reversion del watchdog)
$logShowsBootResult0 = $false  # el log mostro 'action=boot ... result=0'
$lastReadout = ''
$lastUsbConfig = '(adb no visible aun)'
$lastBeat = -9999

while (((Get-Date) - $t0).TotalSeconds -lt $WindowSec) {
  $now = Get-Date
  $ms = [int]((Get-Date) - $t0).TotalMilliseconds
  $sec = [int]($ms / 1000)
  $comp = Get-Comp
  $adbState = Get-AdbState
  $adbUp = $adbState.Up
  if ($adbUp) { $sawAdbUp = $true }

  # Lectura autoritativa cuando adb esta arriba: getprop + log.
  $usbConfigNow = ''
  if ($adbUp) {
    $readout = Read-DeviceOnly
    $usbConfigNow = Get-UsbConfigFromReadout -Readout $readout
    if ($usbConfigNow) { $lastUsbConfig = $usbConfigNow }
    if ($usbConfigNow -match '(^|,)adb(,|$)') { $usbConfigHadAdb = $true }
    if ($readout -match 'action=boot' -and $readout -match 'result=0') { $logShowsBootResult0 = $true }
    if ($readout -ne $lastReadout) {
      "---- [$ms ms] $($now.ToString('o')) ----" | Add-Content -Encoding utf8 $UsbConfigFile
      $readout | Add-Content -Encoding utf8 $UsbConfigFile
      "---- [$ms ms] $($now.ToString('o')) ----" | Add-Content -Encoding utf8 $LogTailFile
      $readout | Add-Content -Encoding utf8 $LogTailFile
      $lastReadout = $readout
    }
  }

  # Reversion: ya vimos adb (devices o getprop) y ahora no esta.
  if (($sawAdbUp -or $usbConfigHadAdb) -and (-not $adbUp)) { $revertedAfterAdb = $true }

  "$($now.ToString('o')),$ms,`"$comp`",$adbUp,`"$lastUsbConfig`",`"$($adbState.Raw -replace '"','''')`"" |
    Add-Content -Encoding utf8 $TimelineCsv

  # Avisos por cambio de estado.
  if ($comp -ne $prevComp) {
    Write-Host "[$ms ms] COMPOSICION(host) -> $comp" -ForegroundColor DarkYellow
    $prevComp = $comp
  }
  if ($adbUp -ne $prevAdbUp) {
    if ($adbUp) { Write-Host "[$ms ms] >>> ADB VISIBLE (sin toolya) <<<  sys.usb.config=$lastUsbConfig" -ForegroundColor Green }
    else        { Write-Host "[$ms ms] adb ya NO visible" -ForegroundColor Red }
    $prevAdbUp = $adbUp
  }

  # Heartbeat cada ~5s aunque nada cambie (para evidenciar que sigue observando).
  if (($sec - $lastBeat) -ge 5) {
    $estado = if ($adbUp) { "adb=UP  sys.usb.config=$lastUsbConfig" } else { "adb=down (esperando el boot...)" }
    Write-Host ("[{0,3}s / {1}s] {2}" -f $sec, $WindowSec, $estado) -ForegroundColor Gray
    $lastBeat = $sec
  }

  Start-Sleep -Milliseconds $PollMs
}

# --- Estado final (ultima muestra autoritativa) ---
$finalAdb = Get-AdbState
$finalComp = Get-Comp
$finalUsbConfig = $lastUsbConfig
if ($finalAdb.Up) {
  $ro = Read-DeviceOnly
  $c = Get-UsbConfigFromReadout -Readout $ro
  if ($c) { $finalUsbConfig = $c }
  if ($c -match '(^|,)adb(,|$)') { $usbConfigHadAdb = $true }
  if ($ro -match 'action=boot' -and $ro -match 'result=0') { $logShowsBootResult0 = $true }
}
$finalConfigHasAdb = ($finalUsbConfig -match '(^|,)adb(,|$)')

Write-Host ""
Write-Host "---------------- RESULTADO ----------------" -ForegroundColor Cyan
Write-Host "adb devices final : $($finalAdb.Raw)" -ForegroundColor Cyan
Write-Host "sys.usb.config    : $finalUsbConfig" -ForegroundColor Cyan
Write-Host "composicion(host) : $finalComp" -ForegroundColor Cyan

# Veredicto (RE_WATCHDOG_BOOT_PERSISTENCIA.md §8), basado en la senal AUTORITATIVA getprop+adb devices:
$verdict = "FAIL"
$reason = ""
if ($finalAdb.Up -and $finalConfigHasAdb -and -not $revertedAfterAdb) {
  if ($logShowsBootResult0) {
    $verdict = "PASS"
    $reason = "sys.usb.config final contiene 'adb', adb.exe ve el dispositivo, y el log del equipo muestra 'action=boot ... result=0' sin reversion. ADB PERSISTE tras el reboot."
  } else {
    $verdict = "PASS (sin linea de boot en el log leido)"
    $reason = "sys.usb.config final = '$finalUsbConfig' (con 'adb') y adb.exe ve el dispositivo, sin reversion. ADB esta activo de forma persistente; no se capturo 'action=boot ... result=0' (el log pudo rotar o adb subio antes de leerlo), pero el estado confirma persistencia."
  }
} elseif ($revertedAfterAdb -and -not $finalAdb.Up) {
  $verdict = "FAIL (reversion)"
  $reason = "Se vio ADB arriba y luego se PERDIO durante la ventana -> posible reversion del watchdog. Revisar timeline.csv y device-access-log-tail.txt."
} elseif ($finalConfigHasAdb -and -not $finalAdb.Up) {
  $verdict = "FAIL (parcial / driver-host)"
  $reason = "sys.usb.config final contiene 'adb' pero adb.exe no ve el dispositivo -> probable tema de DRIVER/binding en el host (re-vincular la interfaz adb), NO de persistencia en firmware."
} elseif (-not $sawAdbUp -and -not $usbConfigHadAdb) {
  $verdict = "FAIL"
  $reason = "Nunca aparecio ADB (ni adb devices ni sys.usb.config con 'adb') en toda la ventana -> ADB no persistio en este boot, o la ventana fue corta, o el boot de ThirdParty no corrio 'thirdparty-device-access boot'. Revisar precondiciones (safe-mode, boot-attempts, espacio /blackbox)."
} else {
  $verdict = "INDETERMINADO"
  $reason = "Estado mixto. adb.Up=$($finalAdb.Up) finalConfigHasAdb=$finalConfigHasAdb sawAdbUp=$sawAdbUp usbConfigHadAdb=$usbConfigHadAdb revertedAfterAdb=$revertedAfterAdb. Revisar timeline.csv."
}

Write-Host ""
Write-Host "VEREDICTO: $verdict" -ForegroundColor $(if ($verdict -like "PASS*") { "Green" } else { "Red" })
Write-Host $reason -ForegroundColor $(if ($verdict -like "PASS*") { "Green" } else { "Yellow" })

@"
VEREDICTO: $verdict
$reason

adb devices final : $($finalAdb.Raw)
sys.usb.config    : $finalUsbConfig
composicion(host) : $finalComp
sawAdbUp              : $sawAdbUp
usbConfigHadAdb       : $usbConfigHadAdb
finalConfigHasAdb     : $finalConfigHasAdb
revertedAfterAdb      : $revertedAfterAdb
logShowsBootResult0   : $logShowsBootResult0

Archivos:
  - timeline.csv                : t_ms,composicion(host),adb_up,usb_config por muestra
  - device-access-log-tail.txt  : lecturas acumuladas del log del dispositivo (read-only)
  - usb-config-history.txt      : lecturas acumuladas (getprop + log) (read-only)
"@ | Set-Content -Encoding utf8 $VerdictFile

Write-Host ""
Write-Host "Salida completa en: $OutDir" -ForegroundColor Cyan
