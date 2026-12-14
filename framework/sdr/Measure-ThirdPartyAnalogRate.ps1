<#
.SYNOPSIS
  Medicion SOLO-LECTURA de la carga del analogico del framework de terceros en
  una DJI Goggles 3 (e3t_zv902), SIN usar ADB mientras el analogico corre.

.DESCRIPTION
  Con el analogico activo las gafas no contestan a tiempo por ADB, asi que la
  medicion se hace con un registrador que corre DENTRO de las gafas:

    -Phase start   (en la vista normal, ANTES de entrar al analogico)
                   lanza en segundo plano un registrador que cada -Step s anota,
                   durante -Duration s: CPU por proceso e hilo del analogico
                   (/proc/<pid>[/task/<tid>]/stat), /proc/<pid>/io y las
                   interrupciones USB (/proc/interrupts). Cada lectura lleva
                   timeout de 2 s; los huecos de tiempo tambien son un dato.
    -Phase collect (tras SALIR del analogico) copia el registro, calcula las
                   tasas entre muestras y guarda el resumen. Anade el final de
                   analog-session.log del framework.
    -Phase status  dice si el registrador sigue vivo.

  No abre FIFOs ni sockets, no lee cmdline (puede bloquear) y no lanza `ps`.
  En el dispositivo solo crea y borra sus propios temporales en /data/local/tmp
  (.mrate-logger.sh, .mrate-log.txt). Salida en el PC:
  framework\sdr\build\logs\mrate-<Label>-<ts>.log (ignorada).

  Uso:
    $mr = '<REPO_ROOT>\framework\sdr\Measure-ThirdPartyAnalogRate.ps1'
    & $mr -Phase start -Duration 120
    (entrar al analogico, esperar imagen fluida, salir)
    & $mr -Phase collect -Label r7
#>
[CmdletBinding()]
param(
  [ValidateSet('start', 'collect', 'status')][string]$Phase = 'start',
  [string]$Label     = 'analog',
  [ValidateRange(20, 900)][int]$Duration = 120,
  [ValidateRange(1, 10)][int]$Step = 2,
  [switch]$Rt,
  [string]$Adb       = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}
if ($Label -notmatch '^[A-Za-z0-9._-]{1,40}$') { throw 'Label: solo letras, numeros, punto, guion y guion bajo (max 40).' }

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\sdr\build\logs'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
$Remote = '/data/local/tmp/.mrate-logger.sh'
$DevLog = '/data/local/tmp/.mrate-log.txt'
function Say($m)  { Write-Host "[mrate] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[mrate] $m" -ForegroundColor Yellow }

$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') { Warn 'adb no ve las gafas como "device".'; throw 'sin dispositivo adb' }

if ($Phase -eq 'status') {
  $o = & $Adb shell "pgrep -f 'mrate-logge[r]' >/dev/null && echo vivo || echo terminado; tail -1 $DevLog 2>/dev/null" 2>&1
  $o | ForEach-Object { Say "$_" }
  return
}

if ($Phase -eq 'start') {
  # Registrador del dispositivo (mksh). Lineas: S <i> <pid|-> <tid|-> <clave> <valor> [extra]
  $dev = @'
OUT=/data/local/tmp/.mrate-log.txt
DUR=__DUR__; STEP=__STEP__
# Solo lecturas con el `read` interno del shell (sin subprocesos, salvo `sleep`).
read -r up _ < /proc/uptime
echo "H device=$(getprop ro.product.device) build=$(getprop ro.build.version.incremental) clk_tck=100 dur=$DUR step=$STEP" > "$OUT"
end=$(( ${up%.*} + DUR )); i=0
while :; do
  read -r up _ < /proc/uptime; [ ${up%.*} -ge $end ] && break
  {
    echo "S $i - - uptime $up"
    while read -r c u n sy idl iow hi si rest; do
      case "$c" in cpu*) echo "K $i $c $u $n $sy $idl $iow $hi $si";; *) break;; esac
    done < /proc/stat
    for f in /proc/[0-9]*/stat; do
      { read -r l < "$f"; } 2>/dev/null || continue
      pid=${l%% *}; cm=${l#*\(}; cm=${cm%%\)*}; rest=${l##*\) }
      set -- $rest
      t=$(( ${12} + ${13} )); [ $t -gt 0 ] || continue
      echo "P $i $pid - $t ${39} ${38} ${37} $cm"
      case "$cm" in *analog*|*vah*|*thirdparty-a*)
        for g in /proc/$pid/task/[0-9]*/stat; do
          { read -r l < "$g"; } 2>/dev/null || continue
          tid=${l%% *}; tc=${l#*\(}; tc=${tc%%\)*}; rest=${l##*\) }
          set -- $rest
          echo "P $i $pid $tid $(( ${12} + ${13} )) ${39} ${38} ${37} $tc"
        done;;
      esac
    done
    while read -r irq rest; do
      case "$rest" in *xhci*|*dwc*|*usb*|*ehci*)
        sm=0; last=""; for x in $rest; do case "$x" in *[!0-9]*) last="$x";; *) [ -z "$last" ] && sm=$((sm + x));; esac; done
        echo "S $i - - irq_${irq%:} $sm ${rest##* }";;
      esac
    done < /proc/interrupts
    read -r l1 _ < /proc/loadavg; echo "S $i - - load $l1"
  } >> "$OUT" 2>/dev/null
  i=$((i + 1)); sleep $STEP
done
echo "E fin muestras=$i" >> "$OUT"
'@ -replace "`r`n", "`n" -replace '__DUR__', "$Duration" -replace '__STEP__', "$Step"
  $local = Join-Path $env:TEMP ("mrate-logger-{0}.sh" -f $ts)
  [IO.File]::WriteAllText($local, $dev, $u8)
  $ErrorActionPreference = 'Continue'
  & $Adb shell "pkill -f 'mrate-logge[r]' 2>/dev/null; rm -f $DevLog" 2>&1 | Out-Null
  & $Adb push $local $Remote 2>&1 | Out-Null
  if ($Rt) {
    # Prioridad de tiempo real FIFO 1: por encima de los procesos normales pero POR DEBAJO de los
    # hilos del analogico (FIFO 10/49, RR 2). Con FIFO 80 el registrador les quitaba el turno y el
    # video se corto (medido 2026-12-10). Lee ~2 ms cada -Step s; solo lectura.
    $how = (& $Adb shell "if command -v chrt >/dev/null 2>&1; then nohup chrt -f 1 sh $Remote >/dev/null 2>&1 & echo rt; else nohup sh $Remote >/dev/null 2>&1 & echo normal-sin-chrt; fi" 2>&1 | Out-String).Trim()
    Say "modo de prioridad: $how"
  } else {
    & $Adb shell "nohup sh $Remote >/dev/null 2>&1 &" 2>&1 | Out-Null
  }
  Start-Sleep -Seconds 2
  $alive = (& $Adb shell "pgrep -f 'mrate-logge[r]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
  $ErrorActionPreference = 'Stop'
  Remove-Item $local -ErrorAction SilentlyContinue
  if ($alive -ne 'vivo') { Warn 'el registrador no quedo corriendo.'; throw 'registrador no arranco' }
  Say "registrador corriendo $Duration s (una muestra cada $Step s)."
  Say 'Ahora entra al analogico. Cuando termine el tiempo (o al salir del analogico), ejecuta:'
  Say "  & `$mr -Phase collect -Label $Label"
  return
}

# ---- collect ----
$ErrorActionPreference = 'Continue'
$alive = (& $Adb shell "pgrep -f 'mrate-logge[r]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
if ($alive -eq 'vivo') { Warn 'el registrador sigue corriendo; se recoge lo que hay (puedes repetir collect al final).' }
$raw = @(& $Adb shell "cat $DevLog" 2>&1 | ForEach-Object { "$_" })
$sess = @(& $Adb shell "tail -40 /blackbox/system/thirdparty/var/log/analog-session.log 2>/dev/null" 2>&1 | ForEach-Object { "$_" })
if ($alive -ne 'vivo') { & $Adb shell "rm -f $Remote $DevLog" 2>&1 | Out-Null }
$ErrorActionPreference = 'Stop'

$S = @{}; $names = @{}; $meta = @{}
foreach ($l in $raw) {
  $f = $l -split '\s+'
  if ($f.Count -lt 5) { continue }
  if ($f[0] -eq 'K') {
    $i = [int]$f[1]; if (-not $S.ContainsKey($i)) { $S[$i] = @{} }
    $busy = [double]$f[3] + [double]$f[4] + [double]$f[5] + [double]$f[8] + [double]$f[9]
    $S[$i]["K|$($f[2])|busy"] = $busy; $S[$i]["K|$($f[2])|all"] = $busy + [double]$f[6] + [double]$f[7]
    continue
  }
  if ($f[0] -eq 'P' -and $f.Count -ge 9) {
    $i = [int]$f[1]; if (-not $S.ContainsKey($i)) { $S[$i] = @{} }
    $key = "P|$($f[2])|$($f[3])"; $S[$i][$key] = [double]$f[4]
    $pol = switch ($f[5]) { '1' { 'FIFO' } '2' { 'RR' } default { '' } }
    $meta[$key] = ('{0}{1}' -f ($f[8..($f.Count-1)] -join ' '), $(if ($pol) { "($pol$($f[6]))" } else { '' }))
    continue
  }
  if ($f[0] -ne 'S' -or $f.Count -lt 6) { continue }
  $i = [int]$f[1]; if (-not $S.ContainsKey($i)) { $S[$i] = @{} }
  $key = "$($f[2])|$($f[3])|$($f[4])"
  if ($f[4] -like 'irq_*') { $names[$key] = ($f[6..($f.Count-1)] -join ' ') }
  $S[$i][$key] = [double]$f[5]
}
$idx = @($S.Keys | Sort-Object)
$sum = New-Object System.Collections.Generic.List[string]
$sum.Add("# mrate $Label $ts (solo lectura, registrador en el dispositivo). Muestras: $($idx.Count)")
$sum.Add('# t(s) hueco(s) load1 | CPU total% [por nucleo] | top procesos CPU% (FIFO/RR=tiempo real) | hilos del analogico >=10% | irq USB/s')
for ($n = 1; $n -lt $idx.Count; $n++) {
  $a = $S[$idx[$n-1]]; $b = $S[$idx[$n]]
  $dt = $b['-|-|uptime'] - $a['-|-|uptime']
  if ($dt -le 0) { continue }
  $cores = @(); $tot = ''
  foreach ($k in ($b.Keys | Where-Object { $_ -like 'K|*|busy' } | Sort-Object { $c0 = (($_ -split '\|')[1]) -replace 'cpu', ''; if ($c0) { [int]$c0 } else { -1 } })) {
    $c = ($k -split '\|')[1]; $ka = "K|$c|all"
    if (-not $a.ContainsKey($k)) { continue }
    $den = $b[$ka] - $a[$ka]; if ($den -le 0) { continue }
    $pct = 100 * ($b[$k] - $a[$k]) / $den
    if ($c -eq 'cpu') { $tot = '{0:N0}' -f $pct } else { $cores += ('{0:N0}' -f $pct) }
  }
  $procs = @(); $thr = @(); $irq = @()
  foreach ($k in $b.Keys) {
    if (-not $a.ContainsKey($k)) { continue }
    $d = ($b[$k] - $a[$k]) / $dt
    if ($k -like 'P|*|-') { if ($d -ge 5) { $procs += [pscustomobject]@{ v = $d; s = ('{0}[{1}]={2:N0}' -f $meta[$k], ($k -split '\|')[1], $d) } } }
    elseif ($k -like 'P|*') { if ($d -ge 10) { $thr += ('{0}={1:N0}' -f $meta[$k], $d) } }
    elseif ($k -like '*irq_*' -and $d -ge 1) { $irq += ('{0}={1:N0}' -f $names[$k], $d) }
  }
  $top = ($procs | Sort-Object v -Descending | Select-Object -First 6 | ForEach-Object { $_.s }) -join ' '
  $sum.Add(('{0,7:N1} {1,5:N1} {2,6:N2} | {3}% [{4}] | {5} | {6} | {7}' -f $b['-|-|uptime'], $dt, $b['-|-|load'], $tot, ($cores -join ','), $top, ($thr -join ' '), ($irq -join ' ')))
}
$sum.Add('# hueco >> step: el registrador no pudo correr a tiempo (gafas saturadas). irq USB/s ~ bloques completados por segundo.')
$sum.Add('# referencia: FMS1 a 15,36 MS/s = 32,768 MB/s; con URB de 64 KiB serian ~500 URB/s.')
$sum | ForEach-Object { Write-Host $_ }
$Out = Join-Path $OutDir ("mrate-{0}-{1}.log" -f $Label, $ts)
(($sum -join "`n") + "`n`n# ---- analog-session.log (tail) ----`n" + ($sess -join "`n") + "`n`n# ---- crudo ----`n" + ($raw -join "`n")) | Out-File -FilePath $Out -Encoding utf8
Say "guardado: $Out"
