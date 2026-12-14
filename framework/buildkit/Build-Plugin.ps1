<#
================================================================================
  Build-Plugin.ps1 -- reproducible aarch64 build of an own-framework plugin
                      (DJI Goggles 3, Android 9 / API 28) with the NDK r25c
                      toolchain, the same the stock/ThirdParty binaries were built with.
--------------------------------------------------------------------------------
  Generic build harness for framework/plugins/<name>. It is tooling ONLY: it
  compiles whatever C sources a plugin directory contains into a shared object
  and reports the resulting ELF (class/type), exported dynamic symbols and size.
  It does NOT touch hardware and writes nothing outside the plugin's build/ dir.

  WHY: every own-framework component (loader, IPC, menu/OSD, feature plugins)
  that replaces a ThirdParty file must compile from our own source. This gives all of
  them one reproducible build path instead of hand-typed clang lines.

  USAGE:
    # build framework/plugins/helloworld (needs the pluginloader headers on -IncludeDirs):
    .\framework\buildkit\Build-Plugin.ps1 -Plugin helloworld `
        -IncludeDirs 'D:\path\to\dump\...\system\thirdparty\include'

    # strict build of our own-headers component (once framework/include exists):
    .\framework\buildkit\Build-Plugin.ps1 -Plugin my-loader -Werror -Strip

  Exported symbols and `llvm-nm -u` (undefined) are printed so you can verify the
  .so resolves pluginloader_*/thirdparty_gui_* at runtime (RTLD_DEFAULT) and exports
  only what it should.
================================================================================
#>
[CmdletBinding()]
param(
    # Plugin directory name under framework/plugins/, or an explicit path to it.
    [Parameter(Mandatory = $true)]
    [string]$Plugin,

    # Extra include directories (-I). The plugin dir and framework/include are
    # added automatically when they exist.
    [string[]]$IncludeDirs = @(),

    # Output .so name. Default: runtime.library basename from plugin.json, else lib<plugin>.so
    [string]$OutName = '',

    # Add -Wextra -Werror (strict). Off by default so third-party headers do not block.
    [switch]$Werror,

    # Strip the resulting .so after a successful build.
    [switch]$Strip,

    # NDK root. Default: $env:ANDROID_NDK_HOME / $env:NDK / C:\Android\ndk\android-ndk-r25c
    [string]$Ndk = '',

    # Android API level and ABI (defaults match the goggles: API 28, arm64).
    [int]$Api = 28,
    [string]$Arch = 'aarch64'
)

$ErrorActionPreference = 'Stop'

function Die($msg) { Write-Host "ERROR: $msg" -ForegroundColor Red; exit 1 }
function Say($msg) { Write-Host $msg }

# --- Resolve repo root (two levels up from this script: framework\buildkit\ -> repo) ---
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path

# --- Resolve plugin directory ---
if (Test-Path $Plugin -PathType Container) {
    $PluginDir = (Resolve-Path $Plugin).Path
} else {
    $PluginDir = Join-Path $RepoRoot (Join-Path 'framework\plugins' $Plugin)
    if (-not (Test-Path $PluginDir -PathType Container)) {
        Die "Plugin directory not found: '$Plugin' (looked in framework/plugins/ and as a path)."
    }
}
$PluginName = Split-Path $PluginDir -Leaf
Say "Plugin:   $PluginName"
Say "Source:   $PluginDir"

# --- Resolve NDK and the clang wrapper ---
if (-not $Ndk) {
    if ($env:ANDROID_NDK_HOME) { $Ndk = $env:ANDROID_NDK_HOME }
    elseif ($env:NDK) { $Ndk = $env:NDK }
    else { $Ndk = 'C:\Android\ndk\android-ndk-r25c' }
}
if (-not (Test-Path $Ndk -PathType Container)) { Die "NDK not found at '$Ndk' (set -Ndk or `$env:ANDROID_NDK_HOME)." }

$binDir = Join-Path $Ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
if (-not (Test-Path $binDir -PathType Container)) { Die "NDK toolchain bin not found: $binDir" }

$clang = Join-Path $binDir "$Arch-linux-android$Api-clang.cmd"
if (-not (Test-Path $clang)) { $clang = Join-Path $binDir "$Arch-linux-android$Api-clang" }
if (-not (Test-Path $clang)) { Die "clang wrapper not found for $Arch API $Api in $binDir" }
$llvmNm = Join-Path $binDir 'llvm-nm.exe'
$llvmReadelf = Join-Path $binDir 'llvm-readelf.exe'
$llvmStrip = Join-Path $binDir 'llvm-strip.exe'
Say "NDK:      $Ndk"

# --- Collect C sources (exclude host tests: test_*.c and *_test.c) ---
$sources = Get-ChildItem -Path $PluginDir -Filter '*.c' -File |
    Where-Object { $_.Name -notmatch '^test_' -and $_.Name -notmatch '_test\.c$' } |
    ForEach-Object { $_.FullName }
if (-not $sources) { Die "No buildable .c sources in $PluginDir (test_*.c / *_test.c are excluded)." }
Say ("Sources:  " + (($sources | ForEach-Object { Split-Path $_ -Leaf }) -join ', '))

# --- Output name: -OutName, else plugin.json runtime.library basename, else lib<name>.so ---
if (-not $OutName) {
    $pjPath = Join-Path $PluginDir 'plugin.json'
    if (Test-Path $pjPath) {
        try {
            $pj = Get-Content $pjPath -Raw | ConvertFrom-Json
            if ($pj.runtime -and $pj.runtime.library) { $OutName = Split-Path $pj.runtime.library -Leaf }
        } catch { Say "  (could not parse plugin.json for output name; using default)" }
    }
}
if (-not $OutName) { $OutName = "lib$PluginName.so" }
if ($OutName -notmatch '\.so$') { $OutName = "$OutName.so" }

$buildDir = Join-Path $PluginDir 'build'
if (-not (Test-Path $buildDir)) { New-Item -ItemType Directory -Force -Path $buildDir | Out-Null }
$outPath = Join-Path $buildDir $OutName

# --- Assemble include flags: plugin dir, framework/include, then -IncludeDirs ---
$incFlags = @("-I`"$PluginDir`"")
$fwInclude = Join-Path $RepoRoot 'framework\include'
if (Test-Path $fwInclude) { $incFlags += "-I`"$fwInclude`"" }
foreach ($d in $IncludeDirs) {
    if (-not (Test-Path $d)) { Die "Include dir not found: $d" }
    $incFlags += "-I`"$((Resolve-Path $d).Path)`""
}

# --- Compiler flags (match Frente 3 / helloworld: -shared -fPIC -O2 -Wall -fvisibility=hidden) ---
$cflags = @('-shared', '-fPIC', '-O2', '-Wall', '-fvisibility=hidden')
if ($Werror) { $cflags += @('-Wextra', '-Werror') }

$argList = @()
$argList += $cflags
$argList += $incFlags
$argList += $sources
$argList += @('-o', "`"$outPath`"")

Say ''
Say "Compiling -> $outPath"
Say "  flags: $($cflags -join ' ')"
& $clang @argList
if ($LASTEXITCODE -ne 0) { Die "clang failed (exit $LASTEXITCODE)." }

if ($Strip) { & $llvmStrip $outPath; if ($LASTEXITCODE -ne 0) { Say '  (strip failed; keeping unstripped .so)' } }

# --- Report: ELF header, exported + undefined dynamic symbols, size ---
Say ''
Say "=== BUILT: $outPath ==="
$sz = (Get-Item $outPath).Length
Say ("size: {0} bytes" -f $sz)
if (Test-Path $llvmReadelf) {
    $hdr = & $llvmReadelf -h $outPath 2>$null | Select-String -Pattern 'Class:|Type:|Machine:'
    $hdr | ForEach-Object { Say ("  " + $_.ToString().Trim()) }
}
if (Test-Path $llvmNm) {
    Say 'exported (dynamic) symbols:'
    (& $llvmNm -D --defined-only $outPath 2>$null) | ForEach-Object { Say ("  " + $_) }
    Say 'undefined (resolved at runtime via RTLD_DEFAULT):'
    (& $llvmNm -D -u $outPath 2>$null) | Select-Object -First 40 | ForEach-Object { Say ("  " + $_) }
}
Say ''
Say 'OK.'
