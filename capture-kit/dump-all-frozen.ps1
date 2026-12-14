# dump-all-frozen.ps1 - MODIFICA EL DISPOSITIVO (congela un daemon; REVERSIBLE).
# ============================================================================
# Estrategia (ver docs/temas/ADB_PERSISTENCIA_GOGGLES3.md):
#   La ventana de root de toolya (0x64) dura ~5 s porque el watchdog de ThirdParty
#   (dentro de pluginloaderd) revierte la composicion USB y mata adbd. Aqui, DENTRO
#   de esa ventana, hacemos SIGSTOP a pluginloaderd: el watchdog queda CONGELADO
#   (no muerto -> init NO lo respawnea) y deja de revertir -> ADB queda estable
#   el tiempo que haga falta -> dump completo. Al final SIGCONT (o reboot) restaura.
#
# Seguridad:
#   - SIGSTOP es reversible (SIGCONT / reboot). No borra ni modifica datos.
#   - Timer on-device (nohup): a los -MaxFreezeSec hace SIGCONT aunque se caiga el PC
#     -> el dispositivo nunca queda con el watchdog congelado indefinidamente.
#   - Sonda previa: si el freeze NO aguanta (p.ej. reboot por watchdog hw), ABORTA
#     con el dispositivo intacto -> caer a 'dump por ventanas' (opcion A).
#   - Riesgo conocido: congelar pluginloaderd deshabilita ThirdParty mientras dure; para
#     un banco de extraccion es aceptable y se restaura solo.
#
# Salida: captures/<Session>/  (carpeta IGNORADA por git; datos del dispositivo).
#   _dump.log   = bitacora de la corrida
#   _done.txt   = manifiesto de carpetas ya copiadas (reanuda al re-ejecutar)
#   meta_*.txt  = getprop / mount / df / ls de raiz y /blackbox
# ============================================================================
param(
  [string]$Session   = ("full-dump-{0}" -f (Get-Date -Format "yyyyMMdd-HHmmss")),
  [string]$Adb       = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya    = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv    = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1",
  [int]$MaxFreezeSec = 2700,   # auto-SIGCONT de seguridad (45 min)
  [int]$ProbeSec     = 25      # vigilancia de estabilidad (> revert normal ~5 s)
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$log = Join-Path $out "_dump.log"
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c; Add-Content -Path $log -Value $m }

Say "=== Salida: $out ===" Cyan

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
Say "[dump] wait-for-device..." Yellow
& $Adb wait-for-device

# --- Fase 2: CONGELAR el watchdog (lo PRIMERO, para ganarle al revert) -------
# p=pid de pluginloaderd; SIGSTOP lo detiene; nohup+sleep programa el SIGCONT de
# seguridad; imprime FROZEN_PID=<pid>. (comillas simples en PS => sin expansion)
$freeze = 'p=$(pidof pluginloaderd); kill -STOP $p 2>/dev/null; nohup sh -c "sleep ' + $MaxFreezeSec + '; kill -CONT $p" >/dev/null 2>&1 & echo FROZEN_PID=$p'
$fz = (& $Adb shell $freeze 2>&1 | Out-String)
Say ("[freeze] " + $fz.Trim()) Green
$pid0 = ([regex]'FROZEN_PID=(\d+)').Match($fz).Groups[1].Value
Say "[freeze] pluginloaderd pid=$pid0" Green

# --- Fase 3: sonda de estabilidad (mas alla del revert ~5 s) -----------------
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
  Say "        Caer a opcion A (dump por ventanas) o revisar otros pluginloader*." Red
  & powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Out-Host
  return
}
Say "[probe] OK: ADB estable con el watchdog congelado. Procedo al dump." Green

# --- metadatos de contexto ---------------------------------------------------
foreach($m in @('getprop','mount','df -h','ls -la /','ls -la /blackbox','ls -la /blackbox/system')){
  $safe = ($m -replace '[^\w]','_')
  (& $Adb shell $m 2>&1 | Out-String) | Out-File (Join-Path $out ("meta_$safe.txt"))
}

# --- Fase 4: DUMP reanudable, por carpeta de nivel superior, alfabetico -------
$deny = @('proc','sys','dev','acct','config','d','storage','mnt','debug_ramdisk','sys_fs')
$doneFile = Join-Path $out "_done.txt"
$done = @(); if(Test-Path $doneFile){ $done = @(Get-Content $doneFile) }
$raw  = (& $Adb shell 'ls -1 /' 2>&1) | ForEach-Object { $_.Trim() } | Where-Object { $_ }
$dirs = $raw | Where-Object { $deny -notcontains $_ } | Sort-Object
Say ("[dump] entradas a copiar (alfabetico): " + ($dirs -join ', ')) Cyan
Say "[dump] Para seguirlo: adb muestra el % de CADA carpeta aqui abajo; ademas" Cyan
Say "       se imprime 'archivos, MB, s' al terminar cada una, y un TOTAL al final." Cyan
Say "       Tambien puedes mirar crecer la carpeta $out en el Explorador." Cyan
$broke=$false; $totN=0; $totB=0
foreach($d in $dirs){
  if($done -contains $d){ Say "[dump] (skip, ya hecho) /$d"; continue }
  Say "[dump] >>> COPIANDO /$d  (adb mostrara el % debajo) ..." Yellow
  $t0=Get-Date
  & $Adb pull -a "/$d" (Join-Path $out $d)          # SIN pipe: progreso en vivo
  $sec=[int]((Get-Date)-$t0).TotalSeconds
  $dest=Join-Path $out $d; $n=0; $bytes=0
  if(Test-Path $dest){
    $gi=Get-ChildItem -LiteralPath $dest -Recurse -File -Force -ErrorAction SilentlyContinue
    $n=($gi | Measure-Object).Count
    $bytes=($gi | Measure-Object -Property Length -Sum).Sum
  }
  $totN+=$n; $totB+=[int64]$bytes
  Add-Content -Path $doneFile -Value $d
  Say ("[dump] <<< /$d  OK  ->  {0} archivos, {1} MB, {2}s" -f $n,[math]::Round($bytes/1MB,1),$sec) Green
  $st=(& $Adb get-state 2>&1 | Out-String).Trim()
  if($st -ne 'device'){ Say "[dump] ADB cayo durante/tras /$d (st=$st). Re-ejecuta el MISMO comando para reanudar (re-congela y sigue por _done.txt)." Red; $broke=$true; break }
}
Say ("[dump] ===== TOTAL copiado: {0} archivos, {1} MB =====" -f $totN,[math]::Round($totB/1MB,1)) Cyan

# --- Fase 5: restaurar watchdog + driver -------------------------------------
Say "=== Restaurando watchdog (SIGCONT) ===" Cyan
(& $Adb shell 'kill -CONT $(pidof pluginloaderd) 2>/dev/null; echo CONT_rc=$?' 2>&1 | Out-String) | ForEach-Object { if($_.Trim()){ Say $_.Trim() } }
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Out-Host
Get-Job | Remove-Job -Force -ErrorAction SilentlyContinue
if($broke){ Say "`n[dump] INCOMPLETO: re-ejecuta el MISMO comando para reanudar." Yellow }
else      { Say "`n[dump] COMPLETO. Revisa $out (manifiesto _done.txt, log _dump.log)." Green }
