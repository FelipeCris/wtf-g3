<#
.SYNOPSIS
  Vigia SOLO-LECTURA de TODA la sesion analogica del framework de terceros: captura
  cada dji_mb_ctrl/brload/fastboot (con args y hora) y la config de los procesos
  thirdparty-analog (grifo iface 7), para decidir QUE activa la salida CVBS del modem stock
  (config pura via dji_mb_ctrl -R diag  vs  overlay sellado via av_protected_upload_v1).

.DESCRIPTION
  Extiende Watch-ModemLoad.ps1 a la sesion completa (setup + run-video + salida):
    - Registra TODO dji_mb_ctrl (no solo en la entrada), dedup por cmdline, con t=uptime.
    - Snapshot periodico (~0.5 s) de los subprocesos thirdparty-analog -> su cmdline revela
      --interface 7 --endpoint 0x88 --fm-monitor (reader) y --controller <freq> <mask>.
    - Best-effort: tracepoint sched_process_exec (ftrace) para cazar los args de fastboot
      (proceso corto); si tracefs no deja habilitarlo, se omite sin fallar.
  Corre detached EN el dispositivo a chrt -f 1 (sobrevive a la saturacion RT del analogico).
  Solo lectura; solo crea/borra sus temporales en /data/local/tmp. NUNCA escribe al modem,
  NUNCA OTP/reflash. Salida en el PC: framework\sdr\build\logs\mcmd-<ts>.log (ignorada).

    -Phase start    (ANTES de entrar al analogico) lanza el vigia -Duration s (def 180).
    -Phase collect  (tras salir del analogico) baja el registro y lo muestra.
    -Phase status   dice si sigue vivo.
#>
[CmdletBinding()]
param(
  [ValidateSet('start', 'collect', 'status')][string]$Phase = 'start',
  [ValidateRange(30, 600)][int]$Duration = 180,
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
$Remote = '/data/local/tmp/.mcmd-watch.sh'
$DevLog = '/data/local/tmp/.mcmd.txt'
function Say($m)  { Write-Host "[mcmd] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[mcmd] $m" -ForegroundColor Yellow }
$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') { Warn 'adb no ve la unidad como "device".'; throw 'sin dispositivo adb' }

if ($Phase -eq 'status') {
  (& $Adb shell "pgrep -f 'mcmd-watc[h]' >/dev/null && echo vivo || echo terminado; wc -l $DevLog 2>/dev/null" 2>&1) | ForEach-Object { Say "$_" }
  return
}

if ($Phase -eq 'start') {
  $dev = @'
OUT=/data/local/tmp/.mcmd.txt
DUR=__DUR__
read -r up _ < /proc/uptime; end=$(( ${up%.*} + DUR )); seen=""; tick=0
echo "H full-session watch $(date '+%Y-%m-%d %H:%M:%S') dur=$DUR" > "$OUT"
TR=/sys/kernel/tracing/events/sched/sched_process_exec/enable
if [ -w "$TR" ]; then
  echo 1 > "$TR" 2>/dev/null
  ( timeout "$DUR" cat /sys/kernel/tracing/trace_pipe 2>/dev/null | grep -E 'brload|fastboot|dji_mb_ctrl|die_probe' | sed 's/^/TRACE: /' >> "$OUT" ) &
  echo "H ftrace exec: on" >> "$OUT"
else
  echo "H ftrace exec: no disponible" >> "$OUT"
fi
while :; do
  read -r up _ < /proc/uptime; [ ${up%.*} -ge $end ] && break
  for c in /proc/[0-9]*/comm; do
    { read -r n < "$c"; } 2>/dev/null || continue
    case "$n" in *brload*|*fastboot*|*mb_ctrl*|*die_probe*) ;; *) continue;; esac
    p=${c#/proc/}; p=${p%/comm}
    cl=$(tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null); [ -n "$cl" ] || cl="($n)"
    case "$seen" in *"<$cl>"*) continue;; esac
    seen="$seen<$cl>"
    echo "=== t=$up pid=$p :: $cl" >> "$OUT"
    ls -l /proc/$p/fd 2>/dev/null | grep -E 'modem_firmware|/dev/bus/usb|[.]img|[.]tmp|[.]bin|/run/|/data/' | sed 's/^/  fd: /' >> "$OUT"
  done
  tick=$((tick + 1))
  if [ $((tick % 5)) -eq 0 ]; then
    for q in /proc/[0-9]*/comm; do
      { read -r m < "$q"; } 2>/dev/null || continue
      case "$m" in *thirdparty-analog*|*analog-host*) ;; *) continue;; esac
      pp=${q#/proc/}; pp=${pp%/comm}
      vl=$(tr '\0' ' ' < /proc/$pp/cmdline 2>/dev/null)
      case "$vl" in *--interface*|*--controller*|*--reader*|*--serve*|*--fm-monitor*) ;; *) continue;; esac
      case "$seen" in *"<V$vl>"*) continue;; esac
      seen="$seen<V$vl>"
      echo "--- t=$up host=$pp :: $vl" >> "$OUT"
    done
  fi
  sleep 0.1 2>/dev/null || sleep 1
done
echo "E fin muestras-host" >> "$OUT"
'@ -replace "`r`n", "`n" -replace '__DUR__', "$Duration"
  $local = Join-Path $env:TEMP ("mcmd-watch-{0}.sh" -f $ts)
  [IO.File]::WriteAllText($local, $dev, $u8)
  $ErrorActionPreference = 'Continue'
  & $Adb shell "pkill -f 'mcmd-watc[h]' 2>/dev/null; rm -f $DevLog" 2>&1 | Out-Null
  & $Adb push $local $Remote 2>&1 | Out-Null
  & $Adb shell "nohup sh $Remote >/dev/null 2>&1 &" 2>&1 | Out-Null
  Start-Sleep -Seconds 1
  $alive = (& $Adb shell "pgrep -f 'mcmd-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
  $ErrorActionPreference = 'Stop'
  Remove-Item $local -ErrorAction SilentlyContinue
  if ($alive -ne 'vivo') { Warn 'el vigia no quedo corriendo.'; throw 'vigia no arranco' }
  Say "vigia corriendo $Duration s. ENTRA al analogico, deja que muestre video, y SAL; luego: -Phase collect"
  return
}

# collect
$ErrorActionPreference = 'Continue'
$alive = (& $Adb shell "pgrep -f 'mcmd-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
if ($alive -eq 'vivo') { Warn 'el vigia sigue corriendo; recojo lo que hay (puedes repetir collect).' }
$raw = @(& $Adb shell "cat $DevLog" 2>&1 | ForEach-Object { "$_" })
$sess = @(& $Adb shell "tail -n 120 /blackbox/system/thirdparty/var/log/analog-session.log 2>/dev/null" 2>&1 | ForEach-Object { "$_" })
if ($alive -ne 'vivo') { & $Adb shell "rm -f $Remote $DevLog" 2>&1 | Out-Null }
$ErrorActionPreference = 'Stop'
$Out = Join-Path $OutDir ("mcmd-{0}.log" -f $ts)
(($raw -join "`n") + "`n`n# ---- analog-session.log (tail) ----`n" + ($sess -join "`n")) | Out-File -FilePath $Out -Encoding utf8
$raw | ForEach-Object { Write-Host $_ }
Say "guardado: $Out"
Say 'Clave: lineas dji_mb_ctrl ... -R diag (config = replicable) y si aparece un upload/av_protected al modem ya arrancado (sellado = no replicable).'
