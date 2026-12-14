# clean-goggles.ps1 - MODIFICA EL DISPOSITIVO (borra restos + logs; DESTRUCTIVO con -Execute).
# ============================================================================
# Deja una G3 en el estado "limpio" conocido (ver docs/temas/REINSTALAR_FIRMWARE_DJI_STOCK.md
# y SESION_ADB_FRAMEWORK_V2_20261211.md). Hace la parte que se hace por ADB:
#   1) Quita los restos del framework: /blackbox/system/thirdparty  (incl. los 4 ficheros
#      con etiqueta SELinux *_exec, para lo que pone SELinux en permissive si hace falta).
#   2) Purga /blackbox: logs rotados, volcados de fallos y vuelos antiguos  -> libera espacio.
#      Conserva el vuelo activo (flight_latest), el estado (info/, tags/, wl/, wlm_persistent/,
#      last_drone_info) y la particion montada /blackbox/upgrade.
#   3) VERIFICA e imprime el estado limpio: ro.boot.json, procesos de framework, /vendor,
#      existencia de /blackbox/system/thirdparty y uso de /blackbox.
#
# NO hace (a propósito):
#   - NO reflashea a stock. Quitar el framework de /system y /vendor y resetear ro.boot.json
#     es el flasheo oficial de DJI Assistant (ver REINSTALAR_FIRMWARE_DJI_STOCK.md). Este
#     script limpia los RESTOS en /blackbox tras ese flasheo (o en una unidad ya stock).
#   - NO toca /blackbox/upgrade, info/, tags/, wl/, wlm_persistent/, flight_record/, adb/.
#
# Seguridad:
#   - Modo informe por defecto: sin -Execute solo inspecciona y lista lo que borraría.
#   - Rutas literales y 'find <ruta> -type f -delete'; nunca expande variables a '/'.
#   - SELinux permissive es de sesión (toolya, devmem): vuelve a Enforcing al reiniciar.
#
# Requiere ADB alcanzable (root). Si la unidad tiene el framework y ADB no aguanta por el
# watchdog, entra antes con: capture-kit\enter-adb-frozen.ps1 ; luego ejecuta este con -SkipAdb.
# ============================================================================
param(
  [switch]$Execute,                                   # sin esto: solo informe (no borra)
  [switch]$SkipAdb,                                   # asumir que ADB ya esta arriba (p.ej. tras enter-adb-frozen)
  [string]$Adb    = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya = "<REPO_ROOT>\env\toolya\toolya.exe",
  [int]$WaitSec   = 60
)
$ErrorActionPreference = 'Continue'
$u = New-Object System.Text.UTF8Encoding($false); $OutputEncoding = $u
try { [Console]::OutputEncoding = $u } catch {}
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c }
function Sh($cmd){ (& $Adb shell $cmd 2>&1 | Out-String).TrimEnd() }
function Adb-Up(){ ((& $Adb get-state 2>$null | Out-String).Trim() -eq 'device') }

$modo = if($Execute){ 'EJECUTAR (borra)' } else { 'INFORME (no borra)' }
Say "=== clean-goggles.ps1  (modo: $modo) ===" Cyan

# --- ADB ---------------------------------------------------------------------
if(-not $SkipAdb -and -not (Adb-Up)){
  Say "[adb] no hay dispositivo; intento habilitarlo con toolya (stock o framework)..." Yellow
  & $Toolya adb --yes --no-telemetry *>&1 | Out-Null
  $sw=[Diagnostics.Stopwatch]::StartNew()
  while($sw.Elapsed.TotalSeconds -lt $WaitSec -and -not (Adb-Up)){ Start-Sleep -Milliseconds 500 }
}
if(-not (Adb-Up)){
  Say "[adb] ADB no disponible. Si la unidad tiene el framework, usa enter-adb-frozen.ps1 y reintenta con -SkipAdb." Red
  exit 2
}
$id = Sh 'id'
if($id -notmatch 'uid=0'){ Say "[adb] se requiere root (uid=0). Obtenido: $id" Red; exit 3 }
Say "[adb] root OK." Green

# --- INFORME previo ----------------------------------------------------------
Say "`n--- Estado actual ---" Cyan
Say ("ro.boot.json = '" + (Sh 'getprop ro.boot.json') + "'  (vacio = arranque stock)")
Say ("procesos framework: " + (Sh "ps -A -o NAME | grep -iE 'thirdparty|pluginloader' | tr '\n' ' '"))
Say ("/vendor/lib64 libthirdparty*: " + (Sh "ls /vendor/lib64 2>/dev/null | grep -i thirdparty | tr '\n' ' '"))
Say ("/blackbox/system/thirdparty: " + (Sh 'ls -d /blackbox/system/thirdparty 2>&1'))
Say ("df /blackbox: " + (Sh "df -h /blackbox | tail -1"))
$flight = (Sh 'cat /blackbox/flight_latest 2>/dev/null').Trim()
Say ("vuelo activo (flight_latest) = '$flight'  (se conserva)")

if(-not $Execute){
  Say "`n--- Se BORRARIA (ejecuta con -Execute) ---" Yellow
  Say "  /blackbox/system/thirdparty (si existe)"
  Say "  Ficheros de flight06* salvo flight0$flight (conserva carpetas)"
  Say "  system/{tombstones,crash_log,coredump,event_track,hms,pstore,dontpanic,memleak,sys_perf,storage_auto_analysis} (ficheros)"
  Say "  system logs rotados (*.N, lvmonitor_*.bin, lk_log_*, teec.log.*, *.trace.bin.*, *_report.*) y camera/log/*_N.*"
  Say "  (los logs activos se truncan, no se borran)"
  Say "`nInforme terminado. Nada se borro." Green
  exit 0
}

# --- BORRADO (solo con -Execute) --------------------------------------------
# 1) restos del framework (puede requerir SELinux permissive por etiquetas *_exec)
if((Sh 'ls -d /blackbox/system/thirdparty 2>/dev/null') -ne ''){
  Say "`n[limpieza] /blackbox/system/thirdparty ..." Yellow
  Sh 'rm -r /blackbox/system/thirdparty' | Out-Null
  if((Sh 'ls -d /blackbox/system/thirdparty 2>/dev/null') -ne ''){
    Say "[selinux] quedan ficheros *_exec; pongo SELinux en permissive (sesion) y reintento..." Yellow
    & $Adb kill-server 2>$null | Out-Null
    & $Toolya selinux permissive --yes *>&1 | Out-Null
    $sw=[Diagnostics.Stopwatch]::StartNew()
    while($sw.Elapsed.TotalSeconds -lt $WaitSec -and -not (Adb-Up)){ Start-Sleep -Milliseconds 500 }
    if(Adb-Up){ Sh 'rm -r /blackbox/system/thirdparty' | Out-Null }
  }
  Say ("[limpieza] /blackbox/system/thirdparty -> " + (Sh 'ls -d /blackbox/system/thirdparty 2>&1'))
}

# 2) vuelos antiguos (conserva el activo y las carpetas)
Say "[limpieza] vuelos antiguos (ficheros) ..." Yellow
$keep = if($flight){ "flight0$flight" } else { '' }
$script = @"
for d in /blackbox/flight06*; do
  [ -d "`$d" ] || continue
  case "`$d" in */$keep) continue;; esac
  find "`$d" -type f -delete 2>/dev/null
done
"@
Sh $script | Out-Null

# 3) system: volcados/diagnosticos (ficheros) + logs rotados; truncar activos
Say "[limpieza] system/* diagnosticos y logs rotados ..." Yellow
foreach($d in 'tombstones','crash_log','coredump','event_track','hms','pstore','dontpanic','memleak','sys_perf','storage_auto_analysis'){
  Sh "find /blackbox/system/$d -type f -delete 2>/dev/null" | Out-Null
}
Sh 'rm -f /blackbox/system/lvmonitor_*.bin /blackbox/system/system.log.* /blackbox/system/kmsg.log.* /blackbox/system/upgrade.log.* /blackbox/system/upgrade_report.* /blackbox/system/emmc.trace.bin.* /blackbox/system/sd.trace.bin.* /blackbox/system/lk_log_*.log /blackbox/system/teec.log.* /blackbox/system/ew_wdg_anr_*.log /blackbox/system/df01.log /blackbox/system/dfall01.log /blackbox/system/playback.memstats' | Out-Null
Sh 'rm -f /blackbox/camera/log/*_[0-9].dat /blackbox/camera/log/*_[0-9].* 2>/dev/null' | Out-Null
foreach($f in 'system.log','dfall00.log','df00.log','upgrade.log','kmsg.log'){ Sh ": > /blackbox/system/$f" | Out-Null }
Sh 'sync' | Out-Null

# --- VERIFICACION final ------------------------------------------------------
Say "`n--- Verificacion (estado limpio esperado) ---" Cyan
Say ("ro.boot.json = '" + (Sh 'getprop ro.boot.json') + "'  (vacio = stock)")
Say ("procesos framework: '" + (Sh "ps -A -o NAME | grep -iE 'thirdparty|pluginloader' | tr '\n' ' '") + "'  (vacio = limpio)")
Say ("/vendor/lib64 libthirdparty*: '" + (Sh "ls /vendor/lib64 2>/dev/null | grep -i thirdparty | tr '\n' ' '") + "'  (vacio = limpio)")
Say ("/blackbox/system/thirdparty: " + (Sh 'ls -d /blackbox/system/thirdparty 2>&1') + "  (No such file = limpio)")
Say ("df /blackbox: " + (Sh "df -h /blackbox | tail -1"))
Say "`n[clean] Hecho. Nota: SELinux permissive (si se uso) vuelve a Enforcing al reiniciar." Green
