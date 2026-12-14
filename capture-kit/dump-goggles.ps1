# dump-goggles.ps1 - LEE del dispositivo (no modifica). Volcado completo REANUDABLE.
# ============================================================================
# Asume que ADB root YA esta arriba y estable (watchdog congelado via
# enter-adb-frozen.ps1). NO abre toolya ni congela nada. Copia, por carpeta de
# nivel superior y en orden alfabetico, todo el arbol salvo pseudo-FS del kernel.
# Reanudable: _done.txt lista las carpetas ya copiadas; re-ejecutar continua.
# Salida: captures/<Session>/  (IGNORADA por git; datos del dispositivo).
# ============================================================================
param(
  [string]$Session = "framework-V2",
  [string]$Adb     = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe"
)
$ErrorActionPreference = 'Continue'
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$log = Join-Path $out "_dump.log"
function Say($m,$c='Gray'){ Write-Host $m -ForegroundColor $c; Add-Content -Path $log -Value $m }

$st = (& $Adb get-state 2>&1 | Out-String).Trim()
if($st -ne 'device'){ Say "[dump] ADB no esta arriba (state=$st). Corre enter-adb-frozen.ps1 primero." Red; exit 2 }
Say "=== Salida: $out  ($(Get-Date -Format s)) ===" Cyan

# metadatos de contexto (no fallan el dump si alguno no existe)
foreach($m in @('getprop','mount','df -h','ls -la /','ls -la /blackbox','ls -la /blackbox/system')){
  $safe = ($m -replace '[^\w]','_')
  (& $Adb shell $m 2>&1 | Out-String) | Out-File (Join-Path $out ("meta_$safe.txt"))
}

# DUMP reanudable, por carpeta de nivel superior, alfabetico.
$deny = @('proc','sys','dev','acct','config','d','storage','mnt','debug_ramdisk','sys_fs','sdcard','tmp')
$doneFile = Join-Path $out "_done.txt"
$done = @(); if(Test-Path $doneFile){ $done = @(Get-Content $doneFile) }
$raw  = (& $Adb shell 'ls -1 /' 2>&1) | ForEach-Object { $_.Trim() } | Where-Object { $_ }
$dirs = $raw | Where-Object { $deny -notcontains $_ } | Sort-Object
Say ("[dump] entradas a copiar: " + ($dirs -join ', ')) Cyan
$broke=$false; $totN=0; $totB=0
foreach($d in $dirs){
  if($done -contains $d){ Say "[dump] (skip, ya hecho) /$d"; continue }
  $stNow=(& $Adb get-state 2>&1 | Out-String).Trim()
  if($stNow -ne 'device'){ Say "[dump] ADB cayo antes de /$d (st=$stNow). Re-ejecuta para reanudar." Red; $broke=$true; break }
  Say "[dump] >>> COPIANDO /$d ..." Yellow
  $t0=Get-Date
  & $Adb pull -a "/$d" (Join-Path $out $d)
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
}
Say ("[dump] ===== TOTAL: {0} archivos, {1} MB =====" -f $totN,[math]::Round($totB/1MB,1)) Cyan
if($broke){ Say "[dump] INCOMPLETO: re-ejecuta el MISMO comando para reanudar." Yellow; exit 3 }
else      { Say "[dump] COMPLETO. Revisa $out (_done.txt, _dump.log)." Green; exit 0 }
