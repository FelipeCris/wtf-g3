# seal-and-unfreeze.ps1 - MODIFICA EL DISPOSITIVO (REVERSIBLE).
# ============================================================================
# Deja ADB estable por la via LEGITIMA (flag del watchdog) y RESTAURA ThirdParty:
#   1. Escribe el flag /dev/.thirdparty_adb_authorized = "VA1 <boot_id> 1" (0600, 42 bytes)
#      para el boot_id ACTUAL -> el watchdog aw_run acepta ADB y no revierte.
#   2. SIGCONT a cualquier pluginloaderd en estado T (descongela el watchdog que
#      quedo detenido de intentos de freeze previos) -> ThirdParty vuelve a estar sano.
#   3. Sonda de estabilidad con el watchdog YA CORRIENDO.
# Temporal: NO toca adb.conf (no persiste tras reboot). Reversible: reboot, o
# 'thirdparty-device-access disable'. Ver docs/temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md.
# ============================================================================
param(
  [string]$Adb      = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [int]$ProbeSec    = 20
)
$ErrorActionPreference = 'Continue'
$u = New-Object System.Text.UTF8Encoding($false); $OutputEncoding=$u
try { [Console]::OutputEncoding=$u } catch {}
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c }

$st = (& $Adb get-state 2>&1 | Out-String).Trim()
if($st -ne 'device'){ Say "[seal] ADB no esta arriba (state=$st). Corre primero enter-adb.ps1 -NoPersist." Red; exit 2 }

# 1+2: sellar flag=1 y descongelar el watchdog (sin pipes; comandos simples).
$fix = '
B=$(cat /proc/sys/kernel/random/boot_id)
printf "VA1 %s 1" "$B" > /dev/.thirdparty_adb_authorized.new
chmod 600 /dev/.thirdparty_adb_authorized.new
mv -f /dev/.thirdparty_adb_authorized.new /dev/.thirdparty_adb_authorized
echo "flag=[$(cat /dev/.thirdparty_adb_authorized)]"
echo -n "size="; wc -c < /dev/.thirdparty_adb_authorized
for p in $(pidof pluginloaderd); do kill -CONT $p; echo "CONT $p rc=$?"; done'
$r = (& $Adb shell $fix 2>&1 | Out-String)
Say "[fix] $($r.Trim())" Green

Say "[probe] vigilando ${ProbeSec}s con el watchdog YA corriendo..." Yellow
$sw=[Diagnostics.Stopwatch]::StartNew(); $stable=$true
while($sw.Elapsed.TotalSeconds -lt $ProbeSec){
  Start-Sleep -Milliseconds 1500
  $s = (& $Adb get-state 2>&1 | Out-String).Trim()
  Say ("[probe t={0}s] {1}" -f [int]$sw.Elapsed.TotalSeconds,$s)
  if($s -ne 'device'){ $stable=$false }
}
$status = (& $Adb shell 'for p in $(pidof pluginloaderd); do echo -n "pluginloaderd $p S="; cut -c1 /proc/$p/stat >/dev/null 2>&1; awk "{print \$3}" /proc/$p/stat; done' 2>&1 | Out-String)
Say "[state] $($status.Trim())" Cyan
if($stable){ Say "[seal] OK: ADB estable por el flag, watchdog corriendo (ThirdParty sano)." Green; exit 0 }
else { Say "[seal] ADB NO se mantuvo; el flag no basto en este arranque." Red; exit 3 }
