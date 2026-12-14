<#
.SYNOPSIS
  "tcpdump de USB" para las DJI Goggles 3 (e3t_zv902). Captura, SOLO LECTURA, el
  trafico USB de un bus del kernel usbmon a un archivo en el PC para analizarlo
  con usbmon_parse.py. No inyecta ni modifica trafico. No deja residuos en las
  gafas salvo temporales propios que borra.

.DESCRIPTION
  Mecanismo primario = usbmon (el monitor USB del kernel). Acciones:

    check   Comprueba usbmon: /sys/kernel/debug/usb/usbmon/ montado (monta
            debugfs si hace falta), modulo CONFIG_USB_MON y nodos /dev/usbmonN.
    buses   Lista los buses y correlaciona /sys/bus/usb/devices/* con idVendor:
            idProduct para identificar el bus del modem Sparrow2
            (BootROM 2ca3:0040 / LK fastboot 18d1:d00d) y el chip 2ca3:1020.
    text    Captura el stream de TEXTO usbmon de un bus N durante -Seconds a
            framework\sdr\build\usbcap\ (ignorada por git). Util para VER URBs,
            direcciones, tamanos y drops. OJO: el kernel topa los datos a 32 B
            por URB en la interfaz de texto -> no reconstruye un firmware completo.
    bin     Empuja usbmon_cap (aarch64), captura el stream BINARIO (payload
            COMPLETO) a un UBC1 en el dispositivo y lo baja al PC. Esta es la via
            para reensamblar el firmware. Requiere build\usbcap\usbmon_cap (build.sh
            o el cross-build con clang NDK).
    probe   Ejecuta usbmon_cap --probe para verificar que la decodificacion del
            header mon_bin cuadra con el kernel antes de confiar en una captura.
    pull    Baja un archivo del dispositivo a build\usbcap\.

  La captura en gafas la dispara Felipe mientras provoca el evento (p.ej. el
  arranque del analogico del tercero). Ver el procedimiento numerado en
  docs/temas/USB_CAPTURE_TOOL.md.

.EXAMPLE
  Set-ExecutionPolicy -Scope Process Bypass -Force
  .\Capture-UsbMon.ps1 check
  .\Capture-UsbMon.ps1 buses
  .\Capture-UsbMon.ps1 bin -Bus 2 -Seconds 25 -Ep 1 -Dir o   # arranque analogico
  python3 usbmon_parse.py reassemble build\usbcap\cap-*.ubc --ep 1 --dir o --min-len 64 --out build\usbcap\modem_fw.bin
#>
[CmdletBinding()]
param(
  [Parameter(Position = 0)]
  [ValidateSet('check', 'buses', 'text', 'bin', 'probe', 'pull')]
  [string]$Action = 'check',

  [int]$Bus = 0,                       # indice usbmon == numero de bus USB (0 = todos)
  [int]$Seconds = 20,
  [int]$Ep = -1,                       # filtro de endpoint (sin bit de direccion)
  [ValidateSet('o', 'i', 'any')]
  [string]$Dir = 'any',
  [int]$ProbeCount = 8,
  [string]$Remote,                     # para 'pull': ruta en el dispositivo
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$CapBin,                     # ruta local a usbmon_cap (aarch64)
  [switch]$MountDebugfs                # permitir montar debugfs en 'check'
)

$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

function Say($m)  { Write-Host "[usbcap] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[usbcap] $m" -ForegroundColor Yellow }

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\sdr\build\usbcap'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
if (-not $CapBin) { $CapBin = Join-Path $OutDir 'usbmon_cap' }

function Require-Device {
  $state = (& $Adb get-state) 2>$null
  if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') {
    throw 'adb no ve la unidad como "device". Conecta el USB y habilita ADB.'
  }
}

# ---- Script de dispositivo para check/buses (solo lecturas; un temporal que se borra) ----
function Invoke-DeviceScript([string]$body) {
  $dev = ($body -replace "`r`n", "`n")
  $remote = '/data/local/tmp/.usbcap-read.sh'
  $devOut = '/data/local/tmp/.usbcap-out.txt'
  $local  = Join-Path $env:TEMP ("usbcap-read-{0}.sh" -f $ts)
  [IO.File]::WriteAllText($local, $dev, $u8)
  $ErrorActionPreference = 'Continue'
  & $Adb shell "rm -f $devOut" 2>&1 | Out-Null
  & $Adb push $local $remote 2>&1 | Out-Null
  & $Adb shell "sh $remote; cat $devOut" 2>&1 | ForEach-Object { "$_" } | Tee-Object -Variable out | Out-Null
  & $Adb shell "rm -f $remote $devOut" 2>&1 | Out-Null
  $ErrorActionPreference = 'Stop'
  Remove-Item $local -ErrorAction SilentlyContinue
  return ($out -join "`n")
}

switch ($Action) {

  'check' {
    Require-Device
    $mount = if ($MountDebugfs) { 'yes' } else { 'no' }
    $body = @"
OUT=/data/local/tmp/.usbcap-out.txt
exec > "`$OUT" 2>&1
echo "device=`$(getprop ro.product.device) build=`$(getprop ro.build.version.incremental) selinux=`$(getenforce 2>/dev/null)"
UM=/sys/kernel/debug/usb/usbmon
if [ -d "`$UM" ]; then
  echo "usbmon_debugfs=present"
else
  echo "usbmon_debugfs=absent"
  if [ "$mount" = "yes" ]; then
    mount -t debugfs none /sys/kernel/debug 2>/dev/null && echo "debugfs_mounted=ok" || echo "debugfs_mounted=failed"
  else
    echo "hint: relanza check con -MountDebugfs (requiere root) o monta debugfs a mano"
  fi
fi
[ -d "`$UM" ] && { echo "--- usbmon text files ---"; ls -1 "`$UM" 2>/dev/null; }
echo "--- /dev/usbmon nodes ---"; ls -1 /dev/usbmon* 2>/dev/null || echo "(ninguno; la interfaz binaria puede faltar)"
echo "--- CONFIG_USB_MON ---"
if [ -f /proc/config.gz ]; then zcat /proc/config.gz 2>/dev/null | grep -i USB_MON || echo "(no en config.gz)"; else echo "(sin /proc/config.gz)"; fi
"@
    Say 'comprobando usbmon en el dispositivo (solo lectura)...'
    Write-Host (Invoke-DeviceScript $body)
  }

  'buses' {
    Require-Device
    $body = @'
OUT=/data/local/tmp/.usbcap-out.txt
exec > "$OUT" 2>&1
echo "# bus:dev  vid:pid  speed  (nombre)  <- nodo"
for d in /sys/bus/usb/devices/*; do
  [ -f "$d/idVendor" ] || continue
  read -r v  < "$d/idVendor"  2>/dev/null
  read -r p  < "$d/idProduct" 2>/dev/null
  read -r bn < "$d/busnum"    2>/dev/null
  read -r dn < "$d/devnum"    2>/dev/null
  read -r sp < "$d/speed"     2>/dev/null
  mark=""
  case "$v:$p" in
    2ca3:0040) mark=" <== MODEM BootROM (Sparrow2)";;
    18d1:d00d) mark=" <== MODEM LK fastboot (Sparrow2)";;
    2ca3:1020) mark=" <== Sparrow2 chip (iface 10 / bulk 7)";;
    2ca3:*)    mark=" <== DJI";;
  esac
  printf "bus=%s dev=%s  %s:%s  %sM  (%s)%s\n" "$bn" "$dn" "$v" "$p" "$sp" "$(basename "$d")" "$mark"
done
echo
echo "# Para capturar el bus del modem usa -Bus <busnum> de la linea marcada MODEM."
echo "# usbmon: /dev/usbmon<busnum> (binario) y /sys/kernel/debug/usb/usbmon/<busnum>u (texto). 0 = todos."
'@
    Say 'enumerando buses USB y correlacionando vid:pid (solo lectura)...'
    Write-Host (Invoke-DeviceScript $body)
  }

  'text' {
    Require-Device
    $src = "/sys/kernel/debug/usb/usbmon/${Bus}u"
    $out = Join-Path $OutDir ("cap-bus{0}-{1}.usbmon.txt" -f $Bus, $ts)
    Say "capturando TEXTO de $src durante ${Seconds}s -> $out"
    Say 'DISPARA AHORA el evento en las gafas (p.ej. arranque del analogico).'
    Warn 'Recuerda: la interfaz de texto topa los datos en 32 B/URB (no sirve para firmware completo; usa bin).'
    $ErrorActionPreference = 'Continue'
    # timeout mata el cat; -2 (SIGINT) para cierre limpio. Pasivo: solo lee el stream.
    $cmd = "if [ ! -e $src ]; then echo 'ERR: no existe $src (usbmon/debugfs? corre check)'; exit 1; fi; timeout -s INT $Seconds cat $src"
    & $Adb shell $cmd 2>&1 | Out-File -FilePath $out -Encoding ascii
    $ErrorActionPreference = 'Stop'
    $sz = (Get-Item $out).Length
    Say "guardado $sz B en $out"
    if ($sz -lt 8) { Warn 'archivo casi vacio: revisa el bus (-Bus) y que haya trafico durante la ventana.' }
    Say "Analiza: python3 usbmon_parse.py summary `"$out`""
  }

  'bin' {
    Require-Device
    if (-not (Test-Path $CapBin)) {
      throw "no existe el binario usbmon_cap en '$CapBin'. Compila: framework\sdr\build.sh (o clang NDK, ver README) y deja el binario en build\usbcap\usbmon_cap."
    }
    $remoteBin = '/data/local/tmp/usbmon_cap'
    $remoteOut = "/data/local/tmp/usbcap-bus${Bus}-${ts}.ubc"
    $localOut  = Join-Path $OutDir ("cap-bus{0}-{1}.ubc" -f $Bus, $ts)
    $epArg  = if ($Ep -ge 0) { "$Ep" } else { '' }
    $dirArg = if ($Dir -ne 'any' -and $Ep -ge 0) { $Dir } else { '' }
    Say "empujando usbmon_cap y capturando BINARIO (payload completo) bus=$Bus ${Seconds}s ep=$epArg dir=$dirArg"
    $ErrorActionPreference = 'Continue'
    & $Adb push $CapBin $remoteBin 2>&1 | Out-Null
    & $Adb shell "chmod 0755 $remoteBin" 2>&1 | Out-Null
    Say 'DISPARA AHORA el evento en las gafas (arranque del analogico / brload).'
    & $Adb shell "$remoteBin $Bus $remoteOut $Seconds $epArg $dirArg" 2>&1 | ForEach-Object { Write-Host "  $_" }
    Say "bajando captura -> $localOut"
    & $Adb pull $remoteOut $localOut 2>&1 | Out-Null
    & $Adb shell "rm -f $remoteBin $remoteOut" 2>&1 | Out-Null
    $ErrorActionPreference = 'Stop'
    if (Test-Path $localOut) {
      $sz = (Get-Item $localOut).Length
      $sha = (Get-FileHash -Algorithm SHA256 $localOut).Hash.ToLower()
      Say "guardado $sz B  sha256=$sha"
      Say "Resumen:    python3 usbmon_parse.py summary `"$localOut`""
      Say "Reensambla: python3 usbmon_parse.py reassemble `"$localOut`" --ep <n> --dir o --min-len 64 --out build\usbcap\payload.bin"
    } else {
      Warn 'no se bajo la captura: revisa que /dev/usbmonN exista (check) y el bus (-Bus).'
    }
  }

  'probe' {
    Require-Device
    if (-not (Test-Path $CapBin)) { throw "no existe usbmon_cap en '$CapBin' (compila primero)." }
    $remoteBin = '/data/local/tmp/usbmon_cap'
    Say "probe: $ProbeCount eventos del bus $Bus (verifica la decodificacion del header)"
    $ErrorActionPreference = 'Continue'
    & $Adb push $CapBin $remoteBin 2>&1 | Out-Null
    & $Adb shell "chmod 0755 $remoteBin; $remoteBin --probe $Bus $ProbeCount" 2>&1 | ForEach-Object { Write-Host "  $_" }
    & $Adb shell "rm -f $remoteBin" 2>&1 | Out-Null
    $ErrorActionPreference = 'Stop'
  }

  'pull' {
    Require-Device
    if (-not $Remote) { throw 'falta -Remote <ruta en el dispositivo>' }
    $name = Split-Path $Remote -Leaf
    $localOut = Join-Path $OutDir ("pull-{0}-{1}" -f $ts, $name)
    Say "bajando $Remote -> $localOut"
    & $Adb pull $Remote $localOut 2>&1 | Out-Null
    if (Test-Path $localOut) {
      $sz = (Get-Item $localOut).Length
      $sha = (Get-FileHash -Algorithm SHA256 $localOut).Hash.ToLower()
      Say "guardado $sz B  sha256=$sha"
    } else { Warn 'no se bajo el archivo.' }
  }
}
