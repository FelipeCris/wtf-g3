<#
.SYNOPSIS
  Vigia SIN frida de la carpeta de sesion del analogico del framework de terceros
  (/tmp/g3-analog-thirdparty/session). Compara las copias que flashea al modem con el stock.

.DESCRIPTION
  La traza frida 4 (docs/temas/FRIDA_TRACE_ANALOG.md) mostro que el --serve copia
  ap/dsp/l1c/cp.img de /vendor/modem_firmware/sparrow2/za530_pro a la sesion y flashea al modem
  ESAS copias, mas modem-sparrow-cpnvram = session/analog-before.bin (en vez del cp_nvram stock).
  Este vigia responde si las copias son identicas al stock (cmp + sha256) y que es analog-before.bin
  (contra los cp_nvram de /cali y /vendor).

  Corre en el dispositivo a prioridad NORMAL (sin chrt, con sleep), solo lee y deja una copia de los
  archivos pequenos (<64 KiB) de la sesion en /data/local/tmp/.asess/ para bajarlos al PC (carpeta
  ignorada framework\sdr\build\logs\asess-<ts>\). NUNCA escribe al modem ni a /cali ni a /blackbox.

    -Phase start    (ANTES de entrar al analogico) lanza el vigia -Duration s (def 180).
                    -SaveImages: guarda tambien las .img completas de la sesion (~1,7 MB, solo local).
    -Phase collect  (tras salir del analogico) baja informe + archivos pequenos y limpia.
    -Phase status   dice si sigue vivo.
#>
[CmdletBinding()]
param(
  [ValidateSet('start', 'collect', 'status')][string]$Phase = 'start',
  [ValidateRange(30, 600)][int]$Duration = 180,
  [switch]$SaveImages,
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
$Remote = '/data/local/tmp/.asess-watch.sh'
$DevDir = '/data/local/tmp/.asess'
function Say($m)  { Write-Host "[asess] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[asess] $m" -ForegroundColor Yellow }
$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') { Warn 'adb no ve la unidad como "device".'; throw 'sin dispositivo adb' }

if ($Phase -eq 'status') {
  (& $Adb shell "pgrep -f 'asess-watc[h]' >/dev/null && echo vivo || echo terminado; ls -l $DevDir 2>/dev/null" 2>&1) | ForEach-Object { Say "$_" }
  return
}

if ($Phase -eq 'start') {
  $dev = @'
D=/data/local/tmp/.asess; S=/tmp/g3-analog-thirdparty/session; DUR=__DUR__; SAVE=__SAVE__
V=/vendor/modem_firmware/sparrow2; P=$V/za530_pro; N=/cali/sdr/nvram
rm -rf "$D"; mkdir -p "$D/files"; R="$D/report.txt"
read -r up _ < /proc/uptime; end=$(( ${up%.*} + DUR )); last=""; done=0; seenp=""
echo "H session watch $(date '+%Y-%m-%d %H:%M:%S') dur=$DUR" > "$R"
snap() {
  echo "=== snapshot t=$up ($1)" >> "$R"
  ls -ln "$S" >> "$R" 2>&1
  for f in "$S"/*; do
    [ -f "$f" ] || continue
    b=${f##*/}
    echo "-- $b sha256=$(sha256sum "$f" 2>/dev/null | cut -d' ' -f1)" >> "$R"
    for ref in "$P/$b" "$V/$b"; do
      [ -f "$ref" ] && { cmp -s "$f" "$ref" && echo "   IGUAL a $ref" >> "$R" || echo "   DISTINTO de $ref ($(cmp "$f" "$ref" 2>&1 | head -1))" >> "$R"; }
    done
    case "$b" in *.img) echo "   cabecera: $(head -c 64 "$f" | od -A n -t x1 | tr -d '\n' | tr -s ' ')" >> "$R"
      head -c 1024 "$f" > "$D/files/$b.hdr" 2>/dev/null
      [ "$SAVE" = 1 ] && cp "$f" "$D/files/$b" 2>/dev/null;; esac
    sz=$(stat -c %s "$f" 2>/dev/null); [ -n "$sz" ] && [ "$sz" -lt 65536 ] && cp "$f" "$D/files/$b" 2>/dev/null
  done
  if [ -f "$S/analog-before.bin" ]; then
    for ref in "$N/cp_nvram.bin" "$N/cp_nvram_bak.bin" "$N/nvram_za530_pro/cp_nvram.bin" "$P/cp_nvram.bin" "$V/cp_nvram.bin"; do
      [ -f "$ref" ] || continue
      cmp -s "$S/analog-before.bin" "$ref" && echo "   analog-before.bin IGUAL a $ref" >> "$R" || echo "   analog-before.bin DISTINTO de $ref ($(cmp -l "$S/analog-before.bin" "$ref" 2>/dev/null | wc -l) bytes difieren)" >> "$R"
      echo "   ref $ref sha256=$(sha256sum "$ref" | cut -d' ' -f1)" >> "$R"
    done
  fi
}
while :; do
  read -r up _ < /proc/uptime; [ ${up%.*} -ge $end ] && break
  if [ -d "$S" ]; then
    cur=$(ls -l "$S" 2>/dev/null | md5sum | cut -c1-12)
    if [ "$cur" != "$last" ]; then echo "--- t=$up cambio en la sesion: $(ls "$S" | tr '\n' ' ')" >> "$R"; last=$cur; fi
    if [ $done -eq 0 ] && [ -f "$S/analog-before.bin" ] && [ -f "$S/ap.img" ]; then sleep 4; read -r up _ < /proc/uptime; snap "con analog-before.bin"; done=1; fi
  fi
  for q in /proc/[0-9]*/comm; do
    { read -r m < "$q"; } 2>/dev/null || continue
    case "$m" in *thirdparty-analog*) ;; *) continue;; esac
    pp=${q#/proc/}; pp=${pp%/comm}
    case "$seenp" in *"<$pp>"*) continue;; esac
    seenp="$seenp<$pp>"
    echo "--- t=$up pid=$pp :: $(tr '\0' ' ' < /proc/$pp/cmdline 2>/dev/null)" >> "$R"
    ls -l /proc/$pp/fd 2>/dev/null | grep -E '/dev/bus/usb|memfd|session|/tmp/' | sed 's/^.*-> /   fd -> /' | sort -u >> "$R"
  done
  sleep 0.5 2>/dev/null || sleep 1
done
[ $done -eq 0 ] && [ -d "$S" ] && snap "final"
echo "E fin" >> "$R"
'@ -replace "`r`n", "`n" -replace '__DUR__', "$Duration" -replace '__SAVE__', $(if ($SaveImages) { '1' } else { '0' })
  $local = Join-Path $env:TEMP ("asess-watch-{0}.sh" -f $ts)
  [IO.File]::WriteAllText($local, $dev, $u8)
  $ErrorActionPreference = 'Continue'
  & $Adb shell "pkill -f 'asess-watc[h]' 2>/dev/null" 2>&1 | Out-Null
  & $Adb push $local $Remote 2>&1 | Out-Null
  & $Adb shell "nohup sh $Remote >/dev/null 2>&1 &" 2>&1 | Out-Null
  Start-Sleep -Seconds 1
  $alive = (& $Adb shell "pgrep -f 'asess-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
  $ErrorActionPreference = 'Stop'
  Remove-Item $local -ErrorAction SilentlyContinue
  if ($alive -ne 'vivo') { Warn 'el vigia no quedo corriendo.'; throw 'vigia no arranco' }
  Say "vigia corriendo $Duration s. ENTRA al analogico, deja video ~20 s y SAL; luego: -Phase collect"
  return
}

# collect
$ErrorActionPreference = 'Continue'
$alive = (& $Adb shell "pgrep -f 'asess-watc[h]' >/dev/null && echo vivo || echo no" 2>&1 | Out-String).Trim()
if ($alive -eq 'vivo') { Warn 'el vigia sigue corriendo; recojo lo que hay (repite collect al terminar).' }
$Dst = Join-Path $OutDir ("asess-{0}" -f $ts)
New-Item -ItemType Directory -Force -Path $Dst | Out-Null
& $Adb pull "$DevDir/." $Dst 2>&1 | ForEach-Object { Say "$_" }
if ($alive -ne 'vivo') { & $Adb shell "rm -rf $DevDir $Remote" 2>&1 | Out-Null }
$ErrorActionPreference = 'Stop'
$rep = Join-Path $Dst 'report.txt'
if (Test-Path $rep) { Get-Content $rep | ForEach-Object { Write-Host $_ } } else { Warn 'sin report.txt' }
Say "guardado en: $Dst (carpeta ignorada; no subir los .bin: pueden llevar calibracion de la unidad)"
if ($SaveImages) {
  Get-ChildItem (Join-Path $Dst 'files') -Filter '*.img' -ErrorAction SilentlyContinue | ForEach-Object {
    Say ("{0}  {1}  sha256={2}" -f $_.Name, $_.Length, (Get-FileHash -Algorithm SHA256 $_.FullName).Hash.ToLower())
  }
  Say 'imagenes completas: firmware de DJI; uso local, NUNCA al repositorio (git las ignora en build/).'
}
