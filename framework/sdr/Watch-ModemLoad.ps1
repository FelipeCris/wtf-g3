<#
.SYNOPSIS
  Vigia SOLO-LECTURA de que le carga el framework de terceros al modem Sparrow2
  al entrar al analogico. Captura la linea de comando y los descriptores abiertos
  de brload/fastboot/dji_mb_ctrl (la ruta del firmware/imagen que suben).

.DESCRIPTION
  Sin usbmon: en vez de capturar el bus, observa el PROCESO que carga el modem.
  brload recibe la imagen a subir como argumento (o la tiene abierta como fd), asi
  que su cmdline + /proc/<pid>/fd revelan QUE archivo sube:
    - /vendor/modem_firmware/sparrow2/<perfil>/dsp.img  -> firmware STOCK
    - un temporal (/data/.../*.tmp, /blackbox/.../run/...) -> su objeto propio
  Corre un registrador detached EN el dispositivo (sobrevive aunque ADB se cuelgue
  durante run-video) y se recoge al salir.

    -Phase start    (ANTES de entrar al analogico) lanza el vigia -Duration s.
    -Phase collect  (tras salir) baja el registro y lo muestra.
    -Phase status   dice si sigue vivo.

  Solo lectura; solo crea/borra sus temporales en /data/local/tmp. Salida en el PC:
  framework\sdr\build\logs\mload-<ts>.log (ignorada).
#>
[CmdletBinding()]
param(
  [ValidateSet('start', 'collect', 'status')][string]$Phase = 'start',
  [ValidateRange(20, 600)][int]$Duration = 90,
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\sdr\build\logs'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
$Remote = '/data/local/tmp/.mload-watch.sh'
$DevLog = '/data/local/tmp/.mload.txt'
function Say($m)  { Write-Host "[mload] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[mload] $m" -ForegroundColor Yellow }

$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') { Warn 'adb no ve la unidad como "device".'; throw 'sin dispositivo adb' }

if ($Phase -eq 'status') {
  $o = & $Adb shell "pgrep -f 'mload-watc[h]' >/dev/null && echo vivo || echo terminado; wc -l $DevLog 2>/dev/null" 2>&1
  $o | ForEach-Object { Say "$_" }
  return
}

if ($Phase -eq 'start') {
  $dev = @'
OUT=/data/local/tmp/.mload.txt
DUR=__DUR__
read -r up _ < /proc/uptime; end=$(( ${up%.*} + DUR )); seen=""
echo "H watch brload/fastboot/mb_ctrl $(date '+%Y-%m-%d %H:%M:%S') dur=$DUR" > "$OUT"
# Bucle ajustado: detecta por comm (rapido/limpio), lee la cmdline COMPLETA al
# instante y deduplica por COMANDO (no por pid), para agarrar cada invocacion
# corta de fastboot (una por imagen) con su ruta .img.
while :; do
  read -r up _ < /proc/uptime; [ ${up%.*} -ge $end ] && break
  for c in /proc/[0-9]*/comm; do
    { read -r n < "$c"; } 2>/dev/null || continue
    case "$n" in *brload*|*fastboot*|*mb_ctrl*) ;; *) continue;; esac
    p=${c#/proc/}; p=${p%/comm}
    cl=$(tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null)
    [ -n "$cl" ] || cl="($n sin cmdline)"
    case "$seen" in *"<$cl>"*) continue;; esac
    seen="$seen<$cl>"
    echo "=== t=$up pid=$p :: $cl" >> "$OUT"
    ls -l /proc/$p/fd 2>/dev/null | grep -E 'modem_firmware|/dev/bus/usb|[.]img|[.]tmp|[.]bin|/run/|/data/' | sed 's/^/  fd: /' >> "$OUT"
  done
done
echo "E fin" >> "$OUT"
'@ -replace "`r`n", "`n" -replace '__DUR__', "$Duration"
  $local = Join-Path $env:TEMP ("mload-watch-{0}.sh" -f $ts)
  [IO.File]::WriteAllText($local, $dev, $u8)
  $ErrorActionPreference = 'Continue'
  & $Adb shell "pkill -f 'mload-watc[h]' 2>/dev/null; rm -f $DevLog" 2>&1 | Out-Null
  & $Adb push $local $Remote 2>&1 | Out-Null
  & $Adb shell "if command -v chrt >/dev/null 2>&1; then nohup chrt -f 1 sh $Remote >/dev/null 2>&1 & else nohup sh $Remote >/dev/null 2>&1 & fi" 2>&1 | Out-Null
  Start-Sleep -Seconds 1
  $alive = (& $Adb shell "pgrep -f 'mload-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
  $ErrorActionPreference = 'Stop'
  Remove-Item $local -ErrorAction SilentlyContinue
  if ($alive -ne 'vivo') { Warn 'el vigia no quedo corriendo.'; throw 'vigia no arranco' }
  Say "vigia corriendo $Duration s. AHORA entra al analogico en las gafas; al salir ejecuta: -Phase collect"
  return
}

# collect
$ErrorActionPreference = 'Continue'
$alive = (& $Adb shell "pgrep -f 'mload-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
if ($alive -eq 'vivo') { Warn 'el vigia sigue corriendo; recojo lo que hay (puedes repetir collect).' }
$raw = @(& $Adb shell "cat $DevLog" 2>&1 | ForEach-Object { "$_" })
if ($alive -ne 'vivo') { & $Adb shell "rm -f $Remote $DevLog" 2>&1 | Out-Null }
$ErrorActionPreference = 'Stop'
$Out = Join-Path $OutDir ("mload-{0}.log" -f $ts)
($raw -join "`n") | Out-File -FilePath $Out -Encoding utf8
$raw | ForEach-Object { Write-Host $_ }
Say "guardado: $Out"
Say 'Busca las lineas cmdline:/fd: de brload -> la ruta .img que sube (stock /vendor/... o un temporal).'
