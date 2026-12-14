<#
================================================================================
  Test-InstallerBundles.ps1  --  Guardia de portabilidad/autocontención de los
  paquetes instaladores (v1 y v2) y del desinstalador.
--------------------------------------------------------------------------------
  POR QUÉ EXISTE: el 2026-12-12 se filtró una ruta ABSOLUTA de la máquina de
  compilación ('D:\repo\...\adb.exe') dentro del .zip "autocontenido", y rompió
  la instalación en otro PC. No había NINGÚN test que lo cazara (solo un privacy
  guard de build que miraba el nombre de usuario). Este script es ese test.

  QUÉ COMPRUEBA (sin hardware):
    1. PARSE      todos los .ps1 embarcados + los builders parsean.
    2. NO-DEV-PATH ningún script EMBARCADO contiene una ruta absoluta de dev
                   (raíz del repo, '<drive>:\repo\' o '<drive>:\Users\<nombre>\').
    3. ADB-PORTABLE el wrapper v2 resuelve adb con Resolve-AdbExe y NO tiene un
                   literal '<drive>:\...\adb.exe'; el motor tampoco.
    4. GUARD      ambos builders conservan el "Dev-path guard" (seccion 8b).
    5. UNINSTALL  el desinstalador trae deteccion/arreglo de driver y limpieza
                   forzada (no asume driver; funciona agnostico a la version).
    6. ZIP        cada dist\*.zip (si existe) es autocontenido: sin rutas de dev,
                   trae tools\adb.exe, el wrapper resuelve adb de tools\, e incluye
                   install-thirdparty(.v2).ps1 + uninstall-thirdparty.ps1.

  USO:
    powershell -NoProfile -ExecutionPolicy Bypass -File framework\install\Test-InstallerBundles.ps1
    # Sin tocar los .zip (solo fuente):   -SkipZip
    # Exit code 0 = todo verde; 1 = algun fallo (apto para CI / hook pre-publicacion).
================================================================================
#>
[CmdletBinding()]
param([switch]$SkipZip)

$ErrorActionPreference = 'Stop'
$here     = $PSScriptRoot
$repoRoot = (Resolve-Path (Join-Path $here '..\..')).Path.TrimEnd('\')

# Regex del tipo de fuga: unidad + ':\repo\' o ':\Users\<algo>\'. NO matchea rutas
# relativas ('..\..\env\...') ni C:\Windows. Se complementa con la raiz real del repo.
$devRe = '(?i)[A-Za-z]:\\(?:repo|Users)\\'

# Identidad de dev a vigilar en los BUILDERS (no se embarcan, pero se commitean y el repo
# puede ser publico): el nombre de usuario actual y su forma corta 8.3. Los builders SI
# pueden tener placeholders de ejemplo ('<name>', 'XXXXXX~1') en comentarios; lo que NO
# pueden tener es el usuario REAL ni la raiz absoluta del repo.
$devWho = @($env:USERNAME)
if ($env:TEMP -match '(?i)\\Users\\([^\\]+)\\') { $devWho += $Matches[1] }
$devWho = @($devWho | Where-Object { $_ -and $_.Length -ge 3 } | Sort-Object -Unique)

$script:pass = 0; $script:fail = 0; $script:failed = @()
function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    if ($Ok) { Write-Host ("  [PASS] {0}" -f $Name) -ForegroundColor Green; $script:pass++ }
    else {
        Write-Host ("  [FAIL] {0}" -f $Name) -ForegroundColor Red
        if ($Detail) { $Detail -split "`n" | ForEach-Object { Write-Host ("         {0}" -f $_) -ForegroundColor DarkYellow } }
        $script:fail++; $script:failed += $Name
    }
}
function Read-Text([string]$Path) { return [IO.File]::ReadAllText($Path) }
function Find-DevPaths([string]$Text) {
    $hits = @()
    foreach ($m in [regex]::Matches($Text, $devRe + '[^\r\n"'' ]*')) { $hits += $m.Value }
    if ($Text.IndexOf($repoRoot, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $hits += "<repo-root> $repoRoot" }
    return @($hits | Sort-Object -Unique)
}

# --- Conjunto de archivos ---------------------------------------------------------
$shipped = @{
    'install-thirdparty.ps1'      = (Join-Path $here 'install-thirdparty.ps1')
    'install-thirdparty-v2.ps1'   = (Join-Path $here 'install-thirdparty-v2.ps1')
    'uninstall-thirdparty.ps1'    = (Join-Path $here 'uninstall-thirdparty.ps1')
    'set-goggles-driver.ps1' = (Join-Path $repoRoot 'capture-kit\set-goggles-driver.ps1')
}
$builders = @{
    'Build-InstallerBundle.ps1'    = (Join-Path $here 'Build-InstallerBundle.ps1')
    'Build-InstallerBundle-v2.ps1' = (Join-Path $here 'Build-InstallerBundle-v2.ps1')
}

Write-Host "=== Test-InstallerBundles  (repo: $repoRoot) ===" -ForegroundColor Cyan

# --- 1) PARSE ---------------------------------------------------------------------
Write-Host "`n[1] Parse de scripts" -ForegroundColor Cyan
foreach ($kv in (@($shipped.GetEnumerator()) + @($builders.GetEnumerator()))) {
    $errs = $null
    if (-not (Test-Path $kv.Value)) { Check "parse $($kv.Key)" $false "no existe: $($kv.Value)"; continue }
    [void][System.Management.Automation.Language.Parser]::ParseFile($kv.Value, [ref]$null, [ref]$errs)
    $msg = ((@($errs) | ForEach-Object { $_.Message } | Select-Object -First 3) -join "`n")
    Check "parse $($kv.Key)" (@($errs).Count -eq 0) $msg
}

# --- 2) NO-DEV-PATH en scripts EMBARCADOS -----------------------------------------
Write-Host "`n[2] Sin rutas absolutas de dev en scripts embarcados" -ForegroundColor Cyan
foreach ($kv in $shipped.GetEnumerator()) {
    if (-not (Test-Path $kv.Value)) { Check "dev-path $($kv.Key)" $false 'no existe'; continue }
    $hits = Find-DevPaths (Read-Text $kv.Value)
    Check "dev-path $($kv.Key)" ($hits.Count -eq 0) ($hits -join "`n")
}

# --- 3) ADB-PORTABLE --------------------------------------------------------------
Write-Host "`n[3] Resolucion de adb portable" -ForegroundColor Cyan
$wrap = Read-Text $shipped['install-thirdparty-v2.ps1']
Check 'wrapper usa Resolve-AdbExe' ($wrap -match 'Resolve-AdbExe')
Check 'wrapper SIN literal adb absoluto' (-not ($wrap -match "(?i)ADB_DEFAULT\s*=\s*'[A-Za-z]:\\"))
$eng = Read-Text $shipped['install-thirdparty.ps1']
Check 'motor SIN literal adb absoluto' (-not ($eng -match "(?i)\`$AdbPath\s*=\s*'[A-Za-z]:\\[^']*adb\.exe'"))
Check 'motor resuelve rutas en el cuerpo (PSScriptRoot)' ($eng -match '(?i)if \(-not \$DumpRoot\)\s*\{\s*\$DumpRoot\s*=\s*Join-Path \$PSScriptRoot')

# --- 4) GUARD en builders ---------------------------------------------------------
Write-Host "`n[4] Dev-path guard presente en los builders" -ForegroundColor Cyan
foreach ($kv in $builders.GetEnumerator()) {
    if (-not (Test-Path $kv.Value)) { Check "guard $($kv.Key)" $false 'no existe'; continue }
    $t = Read-Text $kv.Value
    Check "guard $($kv.Key)" (($t -match 'Dev-path guard') -and ($t -match 'devLeaks'))
    # Los builders no se embarcan, pero se commitean: no pueden llevar el usuario REAL ni
    # la raiz absoluta del repo (placeholders de ejemplo en comentarios si estan permitidos).
    $uLeak = @()
    foreach ($w in $devWho) { if ($t.IndexOf($w, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $uLeak += $w } }
    if ($t.IndexOf($repoRoot, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $uLeak += "<repo-root> $repoRoot" }
    Check "builder sin identidad de dev $($kv.Key)" ($uLeak.Count -eq 0) ($uLeak -join ', ')
}

# --- 5) Desinstalador agnostico ---------------------------------------------------
Write-Host "`n[5] Desinstalador: driver + limpieza forzada" -ForegroundColor Cyan
$uni = Read-Text $shipped['uninstall-thirdparty.ps1']
Check 'uninstall: Get-Mi04Service'        ($uni -match 'function Get-Mi04Service')
Check 'uninstall: Ensure-WinUsbForToolya' ($uni -match 'function Ensure-WinUsbForToolya')
Check 'uninstall: Restore-LibusbDriver'   ($uni -match 'function Restore-LibusbDriver')
Check 'uninstall: Invoke-ForcedClean'     ($uni -match 'function Invoke-ForcedClean')
Check 'uninstall: switch -ForceClean'     ($uni -match '\[switch\]\$ForceClean')
Check 'uninstall: asegura WinUSB antes de toolya' (([regex]::Matches($uni, 'Ensure-WinUsbForToolya')).Count -ge 2)

# --- 6) ZIPs autocontenidos -------------------------------------------------------
if ($SkipZip) {
    Write-Host "`n[6] (omitido por -SkipZip)" -ForegroundColor DarkGray
} else {
    Write-Host "`n[6] dist\*.zip autocontenidos" -ForegroundColor Cyan
    Add-Type -AssemblyName System.IO.Compression.FileSystem | Out-Null
    # Solo los paquetes instaladores (wtfosG3-*.zip = v1, wtfosG3v2-*.zip = v2). Otros
    # artefactos en dist\ (p.ej. wtfg3-mods-*.zip) no son instaladores y se ignoran.
    $zips = @(Get-ChildItem (Join-Path $repoRoot 'dist\wtfosG3*.zip') -ErrorAction SilentlyContinue)
    if ($zips.Count -eq 0) {
        Write-Host "  (no hay wtfosG3*.zip en dist\; genera con Build-InstallerBundle(-v2).ps1 o corre con -SkipZip)" -ForegroundColor DarkYellow
    }
    foreach ($z in $zips) {
        $isV2 = $z.Name -match '(?i)^wtfosG3v2-'
        $za = [IO.Compression.ZipFile]::OpenRead($z.FullName)
        try {
            $names = @($za.Entries | ForEach-Object { $_.FullName })
            $txtEntries = $za.Entries | Where-Object { $_.FullName -match '\.(ps1|cmd|bat|txt|md|json)$' }
            $leaks = @()
            foreach ($e in $txtEntries) {
                $sr = New-Object IO.StreamReader($e.Open()); $c = $sr.ReadToEnd(); $sr.Close()
                $h = Find-DevPaths $c
                if ($h.Count) { $leaks += ($e.FullName + ' :: ' + ($h -join ', ')) }
            }
            Check "zip sin dev-path  [$($z.Name)]" ($leaks.Count -eq 0) ($leaks -join "`n")
            Check "zip trae tools/adb.exe  [$($z.Name)]" (@($names | Where-Object { $_ -match '(?i)/tools/adb\.exe$' }).Count -ge 1)
            Check "zip trae uninstall-thirdparty.ps1  [$($z.Name)]" (@($names | Where-Object { $_ -match 'uninstall-thirdparty\.ps1$' }).Count -ge 1)
            if ($isV2) {
                # v2: el wrapper install-thirdparty-v2.ps1 debe estar y resolver adb de tools\.
                $we = $za.Entries | Where-Object { $_.FullName -match 'install-thirdparty-v2\.ps1$' } | Select-Object -First 1
                if ($we) {
                    $sr = New-Object IO.StreamReader($we.Open()); $wc = $sr.ReadToEnd(); $sr.Close()
                    Check "zip v2 wrapper resuelve adb de tools  [$($z.Name)]" ($wc -match 'Resolve-AdbExe')
                } else { Check "zip v2 wrapper presente  [$($z.Name)]" $false 'falta install-thirdparty-v2.ps1' }
            } else {
                # v1: el motor install-thirdparty.ps1 debe estar y, en bundle, apuntar a tools\adb.exe.
                $ee = $za.Entries | Where-Object { $_.FullName -match 'install-thirdparty\.ps1$' -and $_.FullName -notmatch 'install-thirdparty-v2' } | Select-Object -First 1
                if ($ee) {
                    $sr = New-Object IO.StreamReader($ee.Open()); $ec = $sr.ReadToEnd(); $sr.Close()
                    Check "zip v1 motor resuelve adb de tools  [$($z.Name)]" ($ec -match "(?i)tools\\adb\.exe")
                } else { Check "zip v1 motor presente  [$($z.Name)]" $false 'falta install-thirdparty.ps1' }
            }
        } finally { $za.Dispose() }
    }
}

# --- Resumen ----------------------------------------------------------------------
Write-Host ("`n=== Resultado: {0} PASS, {1} FAIL ===" -f $script:pass, $script:fail) -ForegroundColor Cyan
if ($script:fail -gt 0) {
    Write-Host ("FALLARON: {0}" -f ($script:failed -join '; ')) -ForegroundColor Red
    exit 1
}
Write-Host "Todo verde: los paquetes son autocontenidos y portables." -ForegroundColor Green
exit 0
