<#
.SYNOPSIS
  Lectura SOLO-LECTURA de que cambia en unas DJI Goggles 3 (e3t_zv902) cada vez
  que se toca una opcion del menu del framework de terceros (Plugins / Settings /
  Design). No modifica nada del sistema.

.DESCRIPTION
  Cada ejecucion es una "foto". La primera fija la referencia; cada foto
  siguiente lista los archivos que cambiaron DESDE LA FOTO ANTERIOR en /blackbox,
  /data, /cache y /persist, muestra el contenido de los cambiados que son texto
  pequeno, el final de los logs del framework que se movieron y las propiedades
  persist.* (sin seriales). Asi se ve que escribe cada opcion.

  En el dispositivo solo se crean y se borran archivos propios en
  /data/local/tmp (.obsui-read.sh, .obsui-out.txt) y se deja la marca de tiempo
  /data/local/tmp/.obsui-mark para la siguiente foto (-Reset la borra).
  Nunca se leen ni se copian tokens, claves ni sockets.

  Salida: framework\install\build\logs\observe-ui-<NN>-<Label>-<ts>.log (ignorada).

  Uso (PowerShell):
    $ui = '<REPO_ROOT>\framework\install\Observe-ThirdPartyUi.ps1'
    & $ui -Label base -Reset        # primera foto (referencia)
    & $ui -Label calib-on           # despues de activar una opcion
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$Label,
  [string]$Adb        = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [int]$TimeoutSec    = 180,
  [switch]$Reset
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

if ($Label -notmatch '^[A-Za-z0-9._-]{1,40}$') { throw 'Label: solo letras, numeros, punto, guion y guion bajo (max 40).' }

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\install\build\logs'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ts  = Get-Date -Format 'yyyyMMdd-HHmmss'
$seq = @(Get-ChildItem -Path $OutDir -Filter 'observe-ui-*.log' -ErrorAction SilentlyContinue).Count + 1
$Out = Join-Path $OutDir ("observe-ui-{0:D2}-{1}-{2}.log" -f $seq, $Label, $ts)

function Say($m)  { Write-Host "[observe-ui] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[observe-ui] $m" -ForegroundColor Yellow }

$state = (& $Adb get-state) 2>$null
if ($LASTEXITCODE -ne 0 -or "$state".Trim() -ne 'device') {
  Warn 'adb no ve las gafas como "device". Revisa el cable USB y que ADB este activo.'
  throw 'sin dispositivo adb'
}
if ($Reset) {
  & $Adb shell 'rm -f /data/local/tmp/.obsui-mark' 2>&1 | Out-Null
  Say 'referencia borrada: esta foto sera la nueva referencia.'
}

# -------- Script del dispositivo: SOLO lecturas (salvo sus propios temporales) --------
# Single-quoted here-string: PowerShell NO interpola; los $ son de sh (mksh).
$dev = @'
OUT=/data/local/tmp/.obsui-out.txt
MARK=/data/local/tmp/.obsui-mark
NEW=/data/local/tmp/.obsui-mark.new
exec > "$OUT" 2>&1
if command -v timeout >/dev/null 2>&1; then T="timeout 25"; else T=""; fi
V=/blackbox/system/thirdparty
SECRET='\.(token|key|pem|crt|der|p12|sock)$|secret|cred|bulk|cookie|session|passw|/run/'
NOISE='/data/local/tmp/\.obsui|/data/local/tmp/wtfg3/'
sec() { echo; echo "=== $1 === [$(date +%H:%M:%S)]"; }
# La nueva marca se toma ANTES de buscar: lo que cambie durante la busqueda sale en la proxima foto.
touch "$NEW"

sec "cabecera"
echo "device=$(getprop ro.product.device) build=$(getprop ro.build.version.incremental) selinux=$(getenforce 2>/dev/null) id=$(id -u)"
date '+%Y-%m-%d %H:%M:%S'

CHG=/data/local/tmp/.obsui-chg.txt
: > "$CHG"
sec "archivos cambiados desde la foto anterior"
if [ -f "$MARK" ]; then
  echo "referencia: $(stat -c '%y' "$MARK" 2>/dev/null)"
  for d in $V /data /cache /persist /blackbox; do
    [ -d "$d" ] || continue
    $T find "$d" -xdev -type f -newer "$MARK" ! -newer "$NEW" 2>/dev/null
  done | grep -vE "$NOISE" | sort -u > "$CHG"
  n=$(wc -l < "$CHG"); echo "total=$n (se listan hasta 400)"
  head -400 "$CHG" | while IFS= read -r f; do
    stat -c '%y %8s %n' "$f" 2>/dev/null
  done
else
  echo "(primera foto: no hay referencia todavia; la proxima listara los cambios)"
fi

sec "contenido de los cambiados (texto < 4 KiB, sin logs ni secretos)"
head -400 "$CHG" | grep -vE "$SECRET" | grep -vE '\.log(\.[0-9]+)?$|/blackbox/(dji_)?log|tombstone|\.trace$' | while IFS= read -r f; do
  sz=$(wc -c < "$f" 2>/dev/null); [ -n "$sz" ] || continue
  [ "$sz" -lt 4096 ] || { echo "--- $f ($sz B, grande: solo md5) $(md5sum "$f" 2>/dev/null | cut -d' ' -f1)"; continue; }
  if grep -Iq . "$f" 2>/dev/null; then echo "--- $f ($sz B) ---"; cat "$f"; echo
  else echo "--- $f ($sz B, binario) hex:"; od -An -tx1 -v "$f" 2>/dev/null | head -16; fi
done

sec "logs del framework de terceros que se movieron (tail -60)"
for f in $V/var/log/*.log; do
  [ -f "$f" ] || continue
  if [ ! -f "$MARK" ] || [ "$f" -nt "$MARK" ]; then echo "--- $f ---"; tail -60 "$f" 2>/dev/null; fi
done

sec "arbol de estado y configuracion del framework (var/state, etc) con md5"
$T find $V/var/state $V/etc $V/var/config $V/var/settings -type f 2>/dev/null | grep -vE "$SECRET" | sort | while IFS= read -r f; do
  echo "$(md5sum "$f" 2>/dev/null | cut -d' ' -f1) $(stat -c '%y %6s' "$f" 2>/dev/null) $f"
done

sec "propiedades persist (sin seriales ni ids)"
getprop 2>/dev/null | grep -E '^\[(persist\.|dji\.|thirdparty)' | grep -viE 'serial|\.sn\]|_sn\]|mac|imei|uuid|token|key|account|user|bt\.addr|wifi'

mv -f "$NEW" "$MARK"
rm -f "$CHG"
sec "fin observe-ui"
'@ -replace "`r`n", "`n"

$remote = '/data/local/tmp/.obsui-read.sh'
$devOut = '/data/local/tmp/.obsui-out.txt'
$local  = Join-Path $env:TEMP ("obsui-read-{0}.sh" -f $ts)
[IO.File]::WriteAllText($local, $dev, $u8)

$ErrorActionPreference = 'Continue'
& $Adb shell "rm -f $devOut" 2>&1 | Out-Null
& $Adb push $local $remote 2>&1 | Out-Null
Say "foto '$Label' (read-only, tope ${TimeoutSec}s) -> $Out"
$proc = Start-Process -FilePath $Adb -ArgumentList @('shell', "sh $remote") -NoNewWindow -PassThru
if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
  Warn "no termino en $TimeoutSec s; se guarda lo parcial."
  try { $proc.Kill() } catch {}
}
$result = & $Adb shell "cat $devOut" 2>&1 | ForEach-Object { "$_" }
& $Adb shell "rm -f $remote $devOut /data/local/tmp/.obsui-chg.txt" 2>&1 | Out-Null
$ErrorActionPreference = 'Stop'
Remove-Item $local -ErrorAction SilentlyContinue

$header = "# observe-ui $Label $ts (read-only; Observe-ThirdPartyUi.ps1). No modifica las gafas.`n"
$header + ($result -join "`n") | Out-File -FilePath $Out -Encoding utf8
$n = ($result | Select-String -Pattern '^total=' | Select-Object -First 1)
if ($n) { Say ("cambios: " + ($n.ToString().Trim())) }
Say "guardado: $Out"
