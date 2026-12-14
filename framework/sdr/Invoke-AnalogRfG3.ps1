<#
.SYNOPSIS
  Receptor analogico propio (framework/sdr) en la G3 fw 01.00.1600 (build 38460), por fases.
  Equivalente para Windows/PowerShell de wtfg3_analog_start.sh, acotado a G3 (no sube mods N3).

.DESCRIPTION
  Procedimiento y puntos de parada: docs/temas/ANALOG_RF_BRINGUP_G3_1600.md.
  Requisitos previos (harness del loader, consola de administrador):
    Test-LoaderOnHardware.ps1 -Phase enable-adb   y   -Phase permissive
  SELinux Permissive es de SESION: revierte en cada reinicio -> repetir tras reiniciar.

  Estado de las gafas por fase:
    build      : solo PC (compila en framework/sdr/build, ignorada por git).
    preflight  : solo lectura en las gafas.
    deploy     : escribe binarios inertes en /data/local/tmp (se quitan con 'cleanup').
    bringup    : VOLATIL. Resetea el chip de radio, carga el hook en su RAM y amplia la banda.
                 Se pierde el enlace digital hasta 'restore' o apagar/encender. Exige -Yes.
    ping/status: solo lectura (ping habla con el hook).
    start/scan/tune/digital/show/hide/stop : estado del daemon y archivos IPC en /data/local/tmp/wtfg3.
    restore    : VOLATIL. Pulso gpio0 + arranque del servicio stock. Exige -Yes.
    cleanup    : borra lo que puso 'deploy' y los archivos IPC del daemon.
  La vuelta a stock garantizada es APAGAR Y ENCENDER las gafas (todo lo del chip de radio es RAM).

.EXAMPLE
  $rf = '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1'
  & $rf -Phase build
  & $rf -Phase preflight
  & $rf -Phase deploy
  & $rf -Phase bringup -Yes
  & $rf -Phase start
  & $rf -Phase tune -Freq 5806 -Band R -Ch 5 -Antenna 1
  & $rf -Phase show
  & $rf -Phase stop

  Fase 2 (FM-S8 continuo, solo G3; ver docs/temas/ANALOG_FASE2_FM_STREAMING.md):
  & $rf -Phase fmcaps                       # solo lectura, daemon parado
  & $rf -Phase start -Transport fm          # o -Transport fm -FmThread -FmCpu 2
  & $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1
  & $rf -Phase fmstatus -Samples 10
  & $rf -Phase transport -Transport legacy  # volver a rafagas sin reiniciar

  FM-S8 v2 (diagnostico del M7; ver docs/temas/FM_S8_M7_RATE.md):
  & $rf -Phase fmdiag -Antenna 1            # daemon parado: reloj del M7, tasa DMA y bancos
  & $rf -Phase fmdiag -Antenna 1 -FmDiagCached   # + lectura cacheada (region MPU temporal)
  & $rf -Phase start -Transport fm -FmKernel lut                # kernel sin division (tabla)
  & $rf -Phase start -Transport fm -FmKernel ref -FmKeepSlow   # A/B con el kernel v1
  & $rf -Phase start -Transport fm -FmRate 7680000              # respaldo 7,68 MS/s (B/N)

  RAW1 (I/Q zero-copy al A53, M7 fuera del camino por muestra; docs/temas/ANALOG_RAW_A53.md):
  & $rf -Phase rawcaps                      # solo lectura, daemon parado
  & $rf -Phase rawbench -Seconds 10 -Antenna 1 -Freq 5880   # caudal sostenido, huecos y drops
  & $rf -Phase start -Transport raw         # lector FIFO 20 en CPU 2, decodificacion FIFO 10 en CPU 3
  & $rf -Phase fmstatus -Samples 10         # raw_*, dsp_us_per_field, fields_per_s, color_locked
#>
[CmdletBinding()]
param(
  [ValidateSet('build','preflight','deploy','bringup','ping','fmcaps','fmdiag','rawcaps','rawbench','start','scan','tune','transport','fmstatus','show','hide','status','digital','stop','restore','cleanup')]
  [string]$Phase = 'preflight',
  # Fase 2 (solo G3): transporte de video. 'legacy' = capturas I/Q por rafagas (por defecto).
  # 'fm' = streaming continuo FM-S8 (discriminador en el chip de radio, lector USB continuo).
  # Fail-closed: si el hook no ofrece FM-S8 o algo falla, el daemon sigue en legacy.
  # 'raw' = I/Q en crudo del anillo DMA (zero-copy) + FM y CVBS en el A53 (RAW1, solo G3).
  [ValidateSet('legacy','fm','raw')][string]$Transport = 'legacy',
  # Lector USB en hilo dedicado (opcional) y nucleo fijo (-1 = sin fijar).
  [switch]$FmThread,
  [ValidateRange(-1,7)][int]$FmCpu = -1,
  [ValidateRange(0,120)][int]$FmMaxFps = 60,
  # FM-S8 v2 (hook con CAPS version 2): discriminador del M7 ('fast' = LDM + DSP exacto, por
  # defecto; 'lut' = sin division, tabla 64x64, aproximado; 'ref' = el de la primera prueba,
  # para A/B), tasa de salida (7680000 = respaldo
  # B/N, solo si desviacion + offset < 3,84 MHz) y mantener la sesion aunque el M7 no llegue
  # a tiempo real (diagnostico; sin esto el daemon vuelve a legacy con m7-slow).
  [ValidateSet('fast','lut','ref')][string]$FmKernel = 'fast',
  [ValidateSet(15360000,7680000)][int]$FmRate = 15360000,
  [switch]$FmKeepSlow,
  # fmdiag: anade el banco de lectura cacheada (region MPU temporal; solo con D-cache).
  [switch]$FmDiagCached,
  # RAW1: nucleo de la decodificacion (-1 = sin fijar), prioridades SCHED_FIFO del lector y de la
  # decodificacion (0 = sin RT; ambas por debajo de la IRQ xhci FIFO 50 y del hilo FIFO 49 del
  # tercero), bytes de anillo por cabecera, escrituras grandes (experimental) y mantener la
  # sesion aunque no llegue a tiempo real (diagnostico). El lector usa -FmCpu (2 si es -1).
  [ValidateRange(-1,7)][int]$RawCpu = 3,
  [ValidateRange(0,49)][int]$RawRtReader = 20,
  [ValidateRange(0,49)][int]$RawRtDsp = 10,
  [ValidateSet(64,128,192,256,320,384,448,512,576,640)][int]$RawBatchKiB = 256,
  [switch]$RawBigWrite,
  [switch]$RawKeepSlow,
  # rawbench: segundos de medida.
  [ValidateRange(1,120)][int]$Seconds = 10,
  # fmstatus: numero de muestras de analog.status (1 por segundo).
  [ValidateRange(1,120)][int]$Samples = 5,
  [int]$Freq = 0,
  [ValidatePattern('^[A-Za-z]$')][string]$Band = 'R',
  [ValidateRange(1,8)][int]$Ch = 1,
  # -1 = no tocar; 0 = AUTO (en G3 usa la captura de par coherente MRC, sin validar en HW);
  # 1 = ANT2 (mascara 0x04, ruta validada por upstream en G3 1400); 2 = ANT3; 3 = RX0; 4 = RX1.
  [ValidateRange(-1,4)][int]$Antenna = -1,
  # Estandar de video: auto (autodeteccion, por defecto), ntsc o pal. Se envia en -Phase tune.
  # Util cuando la autodeteccion NTSC/PAL oscila por captura parcial (imagen "de otro canal").
  [ValidateSet('auto','ntsc','pal')][string]$Std = 'auto',
  [ValidateSet('gcc','clang')][string]$HookToolchain = 'gcc',
  # RX continuo L1C2 (rx_state==2) en el bringup: elimina la ventana de silencio del
  # escaneo idle O4 (imagen fluida en vez de entrecortada). Fail-closed y no-op en N3.
  # Usar -ContinuousRx:$false para el bringup por duty-cycle (comportamiento previo).
  [bool]$ContinuousRx = $true,
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Python = 'python',
  [string]$Ndk = 'C:\Android\ndk\android-ndk-r25c',
  [string]$WslDistro = 'Ubuntu',
  [switch]$Yes
)
$ErrorActionPreference = 'Stop'
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}

$SdrDir   = $PSScriptRoot
$BuildDir = Join-Path $SdrDir 'build'
$LogDir   = Join-Path $BuildDir 'logs'
$Wtfg3     = '/data/local/tmp/wtfg3'
$Tmp      = '/data/local/tmp'
$HookName = if ($HookToolchain -eq 'gcc') { 's2_ap_hook_g3.bin' } else { 's2_ap_hook_g3_clang.bin' }
$HookBin  = Join-Path $BuildDir $HookName
$Bins     = @('die_probe','s2_usb3_ctl','s2_sdr_daemon')
$ExpectDevice = 'e3t_zv902'
$ExpectBuild  = '38460'

# Los scripts Python llaman a 'adb' por PATH: anteponer el adb del repo (solo este proceso).
$env:Path = (Split-Path $Adb) + ';' + $env:Path

function Say($m)  { Write-Host "[rfg3] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[rfg3] $m" -ForegroundColor Yellow }
function Stop-Here($m) { Write-Host "[rfg3] PARADA: $m" -ForegroundColor Red; exit 1 }

# Nativos con EAP relajado (PS 5.1 convierte el stderr de un .exe en error terminante).
function Invoke-Native($exe, [string[]]$argv) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try { $out = & $exe @argv 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
  return $out
}
# Igual que Invoke-Native pero muestra la salida y se detiene si el exe falla.
function Invoke-Checked([string]$what, $exe, [string[]]$argv) {
  Invoke-Native $exe $argv | ForEach-Object { Write-Host "   $_" }
  if ($LASTEXITCODE -ne 0) { Stop-Here "$what fallo (exit $LASTEXITCODE)." }
}
# Comando corto en las gafas. Sin comillas dobles dentro (PS 5.1 las quita al pasar a adb).
function AdbSh([string]$cmd) { return ((Invoke-Native $Adb @('shell', $cmd)) -join "`n").Trim() }

# Script largo: se escribe con LF, se sube a /data/local/tmp/wtfg3 y se ejecuta con sh.
function Invoke-DevScript([string]$name, [string]$body) {
  $local = Join-Path $env:TEMP ("rfg3-$name.sh")
  [IO.File]::WriteAllText($local, ($body -replace "`r`n", "`n"), $_utf8NoBom)
  $remote = "$Wtfg3/.rfg3-$name.sh"
  AdbSh "mkdir -p $Wtfg3" | Out-Null
  Invoke-Native $Adb @('push', $local, $remote) | Out-Null
  $out = Invoke-Native $Adb @('shell', "sh $remote; rm -f $remote")
  Remove-Item $local -ErrorAction SilentlyContinue
  $out | ForEach-Object { Write-Host "   $_" }
  return $out
}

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
  if ($inc -ne $ExpectBuild)  { Stop-Here "build '$inc' (este procedimiento es solo para $ExpectBuild / fw 01.00.1600)." }
  if ($id -notmatch 'uid=0') { Stop-Here 'adb shell no es root (corre Test-LoaderOnHardware.ps1 -Phase enable-adb).' }
  return $enf
}

function Assert-Permissive {
  $enf = Assert-Target
  if ($enf -ne 'Permissive') { Stop-Here "SELinux='$enf'. Corre Test-LoaderOnHardware.ps1 -Phase permissive (se pierde en cada reinicio)." }
}

function ConvertTo-WslPath([string]$p) {
  $full = (Resolve-Path $p).Path
  $drive = $full.Substring(0,1).ToLower()
  return '/mnt/' + $drive + ($full.Substring(2) -replace '\\','/')
}

# ---------------------------------------------------------------- build (solo PC)
function Phase-Build {
  New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
  $bin = Join-Path $Ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
  $clang = Join-Path $bin 'clang.exe'
  if (-not (Test-Path $clang)) { Stop-Here "no encuentro $clang" }
  $link = @('-static','-Wl,--build-id=none','-Wl,-z,noseparate-code','-Wl,-z,max-page-size=4096')
  $a64  = @('--target=aarch64-linux-gnu','-mcpu=cortex-a53','-Wall','-Wextra','-fno-stack-protector','-fno-builtin','-nostdlib')
  Push-Location $SdrDir
  try {
    Say 'build: s2_usb3_ctl / s2_sdr_daemon / die_probe (NDK clang, aarch64 estatico)'
    Invoke-Checked 's2_usb3_ctl' $clang ($a64 + @('-O2','-nostdinc') + $link + @('-o','build/s2_usb3_ctl','s2_usb3_ctl.c'))
    Invoke-Checked 's2_sdr_daemon' $clang ($a64 + @('-O3','-ffreestanding') + $link + @('-o','build/s2_sdr_daemon','s2_sdr_daemon.c','s2_mrc.c','s2_usb_bulk.c','fm_cvbs_demod.c','s2_usb_stream.c','s2_fm_stream.c','s2_fm_rx.c','s2_raw_stream.c','s2_raw_rx.c'))
    Invoke-Checked 'die_probe' $clang ($a64 + @('-O2','-nostdinc') + $link + @('-o','build/die_probe','die-usb/die_probe.c'))
    if ($HookToolchain -eq 'gcc') {
      Say 'build: hook G3 con arm-none-eabi-gcc (WSL)'
      # Script con LF ejecutado con 'wsl -e' (sin shell intermedio que reinterprete comillas o $).
      $w = ConvertTo-WslPath $SdrDir
      $hookSh = Join-Path $BuildDir 'build-hook-gcc.sh'
      $body = "#!/bin/bash`nset -e`ncd '$w'`n" +
        "command -v arm-none-eabi-gcc >/dev/null || { echo 'FALTA arm-none-eabi-gcc: sudo apt-get install -y gcc-arm-none-eabi binutils-arm-none-eabi'; exit 3; }`n" +
        "arm-none-eabi-gcc --version | head -1`n" +
        "arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -Os -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -DTARGET_G3_1400 -T s2_ap_hook.ld s2_ap_hook.c -o build/s2_ap_hook_g3.elf`n" +
        "arm-none-eabi-objcopy -O binary build/s2_ap_hook_g3.elf build/s2_ap_hook_g3.bin`n"
      [IO.File]::WriteAllText($hookSh, $body, $_utf8NoBom)
      Invoke-Checked 'hook (arm-none-eabi-gcc)' 'wsl.exe' @('-d', $WslDistro, '-e', 'bash', (ConvertTo-WslPath $hookSh))
      $elf = 'build/s2_ap_hook_g3.elf'
    } else {
      Warn 'build: hook G3 con NDK clang + ld.lld (ningun hook de clang ha corrido aun en un chip)'
      $m7 = @('--target=armv7em-none-eabi','-mcpu=cortex-m7','-mthumb','-mfloat-abi=soft','-Os','-ffreestanding','-fno-builtin','-nostdlib','-fuse-ld=lld','-Wall','-Wextra','-DTARGET_G3_1400','-T','s2_ap_hook.ld')
      Invoke-Checked 'hook (clang)' $clang ($m7 + @('s2_ap_hook.c','-o','build/s2_ap_hook_g3_clang.elf'))
      Invoke-Checked 'objcopy' (Join-Path $bin 'llvm-objcopy.exe') @('-O','binary','build/s2_ap_hook_g3_clang.elf','build/s2_ap_hook_g3_clang.bin')
      $elf = 'build/s2_ap_hook_g3_clang.elf'
    }
    # Comprobaciones: entrada del hook en 0x00051000, cero indefinidos, aarch64 sin indefinidos.
    $nm = Join-Path $bin 'llvm-nm.exe'
    $entry = (Invoke-Native $nm @($elf)) | Where-Object { $_ -match ' T wtfg3_omc_hook$' }
    if ("$entry" -notmatch '^00051000 ') { Stop-Here "wtfg3_omc_hook no esta en 0x00051000 ($entry)" }
    foreach ($f in @($elf) + ($Bins | ForEach-Object { "build/$_" })) {
      $u = @(Invoke-Native $nm @('-u', $f) | Where-Object { $_ -match '\S' })
      if ($u.Count -gt 0) { Stop-Here "$f tiene simbolos indefinidos: $($u -join ', ')" }
    }
  } finally { Pop-Location }
  foreach ($f in ($Bins + @($HookName))) {
    $p = Join-Path $BuildDir $f
    $h = (Get-FileHash -Algorithm SHA256 $p).Hash.ToLower().Substring(0,16)
    Say ("  {0,-26} {1,8} B  sha256={2}" -f $f, (Get-Item $p).Length, $h)
  }
  Say 'build OK (wtfg3_omc_hook=0x00051000, 0 simbolos indefinidos)'
}

# ---------------------------------------------------------------- preflight (solo lectura)
function Phase-Preflight {
  $null = Assert-Target   # fuera del transcript: si para aqui, no queda transcript abierto
  $log = New-Log 'preflight'
  $verdict = ''
  Start-Transcript -Path $log -Append | Out-Null
  try {
    Say 'radio: servicio stock, perfil, pin de reset, consola y USB interno (solo lectura)'
    Write-Host ('   dji.sdrs_agent_service = ' + (AdbSh 'getprop dji.sdrs_agent_service'))
    Write-Host ('   init.svc.dji_sdrs_agent = ' + (AdbSh 'getprop init.svc.dji_sdrs_agent'))
    Write-Host ('   pigeon_current_type    = ' + (AdbSh 'cat /cali/sdr/nvram/pigeon_current_type 2>&1'))
    Write-Host ('   /dev/.pigeon_bringup_done: ' + (AdbSh 'ls /dev/.pigeon_bringup_done 2>&1'))
    Write-Host ('   gpio0: ' + (AdbSh 'ls -l /sys/class/gpio/gpio0/value 2>&1; cat /sys/class/gpio/gpio0/direction /sys/class/gpio/gpio0/value 2>&1'))
    Write-Host ('   ttyS1: ' + (AdbSh 'ls -lZ /dev/ttyS1 2>&1'))
    Write-Host '   USB del chip de radio (esperado 2ca3:1020 a 5000M):'
    (AdbSh 'for d in /sys/bus/usb/devices/*; do [ -f $d/idVendor ] || continue; v=$(cat $d/idVendor); p=$(cat $d/idProduct); case $v:$p in 2ca3:*|18d1:d00d) echo $(basename $d) $v:$p speed=$(cat $d/speed)M;; esac; done') -split "`n" |
      ForEach-Object { Write-Host "     $_" }
    Write-Host ('   procesos: ' + (AdbSh 'ps -A 2>/dev/null | grep -E dji_sdrs_agent\|s2_sdr_daemon | grep -v grep'))
    Say 'python s2_profile_preflight.py --check (solo lectura)'
    Push-Location $SdrDir
    try {
      Invoke-Native $Python @('s2_profile_preflight.py','--check','--adb','adb') | ForEach-Object { Write-Host "   $_" }
      $pf = $LASTEXITCODE
      Say 'python s2_ap_bringup.py --preflight-only --profile auto (solo lectura)'
      Invoke-Native $Python @('s2_ap_bringup.py','--preflight-only','--profile','auto') | ForEach-Object { Write-Host "   $_" }
      $bp = $LASTEXITCODE
    } finally { Pop-Location }
    if ($pf -ne 0) { Warn 'ready_for_takeover=False: revisa los WARN de arriba antes de seguir.' }
    if ($bp -ne 0) { $verdict = 's2_ap_bringup --preflight-only devolvio error ([ERR]).' }
  } finally { Stop-Transcript | Out-Null }
  if ($verdict) { Stop-Here "$verdict Log: $log" }
  Say "preflight terminado. Log: $log"
}

# ---------------------------------------------------------------- deploy (archivos inertes)
function Phase-Deploy {
  Assert-Permissive
  AdbSh "mkdir -p $Wtfg3" | Out-Null
  foreach ($f in $Bins) {
    $p = Join-Path $BuildDir $f
    if (-not (Test-Path $p)) { Stop-Here "falta $p (corre -Phase build)" }
    Invoke-Native $Adb @('push', $p, "$Tmp/$f") | ForEach-Object { Write-Host "   $_" }
    AdbSh "chmod 755 $Tmp/$f" | Out-Null
    $want = (Get-FileHash -Algorithm SHA256 $p).Hash.ToLower()
    $got  = (AdbSh "sha256sum $Tmp/$f").Split(' ')[0]
    if ($got -ne $want) { Stop-Here "sha256 de $f en las gafas no coincide ($got)" }
    Say "  $Tmp/$f OK (sha256 $($want.Substring(0,16)))"
  }
  Say 'deploy OK (el hook lo sube bringup; s2_usb3_ctl se vuelve a subir alli)'
}

# ---------------------------------------------------------------- bringup (VOLATIL)
function Phase-Bringup {
  if (-not $Yes) { Stop-Here 'bringup resetea el chip de radio (volatil). Repite con -Yes.' }
  Assert-Permissive
  if (-not (Test-Path $HookBin)) { Stop-Here "falta $HookBin (corre -Phase build)" }
  if ((AdbSh "ls $Tmp/die_probe 2>/dev/null") -ne "$Tmp/die_probe") { Stop-Here 'die_probe no esta en las gafas (corre -Phase deploy).' }
  $log = New-Log 'bringup'
  Say ("bringup: hook=$HookName  continuous-rx=" + ($(if ($ContinuousRx) { 'on' } else { 'off' })) + "  log=$log")
  $env:PYTHONUNBUFFERED = '1'
  $pyArgs = @('s2_ap_bringup.py','--profile','auto','--hook-bin',$HookBin,'--usb3-ctl',(Join-Path $BuildDir 's2_usb3_ctl'))
  if (-not $ContinuousRx) { $pyArgs += '--no-continuous-rx' }
  Push-Location $SdrDir
  try {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try {
      $lines = & $Python @pyArgs 2>&1 |
        ForEach-Object { $s = "$_"; Write-Host "   $s"; $s }
      $rc = $LASTEXITCODE
    } finally { $ErrorActionPreference = $old }
  } finally { Pop-Location }
  [IO.File]::WriteAllLines($log, [string[]]@($lines), $_utf8NoBom)
  $text = ($lines -join "`n")
  $stops = @(
    @{ re = 'Unexpected word at 0x898';            msg = 'los simbolos del hook no corresponden a este ap.img (fail-closed antes de cargarlo).' },
    @{ re = 'brload failed';                        msg = 'BootROM no acepto bootarea.img.' },
    @{ re = 'did not enumerate';                    msg = 'el chip no aparecio en USB en el modo esperado.' },
    @{ re = "Did not receive LK";                   msg = 'sin consola LK en /dev/ttyS1.' },
    @{ re = 'fbflash .* failed';                    msg = 'LK rechazo una imagen al prepararla.' },
    @{ re = 'hooked AP did not enumerate';          msg = 'el AP con hook no arranco.' }
  )
  foreach ($s in $stops) { if ($text -match $s.re) { Stop-Here ("{0} -> APAGA Y ENCIENDE las gafas. Log: {1}" -f $s.msg, $log) } }
  if ($text -match 'mismatch \(skipping band expansion\)') { Warn 'L1C sin ampliar: solo ~5725-5874 MHz sintonizables. Anotalo y sigue o apaga/enciende.' }
  if ($text -match 'L1C2 continuous RX lock applied') { Say 'L1C2 RX continuo activo (rx_state=2): imagen fluida esperada.' }
  if ($text -match 'skipping continuous-RX lock') { Warn 'L1C2 sin bloqueo de RX continuo: imagen entrecortada (duty-cycle). Anota la palabra leida en 0x7302a860.' }
  if ($text -match 'continuous-RX lock disabled') { Warn 'L1C2 desactivado por -ContinuousRx:$false: captura por duty-cycle.' }
  if ($rc -ne 0 -or $text -notmatch 'POST-SDRS_AGENT USB 3.0 PING OK') {
    Stop-Here "bringup sin PING final (rc=$rc). APAGA Y ENCIENDE las gafas. Log: $log"
  }
  Say 'bringup OK: hook vivo y servicio stock reactivado.'
}

function Phase-Ping { Assert-Target | Out-Null; Write-Host ('   ' + (AdbSh "$Tmp/s2_usb3_ctl ping 2>&1")) }

# ---------------------------------------------------------------- daemon
function Get-DaemonArgs {
  $a = '--daemon'
  if ($Transport -eq 'fm') {
    $a += ' --transport fm'
    if ($FmThread) { $a += ' --fm-thread'; if ($FmCpu -ge 0) { $a += " $FmCpu" } }
    $a += " --fm-max-fps $FmMaxFps"
    if ($FmKernel -ne 'fast') { $a += " --fm-kernel $FmKernel" }
    if ($FmRate -ne 15360000) { $a += " --fm-rate $FmRate" }
    if ($FmKeepSlow) { $a += ' --fm-keep-slow' }
  } elseif ($Transport -eq 'raw') {
    $a += ' --transport raw' + (Get-RawArgs)
  }
  return $a
}

# Opciones RAW1 comunes a start y rawbench.
function Get-RawArgs {
  $cpu = if ($FmCpu -ge 0) { $FmCpu } else { 2 }
  $a = " --fm-thread $cpu --raw-cpu $RawCpu --raw-rt-reader $RawRtReader --raw-rt-dsp $RawRtDsp --fm-max-fps $FmMaxFps"
  if ($RawBatchKiB -ne 256) { $a += " --raw-batch $($RawBatchKiB * 1024)" }
  if ($RawBigWrite) { $a += ' --raw-bigwrite' }
  if ($RawKeepSlow) { $a += ' --raw-keep-slow' }
  return $a
}

function Get-AntMask { switch ($Antenna) { 2 { '8' } 3 { '1' } 4 { '2' } default { '4' } } }

# Sonda de solo lectura: el hook ofrece RAW1? Necesita el daemon PARADO.
function Phase-RawCaps {
  Assert-Permissive
  $out = Invoke-DevScript 'rawcaps' @"
if pidof s2_sdr_daemon >/dev/null; then echo DAEMON-RUNNING; exit 0; fi
$Tmp/s2_sdr_daemon --raw-caps 2>&1; echo rc=`$?
"@
  if ($out -match 'DAEMON-RUNNING') { Stop-Here 'el daemon esta en marcha: corre -Phase stop antes de rawcaps.' }
  if ($out -match 'RAW1 CAPS OK') { Say 'el hook ofrece RAW1 (I/Q zero-copy continuo).' }
  else { Warn 'el hook NO ofrece RAW1: -Phase build + deploy + bringup con el hook nuevo.' }
}

# Banco RAW1 (sin decodificar): caudal sostenido, cobertura del anillo, huecos y drops durante
# -Seconds. Arranca y para la DMA de volcado; si das -Freq, sintoniza antes (bw=4). Daemon PARADO.
function Phase-RawBench {
  Assert-Permissive
  $mask = Get-AntMask
  $f = if ($Freq -gt 0) { " --raw-freq $Freq" } else { '' }
  $log = New-Log 'rawbench'
  Say "rawbench: $Seconds s, mascara $mask$f"
  $out = Invoke-DevScript 'rawbench' @"
if pidof s2_sdr_daemon >/dev/null; then echo DAEMON-RUNNING; exit 0; fi
$Tmp/s2_sdr_daemon --raw-bench $Seconds --raw-ant $mask$f$(Get-RawArgs) 2>&1; echo rc=`$?
"@
  [IO.File]::WriteAllText($log, ($out -join "`n"), $_utf8NoBom)
  if ($out -match 'DAEMON-RUNNING') { Stop-Here 'el daemon esta en marcha: corre -Phase stop antes de rawbench.' }
  if (-not ($out -match 'RAWBENCH OK')) { Stop-Here "el banco no corrio (hook sin RAW1 o START rechazado). Log: $log" }
  $keys = '^(rawbench_(mb_per_s_x100|data_bytes_per_s|need_ratio_x100|coverage_permille|gap_events|torn|usb_drops|fits_realtime)|raw_m7_(dma_hz|tx_us_avg|tx_us_max|tx_busy_permille|bigwrite|cpu_mhz)|raw_rt_reader|transport_reason)='
  foreach ($l in @($out -split "`n" | Where-Object { $_ -match $keys })) { Say "  $l" }
  if ($out -match 'rawbench_fits_realtime=1') { Say 'VEREDICTO: el anillo completo CABE en tiempo real por usb0bulk10.' }
  else { Warn 'VEREDICTO: el anillo completo NO cabe en tiempo real (ver rawbench_need_ratio_x100 y coverage).' }
  Say "rawbench guardado en $log"
}

# Sonda de solo lectura: pregunta al hook si ofrece FM-S8 (CMD_IQ_FIELD_FM / CAPS).
# Necesita el daemon PARADO (ambos reclaman la misma interfaz USB).
function Phase-FmCaps {
  Assert-Permissive
  $out = Invoke-DevScript 'fmcaps' @"
if pidof s2_sdr_daemon >/dev/null; then echo DAEMON-RUNNING; exit 0; fi
$Tmp/s2_sdr_daemon --fm-caps 2>&1; echo rc=`$?
"@
  if ($out -match 'DAEMON-RUNNING') { Stop-Here 'el daemon esta en marcha: corre -Phase stop antes de fmcaps.' }
  if ($out -match 'FM-S8 CAPS OK version=2') { Say 'el hook ofrece FM-S8 v2 (STAT ampliado, DIAG, kernel ref/fast, 7,68 MS/s).' }
  elseif ($out -match 'FM-S8 CAPS OK') { Say 'el hook ofrece FM-S8 version 1 (sin DIAG): carga el hook nuevo para el diagnostico.' }
  else { Warn 'el hook NO ofrece FM-S8: el daemon usara legacy. Comprueba que el bringup cargo el hook nuevo (-Phase build + bringup).' }
}

# DIAG del hook FM-S8 v2 (~0,5 s): ciclos por tick del M7, tasa DMA sin aliasing, pausa
# maxima del puntero y coste en ciclos de cada lectura/discriminador. Arranca y para la DMA
# de volcado por su cuenta. Necesita el daemon PARADO. Guarda la salida en build/logs.
function Phase-FmDiag {
  Assert-Permissive
  $mask = switch ($Antenna) { 2 { '0x08' } 3 { '0x01' } 4 { '0x02' } default { '0x04' } }
  $extra = if ($FmDiagCached) { ' --fm-diag-cached' } else { '' }
  $log = New-Log 'fmdiag'
  $out = Invoke-DevScript 'fmdiag' @"
if pidof s2_sdr_daemon >/dev/null; then echo DAEMON-RUNNING; exit 0; fi
$Tmp/s2_sdr_daemon --fm-diag$extra --fm-diag-mask $mask 2>&1; echo rc=`$?
"@
  [IO.File]::WriteAllText($log, ($out -join "`n"), $_utf8NoBom)
  if ($out -match 'DAEMON-RUNNING') { Stop-Here 'el daemon esta en marcha: corre -Phase stop antes de fmdiag.' }
  if (-not ($out -match 'FM-S8 DIAG OK')) { Stop-Here 'el hook no tiene DIAG (CAPS v1 o sin FM-S8): -Phase build + deploy + bringup con el hook nuevo.' }
  $fits = @($out -split "`n" | Where-Object { $_ -match '^diag_(fits_|cpu_mhz|dma_hz_ticks|budget|need_)' })
  foreach ($l in $fits) { Say "  $l" }
  Say "fmdiag guardado en $log"
}

function Phase-Transport {
  Assert-Permissive
  $t = if ($Transport -eq 'legacy') { 'legacy' } else { $Transport }
  AdbSh "echo set-transport $t >> $Wtfg3/analog.cmd" | Out-Null
  Say "set-transport $t enviado; espera 3 s"
  Start-Sleep -Seconds 3
  Invoke-DevScript 'transport' "grep -E '^(transport|stream_id|fm_|reader_thread|bytes_per_s|fields_per_s|published_per_s|color_locked|m7_rate_hz|raw_coverage_permille|dsp_us_per_field)' $Wtfg3/analog.status 2>/dev/null; tail -4 $Wtfg3/sdr-daemon.log" | Out-Null
}

# Muestras periodicas del estado del transporte (1/s), guardadas en build/logs.
function Phase-FmStatus {
  Assert-Target | Out-Null
  $log = New-Log 'fmstatus'
  # m7_[a-z0-9_]+ recoge toda la telemetria v2 (tick y tasa DMA por reloj del host, ciclos).
  $keys = 'transport|transport_why|transport_state|transport_reason|bytes_per_s|urbs_done|urb_errors|usb_drops|ring_high_water|records|gap_events|gap_samples|m7_[a-z0-9_]+|dma_overruns|tx_overruns|fields_per_s|published_per_s|valid_fields|degraded_fields|published_fields|publish_skipped|color_locked|color_line_pct|decoder_resyncs|detected_std|hsync|vsync|temp_c|frames|raw_[a-z0-9_]+|dsp_[a-z_]+|urb_short|urb_zero_len'
  $all = @()
  for ($i = 1; $i -le $Samples; $i++) {
    $txt = AdbSh "grep -E '^($keys)=' $Wtfg3/analog.status 2>/dev/null | tr '\n' ' '"
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss'), $txt
    Write-Host "   $line"
    $all += $line
    if ($i -lt $Samples) { Start-Sleep -Seconds 1 }
  }
  $all += '--- sdr-daemon.log (cola)'
  $all += (AdbSh "tail -12 $Wtfg3/sdr-daemon.log") -split "`n"
  [IO.File]::WriteAllLines($log, [string[]]$all, $_utf8NoBom)
  Say "fmstatus guardado en $log"
}

function Phase-Start {
  Assert-Permissive
  $dargs = Get-DaemonArgs
  Say "daemon: s2_sdr_daemon $dargs"
  $out = Invoke-DevScript 'start' @"
pkill -x s2_sdr_daemon 2>/dev/null; sleep 0.3
cd $Wtfg3
nohup $Tmp/s2_sdr_daemon $dargs > $Wtfg3/sdr-daemon.log 2>&1 < /dev/null &
sleep 2
echo pid=`$(pidof s2_sdr_daemon)
cat $Wtfg3/sdr-daemon.log
cat $Wtfg3/analog.status 2>/dev/null | head -20
"@
  if (-not ($out -match 'v2 online')) { Stop-Here 'el daemon no arranco (ver sdr-daemon.log arriba). No sigas; ejecuta -Phase status.' }
  Say 'daemon en marcha.'
}

function Phase-Scan {
  Assert-Permissive
  AdbSh "echo search common >> $Wtfg3/analog.cmd" | Out-Null
  Say 'scan: 47 canales; espera ~8 s'
  Start-Sleep -Seconds 8
  Invoke-DevScript 'scan' @"
grep -E '^(link|mode|freq|signal|scan_mask|temp_c|die|air_)' $Wtfg3/analog.status 2>/dev/null
echo --- scan-results.txt
head -60 $Wtfg3/scan-results.txt 2>/dev/null
"@ | Out-Null
}

function Phase-Tune {
  Assert-Permissive
  $ok = ($Freq -ge 5130 -and $Freq -le 5249) -or ($Freq -ge 5470 -and $Freq -le 5969)
  if (-not $ok) { Stop-Here "-Freq $Freq fuera de rango (5130-5249 o 5470-5969 MHz; bandas A/B/E/F/R)." }
  if ($Antenna -ge 0) {
    AdbSh "echo set-antenna $Antenna >> $Wtfg3/analog.cmd" | Out-Null
    Say "antena: set-antenna $Antenna"
  }
  AdbSh "echo set-std $Std >> $Wtfg3/analog.cmd" | Out-Null
  Say "estandar: set-std $Std"
  $line = "set-mode analog band $($Band.ToUpper()) ch $Ch freq $Freq"
  AdbSh "echo $line >> $Wtfg3/analog.cmd" | Out-Null
  Say "tune: $line ; espera 3 s"
  Start-Sleep -Seconds 3
  Invoke-DevScript 'tune' "cat $Wtfg3/analog.status 2>/dev/null | head -20; stat -c '%n %s B mtime=%y' $Wtfg3/sdr-canvas.bin 2>&1; echo now=`$(date '+%Y-%m-%d %H:%M:%S')" | Out-Null
}

function Phase-Digital { Assert-Permissive; AdbSh "echo set-mode digital >> $Wtfg3/analog.cmd" | Out-Null; Say 'set-mode digital enviado (CMD_RESTORE_DIGITAL via daemon).' }

# ---------------------------------------------------------------- compositor
function Phase-Show {
  Assert-Permissive
  Invoke-DevScript 'show' @"
printf 'mode=plane-punch\n' > $Wtfg3/analog-compositor.conf
ls $Wtfg3/analog-compositor-on 2>/dev/null || echo AVISO: falta el flag analog-compositor-on, el mod no se activara
pidof s2_sdr_daemon >/dev/null || echo AVISO: daemon parado, nadie convertira menu.cmd en analog-on
echo analog > $Wtfg3/menu.cmd
sleep 2
ls -l $Wtfg3/analog-on 2>&1
grep -E 'analog-on|view:|plane:|punch:|stats:' $Wtfg3/analog-compositor.log 2>/dev/null | tail -12
"@ | Out-Null
}

function Phase-Hide {
  Assert-Permissive
  Invoke-DevScript 'hide' @"
echo close > $Wtfg3/menu.cmd
sleep 2
ls $Wtfg3/analog-on 2>/dev/null && echo analog-on sigue presente || echo analog-on retirado
grep -E 'analog-on|view:|plane:|punch:' $Wtfg3/analog-compositor.log 2>/dev/null | tail -6
"@ | Out-Null
}

# ---------------------------------------------------------------- estado / parada
function Phase-Status {
  Assert-Target | Out-Null
  Invoke-DevScript 'status' @"
echo === USB del chip de radio
for d in /sys/bus/usb/devices/*; do [ -f `$d/idVendor ] || continue; v=`$(cat `$d/idVendor); p=`$(cat `$d/idProduct); case `$v:`$p in 2ca3:*|18d1:d00d) echo `$(basename `$d) `$v:`$p speed=`$(cat `$d/speed)M;; esac; done
echo === servicio stock: `$(getprop init.svc.dji_sdrs_agent) prop=`$(getprop dji.sdrs_agent_service)
echo === daemon: pid=`$(pidof s2_sdr_daemon)
tail -15 $Wtfg3/sdr-daemon.log 2>/dev/null
echo === analog.status
cat $Wtfg3/analog.status 2>/dev/null | head -24
echo === canvas
stat -c '%n %s B mtime=%y' $Wtfg3/sdr-canvas.bin $Wtfg3/analog-on 2>&1; echo now=`$(date '+%Y-%m-%d %H:%M:%S')
echo === compositor
grep -E 'analog-on|view:|plane:|punch:|stats:' $Wtfg3/analog-compositor.log 2>/dev/null | tail -8
echo === dji_glasses: `$(pidof dji_glasses)
"@ | Out-Null
}

function Phase-StopDaemon {
  Assert-Permissive
  Invoke-DevScript 'stop' @"
echo close > $Wtfg3/menu.cmd
echo set-mode digital >> $Wtfg3/analog.cmd
sleep 1
pkill -x s2_sdr_daemon 2>/dev/null; sleep 0.5
pidof s2_sdr_daemon && echo AVISO: daemon sigue vivo || echo daemon parado
rm -f $Wtfg3/analog-on $Wtfg3/sdr-canvas.bin $Wtfg3/sdr-canvas.bin.tmp
"@ | Out-Null
  Say 'daemon parado y analog-on retirado. El chip sigue con el hook hasta restore o apagar/encender.'
}

function Phase-Restore {
  if (-not $Yes) { Stop-Here 'restore pulsa el reset del chip de radio (volatil). Repite con -Yes, o simplemente apaga y enciende.' }
  Assert-Permissive
  $out = Invoke-DevScript 'restore' @"
pkill -x s2_sdr_daemon 2>/dev/null
rm -f $Wtfg3/analog-on
setprop dji.sdrs_agent_service 0
sleep 1
echo 0 > /sys/class/gpio/gpio0/value
sleep 0.3
echo 1 > /sys/class/gpio/gpio0/value
sleep 1
setprop dji.sdrs_agent_service 1
i=0
while [ `$i -lt 15 ]; do
  for d in /sys/bus/usb/devices/*; do [ -f `$d/idVendor ] || continue
    if [ `$(cat `$d/idVendor):`$(cat `$d/idProduct) = 2ca3:1020 ]; then echo RESTORED `$(basename `$d) speed=`$(cat `$d/speed)M; exit 0; fi
  done
  sleep 1; i=`$((i+1))
done
echo NO-1020
"@
  if (-not ($out -match 'RESTORED')) { Stop-Here 'el chip no volvio a 2ca3:1020. APAGA Y ENCIENDE las gafas.' }
  Say 'chip de radio de nuevo en stock (2ca3:1020). Para garantia total: apagar y encender.'
}

function Phase-Cleanup {
  Assert-Permissive
  AdbSh ("rm -f $Tmp/die_probe $Tmp/s2_usb3_ctl $Tmp/s2_sdr_daemon $Tmp/s2_ap_hook.bin " +
         "$Wtfg3/analog.cmd $Wtfg3/analog.status $Wtfg3/analog.status.tmp $Wtfg3/sdr-canvas.bin $Wtfg3/sdr-canvas.bin.tmp " +
         "$Wtfg3/scan-results.txt $Wtfg3/scan-results.txt.tmp $Wtfg3/sdr-daemon.log $Wtfg3/menu.cmd $Wtfg3/analog-on $Wtfg3/capture_* $Wtfg3/capture.tmp") | Out-Null
  Write-Host ('   quedan en /data/local/tmp: ' + (AdbSh "ls $Tmp | grep -E die_probe\|s2_ 2>/dev/null"))
  Say 'cleanup OK (la configuracion del compositor la retira Test-LoaderOnHardware.ps1 -Phase revert).'
}

switch ($Phase) {
  'build'     { Phase-Build }
  'preflight' { Phase-Preflight }
  'deploy'    { Phase-Deploy }
  'bringup'   { Phase-Bringup }
  'ping'      { Phase-Ping }
  'fmcaps'    { Phase-FmCaps }
  'fmdiag'    { Phase-FmDiag }
  'rawcaps'   { Phase-RawCaps }
  'rawbench'  { Phase-RawBench }
  'transport' { Phase-Transport }
  'fmstatus'  { Phase-FmStatus }
  'start'     { Phase-Start }
  'scan'      { Phase-Scan }
  'tune'      { Phase-Tune }
  'digital'   { Phase-Digital }
  'show'      { Phase-Show }
  'hide'      { Phase-Hide }
  'status'    { Phase-Status }
  'stop'      { Phase-StopDaemon }
  'restore'   { Phase-Restore }
  'cleanup'   { Phase-Cleanup }
}
