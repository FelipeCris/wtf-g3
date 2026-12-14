<#
.SYNOPSIS
  Lectura SOLO-LECTURA del estado de unas DJI Goggles 3 (e3t_zv902) mientras
  corre OTRO framework analogico (framework de terceros). No modifica NADA en
  las gafas. Sirve para comparar como resuelve fps/color/nitidez.

.DESCRIPTION
  v3 (para gafas muy cargadas en analogico):
   - Lo importante va primero: planos de pantalla, procesos objetivo, estado.
   - Los pids objetivo salen de /proc/display/status (dueno de cada plano) y de
     los nombres en /proc/*/comm leidos con el `read` interno del shell (sin
     lanzar `ps`, que en analogico tarda demasiado).
   - Pocos procesos por lectura, `timeout 15` en cada una, solo ARCHIVOS
     REGULARES (nunca FIFOs/sockets) y tope global (-TimeoutSec, 300 s).
   - Si algo se corta, se recupera lo parcial con marcas de seccion y hora.
  En el dispositivo solo se crean y se borran dos temporales propios
  (/data/local/tmp/.obs-read.sh y .obs-out.txt). La salida queda en
  framework\sdr\build\logs\observe-<Label>-<ts>.log (carpeta ignorada).

  Uso: & $obs -Label digital   |   & $obs -Label analog
#>
[CmdletBinding()]
param(
  [string]$Label      = 'analog',
  [string]$Adb        = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Toolya     = '<REPO_ROOT>\env\toolya\toolya.exe',
  [string]$SetDrv     = '<REPO_ROOT>\capture-kit\set-goggles-driver.ps1',
  [string]$DriverMi   = '04',
  [int]$TimeoutSec    = 300,
  [switch]$SetDriver,
  [switch]$Permissive
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\sdr\build\logs'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ts  = Get-Date -Format 'yyyyMMdd-HHmmss'
$Out = Join-Path $OutDir ("observe-{0}-{1}.log" -f $Label, $ts)

function Say($m)  { Write-Host "[observe] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[observe] $m" -ForegroundColor Yellow }

if ($SetDriver) {
  Say 'driver WinUSB MI_04 (solo PC, no toca las gafas)'
  try { & powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi $DriverMi | Write-Host } catch { Warn "driver: $_" }
}
if ($Permissive) {
  Say 'SELinux permissive (sesion; se revierte al reiniciar). Solo habilita lectura de /data.'
  try { & $Toolya selinux permissive --yes --i-own-this-device | Write-Host } catch { Warn "permissive: $_" }
}

$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') {
  Warn 'adb no ve la unidad como "device". Conecta el USB y/o relanza con -SetDriver.'
  throw 'sin dispositivo adb'
}

# -------- Script del dispositivo: SOLO lecturas --------
# Single-quoted here-string: PowerShell NO interpola; los $ son de sh (mksh).
$dev = @'
OUT=/data/local/tmp/.obs-out.txt
exec > "$OUT" 2>&1
if command -v timeout >/dev/null 2>&1; then T="timeout 15"; TL="timeout 40"; else T=""; TL=""; fi
sec() { echo; echo "=== $1 === [$(date +%H:%M:%S)]"; }
rd() { f="$1"; lim="${2:-8192}"; [ -f "$f" ] || return 0
       sz=$(wc -c < "$f" 2>/dev/null); [ -n "$sz" ] || return 0
       if [ "$sz" -lt "$lim" ]; then echo "--- $f ($sz B) ---"; $T cat "$f"; echo; fi; }

sec "cabecera"
echo "device=$(getprop ro.product.device) build=$(getprop ro.build.version.incremental) selinux=$(getenforce 2>/dev/null)"
cat /proc/loadavg 2>/dev/null

sec "VOP / planos de pantalla"
DP=$($T cat /proc/display/status 2>/dev/null)
echo "$DP"

sec "procesos objetivo (de la tabla de planos y de /proc/*/comm)"
VPIDS=$(echo "$DP" | grep -oE "used by pid [0-9]+" | grep -oE "[0-9]+$")
UPIDS=$(echo "$DP" | grep "PID:" | grep -oE "[0-9]+")
CPIDS=""
for c in /proc/[0-9]*/comm; do
  { read -r n < "$c"; } 2>/dev/null || continue
  case "$n" in *thirdparty*|*analog*|*plugin*|*sdr*|*vah*) p=${c#/proc/}; CPIDS="$CPIDS ${p%/comm}";; esac
done
ALL=$(printf '%s\n' $VPIDS $UPIDS $CPIDS | sort -u)
for p in $ALL; do
  { read -r n < /proc/$p/comm; } 2>/dev/null || continue
  case "$n" in dji_glasses|dji_media_server|dji_arhome|kworker*) continue;; esac
  echo; echo "##### pid=$p comm=$n"
  ls -l /proc/$p/exe 2>/dev/null
  echo "cmdline: $($T tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null)"
  $T grep -E "^(State|PPid|Threads|VmRSS)" /proc/$p/status 2>/dev/null
  echo "-- hilos (cuenta nombre) --"
  $T cat /proc/$p/task/*/comm 2>/dev/null | sort | uniq -c
  echo "-- descriptores (cuenta destino) --"
  $T ls -l /proc/$p/fd 2>/dev/null | grep -oE "> .*" | sed -E 's/^> //; s/[0-9]+\]$/N]/' | sort | uniq -c
  echo "-- libs mapeadas --"
  $T grep -oE "/[^ ]+$" /proc/$p/maps 2>/dev/null | sort -u | head -60
  s1=$(cut -d' ' -f14,15 /proc/$p/stat 2>/dev/null); sleep 2
  s2=$(cut -d' ' -f14,15 /proc/$p/stat 2>/dev/null)
  echo "cpu utime/stime ticks: t0=[$s1] t+2s=[$s2] (CLK_TCK=100; delta/2 = % de un nucleo)"
done

sec "estado del framework de terceros (run/libexec)"
$T ls -la /blackbox/system/thirdparty/run /blackbox/system/thirdparty/libexec 2>/dev/null
for f in /blackbox/system/thirdparty/run/*; do rd "$f" 16384; done
echo "--- FIFOs/sockets (solo nombres, NO se abren) ---"
$T find /tmp /blackbox/system/thirdparty/run -maxdepth 2 \( -type p -o -type s \) 2>/dev/null

sec "chip de radio Sparrow2 por USB"
for d in /sys/bus/usb/devices/*; do
  [ -f "$d/idVendor" ] || continue
  { read -r v < "$d/idVendor"; read -r pr < "$d/idProduct"; } 2>/dev/null
  case "$v:$pr" in 2ca3:*|18d1:d00d) { read -r sp < "$d/speed"; } 2>/dev/null; echo "$(basename $d) $v:$pr speed=${sp}M";; esac
done
echo "pigeon_current_type=$(cat /cali/sdr/nvram/pigeon_current_type 2>/dev/null)"

sec "logcat analogico (snapshot -d)"
$TL logcat -d -t 600 2>/dev/null | grep -iE "thirdparty|analog|sparrow|cvbs|ntsc|pal |rx_state|iq_field|fms|fps|demod|vsync|color|plane" | grep -v grep | tail -150

sec "dmesg analogico (tail)"
$T dmesg 2>/dev/null | grep -iE "thirdparty|sparrow|analog|2ca3|rxdfe|l1c|usb 2-1" | tail -40

sec "procesos completos (opcional, puede tardar)"
$TL ps -A 2>/dev/null | grep -vE "\[(kworker|irq|ksoftirqd|rcu|migration|cpuhp|posixcputmr|jbd2|ext4)"

sec "fin observe"
'@ -replace "`r`n", "`n"

$remote = '/data/local/tmp/.obs-read.sh'
$devOut = '/data/local/tmp/.obs-out.txt'
$local  = Join-Path $env:TEMP ("obs-read-{0}.sh" -f $ts)
[IO.File]::WriteAllText($local, $dev, $u8)

$ErrorActionPreference = 'Continue'
& $Adb shell "pkill -f 'obs-rea[d]' 2>/dev/null; rm -f $devOut" 2>&1 | Out-Null
& $Adb push $local $remote 2>&1 | Out-Null

Say "volcando estado (read-only, tope ${TimeoutSec}s; en analogico tarda) -> $Out"
$proc = Start-Process -FilePath $Adb -ArgumentList @('shell', "sh $remote") -NoNewWindow -PassThru
if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
  Warn "no termino en $TimeoutSec s. Se guarda lo parcial (mira la ultima seccion)."
  try { $proc.Kill() } catch {}
}
$result = & $Adb shell "cat $devOut" 2>&1 | ForEach-Object { "$_" }
& $Adb shell "pkill -f 'obs-rea[d]' 2>/dev/null; rm -f $remote $devOut" 2>&1 | Out-Null
$ErrorActionPreference = 'Stop'
Remove-Item $local -ErrorAction SilentlyContinue

$header = @(
  "# observe-$Label-$ts  (read-only; framework de terceros en modo: $Label)",
  "# Generado por Observe-ThirdPartyAnalog.ps1 v3 (pids desde planos, timeouts, sin FIFOs). No modifica las gafas.",
  ""
) -join "`n"
$header + ($result -join "`n") | Out-File -FilePath $Out -Encoding utf8
Say "guardado: $Out"
Say "Pasa la RUTA de ese .log al coordinador (no hace falta copiar el texto)."
