<#
.SYNOPSIS
  Empaqueta un bundle instalable y PORTABLE de nuestros mods propios (loader +
  plugins) para DJI Goggles 3. Herramienta LIBRE: sin TEE, sin cifrado, sin opkg,
  sin instalacion sellada. Produce dist\wtfg3-mods-<stamp>.zip. NO toca ningun device.

.DESCRIPTION
  Compila el loader y los plugins seleccionados a aarch64 (NDK r25c), los ensambla
  con los instaladores (g3_boot_json_install.py, mod_toggle.py), genera INSTALL.md y
  un MANIFEST.sha256, y comprime todo en un zip. El bundle se instala luego en una G3
  YA rooteada y en SELinux Permissive (ver install-thirdparty.ps1 / toolya).

  Capas (ver docs/temas/FRAMEWORK_PROPIO_ARQUITECTURA.md):
    arranque self_lib (ro.boot.json) -> loader -> plugins .so (enabled/ markers).

.PARAMETER Plugins
  Plugins a incluir (carpetas bajo framework/mods/mods/). Default: los 5 base.
.PARAMETER Out
  Carpeta de salida. Default: <repo>/dist (ignorada por git).
.PARAMETER Ndk
  Ruta del NDK. Default: C:\Android\ndk\android-ndk-r25c.
.PARAMETER SkipBuild
  Reutiliza los .so ya compilados en framework/mods/build en vez de recompilar.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File framework/install/Build-ModsBundle.ps1
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File framework/install/Build-ModsBundle.ps1 -Plugins menu-inject,analog-video
#>
[CmdletBinding()]
param(
  [string[]]$Plugins = @('menu-inject','analog-menu','display-hook','input-guard','sdr-view'),
  [string]$Out = '',
  [string]$Ndk = 'C:\Android\ndk\android-ndk-r25c',
  [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Mods     = Join-Path $RepoRoot 'framework\mods'
$BuildDir = Join-Path $Mods 'build'
if (-not $Out) { $Out = Join-Path $RepoRoot 'dist' }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$Stage = Join-Path $Out "staging-wtfg3-mods-$stamp"   # bajo dist/ (repo, NO %TEMP%): evita nombre 8.3

$bin     = Join-Path $Ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
$Clang   = Join-Path $bin 'clang.exe'
$ReadElf = Join-Path $bin 'llvm-readelf.exe'
$Target  = '--target=aarch64-linux-android28'
if (-not (Test-Path $Clang))   { throw "NDK clang no encontrado: $Clang" }
if (-not (Test-Path $ReadElf)) { throw "NDK llvm-readelf no encontrado: $ReadElf" }

New-Item -ItemType Directory -Force -Path $BuildDir,"$Stage\loader","$Stage\mods","$Stage\tools" | Out-Null

function Assert-Aarch64([string]$so) {
  $h = & $ReadElf -h $so 2>$null
  if (-not ($h | Select-String -SimpleMatch 'AArch64')) { throw "NO es aarch64: $so" }
}

# --- loader ---
$loaderSo = Join-Path $BuildDir 'libwtfg3_loader.so'
if (-not $SkipBuild) {
  Write-Host "[build] loader"
  & $Clang $Target -O2 -Wall -Wextra -fPIC -fvisibility=hidden -shared -o $loaderSo (Join-Path $Mods 'loader\loader.c')
  if ($LASTEXITCODE -ne 0) { throw 'loader build fallo' }
}
if (-not (Test-Path $loaderSo)) { throw "falta $loaderSo (compila sin -SkipBuild)" }
Assert-Aarch64 $loaderSo
Copy-Item $loaderSo "$Stage\loader\"

# --- plugins ---
$included = @()
foreach ($p in $Plugins) {
  $dir = Join-Path $Mods "mods\$p"
  if (-not (Test-Path $dir)) { Write-Warning "plugin inexistente: $p (se omite)"; continue }
  $base = ($p -replace '-','_')
  $csrc = Join-Path $dir "$base.c"
  if (-not (Test-Path $csrc)) { Write-Warning "sin fuente $base.c en $p (se omite)"; continue }
  $so = Join-Path $BuildDir "mod_$base.so"
  if (-not $SkipBuild) {
    Write-Host "[build] $p"
    $extra = @(); if ($p -eq 'menu-inject') { $extra = @('-DWTFG3_LOADER') }
    & $Clang $Target -O2 -Wall -Wextra -fPIC -fvisibility=hidden -shared -I $Mods @extra -o $so $csrc
    if ($LASTEXITCODE -ne 0) { throw "plugin build fallo: $p" }
  }
  if (-not (Test-Path $so)) { Write-Warning "falta $so (se omite)"; continue }
  Assert-Aarch64 $so
  Copy-Item $so "$Stage\mods\"
  $mj = Join-Path $dir 'mod.json'
  if (Test-Path $mj) { Copy-Item $mj "$Stage\mods\$base.mod.json" }
  $included += $p
}
if ($included.Count -eq 0) { throw 'ningun plugin incluido' }

# --- instaladores ---
Copy-Item (Join-Path $RepoRoot 'framework\inject\g3_boot_json_install.py') "$Stage\tools\"
Copy-Item (Join-Path $Mods 'host\mod_toggle.py') "$Stage\tools\"

# --- MANIFEST.sha256 (rutas relativas via Resolve-Path -Relative; memoria 8.3) ---
Push-Location $Stage
try {
  $man = Get-ChildItem -Recurse -File | Where-Object { $_.Name -ne 'MANIFEST.sha256' } | ForEach-Object {
    $rel = (Resolve-Path -Relative $_.FullName) -replace '^\.\\',''
    '{0}  {1}  {2}B' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash, $rel, $_.Length
  }
} finally { Pop-Location }
$man | Set-Content -Encoding ascii (Join-Path $Stage 'MANIFEST.sha256')

# --- INSTALL.md (dentro del bundle) ---
$install = @'
# Instalar wtfg3-mods en una DJI Goggles 3 (libre, sin TEE)

Bundle portable: loader + plugins propios. Herramienta libre; NO cifra ni ata al equipo.

## Requisitos (en la gafa, una vez)
- G3 `e3t_zv902`, build `32055` (fw1400) o `38460` (fw1600).
- ADB root encendido (toolya) y **SELinux en Permissive** (`setenforce 0`, o `toolya selinux permissive --yes`;
  confirma con `adb shell getenforce`). En una unidad de fabrica SELinux arranca Enforcing: el instalador
  aborta si no esta Permissive.

## Instalar
```
# 1) loader (arranque self_lib via ro.boot.json)
python tools/g3_boot_json_install.py --dry-run
python tools/g3_boot_json_install.py --install --loader loader/libwtfg3_loader.so --yes --i-own-this-device

# 2) plugins: empuja los .so al directorio de mods y habilitalos
adb shell 'mkdir -p /data/local/tmp/wtfg3/mods'
adb push mods/*.so /data/local/tmp/wtfg3/mods/
python tools/mod_toggle.py --all-on

# 3) reinicia (gesto DJI). El loader carga los plugins habilitados al arrancar.
```

## Desinstalar / revertir
```
python tools/mod_toggle.py --all-off
python tools/g3_boot_json_install.py --revert --yes --i-own-this-device
```
`--revert` restaura `/vendor/default.prop` byte-identico al backup. `/system` nunca se toca.

## Seguridad
- kill-switch: `adb shell 'touch /data/local/tmp/wtfg3/DISABLED'` (el arranque ignora los mods).
- Verifica los binarios con MANIFEST.sha256.
'@
$install | Set-Content -Encoding utf8 (Join-Path $Stage 'INSTALL.md')

# --- zip ---
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$zip = Join-Path $Out "wtfg3-mods-$stamp.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path "$Stage\*" -DestinationPath $zip -Force

Write-Host ''
Write-Host "Bundle:   $zip"
Write-Host "Plugins:  $($included -join ', ')"
Write-Host 'Contenido:'
Push-Location $Stage
try { Get-ChildItem -Recurse -File | ForEach-Object { '  ' + ((Resolve-Path -Relative $_.FullName) -replace '^\.\\','') } | Out-Host }
finally { Pop-Location }
