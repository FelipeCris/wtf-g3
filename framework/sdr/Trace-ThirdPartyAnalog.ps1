<#
.SYNOPSIS
  Lanzador del trazador frida SOLO LECTURA del analogico del framework de terceros (G3).

.DESCRIPTION
  Fases:
    -Phase setup   empuja frida-server 17.27.5 a /data/local/tmp/fs-17.27.5 (chmod 755), lo
                   arranca como root en segundo plano y comprueba que `frida-ps -U` lista
                   procesos (incluido dji_glasses).
    -Phase trace   lanza el host python (frida_trace_analog.py) durante -Seconds. Inicialo ANTES
                   de entrar al analogico. Log: framework\sdr\build\logs\frida-analog-<ts>.log
    -Phase stop    mata frida-server y borra el binario del dispositivo.
    -Phase status  dice si frida-server corre y si el binario sigue en el dispositivo.

  Comprobaciones previas (setup/trace): adb "device", ro.product.device=e3t_zv902, adb root y
  SELinux Permissive (si no: & $test -Phase permissive, con
  $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1').

  El script frida solo observa (Interceptor.attach que lee y envia). No escribe en el modem,
  ni en flash, ni en OTP. Lo unico que crea en el dispositivo es el binario de frida-server, que
  -Phase stop borra. Bitacora: docs\temas\FRIDA_TRACE_ANALOG.md
#>
[CmdletBinding()]
param(
  [ValidateSet('setup', 'trace', 'stop', 'status')][string]$Phase = 'status',
  [ValidateRange(10, 1800)][int]$Seconds = 180,
  [ValidateSet('off', 'children', 'all')][string]$Ioctl = 'children',
  [switch]$IoctlSetup,
  [switch]$NoChildGating,
  [switch]$HookLoader,
  [switch]$VerboseTrace,
  [switch]$NoServe,
  [string]$Target = 'serve',
  [string]$Adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$FridaServer = '<REPO_ROOT>\env\downloads\frida-17.27.5\frida-server-17.27.5-android-arm64',
  [string]$Python = 'python'
)
$ErrorActionPreference = 'Stop'
$u8 = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $u8
try { [Console]::OutputEncoding = $u8 } catch {}

$ExpectDevice = 'e3t_zv902'
$ExpectSha    = '02cb10ff691adc60eff69450c99d9296b0a285f89374d6db8f8bd2b8a82f5967'
$Remote       = '/data/local/tmp/fs-17.27.5'
$HostPy       = Join-Path $PSScriptRoot 'frida_trace_analog.py'
$TestScript   = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'

function Say($m)  { Write-Host "[ftrace] $m" -ForegroundColor Cyan }
function Warn($m) { Write-Host "[ftrace] $m" -ForegroundColor Yellow }
function Stop-Here($m) { Write-Host "[ftrace] ALTO: $m" -ForegroundColor Red; throw $m }

function AdbSh([string]$cmd) {
  $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  try { $o = & $Adb shell $cmd 2>&1 | ForEach-Object { "$_" } }
  finally { $ErrorActionPreference = $prev }
  return (($o -join "`n").Trim())
}

function Assert-Adb {
  if (-not (Test-Path $Adb)) { Stop-Here "no existe adb en $Adb" }
  $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  & $Adb start-server 2>&1 | Out-Null
  $state = (& $Adb get-state 2>&1 | Out-String).Trim()
  $ErrorActionPreference = $prev
  if ($state -ne 'device') { Stop-Here "adb no ve las gafas como 'device' (estado: '$state')." }
}

function Assert-Target {
  Assert-Adb
  $dev = AdbSh 'getprop ro.product.device'
  $enf = AdbSh 'getenforce 2>/dev/null'
  $id  = AdbSh 'id'
  Say "device=$dev selinux=$enf"
  if ($dev -ne $ExpectDevice) { Stop-Here "ro.product.device='$dev' (se esperaba $ExpectDevice)." }
  if ($id -notmatch 'uid=0') { Stop-Here "adb shell no es root. Corre: `$test = '$TestScript'; & `$test -Phase enable-adb" }
  if ($enf -ne 'Permissive') {
    Stop-Here "SELinux no esta en Permissive ('$enf'). Corre: `$test = '$TestScript'; & `$test -Phase permissive  (temporal; vuelve a Enforcing al reiniciar)"
  }
}

function Get-ServerPid { return (AdbSh "pidof fs-17.27.5 2>/dev/null") }

function Find-FridaPs {
  $c = Get-Command frida-ps -ErrorAction SilentlyContinue
  if ($c) { return @($c.Source) }
  return $null
}

switch ($Phase) {
  'status' {
    Assert-Adb
    $fsPid = Get-ServerPid
    $bin = AdbSh "ls -l $Remote 2>/dev/null"
    if ($fsPid) { Say "frida-server corriendo (pid $fsPid)" } else { Say 'frida-server NO corre' }
    if ($bin) { Say "binario presente: $bin" } else { Say 'binario ausente en el dispositivo' }
    return
  }

  'setup' {
    Assert-Target
    if (-not (Test-Path $FridaServer)) { Stop-Here "no encuentro frida-server en $FridaServer (ver bitacora, descarga oficial)." }
    $sha = (Get-FileHash -Algorithm SHA256 $FridaServer).Hash.ToLower()
    if ($sha -ne $ExpectSha) { Stop-Here "sha256 de frida-server inesperado: $sha (esperado $ExpectSha)." }
    Say "frida-server local verificado (sha256 $sha)"
    $fsPid = Get-ServerPid
    if ($fsPid) {
      Warn "frida-server ya corre (pid $fsPid); no lo relanzo."
    } else {
      $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
      & $Adb push $FridaServer $Remote 2>&1 | ForEach-Object { Say "$_" }
      $ErrorActionPreference = $prev
      AdbSh "chmod 755 $Remote" | Out-Null
      # -D: frida-server se demoniza solo (el adb shell vuelve en cuanto queda escuchando)
      AdbSh "$Remote -D >/dev/null 2>&1" | Out-Null
      $fsPid = ''
      for ($i = 0; $i -lt 20 -and -not $fsPid; $i++) { Start-Sleep -Milliseconds 500; $fsPid = Get-ServerPid }
      if (-not $fsPid) {
        Warn 'con -D no aparecio; pruebo nohup en segundo plano'
        AdbSh "nohup $Remote >/dev/null 2>&1 </dev/null &" | Out-Null
        for ($i = 0; $i -lt 20 -and -not $fsPid; $i++) { Start-Sleep -Milliseconds 500; $fsPid = Get-ServerPid }
      }
      if (-not $fsPid) { Stop-Here 'frida-server no quedo corriendo (mira: adb shell /data/local/tmp/fs-17.27.5 en primer plano).' }
      Say "frida-server corriendo como root (pid $fsPid)"
    }
    # Find-FridaPs puede devolver una ruta (string) o varias; @(...)[0] da siempre la ruta completa
    # (con un string, $fps[0] era su primer caracter: 'C').
    $fps = @(Find-FridaPs) | Select-Object -First 1
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    if ($fps) { $list = & "$fps" -U 2>&1 | ForEach-Object { "$_" } }
    else { $list = & $Python -I -m frida_tools.ps -U 2>&1 | ForEach-Object { "$_" } }
    $ErrorActionPreference = $prev
    $n = @($list).Count
    $glasses = @($list | Where-Object { $_ -match '\sdji_glasses\s*$' })
    $hosts = @($list | Where-Object { $_ -match 'thirdparty-analog' })
    Say "frida-ps -U: $n lineas; dji_glasses: $($glasses.Count); thirdparty-analog*: $($hosts.Count)"
    $glasses | ForEach-Object { Say "  $_" }
    $hosts | ForEach-Object { Say "  $_" }
    if ($glasses.Count -lt 1) {
      @($list | Select-Object -First 15) | ForEach-Object { Warn "  $_" }
      if (($list -join ' ') -match 'libart') {
        # La G3 no tiene ART (Android sin Java): frida no puede LISTAR procesos, pero si
        # adjuntarse por PID. La fase trace resuelve el PID con pidof y no lista procesos.
        $gp = (AdbSh "pidof dji_glasses 2>/dev/null").Trim()
        if (-not $gp) { Stop-Here 'sin ART y sin pidof dji_glasses: no hay objetivo.' }
        Warn "sin ART en las gafas: frida no lista procesos; se adjuntara por PID (dji_glasses pid $gp)."
      } else {
        Stop-Here 'frida-ps -U no lista dji_glasses (ver plan B en la bitacora).'
      }
    }
    Say "listo. Siguiente: & `$ft -Phase trace -Seconds $Seconds  (y ENTONCES entra al analogico)"
    return
  }

  'trace' {
    Assert-Target
    if (-not (Get-ServerPid)) { Stop-Here 'frida-server no corre: ejecuta primero -Phase setup.' }
    if (-not (Test-Path $HostPy)) { Stop-Here "no encuentro $HostPy" }
    # La G3 no tiene ART: frida no puede enumerar procesos. Resolver el objetivo a PID con pidof
    # y desactivar el sondeo por enumeracion (--poll 0); los hijos se siguen por child gating.
    $tgt = $Target
    if ($tgt -eq 'serve') {
      # Modo minimo (por defecto, tras las trazas 2-3): SOLO el thirdparty-analog-host --serve ya en
      # reposo, sin gating y sin adjuntar a sus hijos. El loader sellado corre DENTRO del --serve
      # (analog-session.log: todas las etapas loader llevan su pid), asi que av_* y los posix_spawn
      # de brload/fastboot/dji_mb_ctrl se ven desde ahi. Adjuntarse al --serve mientras nace o a
      # sus hijos de tiempo real rompio el arranque (host-ready -2, FM drain failed).
      $sp = (AdbSh "pgrep -f 'thirdparty-analog-host --serv[e]' 2>/dev/null").Trim() -split '\s+' | Where-Object { $_ -match '^\d+$' } | Select-Object -First 1
      if (-not $sp) {
        Stop-Here "no hay thirdparty-analog-host --serve vivo. Entra al analogico UNA vez SIN frida, sal al menu, espera 10 s y repite -Phase trace."
      }
      Say "objetivo: solo thirdparty-analog-host --serve en reposo -> pid $sp (sin gating, sin hijos)"
      $pyArgs = @('-I', $HostPy, '--seconds', "$Seconds", '--ioctl', 'off', '--target', "$sp=thirdparty-analog-host", '--poll', '0', '--no-child-gating')
      if ($HookLoader)   { $pyArgs += '--hook-loader' }
      if ($VerboseTrace) { $pyArgs += '-v' }
      Say ("python " + ($pyArgs -join ' '))
      Say "trazando $Seconds s. AHORA entra al analogico, deja video ~20 s y sal al menu."
      $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
      & $Python @pyArgs
      $rc = $LASTEXITCODE
      $ErrorActionPreference = $prev
      if ($rc -ne 0) { Warn "el host termino con codigo $rc." }
      Say 'cuando termines: -Phase stop  (mata frida-server y borra el binario).'
      return
    }
    if ($tgt -notmatch '^\d+$') {
      $tp = (AdbSh "pidof $tgt 2>/dev/null").Trim() -split '\s+' | Select-Object -First 1
      if (-not $tp) { Stop-Here "no encuentro el pid de '$tgt' (pidof)." }
      Say "objetivo $tgt -> pid $tp"
      $tgt = $tp
    }
    # El arranque del modem (brload/fastboot/dji_mb_ctrl) NO lo lanza dji_glasses sino el
    # thirdparty-analog-host --serve, que es hijo de dji_glasses pero ya existe antes de entrar al
    # analogico (el child gating de dji_glasses no lo ve nacer). Adjuntarlo tambien por PID:
    # sus hijos nuevos (--controller/--reader/--guard, brload, dji_mb_ctrl) entran por gating.
    if (-not $NoServe) {
      $sp = (AdbSh "pgrep -f 'thirdparty-analog-host --serv[e]' 2>/dev/null").Trim() -split '\s+' | Where-Object { $_ -match '^\d+$' }
      if ($sp) {
        foreach ($p in $sp) { Say "thirdparty-analog-host --serve -> pid $p"; $tgt += ",$p=thirdparty-analog-host" }
      } else {
        Warn 'no hay thirdparty-analog-host --serve vivo: si nace durante la traza lo vera el gating de dji_glasses.'
      }
    }
    $pyArgs = @('-I', $HostPy, '--seconds', "$Seconds", '--ioctl', $Ioctl, '--target', $tgt, '--poll', '0')
    if ($IoctlSetup)    { $pyArgs += '--ioctl-setup' }
    if ($NoChildGating) { $pyArgs += '--no-child-gating' }
    if ($HookLoader)    { $pyArgs += '--hook-loader' }
    if ($VerboseTrace)  { $pyArgs += '-v' }
    Say ("python " + ($pyArgs -join ' '))
    Say "trazando $Seconds s. AHORA entra al analogico en las gafas, deja video ~20 s y sal al menu."
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    & $Python @pyArgs
    $rc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($rc -ne 0) { Warn "el host termino con codigo $rc (2=objetivo no encontrado, 3=no se pudo adjuntar)." }
    Say 'cuando termines: -Phase stop  (mata frida-server y borra el binario).'
    return
  }

  'stop' {
    Assert-Adb
    $fsPid = Get-ServerPid
    if ($fsPid) {
      AdbSh "kill $fsPid" | Out-Null
      for ($i = 0; $i -lt 10 -and (Get-ServerPid); $i++) { Start-Sleep -Milliseconds 500 }
      $left = Get-ServerPid
      if ($left) { Warn "sigue vivo ($left); envio SIGKILL"; AdbSh "kill -9 $left" | Out-Null; Start-Sleep 1 }
    }
    AdbSh "rm -f $Remote" | Out-Null
    $fsPid = Get-ServerPid
    $bin = AdbSh "ls $Remote 2>/dev/null"
    if ($fsPid -or $bin) { Warn "quedan restos: pid='$fsPid' bin='$bin'" } else { Say 'frida-server detenido y binario borrado del dispositivo.' }
    return
  }
}
