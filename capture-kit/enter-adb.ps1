# enter-adb.ps1 - MODIFICA EL DISPOSITIVO (REVERSIBLE). Entrada ADB estable SIN congelar.
# ============================================================================
# Via documentada (docs/temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md §2-3):
#   El watchdog aw_run (pluginloaderd) revierte ADB solo si ve 'adb' en la
#   composicion USB SIN el flag /dev/.thirdparty_adb_authorized = "VA1 <boot_id> 1".
#   toolya (0x64) abre ADB ~5 s; DENTRO de esa ventana corremos
#   'thirdparty-device-access persistent': va_write(boot_id,1) -> el watchdog ACEPTA
#   ADB (no revierte) y ademas escribe adb.conf=persistent=1 (persistencia tras
#   reboot). Es a prueba de carreras: una vez el flag=1 el watchdog deja ADB en paz.
#   Fallback: si el helper no esta, escribimos el flag a mano (VA1 <boot_id> 1, 0600).
# Reversible: 'thirdparty-device-access disable' / 'persistent-disable', o reboot.
# ============================================================================
param(
  [string]$Session   = ("enter-adb-{0}" -f (Get-Date -Format "yyyyMMdd-HHmmss")),
  [string]$Adb       = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya    = "<REPO_ROOT>\env\toolya\toolya.exe",
  [int]$WaitSec      = 120,
  [int]$ProbeSec     = 20,
  [switch]$NoPersist     # usar 'temporary' (solo esta sesion) en vez de 'persistent'
)
$ErrorActionPreference = 'Continue'
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$log = Join-Path $out "_enter.log"
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c; Add-Content -Path $log -Value $m }
$H = '/blackbox/system/thirdparty/libexec/thirdparty-device-access'
$cmd = if($NoPersist){ 'temporary' } else { 'persistent' }

Say "=== Salida: $out ===" Cyan
Say "=== toolya adb --yes (0x64) ===" Cyan
$job = Start-Job -ScriptBlock {
    param($t,$o)
    $u = New-Object System.Text.UTF8Encoding($false); $OutputEncoding=$u
    try { [Console]::OutputEncoding=$u } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath (Join-Path $o 'toolya.log') -Encoding UTF8
} -ArgumentList $Toolya,$out

Say "[enter] esperando adb (max ${WaitSec}s)..." Yellow
$sw=[Diagnostics.Stopwatch]::StartNew(); $up=$false
while($sw.Elapsed.TotalSeconds -lt $WaitSec){
  $st = (& $Adb get-state 2>$null | Out-String).Trim()
  if($st -eq 'device'){ $up=$true; break }
  Start-Sleep -Milliseconds 150
}
if(-not $up){ Say "[enter] ADB no aparecio. Ver $out\toolya.log" Red; Receive-Job $job -EA SilentlyContinue | Out-Null; exit 2 }

# Dentro de la ventana: sellar el flag=1 para ESTE boot_id.
# IMPORTANTE: adb shell se come las comillas dobles -> NADA de printf "..." ni sh -c "...".
# 'echo -n VA1 $B 1' produce exactamente "VA1 <boot_id> 1" (42 bytes) sin comillas.
# El bloque se pasa como un unico arg multilinea (los ';' y $(...) si sobreviven).
$F = '/dev/.thirdparty_adb_authorized'
$seal = 'B=$(cat /proc/sys/kernel/random/boot_id); echo -n VA1 $B 1 > ' + $F + '.new; chmod 600 ' + $F + '.new; mv -f ' + $F + '.new ' + $F + '; echo -n size=; wc -c < ' + $F + '; echo flag=$(cat ' + $F + ')'
$res = (& $Adb shell $seal 2>&1 | Out-String)
Say "[seal] $($res.Trim())" Green
if($cmd -eq 'persistent'){
  # adb.conf vive en particion persistente; aqui si vale un append simple sin comillas.
  $pc = 'C=/blackbox/system/thirdparty/etc/adb.conf; grep -q persistent=1 $C 2>/dev/null || echo persistent=1 >> $C; echo adbconf=$(cat $C 2>/dev/null)'
  $pr = (& $Adb shell $pc 2>&1 | Out-String)
  Say "[persist] $($pr.Trim())" Green
}

Say "[probe] vigilando ${ProbeSec}s que ADB siga vivo..." Yellow
$sw=[Diagnostics.Stopwatch]::StartNew(); $stable=$true
while($sw.Elapsed.TotalSeconds -lt $ProbeSec){
  Start-Sleep -Milliseconds 1500
  $st = (& $Adb get-state 2>&1 | Out-String).Trim()
  Say ("[probe t={0}s] {1}" -f [int]$sw.Elapsed.TotalSeconds,$st)
  if($st -ne 'device'){ $stable=$false }
}
$id = (& $Adb shell 'id; getprop ro.product.name; getprop ro.build.version.incremental' 2>&1 | Out-String).Trim()
Say "[shell] $id" Cyan
Receive-Job $job -EA SilentlyContinue | Out-Null
if($stable){ Say "[enter] OK: ADB estable (flag sellado, watchdog acepta adb)." Green; exit 0 }
else { Say "[enter] ADB no se mantuvo estable; revisar $out\_enter.log" Red; exit 3 }
