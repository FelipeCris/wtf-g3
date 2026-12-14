# coldtest-prep.ps1 - MODIFICA EL DISPOSITIVO (REVERSIBLE). Prepara el cold-test de persistencia.
# ============================================================================
# Qué hace (todo DENTRO de una ventana de root transitorio con el watchdog CONGELADO,
# para que la ventana no se cierre a los ~5 s; ver docs/temas/COLDTEST_RUNBOOK.md):
#   1. Pone WinUSB en MI_04 y dispara toolya 0x64 (root transitorio).
#   2. SIGSTOP a pluginloaderd (watchdog congelado, reversible; timer de seguridad que hace
#      SIGCONT solo a los -MaxFreezeSec aunque se caiga el PC).
#   3. Verifica y aplica SOLO lo que falte:
#        - adb.conf  -> si no tiene 'persistent=1', lo escribe directo (como set-persist-manual.ps1).
#        - var/recovery/safe-mode -> si existe, lo borra.
#        - var/recovery/boot-attempts -> si es >0, lo pone a 0.
#        - /blackbox lleno (>= -FreeThreshold %) -> si -FreeBlackbox (default $true), borra SOLO
#          logs de vuelo/coredump/crash (NUNCA toca /blackbox/system/thirdparty ni /system/adb).
#   4. Confirma con 'thirdparty-device-access status' (debe decir "persistent":true).
#   5. Restaura: SIGCONT a pluginloaderd + revierte MI_04 a libusb.
# Luego: REINICIA las gafas a mano y corre  cold-test-persist.ps1 -WindowSec 150.
#
# Seguridad: NO borra nada bajo /blackbox/system/thirdparty ni /blackbox/system/adb. El borrado de
# /blackbox solo ocurre si está casi lleno y -FreeBlackbox está activo. SIGSTOP es reversible.
# ============================================================================
param(
  [string]$Session      = ("coldtest-prep-{0}" -f (Get-Date -Format "yyyyMMdd-HHmmss")),
  [string]$Adb          = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya       = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv       = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1",
  [int]$MaxFreezeSec    = 600,      # auto-SIGCONT de seguridad (10 min; sobra para esto)
  [int]$ProbeSec        = 18,       # vigilancia de estabilidad (> revert normal ~5 s)
  [bool]$FreeBlackbox   = $true,    # borrar logs de vuelo/coredump/crash si /blackbox está lleno
  [int]$FreeThreshold   = 90        # % de uso de /blackbox a partir del cual liberar
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$H = '/blackbox/system/thirdparty/libexec/thirdparty-device-access'
$C = '/blackbox/system/thirdparty/etc/adb.conf'
$R = '/blackbox/system/thirdparty/var/recovery'
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$log = Join-Path $out "_prep.log"
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c; Add-Content -Path $log -Value $m }

Say "=== Salida: $out ===" Cyan
Say "=== coldtest-prep: prepara precondiciones del cold-test de persistencia ===" Cyan

# --- Fase 1: abrir la ventana de root ---------------------------------------
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Out-Host
Say "=== toolya adb --yes (0x64) ===" Cyan
Start-Job -ScriptBlock {
    param($t,$o)
    $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $OutputEncoding = $_utf8NoBom
    try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath (Join-Path $o 'toolya.log') -Encoding UTF8
} -ArgumentList $Toolya,$out | Out-Null
Say "[prep] wait-for-device..." Yellow
& $Adb wait-for-device

# --- Fase 2: CONGELAR el watchdog (lo PRIMERO, para ganarle al revert) -------
$freeze = 'p=$(pidof pluginloaderd); kill -STOP $p 2>/dev/null; nohup sh -c "sleep ' + $MaxFreezeSec + '; kill -CONT $p" >/dev/null 2>&1 & echo FROZEN_PID=$p'
$fz = (& $Adb shell $freeze 2>&1 | Out-String)
Say ("[freeze] " + $fz.Trim()) Green
$pid0 = ([regex]'FROZEN_PID=(\d+)').Match($fz).Groups[1].Value
Say "[freeze] pluginloaderd pid=$pid0" Green

# --- Fase 3: sonda de estabilidad -------------------------------------------
Say "[probe] vigilando ${ProbeSec}s que ADB siga vivo (revert normal ~5 s)..." Yellow
$sw=[Diagnostics.Stopwatch]::StartNew(); $stable=$false
while($sw.Elapsed.TotalSeconds -lt $ProbeSec){
  Start-Sleep -Milliseconds 1500
  $st = (& $Adb get-state 2>&1 | Out-String).Trim()
  $t  = [int]$sw.Elapsed.TotalSeconds
  Say "[probe t=${t}s] adb get-state: $st"
  if($t -ge 12 -and $st -eq 'device'){ $stable=$true }
}
if(-not $stable){
  Say "[probe] NO se mantuvo -> el freeze no basto. ABORTO (dispositivo intacto)." Red
  & powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Out-Host
  return
}
Say "[probe] OK: ADB estable con el watchdog congelado. Aplico precondiciones." Green

# --- Fase 4: liberar /blackbox si esta lleno (opcional, scope seguro) --------
if($FreeBlackbox){
  $free = @"
used=`$(df /blackbox 2>/dev/null | awk 'NR==2{print `$5}' | tr -d '%')
echo "##blackbox-used=`$used%"
if [ -n "`$used" ] && [ "`$used" -ge $FreeThreshold ]; then
  echo '##freeing (solo flight/coredump/crash; NUNCA system/thirdparty ni system/adb)'
  rm -rf /blackbox/flight[0-9]* /blackbox/flight_record 2>/dev/null
  rm -rf /blackbox/system/coredump/* 2>/dev/null
  rm -rf /blackbox/system/crash_log/* 2>/dev/null
  df -h /blackbox 2>&1
else
  echo '##no-free-needed'
fi
"@
  $fr = (& $Adb shell $free 2>&1 | Out-String)
  $fr | Out-File "$out\free-result.txt"; Say $fr
}

# --- Fase 5: verificar/aplicar precondiciones en un solo batch ---------------
$cmd = @"
echo '##df';          df -h /blackbox 2>&1
echo '##conf-before'; cat $C 2>&1
if ! cat $C 2>/dev/null | grep -q 'persistent=1'; then
  printf 'persistent=1\n' > $C; echo "write_rc=`$?"; chmod 600 $C 2>&1; echo '##wrote-adbconf'
else
  echo '##adbconf-already-ok'
fi
echo '##conf-after';  cat $C 2>&1
echo '##recovery';    ls -la $R/ 2>&1
if [ -e $R/safe-mode ]; then rm -f $R/safe-mode; echo '##removed-safe-mode'; fi
if [ -e $R/boot-attempts ]; then
  ba=`$(cat $R/boot-attempts 2>/dev/null)
  echo "##boot-attempts=`$ba"
  if [ "`$ba" != "0" ]; then printf '0' > $R/boot-attempts; echo '##reset-boot-attempts'; fi
fi
echo '##status';      $H status 2>&1
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\prep-result.txt"
Say "---------------- PRECONDICIONES ----------------" Cyan
Say $res

# --- Fase 6: restaurar -------------------------------------------------------
Say "=== SIGCONT pluginloaderd (descongelar watchdog) ===" Cyan
if($pid0){ (& $Adb shell "kill -CONT $pid0 2>/dev/null; echo cont_rc=`$?" 2>&1 | Out-String) | ForEach-Object { Say $_.Trim() } }
Say "=== Revirtiendo MI_04 a libusb ===" Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Out-Host

# --- Veredicto de la preparacion --------------------------------------------
if($res -match '"persistent"\s*:\s*true'){
  Say "`n[prep] OK -> status dice persistent:true." Green
  Say "[prep] SIGUIENTE: reinicia las gafas a mano (power cycle) y corre:" Yellow
  Say '       powershell -ExecutionPolicy Bypass -File <REPO_ROOT>\capture-kit\cold-test-persist.ps1 -WindowSec 150' Yellow
} else {
  Say "`n[prep] ATENCION: status no confirmo persistent:true. Revisa $out\prep-result.txt" Red
}
