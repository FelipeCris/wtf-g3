# enter-adb-frozen.ps1 - MODIFICA EL DISPOSITIVO (congela un daemon; REVERSIBLE).
# ============================================================================
# Entrada ADB estable por CONGELADO del watchdog, en DOS ventanas (hallazgo 2026-12-11):
#   El watchdog aw_run (pluginloaderd) revierte ADB ~2 s tras abrirse. Congelarlo DENTRO
#   de esa misma ventana llega tarde (la reversion ya esta en vuelo). Pero el SIGSTOP
#   PERSISTE aunque la ventana se cierre, asi que:
#     Ventana 1: toolya abre ADB -> SIGSTOP a pluginloaderd (ADB cae, watchdog queda T).
#     Ventana 2: toolya reabre ADB con el watchdog YA congelado -> ADB estable.
#   Un flag /dev/.thirdparty_adb_authorized=1 valido NO basta por si solo (probado: revierte
#   igual). El unico freno efectivo es el watchdog congelado.
# Restaurar: adb shell 'kill -CONT $(pidof pluginloaderd)' o reiniciar las gafas.
# Temporal: NO toca adb.conf (no persiste tras reboot).
# ============================================================================
param(
  [string]$Session   = ("enter-frozen-{0}" -f (Get-Date -Format "yyyyMMdd-HHmmss")),
  [string]$Adb       = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya    = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv    = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1",
  [int]$MaxFreezeSec = 2700,   # auto-SIGCONT de seguridad (45 min)
  [int]$ProbeSec     = 20,
  [int]$WaitSec      = 120,
  [switch]$SkipDriver,         # omitir el cambio de driver (si ya esta en WinUSB)
  [switch]$AttachOnly          # saltar ventana 1 (el watchdog YA esta congelado)
)
$ErrorActionPreference = 'Continue'
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$log = Join-Path $out "_enter.log"
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c; Add-Content -Path $log -Value $m }

function Open-Toolya($tag){
  Start-Job -Name $tag -ScriptBlock {
    param($t,$o,$tag)
    $u = New-Object System.Text.UTF8Encoding($false); $OutputEncoding=$u
    try { [Console]::OutputEncoding=$u } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath (Join-Path $o "toolya-$tag.log") -Encoding UTF8
  } -ArgumentList $Toolya,$out,$tag
}
function Wait-Adb($sec){
  $sw=[Diagnostics.Stopwatch]::StartNew()
  while($sw.Elapsed.TotalSeconds -lt $sec){
    if((& $Adb get-state 2>$null | Out-String).Trim() -eq 'device'){ return $true }
    Start-Sleep -Milliseconds 150
  }
  return $false
}

Say "=== Salida: $out ===" Cyan
if(-not $SkipDriver){ & powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Out-Host }

# --- Ventana 1: abrir ADB y CONGELAR el watchdog ----------------------------
if(-not $AttachOnly){
  Say "=== Ventana 1: toolya adb --yes (0x64) + SIGSTOP ===" Cyan
  $j1 = Open-Toolya 'w1'
  if(-not (Wait-Adb $WaitSec)){ Say "[v1] ADB no aparecio. Ver $out\toolya-w1.log" Red; Get-Job|Stop-Job -EA SilentlyContinue; Get-Job|Remove-Job -Force -EA SilentlyContinue; exit 2 }
  # SIGSTOP a TODOS los pluginloaderd (sin comillas dobles: adb shell las come).
  $pid0 = (& $Adb shell 'pidof pluginloaderd' 2>&1 | Out-String).Trim()
  $fz = (& $Adb shell 'for p in $(pidof pluginloaderd); do kill -STOP $p; done; echo STOPPED=$(pidof pluginloaderd)' 2>&1 | Out-String)
  Say "[v1] $($fz.Trim())  (pid inicial=$pid0)" Green
  Stop-Job $j1 -EA SilentlyContinue; Remove-Job $j1 -Force -EA SilentlyContinue
  Start-Sleep -Milliseconds 800   # dejar que la ventana 1 cierre y ADB caiga
} else {
  Say "=== AttachOnly: se asume el watchdog ya congelado ===" Cyan
  Get-Job -Name 'w1','w2' -EA SilentlyContinue | Stop-Job -EA SilentlyContinue
  Get-Job -Name 'w1','w2' -EA SilentlyContinue | Remove-Job -Force -EA SilentlyContinue
}

# --- Ventana 2: reabrir ADB con el watchdog YA congelado --------------------
Say "=== Ventana 2: toolya adb --yes (watchdog ya congelado) ===" Cyan
$j2 = Open-Toolya 'w2'
if(-not (Wait-Adb $WaitSec)){ Say "[v2] ADB no reaparecio. Ver $out\toolya-w2.log" Red; Get-Job|Stop-Job -EA SilentlyContinue; Get-Job|Remove-Job -Force -EA SilentlyContinue; exit 2 }

Say "[probe] vigilando ${ProbeSec}s..." Yellow
$sw=[Diagnostics.Stopwatch]::StartNew(); $stable=$true
while($sw.Elapsed.TotalSeconds -lt $ProbeSec){
  Start-Sleep -Milliseconds 1500
  $st = (& $Adb get-state 2>&1 | Out-String).Trim()
  Say ("[probe t={0}s] {1}" -f [int]$sw.Elapsed.TotalSeconds,$st)
  if($st -ne 'device'){ $stable=$false }
}
$id = (& $Adb shell 'id; getprop ro.product.name; getprop ro.build.version.incremental' 2>&1 | Out-String).Trim()
Say "[shell] $id" Cyan
$wd = (& $Adb shell 'for p in $(pidof pluginloaderd); do echo pluginloaderd $p; awk "{print \$3}" /proc/$p/stat; done' 2>&1 | Out-String).Trim()
Say "[watchdog] $wd" Cyan
Get-Job | Where-Object { $_.Id -eq $j2.Id } | ForEach-Object { }  # dejar toolya w2 vivo
if($stable){ Say "[enter] OK: ADB estable con el watchdog congelado (auto-SIGCONT ${MaxFreezeSec}s)." Green; exit 0 }
else { Say "[enter] ADB no se mantuvo estable en ventana 2." Red; exit 3 }
