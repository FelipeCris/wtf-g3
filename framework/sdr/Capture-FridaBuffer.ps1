<#
.SYNOPSIS
  Lanzador del respaldo frida (usb_dump_frida.js): engancha una funcion dada de
  un proceso y vuelca un buffer (puntero+longitud de sus argumentos) a archivos en
  el dispositivo, que luego baja al PC. Via de RESPALDO cuando usbmon no esta en el
  kernel. Solo lectura de memoria: nunca modifica argumentos ni trafico.

.DESCRIPTION
  Generico: la funcion objetivo y que argumento es el puntero/longitud se pasan por
  parametro, no se fija aqui ninguna funcion concreta (eso lo decide el frente del
  objeto sellado). Requiere frida en el PC y frida-server corriendo en las gafas
  (pasa -FridaServer <ruta local> para empujarlo y arrancarlo; o arrancalo tu).

  El script compone un prelude JS con globalThis.USBDUMP_CFG = {config} y lo carga
  junto con usb_dump_frida.js via `frida -U`. Al terminar, con -Pull baja los
  volcados de <OutDir del dispositivo> a framework\sdr\build\usbcap\.

.EXAMPLE
  Set-ExecutionPolicy -Scope Process Bypass -Force
  # Enganchar por simbolo el envio del cargador y volcar arg0=ptr, arg1=len:
  .\Capture-FridaBuffer.ps1 -Process thirdparty-analog-host -Module libanalog_loader.so `
      -Symbol av_protected_upload_v1 -PtrArg 0 -LenArg 1 -Seconds 30
  # Luego bajar los volcados del dispositivo:
  .\Capture-FridaBuffer.ps1 -Pull
#>
[CmdletBinding()]
param(
  [string]$Process,                 # nombre del proceso (p.ej. thirdparty-analog-host)
  [int]$ProcId = 0,                    # o PID directo
  [switch]$Spawn,                   # lanzar el proceso con -f en lugar de adjuntar
  [string]$Module,                  # modulo donde resolver Symbol/Offset
  [string]$Symbol,                  # simbolo exportado (o)
  [string]$Offset,                  # offset hex en el modulo (o)
  [string]$Address,                 # direccion absoluta en runtime
  [int]$PtrArg = 0,                 # indice del argumento puntero (base 0)
  [int]$LenArg = 1,                 # indice del argumento longitud
  [int]$LenConst = 0,               # usar longitud fija en vez de argumento
  [switch]$OnLeave,                 # leer el buffer al retorno en vez de a la entrada
  [int]$MaxDumps = 64,
  [int]$MaxBytes = 4194304,
  [int]$Seconds = 30,
  [string]$DeviceOutDir = '/data/local/tmp/usbdump',
  [string]$FridaServer,             # ruta local a un frida-server aarch64 para empujar
  [switch]$Pull,                    # solo bajar los volcados del dispositivo
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Frida = 'frida'
)

$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
try { [Console]::OutputEncoding = $u8 } catch {}
function Say($m)  { Write-Host "[frida] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[frida] $m" -ForegroundColor Yellow }

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$OutDir   = Join-Path $RepoRoot 'framework\sdr\build\usbcap'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$Script   = Join-Path $PSScriptRoot 'usb_dump_frida.js'
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'

if ($Pull) {
  $dest = Join-Path $OutDir ("frida-dumps-{0}" -f $ts)
  New-Item -ItemType Directory -Force -Path $dest | Out-Null
  Say "bajando $DeviceOutDir -> $dest"
  & $Adb pull $DeviceOutDir $dest 2>&1 | Out-Null
  Get-ChildItem -Recurse $dest -File | ForEach-Object {
    $sha = (Get-FileHash -Algorithm SHA256 $_.FullName).Hash.ToLower()
    Say ("  {0}  {1} B  sha256={2}" -f $_.Name, $_.Length, $sha)
  }
  Warn 'NO subas estos volcados a git (firmware/carga de terceros). Quedan solo en build\usbcap\ (ignorada).'
  return
}

if (-not (Test-Path $Script)) { throw "no encuentro usb_dump_frida.js en $Script" }
if (-not $Process -and $ProcId -le 0) { throw 'indica -Process <nombre> o -Pid <n>' }
if (-not $Symbol -and -not $Offset -and -not $Address) {
  throw 'indica un objetivo: -Symbol, -Offset (con -Module), o -Address'
}

# frida-server opcional en el dispositivo
if ($FridaServer) {
  if (-not (Test-Path $FridaServer)) { throw "no existe FridaServer en $FridaServer" }
  Say 'empujando y arrancando frida-server en el dispositivo (root)'
  & $Adb push $FridaServer /data/local/tmp/frida-server 2>&1 | Out-Null
  & $Adb shell 'chmod 0755 /data/local/tmp/frida-server' 2>&1 | Out-Null
  Start-Process -FilePath $Adb -ArgumentList @('shell', '/data/local/tmp/frida-server &') -NoNewWindow | Out-Null
  Start-Sleep -Seconds 2
}

# Construir la config como JSON y el prelude JS
$cfg = @{
  module   = $Module
  symbol   = $Symbol
  offset   = $Offset
  address  = $Address
  ptrArg   = $PtrArg
  lenArg   = $LenArg
  outDir   = $DeviceOutDir
  maxDumps = $MaxDumps
  maxBytes = $MaxBytes
  onLeave  = [bool]$OnLeave
}
if ($LenConst -gt 0) { $cfg['lenConst'] = $LenConst }
# quitar claves nulas/vacias para no pisar defaults del JS
$clean = @{}
foreach ($k in $cfg.Keys) { if ($null -ne $cfg[$k] -and "$($cfg[$k])" -ne '') { $clean[$k] = $cfg[$k] } }
$json = ($clean | ConvertTo-Json -Compress)

$prelude = "globalThis.USBDUMP_CFG = $json;`n"
$combined = Join-Path $env:TEMP ("usbdump-combined-{0}.js" -f $ts)
[IO.File]::WriteAllText($combined, $prelude + (Get-Content -Raw $Script), $u8)
Say "config: $json"
Say "dispositivo asegura outDir $DeviceOutDir"
& $Adb shell "mkdir -p $DeviceOutDir" 2>&1 | Out-Null

# Armar los argumentos de frida (USB)
$fargs = @('-U')
if ($Spawn -and $Process) { $fargs += @('-f', $Process) }
elseif ($ProcId -gt 0) { $fargs += @('-p', "$ProcId") }
else { $fargs += @('-n', $Process) }
$fargs += @('-l', $combined, '--runtime=qjs')

Say "lanzando frida; la captura corre ~${Seconds}s. Dispara el evento en las gafas ahora."
Say ("frida {0}" -f ($fargs -join ' '))
try {
  $p = Start-Process -FilePath $Frida -ArgumentList $fargs -NoNewWindow -PassThru
  if (-not $p.WaitForExit($Seconds * 1000)) { try { $p.Kill() } catch {} ; Say 'ventana cumplida, frida detenido.' }
} catch {
  Warn "no se pudo lanzar frida ('$Frida'). Instala frida en el PC y frida-server en las gafas (-FridaServer)."
  Warn "detalle: $_"
} finally {
  Remove-Item $combined -ErrorAction SilentlyContinue
}
Say "Para bajar los volcados:  .\Capture-FridaBuffer.ps1 -Pull -DeviceOutDir $DeviceOutDir"
