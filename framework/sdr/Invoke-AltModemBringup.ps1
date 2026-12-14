<#
.SYNOPSIS
  Bringup del modem Sparrow2 de la G3 (fw 01.00.1600 / build 38460) con las 4 imagenes
  ALTERNATIVAS (dsp/l1c/cp/ap, build DJI 2024-12-11), replicando el flujo del framework de
  terceros SIN nuestro hook del M7. Todo carga SOLO en RAM del modem (volatil; se restaura
  reiniciando). Incluye volcado de firmware DESCIFRADO desde RAM (fase dump-plain) para diff.

.DESCRIPTION
  Procedimiento, RE y riesgos: docs/temas/ALT_MODEM_BRINGUP.md.
  NADA se ejecuta aqui contra las gafas salvo que Felipe lo lance. Fases:

    preflight  : SOLO LECTURA. device/build/uid/selinux, perfil za530_pro, sha256 de las 4
                 imagenes locales vs SHA256SUMS, herramientas y firmware stock presentes.
    run        : VOLATIL (-Yes). Empuja las 4 imagenes a /data/local/tmp/altimg y hace
                 setprop dji.sdrs_agent_service 0 -> brload bootarea -> 12x /system/bin/fastboot
                 (dsp/l1c/cp/ap alternativas). No arranca el controller.
    read       : SOLO LECTURA sobre el modem. Lee iface 7 / EP 0x88 -Seconds s con el --reader
                 del binario de terceros ya presente, a prioridad NORMAL, y mide bytes/s por
                 /proc/<pid>/io. Vuelca a build/logs (ignorado).
    controller : reconstruido (ver doc (b)). Imprime el argv del tercero; con -RunController -Yes
                 intenta --controller-upload (requiere su blob; best-effort).
    dump-plain : VOLATIL (-Yes). Vuelca el firmware DESCIFRADO desde RAM via consola LK
                 (sparrow2_lk_dump.py) con el parche no-chain 'mb 0x6110bcc9 0x57'. -ImgSet
                 stock|alt elige que se escenifica. Salida en captures/ (ignorado). Diff despues.
                 -DumpLk: vuelca tambien el codigo LK (lk_bllk@0x61100000) para RE de la auth.
                 -VerifyBypass 'mb <addr> <val>' [...]: parche(s) extra que neutralizan el
                 'failed to auth the image' de la LK para que las imagenes alt verifiquen y la LK
                 las copie al destino (ver docs/temas/LK_VERIFY_BYPASS.md).
    restore    : VOLATIL (-Yes). setprop 0 + pulso gpio0 + setprop 1; espera 2ca3:1020.
    status     : SOLO LECTURA.
    cleanup    : borra SOLO nuestros temporales en /data/local/tmp.

  La vuelta a stock garantizada es APAGAR Y ENCENDER las gafas (todo el modem es RAM).
  NUNCA OTP ni reflash persistente. No se escribe en /cali ni /blackbox.

.EXAMPLE
  $alt = '<REPO_ROOT>\framework\sdr\Invoke-AltModemBringup.ps1'
  & $alt -Phase preflight
  & $alt -Phase run -Yes
  & $alt -Phase read -Seconds 6
  & $alt -Phase dump-plain -ImgSet alt -Yes
  & $alt -Phase dump-plain -ImgSet stock -Yes
  & $alt -Phase restore -Yes
#>
[CmdletBinding()]
param(
  [ValidateSet('preflight','run','read','controller','dump-plain','recon','exec','restore','status','cleanup')]
  [string]$Phase = 'preflight',
  # Carpeta LOCAL (ignorada) con dsp.img l1c.img cp.img ap.img + SHA256SUMS.
  [string]$ImgDir = '<REPO_ROOT>\captures\thirdparty-modem-imgs-20241211',
  # dump-plain: que firmware se escenifica antes del volcado.
  [ValidateSet('stock','alt')][string]$ImgSet = 'alt',
  [ValidateRange(1,30)][int]$Seconds = 4,
  [int]$Freq = 5880,
  [int]$Scale = 36,
  # run/restore: pulsar gpio0 (reset del modem). En run por defecto off (el tercero no lo mostro);
  # en restore siempre se pulsa.
  [switch]$Gpio0Reset,
  # controller: ejecutar realmente --controller-upload (best-effort; requiere el blob del tercero).
  [switch]$RunController,
  # dump-plain: volcar tambien el CODIGO LK descifrado (lk_bllk@0x61100000, lk_blfa@0x00057000) para
  # RE de la rutina de auth (deriva el 'mb' de bypass). Usar con -ImgSet stock (verifica OK = LK estable).
  [switch]$DumpLk,
  # dump-plain: comandos de consola LK extra (--pre-cmd) ANTES de escenificar imagenes. Aqui va el
  # 'mb <addr> <val>' del bypass de auth una vez derivado del LK (ver docs/temas/LK_VERIFY_BYPASS.md).
  [string[]]$VerifyBypass = @(),
  # dump-plain -ImgSet alt: tamano de la region del dsp a volcar (= chunk BLLK del dsp.img, +margen).
  # El tercero (2024-12-11, +122 KB) usa 0x5a000; el stock 2024-12-11 (OTA 1300) usa 0x3c000. Ajustar
  # al build staged para no leer de mas (cuelga) ni de menos (trunca).
  [string]$DspRegion = '0x5a000',
  # exec: imagen dsp FORJADA a ejecutar (se escenifica como modem-sparrow-dsp en lugar del dsp stock;
  # el resto del stack va stock). Debe pasar el bypass #2 de auth (no firmada por DJI). Ver
  # docs/temas/DSP_FIRMWARE_FORGE.md. Carpeta ignorada.
  [string]$DspImg = '<REPO_ROOT>\captures\scratch\mintest\dsp_exec_test.img',
  # exec: comandos 'mb' del bypass #2 de auth de la LK (SIN el no-chain, para que encadene al AP).
  # Derivados en docs/temas/LK_VERIFY_BYPASS.md (RSA-3072 + checksum -> exito).
  [string[]]$ExecBypass = @('mb 0x6110b1b9 0xe7', 'mb 0x6110b200 0x04', 'mb 0x6110b201 0xe0'),
  # exec: stack que acompana al dsp. stock = l1c/cp/ap stock (OcuSync digital). alt = las 3 del tercero
  # (firmware ANALOGICO, +122 KB), necesario para demodular un VTX FM (p.ej. R7) y tener IQ en iface7.
  [ValidateSet('stock','alt')][string]$Stack = 'stock',
  # exec -Stack alt: usar el dsp alt GENUINO del tercero (linea base, sin forjar) en vez de -DspImg.
  [switch]$GenuineAlt,
  # recon: barrido de reconocimiento de memoria (framework/sdr/dsp_re/recon_map.py) tras el MISMO
  # staging que dump-plain, para localizar el codigo descifrado del DSP (direccion desconocida) por
  # diff temporal (estable=codigo) y diff de estado (stock vs alt). coarse = stride 1 MiB (rapido,
  # mapea bloques); fine = stride 64 KiB (localiza regiones del tamano del DSP ~245 KiB).
  [ValidateSet('coarse','fine')][string]$ReconMode = 'coarse',
  [ValidateRange(1,5)][int]$ReconRepeat = 2,
  [int]$ReconGap = 45,
  # recon: leer cada rango de forma CONTIGUA (dump_region por bloque) y parar en el primer hueco.
  # OBLIGATORIO en la practica: leer una direccion no mapeada cuelga la sesion LK (ver DSP_ISA_RE).
  [switch]$ReconContiguous,
  # recon: rangos 'start:end:stride' a barrer (sobreescribe los de -ReconMode). Empezar SIEMPRE en una
  # direccion mapeada conocida (p.ej. 0x73000000) porque el barrido para en el primer hueco.
  [string[]]$ReconRanges = @(),
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Python = 'python',
  [switch]$Yes
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

$SdrDir   = $PSScriptRoot
$BuildDir = Join-Path $SdrDir 'build'
$LogDir   = Join-Path $BuildDir 'logs'
$DevDir   = '/data/local/tmp/altimg'
$DevSh    = '/data/local/tmp/alt_modem_bringup.sh'
$LocalSh  = Join-Path $SdrDir 'alt_modem_bringup.sh'
$ExpectDevice = 'e3t_zv902'
$ExpectBuild  = '38460'
$AltImgs  = @('dsp.img','l1c.img','cp.img','ap.img')

$env:Path = (Split-Path $Adb) + ';' + $env:Path

function Say($m)  { Write-Host "[alt] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[alt] $m" -ForegroundColor Yellow }
function Stop-Here($m) { Write-Host "[alt] PARADA: $m" -ForegroundColor Red; exit 1 }

function Invoke-Native($exe, [string[]]$argv) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try { $out = & $exe @argv 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
  return $out
}
function AdbSh([string]$cmd) { return ((Invoke-Native $Adb @('shell', $cmd)) -join "`n").Trim() }
function New-Log([string]$tag) {
  New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
  return Join-Path $LogDir ("{0}-{1}.log" -f $tag, (Get-Date -Format 'yyyyMMdd-HHmmss'))
}

function Assert-Target {
  $dev = AdbSh 'getprop ro.product.device'
  $inc = AdbSh 'getprop ro.build.version.incremental'
  $enf = AdbSh 'getenforce 2>/dev/null'
  $id  = AdbSh 'id'
  Say "device=$dev build=$inc selinux=$enf"
  Say "id: $id"
  if ($dev -ne $ExpectDevice) { Stop-Here "ro.product.device='$dev' (se esperaba $ExpectDevice)." }
  if ($inc -ne $ExpectBuild)  { Stop-Here "build '$inc' (solo $ExpectBuild / fw 01.00.1600)." }
  if ($id -notmatch 'uid=0')  { Stop-Here 'adb shell no es root (Test-LoaderOnHardware.ps1 -Phase enable-adb).' }
  return $enf
}
function Assert-Permissive {
  $enf = Assert-Target
  if ($enf -ne 'Permissive') { Stop-Here "SELinux='$enf'. Corre Test-LoaderOnHardware.ps1 -Phase permissive (se pierde al reiniciar)." }
}
function Assert-Za530 {
  $t = AdbSh 'cat /cali/sdr/nvram/pigeon_current_type 2>/dev/null'
  Say "pigeon_current_type=$t"
  if ($t -ne 'za530_pro') { Stop-Here "pigeon_current_type='$t' (se espera za530_pro; empareja la O4 Pro antes)." }
}

# Comprueba sha256 de las 4 imagenes locales contra SHA256SUMS.
function Assert-LocalImages {
  if (-not (Test-Path $ImgDir)) { Stop-Here "no existe ImgDir '$ImgDir'." }
  $sumFile = Join-Path $ImgDir 'SHA256SUMS'
  if (-not (Test-Path $sumFile)) { Stop-Here "falta $sumFile." }
  $want = @{}
  foreach ($l in Get-Content $sumFile) {
    if ($l -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') { $want[$matches[2].Trim()] = $matches[1].ToLower() }
  }
  foreach ($f in $AltImgs) {
    $p = Join-Path $ImgDir $f
    if (-not (Test-Path $p)) { Stop-Here "falta la imagen local $p." }
    if (-not $want.ContainsKey($f)) { Stop-Here "$f no esta en SHA256SUMS." }
    $got = (Get-FileHash -Algorithm SHA256 $p).Hash.ToLower()
    if ($got -ne $want[$f]) { Stop-Here "sha256 de $f no coincide con SHA256SUMS ($got)." }
    Say "  ok  $f ($((Get-Item $p).Length) B) sha256=$($got.Substring(0,16))"
  }
}

# Empuja las 4 imagenes al dispositivo y reverifica sha256 en gafas.
function Push-AltImages {
  Assert-LocalImages
  AdbSh "mkdir -p $DevDir" | Out-Null
  foreach ($f in $AltImgs) {
    $p = Join-Path $ImgDir $f
    Invoke-Native $Adb @('push', $p, "$DevDir/$f") | Out-Null
    $want = (Get-FileHash -Algorithm SHA256 $p).Hash.ToLower()
    $got  = (AdbSh "sha256sum $DevDir/$f").Split(' ')[0]
    if ($got -ne $want) { Stop-Here "sha256 de $f en las gafas no coincide ($got)." }
    Say "  $DevDir/$f OK"
  }
}

# Sube el script de dispositivo (LF) y lo ejecuta con sh, pasando las variables de entorno.
function Invoke-DevSh([string]$sub, [hashtable]$envv) {
  if (-not (Test-Path $LocalSh)) { Stop-Here "falta $LocalSh." }
  $tmp = Join-Path $env:TEMP 'alt_modem_bringup.sh'
  [IO.File]::WriteAllText($tmp, ((Get-Content -Raw $LocalSh) -replace "`r`n", "`n"), $u8)
  Invoke-Native $Adb @('push', $tmp, $DevSh) | Out-Null
  Remove-Item $tmp -ErrorAction SilentlyContinue
  $pre = ''
  if ($envv) { foreach ($k in $envv.Keys) { $pre += "$k=$($envv[$k]) " } }
  $out = Invoke-Native $Adb @('shell', "${pre}sh $DevSh $sub")
  $out | ForEach-Object { Write-Host "   $_" }
  return $out
}

function Phase-Preflight {
  Assert-Target | Out-Null
  Assert-Za530
  Say 'sha256 de las 4 imagenes alternativas locales vs SHA256SUMS:'
  Assert-LocalImages
  Say 'preflight en el dispositivo (solo lectura):'
  Invoke-DevSh 'preflight' @{ IMGDIR = $DevDir } | Out-Null
  Say 'preflight terminado.'
}

function Phase-Run {
  if (-not $Yes) { Stop-Here 'run carga firmware en RAM del modem (volatil). Repite con -Yes.' }
  Assert-Permissive | Out-Null
  Assert-Za530
  Say 'empujando las 4 imagenes alternativas al dispositivo...'
  Push-AltImages
  $log = New-Log 'altrun'
  $g = if ($Gpio0Reset) { '1' } else { '0' }
  Say "load (VOLATIL)  gpio0=$g  log=$log"
  $out = Invoke-DevSh 'load' @{ IMGDIR = $DevDir; GPIO0 = $g }
  [IO.File]::WriteAllLines($log, [string[]]@($out), $u8)
  if ($out -match 'ERR ') { Stop-Here "la carga fallo -> APAGA Y ENCIENDE las gafas. Log: $log" }
  if (-not ($out -match 'ALT-LOAD OK')) { Stop-Here "la carga no reporto ALT-LOAD OK. Log: $log" }
  Say 'ALT-LOAD OK. El modem tiene el firmware alternativo en RAM (agente stock detenido).'
  Say 'Para streaming necesitas el handshake del tercero (fase controller) o APAGA Y ENCIENDE para stock.'
}

function Phase-Read {
  Assert-Permissive | Out-Null
  $log = New-Log 'altread'
  Say "read iface7/EP0x88 ${Seconds}s (prioridad normal)"
  $out = Invoke-DevSh 'read' @{ IMGDIR = $DevDir; ADUR = "$Seconds" }
  [IO.File]::WriteAllLines($log, [string[]]@($out), $u8)
  if (-not ($out -match 'ALT-READ DONE')) { Warn "la lectura no termino limpia. Log: $log" }
  Say "read guardado en $log"
}

function Phase-Controller {
  Assert-Permissive | Out-Null
  $ctrl = if ($RunController -and $Yes) { '1' } else { '0' }
  if ($ctrl -eq '1') { Warn 'intento best-effort de --controller-upload (requiere el blob del tercero).' }
  Invoke-DevSh 'controller' @{ IMGDIR = $DevDir; FREQ = "$Freq"; SCALE = "$Scale"; CTRL_RUN = $ctrl } | Out-Null
}

# --------------------------------------------------- dump-plain (firmware descifrado en RAM)
# Nombres de particion die_probe (fbflash) de s2_ap_bringup.py / sparrow2_lk_dump.py.
# dsp/l1c/cp/ap se escenifican desde $DevDir si -ImgSet alt, o desde za530_pro si stock.
function Phase-DumpPlain {
  if (-not $Yes) { Stop-Here 'dump-plain escenifica firmware en RAM del modem (volatil). Repite con -Yes.' }
  Assert-Permissive | Out-Null
  Assert-Za530
  $dp = Join-Path $BuildDir 'die_probe'
  if (-not (Test-Path $dp)) { Stop-Here "falta $dp (corre Invoke-AnalogRfG3.ps1 -Phase build)." }
  if ((AdbSh "ls /data/local/tmp/die_probe 2>/dev/null") -ne '/data/local/tmp/die_probe') {
    Invoke-Native $Adb @('push', $dp, '/data/local/tmp/die_probe') | Out-Null
    AdbSh 'chmod 755 /data/local/tmp/die_probe' | Out-Null
    Say 'die_probe desplegado.'
  }
  $prof = '/vendor/modem_firmware/sparrow2/za530_pro'
  $nv   = '/cali/sdr/nvram'
  $root = '/vendor/modem_firmware/sparrow2'
  if ($ImgSet -eq 'alt') {
    Push-AltImages
    $dsp = "$DevDir/dsp.img"; $l1c = "$DevDir/l1c.img"; $cp = "$DevDir/cp.img"; $ap = "$DevDir/ap.img"
  } else {
    $dsp = "$prof/dsp.img"; $l1c = "$prof/l1c.img"; $cp = "$prof/cp.img"; $ap = "$prof/ap.img"
  }
  # cpnvram: instantanea read-only de la unidad (sin escribir /cali).
  AdbSh "mkdir -p $DevDir; cp $nv/cp_nvram.bin $DevDir/cpnvram.bin" | Out-Null
  $outRel = "captures/sparrow2-plain-$ImgSet-" + (Get-Date -Format 'yyyyMMdd-HHmmss')
  $outAbs = Join-Path '<REPO_ROOT>' $outRel
  New-Item -ItemType Directory -Force -Path $outAbs | Out-Null
  $stages = @(
    "modem-pub_key:$root/bootarea.img",
    "modem-sparrow-scp:$prof/scp.img",
    "modem-sparrow-info:$nv/share_info.bin",
    "modem-sparrow-amt:$nv/amt.bin",
    "modem-sparrow-pwr:$prof/pwr.bin",
    "modem-sparrow-cpnvram:$DevDir/cpnvram.bin",
    "modem-sparrow-rfnvram:$nv/rf_nvram.bin",
    "modem-sparrow-ipc:$prof/ipc.bin",
    "modem-sparrow-dsp:$dsp",
    "modem-sparrow-l1c:$l1c",
    "modem-sparrow-cp:$cp",
    "modem-sparrow-ap:$ap"
  )
  # Regiones DESCIFRADAS en RAM. Tamanos = longitud REAL del chunk de cada cabecera IM*H
  # (scripts/sparrow2_imh_inspect.py), redondeada a 4 KiB, para NO salirse a memoria no mapeada
  # (leer de mas cuelga el volcado; leer de menos trunca la imagen). El dsp va PRIMERO (es el de
  # interes: +122 KB en alt). Las cabeceras alt y stock (1600) tienen chunks de distinto tamano.
  if ($ImgSet -eq 'alt') {
    $regions = @(
      "dsp:0x73200000:$DspRegion",    # chunk BLLK del dsp (tercero 0x59b60; stock-1300 0x3bc40)
      'l1c:0x71000000:0x4f000',       # chunk 0x4ec44
      'l1c_seg1:0x73018000:0x49000',  # chunk 0x480f8
      'ap:0x00000400:0x50000',        # chunk 0x4f73c
      'cp:0x70000000:0x6a000',        # chunk 0x6967c
      'cp_seg1:0x73078000:0x3000'     # chunk 0x2168
    )
  } else {
    $regions = @(
      'dsp:0x73200000:0x3f000',       # chunk 0x3e440
      'l1c:0x71000000:0x4d000',       # chunk 0x4ca80
      'l1c_seg1:0x73018000:0x51000',  # chunk 0x50978
      'ap:0x00000400:0x4e000',        # chunk 0x4d52c
      'cp:0x70000000:0x6f000',        # chunk 0x6e490
      'cp_seg1:0x733ca000:0xe000'     # chunk 0xde44 (stock cp_seg1 @0x733ca000, no 0x73078000)
    )
  }
  # -DumpLk: anade el CODIGO LK descifrado al volcado (para RE de la rutina de auth que derivara el
  # 'mb' de bypass). Direcciones de sparrow2-architecture.md §3-§4 (lk_bllk@0x61100000). Van PRIMERO
  # (la LK esta recien arriba y estable tras brload). Mejor con -ImgSet stock (verifica OK).
  if ($DumpLk) {
    $regions = @(
      'lk_bllk:0x61100000:0x15430',
      'lk_blfa:0x00057000:0x1000'
    ) + $regions
  }
  $pyArgs = @('sparrow2_lk_dump.py','--outdir',$outAbs,'--pre-cmd','mb 0x6110bcc9 0x57')
  # Bypass de auth de la LK (ver docs/temas/LK_VERIFY_BYPASS.md): sin esto, las imagenes alt fallan
  # 'failed to auth the image' y la LK NO copia al destino (se lee RAM residual). Cada comando va
  # como --pre-cmd extra, DESPUES del no-chain. Vacio por defecto (parche pendiente de derivar del LK).
  foreach ($vb in $VerifyBypass) { $pyArgs += @('--pre-cmd', $vb) }
  foreach ($s in $stages)  { $pyArgs += @('--stage',  $s) }
  foreach ($r in $regions) { $pyArgs += @('--region', $r) }
  if ($VerifyBypass.Count -gt 0) { Warn ("bypass de auth LK activo: " + ($VerifyBypass -join ' ; ')) }
  if ($DumpLk) { Say 'DumpLk: se volcara lk_bllk@0x61100000 y lk_blfa@0x00057000 (codigo LK para RE).' }
  Say "dump-plain ImgSet=$ImgSet -> $outRel (ignorado)"
  Warn 'parche no-chain tbb @0x6110bcc9 (de s2_ap_bringup.py:665, validado en bringup G3 38460);'
  Warn 'NO se dispara el AP boot -> imagenes quedan descifradas y quietas en RAM. dsp 0x73200000 = por verificar.'
  Push-Location $SdrDir
  try {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Python @pyArgs 2>&1 | ForEach-Object { $s2 = "$_"; Write-Host "   $s2"; $s2 }; $rc = $LASTEXITCODE }
    finally { $ErrorActionPreference = $old }
  } finally { Pop-Location }
  if ($rc -ne 0) { Stop-Here "sparrow2_lk_dump.py devolvio $rc. Si el modem quedo raro: APAGA Y ENCIENDE." }
  # Manifiesto pequeno (sha256+size) al repo-ignorado outdir; NO subir los .bin.
  $man = Join-Path $outAbs 'MANIFEST.txt'
  "# sparrow2-plain $ImgSet  $(Get-Date -Format s)" | Set-Content -Path $man -Encoding utf8
  Get-ChildItem $outAbs -Filter *.bin | ForEach-Object {
    $h = (Get-FileHash -Algorithm SHA256 $_.FullName).Hash.ToLower()
    "{0}  {1}  {2} B" -f $h, $_.Name, $_.Length | Add-Content -Path $man -Encoding utf8
  }
  Say "dump-plain OK. .bin y MANIFEST en $outRel (firmware DJI: NO subir al repo)."
  Say 'Diff: compara sparrow2-plain-alt vs sparrow2-plain-stock por region (dsp = candidato FM/CVBS).'
  Say 'El agente stock ya fue restaurado por sparrow2_lk_dump.py (setprop ... 1). Para garantia: APAGA Y ENCIENDE.'
}

function Phase-Restore {
  if (-not $Yes) { Stop-Here 'restore pulsa el reset del modem (volatil). Repite con -Yes, o apaga y enciende.' }
  Assert-Permissive | Out-Null
  $out = Invoke-DevSh 'restore' @{}
  if (-not ($out -match 'RESTORED')) { Stop-Here 'el modem no volvio a 2ca3:1020. APAGA Y ENCIENDE las gafas.' }
  Say 'modem de nuevo en stock (2ca3:1020). Para garantia total: apagar y encender.'
}

function Phase-Status  { Assert-Target | Out-Null; Invoke-DevSh 'status'  @{ IMGDIR = $DevDir } | Out-Null }
function Phase-Cleanup {
  Assert-Target | Out-Null
  Invoke-DevSh 'cleanup' @{ IMGDIR = $DevDir } | Out-Null
  AdbSh "rm -f $DevSh" | Out-Null
  Say 'cleanup OK.'
}

# --------------------------------------------------- recon (barrido de memoria + diff temporal)
# Mismo staging que dump-plain (no-chain + bypass para alt), pero en vez de volcar regiones fijas
# lanza framework/sdr/dsp_re/recon_map.py para BARRER el mapa y localizar el codigo descifrado del
# DSP (direccion desconocida; 0x73200000 es el buffer IQ). --repeat hace t1..tN en la misma sesion LK
# para el diff temporal (estable=codigo, cambia=buffer). Comparar luego con dsp_re/diff_recon.py.
function Phase-Recon {
  if (-not $Yes) { Stop-Here 'recon escenifica firmware en RAM del modem (volatil). Repite con -Yes.' }
  Assert-Permissive | Out-Null
  Assert-Za530
  $dp = Join-Path $BuildDir 'die_probe'
  if (-not (Test-Path $dp)) { Stop-Here "falta $dp (corre Invoke-AnalogRfG3.ps1 -Phase build)." }
  if ((AdbSh "ls /data/local/tmp/die_probe 2>/dev/null") -ne '/data/local/tmp/die_probe') {
    Invoke-Native $Adb @('push', $dp, '/data/local/tmp/die_probe') | Out-Null
    AdbSh 'chmod 755 /data/local/tmp/die_probe' | Out-Null
    Say 'die_probe desplegado.'
  }
  $prof = '/vendor/modem_firmware/sparrow2/za530_pro'
  $nv   = '/cali/sdr/nvram'
  $root = '/vendor/modem_firmware/sparrow2'
  if ($ImgSet -eq 'alt') {
    Push-AltImages
    $dsp = "$DevDir/dsp.img"; $l1c = "$DevDir/l1c.img"; $cp = "$DevDir/cp.img"; $ap = "$DevDir/ap.img"
  } else {
    $dsp = "$prof/dsp.img"; $l1c = "$prof/l1c.img"; $cp = "$prof/cp.img"; $ap = "$prof/ap.img"
  }
  AdbSh "mkdir -p $DevDir; cp $nv/cp_nvram.bin $DevDir/cpnvram.bin" | Out-Null
  $outRel = "captures/recon-$ReconMode-$ImgSet-" + (Get-Date -Format 'yyyyMMdd-HHmmss')
  $outAbs = Join-Path '<REPO_ROOT>' $outRel
  New-Item -ItemType Directory -Force -Path $outAbs | Out-Null
  $stages = @(
    "modem-pub_key:$root/bootarea.img",
    "modem-sparrow-scp:$prof/scp.img",
    "modem-sparrow-info:$nv/share_info.bin",
    "modem-sparrow-amt:$nv/amt.bin",
    "modem-sparrow-pwr:$prof/pwr.bin",
    "modem-sparrow-cpnvram:$DevDir/cpnvram.bin",
    "modem-sparrow-rfnvram:$nv/rf_nvram.bin",
    "modem-sparrow-ipc:$prof/ipc.bin",
    "modem-sparrow-dsp:$dsp",
    "modem-sparrow-l1c:$l1c",
    "modem-sparrow-cp:$cp",
    "modem-sparrow-ap:$ap"
  )
  if ($ReconMode -eq 'fine') {
    $ranges = @(
      '0x00000000:0x02000000:0x10000',
      '0x20000000:0x24000000:0x10000',
      '0x60000000:0x62000000:0x10000',
      '0x70000000:0x7c000000:0x10000'
    )
  } else {
    $ranges = @(
      '0x00000000:0x02000000:0x100000',
      '0x20000000:0x24000000:0x100000',
      '0x50000000:0x54000000:0x100000',
      '0x60000000:0x64000000:0x100000',
      '0x70000000:0x7c000000:0x100000'
    )
  }
  if ($ReconRanges.Count -gt 0) { $ranges = $ReconRanges }
  $recon = Join-Path $SdrDir 'dsp_re\recon_map.py'
  $pyArgs = @($recon, '--outdir', $outAbs, '--label', $ImgSet,
              '--repeat', "$ReconRepeat", '--repeat-gap', "$ReconGap",
              '--pre-cmd', 'mb 0x6110bcc9 0x57')
  if ($ReconContiguous) { $pyArgs += '--contiguous' }
  foreach ($vb in $VerifyBypass) { $pyArgs += @('--pre-cmd', $vb) }
  foreach ($s in $stages)  { $pyArgs += @('--stage',  $s) }
  foreach ($r in $ranges)  { $pyArgs += @('--range',  $r) }
  if ($VerifyBypass.Count -gt 0) { Warn ("bypass de auth LK activo: " + ($VerifyBypass -join ' ; ')) }
  if ($ImgSet -eq 'alt' -and $VerifyBypass.Count -eq 0) {
    Warn 'ImgSet=alt SIN -VerifyBypass: el dsp del tercero fallara la auth y NO se descifra. Pasa el bypass #2.'
  }
  Say "recon ImgSet=$ImgSet mode=$ReconMode repeat=$ReconRepeat -> $outRel (ignorado)"
  Warn 'solo se barren rangos de RAM conocidos; NO periferico a ciegas. Todo volatil (restaura stock).'
  Push-Location $SdrDir
  try {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Python @pyArgs 2>&1 | ForEach-Object { $s2 = "$_"; Write-Host "   $s2"; $s2 }; $rc = $LASTEXITCODE }
    finally { $ErrorActionPreference = $old }
  } finally { Pop-Location }
  if ($rc -ne 0) { Stop-Here "recon_map.py devolvio $rc. Si el modem quedo raro: APAGA Y ENCIENDE." }
  Say "recon OK. .tsv en $outRel. Diff: python -I framework/sdr/dsp_re/diff_recon.py <dir(s) stock+alt>"
}

# --------------------------------------------------- exec (EJECUTA un dsp.img por bypass #2 + chain)
# Prueba de EJECUCION (no de volcado): escenifica el modem con el dsp = -DspImg (forjada) o, con
# -Stack alt -GenuineAlt, el dsp ALT genuino del tercero (linea base). Acompana con stack stock
# (OcuSync digital) o -Stack alt (l1c/cp/ap analogicos del tercero, para demodular un VTX FM como R7).
# Aplica el bypass #2 de auth de la LK (ExecBypass) SIN el parche no-chain y deja que la LK ENCADENE
# al AP. Observable: IQ en iface7/EP0x88 (fase read) -> solo lo expone el firmware ANALOGICO (alt).
# Todo RAM VOLATIL: apagar y encender restaura stock. NO /cali ni /blackbox; NO OTP/reflash.
# Ver docs/temas/DSP_FIRMWARE_FORGE.md.
function Phase-Exec {
  if (-not $Yes) { Stop-Here 'exec ARRANCA una dsp.img forjada en el modem (volatil, pero EJECUTA). Repite con -Yes.' }
  Assert-Permissive | Out-Null
  Assert-Za530
  $dp = Join-Path $BuildDir 'die_probe'
  if (-not (Test-Path $dp)) { Stop-Here "falta $dp (corre Invoke-AnalogRfG3.ps1 -Phase build)." }
  if ((AdbSh "ls /data/local/tmp/die_probe 2>/dev/null") -ne '/data/local/tmp/die_probe') {
    Invoke-Native $Adb @('push', $dp, '/data/local/tmp/die_probe') | Out-Null
    AdbSh 'chmod 755 /data/local/tmp/die_probe' | Out-Null
    Say 'die_probe desplegado.'
  }
  $prof = '/vendor/modem_firmware/sparrow2/za530_pro'
  $nv   = '/cali/sdr/nvram'
  $root = '/vendor/modem_firmware/sparrow2'
  AdbSh "mkdir -p $DevDir" | Out-Null
  # Stack que acompana al dsp: stock (OcuSync digital) o alt (analogico del tercero, para demodular FM).
  # scp/pwr/ipc/nvram/bootarea son comunes (stock) en ambos; solo dsp/l1c/cp/ap cambian.
  if ($Stack -eq 'alt') {
    Push-AltImages
    $l1c = "$DevDir/l1c.img"; $cp = "$DevDir/cp.img"; $ap = "$DevDir/ap.img"
  } else {
    $l1c = "$prof/l1c.img"; $cp = "$prof/cp.img"; $ap = "$prof/ap.img"
  }
  # Fuente del dsp: genuino alt (linea base, sin forjar) o la imagen -DspImg (forjada).
  if ($Stack -eq 'alt' -and $GenuineAlt) {
    $dspPart = "$DevDir/dsp.img"
    Say "dsp = ALT GENUINO del tercero ($dspPart) [linea base, sin forjar]"
  } else {
    if (-not (Test-Path $DspImg)) { Stop-Here "no existe -DspImg '$DspImg'." }
    $want = (Get-FileHash -Algorithm SHA256 $DspImg).Hash.ToLower()
    Invoke-Native $Adb @('push', $DspImg, "$DevDir/dsp_exec.img") | Out-Null
    $got = (AdbSh "sha256sum $DevDir/dsp_exec.img").Split(' ')[0]
    if ($got -ne $want) { Stop-Here "sha256 del dsp en las gafas no coincide ($got)." }
    $dspPart = "$DevDir/dsp_exec.img"
    Say "dsp = $DspImg -> $dspPart OK (sha256=$($want.Substring(0,16)), $((Get-Item $DspImg).Length) B)"
  }
  AdbSh "cp $nv/cp_nvram.bin $DevDir/cpnvram.bin" | Out-Null
  $outRel = "captures/exec-$Stack-" + (Get-Date -Format 'yyyyMMdd-HHmmss')
  $outAbs = Join-Path '<REPO_ROOT>' $outRel
  New-Item -ItemType Directory -Force -Path $outAbs | Out-Null
  # Orden stock (s2_fastboot.json). dsp = $dspPart; l1c/cp/ap segun -Stack.
  $stages = @(
    "modem-pub_key:$root/bootarea.img",
    "modem-sparrow-scp:$prof/scp.img",
    "modem-sparrow-info:$nv/share_info.bin",
    "modem-sparrow-amt:$nv/amt.bin",
    "modem-sparrow-pwr:$prof/pwr.bin",
    "modem-sparrow-cpnvram:$DevDir/cpnvram.bin",
    "modem-sparrow-rfnvram:$nv/rf_nvram.bin",
    "modem-sparrow-ipc:$prof/ipc.bin",
    "modem-sparrow-dsp:$dspPart",
    "modem-sparrow-l1c:$l1c",
    "modem-sparrow-cp:$cp",
    "modem-sparrow-ap:$ap"
  )
  # --boot-after: tras escenificar NO vuelca y NO restaura; sin no-chain -> la LK encadena al AP.
  $pyArgs = @('sparrow2_lk_dump.py', '--outdir', $outAbs, '--boot-after')
  foreach ($vb in $ExecBypass) { $pyArgs += @('--pre-cmd', $vb) }
  foreach ($s in $stages) { $pyArgs += @('--stage', $s) }
  Warn ("bypass #2 de auth LK: " + ($ExecBypass -join ' ; '))
  Warn 'SIN parche no-chain -> la LK encadenara al AP (el modem ARRANCA con este dsp).'
  if ($Stack -eq 'alt') {
    Warn 'Stack ALT (analogico del tercero): enciende el VTX FM en R7 ANTES de leer -> IQ en iface7/EP0x88.'
  } else {
    Warn 'Stack STOCK (OcuSync digital): el IQ de iface7/EP0x88 es el tap del firmware ANALOGICO, no del stock.'
  }
  Say "exec -Stack $Stack -> escenificando y arrancando. Log UART en $outRel (ignorado)."
  Push-Location $SdrDir
  try {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Python @pyArgs 2>&1 | ForEach-Object { $s2 = "$_"; Write-Host "   $s2"; $s2 }; $rc = $LASTEXITCODE }
    finally { $ErrorActionPreference = $old }
  } finally { Pop-Location }
  if ($rc -ne 0) { Stop-Here "sparrow2_lk_dump.py --boot-after devolvio $rc. APAGA Y ENCIENDE las gafas." }
  Say 'staging+chain lanzado. Leyendo iface7/EP0x88 para observar IQ...'
  Phase-Read
  $q = if ($Stack -eq 'alt' -and $GenuineAlt) { 'la dsp ALT genuina' } else { 'este dsp' }
  Say "exec terminado. Si hubo bytes en iface7/EP0x88, $q ejecuto y demodula. APAGA Y ENCIENDE para volver a stock."
}

switch ($Phase) {
  'preflight'  { Phase-Preflight }
  'run'        { Phase-Run }
  'read'       { Phase-Read }
  'controller' { Phase-Controller }
  'dump-plain' { Phase-DumpPlain }
  'recon'      { Phase-Recon }
  'exec'       { Phase-Exec }
  'restore'    { Phase-Restore }
  'status'     { Phase-Status }
  'cleanup'    { Phase-Cleanup }
}
