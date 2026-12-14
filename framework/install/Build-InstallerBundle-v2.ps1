<#
.SYNOPSIS
  Packages a portable, self-contained BUNDLE for the FRAMEWORK V2 on a CLEAN
  DJI Goggles 3 (same model/build), from ANY PC, by anyone, without knowing the
  serial or having anything pre-installed. V2 twin of Build-InstallerBundle.ps1.

.DESCRIPTION
  Produces dist\wtfosG3v2-<variant>.zip with EVERYTHING needed:
    wtfosG3v2\
      INSTALL.cmd             <- launcher: self-elevates and runs the V2 wrapper
      install-thirdparty-v2.ps1    <- V2 wrapper (bundle-aware; on-demand post-step)
      install-thirdparty.ps1       <- engine (detects "bundle mode", -SoftReboot)
      uninstall-thirdparty.ps1     <- (if present) official on-device remover driver
      tools\
        set-goggles-driver.ps1
        adb.exe + AdbWinApi.dll + AdbWinUsbApi.dll
        toolya.exe
        drivers\winusb\*       <- WinUSB INF for MI_04
        drivers\libusb\*       <- libusb INF for MI_04 (restored at the end)
      payload\
        thirdparty\...              <- ThirdParty V2 tree ALREADY staged (no secrets/logs/cache)
                                  + the on-demand assets the staging prunes (see below)
        vendor\lib64\*.so + thirdparty-gui.json + thirdparty-default.prop.stock
      README.txt

  DIFFERENCE vs the v1 bundle (the 3 "holes" this closes):
    1. The engine reboots by SOFTWARE automatically: INSTALL.cmd passes -SoftReboot,
       so Phase 5 uses the kernel sysrq hard trigger (the only software reboot that
       works on this G3; SESION_ADB_FRAMEWORK_V2_20261211.md §5.1). No manual
       power-cycle in the normal flow (kept only as a backup note).
    2. V2 model = disabled/on-demand: after the engine install, install-thirdparty-v2.ps1
       removes the enabled/ markers and restores var/state/runtime/<feature> (+ .lock
       0600) from the PAYLOAD (bundle mode), then reboots. For that to work in a
       bundle, this builder ADDS the on-demand assets the engine staging prunes:
         payload\thirdparty\var\state\runtime\{analog-video,font-engine} (+ empty .lock)
       (var/state/font-engine-active, var/state/font-engine-metadata and
        var/state/font-engine.conf are KEPT by the engine staging already; we
        re-copy them from the dump as a belt-and-suspenders and verify presence.)

  REQUIRES Administrator (pnputil /export-driver exports the INFs from the DriverStore).

.PARAMETER OutDir
  Folder where the .zip is written (defaults to <repo>\dist).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File framework\install\Build-InstallerBundle-v2.ps1 -IncludeAnalog -IncludeFontEngine
#>
param(
    [string]$RepoRoot   = '',
    [string]$DumpRoot   = '',
    [string]$VendorDir  = '',
    [string]$ToolyaExe  = '',
    [string]$AdbDir     = '',
    [string]$OutDir     = '',
    [string]$ZadigExe   = '',
    [switch]$IncludePlugins,
    [switch]$IncludeAnalog,
    [switch]$IncludeFontEngine
)

# Which optional plugins this bundle carries. -IncludePlugins = both (alias).
# The "full" V2 bundle = analog-video + font-engine.
$bWantAnalog = [bool]($IncludePlugins -or $IncludeAnalog)
$bWantFont   = [bool]($IncludePlugins -or $IncludeFontEngine)
# Flags passed through to install-thirdparty.ps1 (staging now) and to INSTALL.cmd (install time).
$pluginFlags = @()
if ($bWantAnalog) { $pluginFlags += '-IncludeAnalog' }
if ($bWantFont)   { $pluginFlags += '-IncludeFontEngine' }
# Short suffix for the output .zip name so the variants are distinguishable.
$variantTag = if ($bWantAnalog -and $bWantFont) { 'full' }
              elseif ($bWantAnalog) { 'analog' }
              elseif ($bWantFont)   { 'fontengine' }
              else { 'core' }

$ErrorActionPreference = 'Stop'
function Say  ($m) { Write-Host "[bundle-v2] $m" -ForegroundColor Cyan }
function Ok   ($m) { Write-Host "[bundle-v2][OK] $m" -ForegroundColor Green }
function Warn ($m) { Write-Host "[bundle-v2][WARN] $m" -ForegroundColor Yellow }
function Die  ($m) { Write-Host "[bundle-v2][ABORT] $m" -ForegroundColor Red; exit 1 }

# --- Resolve repo paths (V2 dump by default) ------------------------------------
if (-not $RepoRoot)  { $RepoRoot  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot) }
if (-not $DumpRoot)  { $DumpRoot  = Join-Path $RepoRoot 'captures\framework-V2\blackbox\system\thirdparty' }
if (-not $VendorDir) { $VendorDir = Join-Path $RepoRoot 'captures\framework-V2\vendor' }
if (-not $ToolyaExe) { $ToolyaExe = Join-Path $RepoRoot 'env\toolya\toolya.exe' }
if (-not $AdbDir)    { $AdbDir    = Join-Path $RepoRoot 'env\platform-tools\platform-tools' }
if (-not $OutDir)    { $OutDir    = Join-Path $RepoRoot 'dist' }

$engine   = Join-Path $PSScriptRoot 'install-thirdparty.ps1'
$wrapper  = Join-Path $PSScriptRoot 'install-thirdparty-v2.ps1'
$driverPs = Join-Path $RepoRoot 'capture-kit\set-goggles-driver.ps1'

foreach ($p in @($engine, $wrapper, $driverPs, $ToolyaExe, $DumpRoot, $VendorDir)) {
    if (-not (Test-Path $p)) { Die "Not found: $p" }
}
$adbExe = Join-Path $AdbDir 'adb.exe'
if (-not (Test-Path $adbExe)) { Die "adb.exe not found in: $AdbDir" }

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { Warn 'Not Administrator: pnputil /export-driver may fail. Reopen as Administrator if the INFs are not exported.' }

# --- Work folder ----------------------------------------------------------------
$stamp   = Get-Date -Format 'yyyyMMdd-HHmmss'
$work    = Join-Path $env:TEMP "wtfosg3v2-bundle-$stamp"
$bundle  = Join-Path $work 'wtfosG3v2'
$tools   = Join-Path $bundle 'tools'
$payload = Join-Path $bundle 'payload'
$drvDir  = Join-Path $tools 'drivers'
New-Item -ItemType Directory -Force -Path $bundle, $tools, $payload, $drvDir | Out-Null
Say "Working in: $work"

# --- 1) Payload: stage the thirdparty tree (reuses the ENGINE install-thirdparty -StageOnly) ---
Say 'Staging the thirdparty V2 tree (same secret-exclusion logic as the installer)...'
$stageThirdParty = Join-Path $payload 'thirdparty'
& powershell -NoProfile -ExecutionPolicy Bypass -File $engine -StageOnly $stageThirdParty -DumpRoot $DumpRoot @pluginFlags
if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $stageThirdParty 'lib\core\components\goggles-ui\libgoggles_ui.so'))) {
    Die "Staging failed (install-thirdparty -StageOnly returned $LASTEXITCODE)."
}

# --- 1b) Payload: on-demand assets the engine staging PRUNES but V2 on-demand needs --
# The engine staging deletes var/state/runtime/{analog-video,font-engine} (they are the
# on-demand seeds) and strips every *.lock. install-thirdparty-v2.ps1 (bundle mode) re-pushes
# those seeds from payload\thirdparty; so they must be present in the payload. We copy them
# straight from the V2 dump (8192 B VFR/VRT records, no per-unit identifiers) and create
# an empty <seed>.lock next to each (0600 is applied on the device by the wrapper).
function Copy-OnDemandSeed([string]$feature) {
    $src = Join-Path $DumpRoot "var\state\runtime\$feature"
    if (-not (Test-Path $src)) { Warn "V2 dump has no var/state/runtime/$feature; on-demand will rely on the plugin regenerating it."; return $false }
    $dstDir = Join-Path $stageThirdParty 'var\state\runtime'
    New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
    Copy-Item $src (Join-Path $dstDir $feature) -Force
    # Empty lock placeholder (dump ships a 0-byte <feature>.lock); perms set on device.
    [System.IO.File]::WriteAllBytes((Join-Path $dstDir "$feature.lock"), [byte[]]@())
    $sz = (Get-Item (Join-Path $dstDir $feature)).Length
    Ok "on-demand seed added to payload: var/state/runtime/$feature ($sz B) + empty .lock"
    return $true
}
if ($bWantAnalog) { [void](Copy-OnDemandSeed 'analog-video') }
if ($bWantFont) {
    [void](Copy-OnDemandSeed 'font-engine')
    # font-engine durable assets: the engine staging KEEPS these; re-copy from the dump
    # as a safety net and verify each is present in the payload (document what is not).
    $feAssets = @(
        @{ rel = 'var\state\font-engine.conf';      kind = 'file' },
        @{ rel = 'var\state\font-engine-active';     kind = 'dir'  },
        @{ rel = 'var\state\font-engine-metadata';   kind = 'dir'  }
    )
    foreach ($a in $feAssets) {
        $src = Join-Path $DumpRoot $a.rel
        $dst = Join-Path $stageThirdParty $a.rel
        if (-not (Test-Path $src)) { Warn "V2 dump has no $($a.rel) (not copied)."; continue }
        if ($a.kind -eq 'dir') {
            New-Item -ItemType Directory -Force -Path $dst | Out-Null
            & robocopy $src $dst /E /NFL /NDL /NJH /NJS /NP /R:1 /W:1 | Out-Null
            if ($LASTEXITCODE -ge 8) { Die "robocopy of $($a.rel) failed (code $LASTEXITCODE)." }
            $global:LASTEXITCODE = 0
        } else {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dst) | Out-Null
            Copy-Item $src $dst -Force
        }
        if (Test-Path $dst) { Ok "font-engine asset present in payload: $($a.rel)" } else { Warn "font-engine asset MISSING after copy: $($a.rel)" }
    }
}

# --- 2) Payload: /vendor (2 .so + thirdparty-gui.json + prop.stock) -------------------
$vl = Join-Path $payload 'vendor\lib64'
New-Item -ItemType Directory -Force -Path $vl | Out-Null
$vsrc = Join-Path $VendorDir 'lib64'
foreach ($f in @('thirdparty-gui.json', 'thirdparty-default.prop.stock')) {
    $s = Join-Path $vsrc $f
    if (Test-Path $s) { Copy-Item $s (Join-Path $vl $f) -Force }
}
$soCount = 0
foreach ($prefix in @('libthirdparty-gui-boot-', 'libthirdparty-boot-prep-')) {
    $hits = @(Get-ChildItem (Join-Path $vsrc "$prefix*.so") -ErrorAction SilentlyContinue)
    if ($hits.Count -ne 1) { Die "Expected 1 '$prefix*.so' in $vsrc (found $($hits.Count))." }
    Copy-Item $hits[0].FullName (Join-Path $vl $hits[0].Name) -Force; $soCount++
}
Ok "Vendor payload: $soCount .so + thirdparty-gui.json."

# --- 3) tools: scripts (wrapper + engine) + adb + toolya -------------------------
Copy-Item $wrapper (Join-Path $bundle 'install-thirdparty-v2.ps1') -Force
Copy-Item $engine  (Join-Path $bundle 'install-thirdparty.ps1') -Force
$uninstaller = Join-Path $PSScriptRoot 'uninstall-thirdparty.ps1'
if (Test-Path $uninstaller) { Copy-Item $uninstaller (Join-Path $bundle 'uninstall-thirdparty.ps1') -Force; Ok 'tools: uninstall-thirdparty.ps1 included.' }
else { Warn "uninstall-thirdparty.ps1 not found next to the installer; the bundle will NOT include an uninstaller." }
Copy-Item $driverPs  (Join-Path $tools  'set-goggles-driver.ps1') -Force
Copy-Item $ToolyaExe (Join-Path $tools  'toolya.exe') -Force
Copy-Item $adbExe    (Join-Path $tools  'adb.exe') -Force
foreach ($dll in @('AdbWinApi.dll', 'AdbWinUsbApi.dll')) {
    $d = Join-Path $AdbDir $dll
    if (Test-Path $d) { Copy-Item $d (Join-Path $tools $dll) -Force } else { Warn "Missing $dll next to adb.exe." }
}
Ok 'tools: install-thirdparty-v2, install-thirdparty (engine), set-goggles-driver, adb(+dll), toolya.'

# Privacy: compiled binaries built on a developer PC embed that PC's profile path (e.g. Rust
# panic locations such as C:\Users\<name>\.cargo\registry\...), which leaks the builder's
# Windows user name. Replace every '<drive>:\Users\<name>\' occurrence with a same-length
# placeholder IN PLACE. Latin-1 maps bytes 1:1 to chars, so file size, offsets and string
# lengths stay valid (only diagnostic text changes). Files without matches are not rewritten.
function Remove-BuildUserPaths([string]$Path) {
    $latin1 = [Text.Encoding]::GetEncoding(28591)
    $bytes  = [IO.File]::ReadAllBytes($Path)
    $text   = $latin1.GetString($bytes)
    $names  = @([regex]::Matches($text, '(?i)[A-Z]:\\Users\\([^\\\x00-\x1f"<>|:*?/]{1,64})\\') |
                ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    if ($names.Count -eq 0) { return 0 }
    foreach ($n in $names) {
        $text = [regex]::Replace($text, '(?i)(?<=[A-Z]:\\Users\\)' + [regex]::Escape($n) + '(?=\\)', ('X' * $n.Length))
    }
    $out = $latin1.GetBytes($text)
    if ($out.Length -ne $bytes.Length) { Die "Path sanitizer changed the size of $Path" }
    [IO.File]::WriteAllBytes($Path, $out)
    return $names.Count
}
foreach ($bin in @(Get-ChildItem (Join-Path $tools '*') -Include '*.exe', '*.dll' -File)) {
    $n = Remove-BuildUserPaths $bin.FullName
    if ($n -gt 0) { Ok "Removed embedded build-PC user path(s) from tools\$($bin.Name) ($n distinct name(s), same size)." }
}

# --- 4) tools\drivers: export WinUSB and libusb INFs for MI_04 -------------------
function Export-InfFor([string]$kind, [string]$dest) {
    $pat = if ($kind -eq 'winusb') { '(?i)winusb' } else { 'libusb0_device' }
    $hit = Get-ChildItem C:\Windows\INF\oem*.inf -ErrorAction SilentlyContinue | Where-Object {
        $t = Get-Content $_.FullName -Raw -ErrorAction SilentlyContinue
        ($t -match 'VID_2CA3&PID_0020&MI_04') -and ($t -match $pat)
    } | Select-Object -First 1
    if (-not $hit) { Warn "No '$kind' INF for MI_04 in the DriverStore; the bundle will not include it."; return }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Say "Exporting '$kind' INF ($($hit.Name)) -> drivers\$kind"
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & pnputil.exe /export-driver $hit.Name $dest 2>&1 | ForEach-Object { Write-Host "    $_" } } finally { $ErrorActionPreference = $prev }
    if (-not (Get-ChildItem (Join-Path $dest '*.inf') -ErrorAction SilentlyContinue)) {
        Warn "pnputil did not export the '$kind' INF (not Administrator?). The target PC will have to use Zadig."
    } else { Ok "'$kind' INF included." }
}
Export-InfFor 'winusb' (Join-Path $drvDir 'winusb')
Export-InfFor 'libusb' (Join-Path $drvDir 'libusb')

# --- 5) Zadig (optional, manual fallback) ---------------------------------------
if ($ZadigExe -and (Test-Path $ZadigExe)) {
    Copy-Item $ZadigExe (Join-Path $tools 'zadig.exe') -Force; Ok 'Zadig included as fallback.'
} else {
    Warn 'No Zadig in the bundle (optional). If pnputil is enough, it is not needed. To include it: -ZadigExe <path>.'
}

# --- 6) INSTALL.cmd (self-elevates + launches the V2 wrapper) --------------------
# The wrapper re-stages payload\thirdparty at install time; it must pass the plugin flags
# so that re-staging keeps analog-video/font-engine and provisions them. -SoftReboot
# makes the engine's Phase 5 reboot by software (sysrq); the wrapper also forces it,
# passing it here keeps it explicit and idempotent.
$cmd = @'
@echo off
setlocal
cd /d "%~dp0"
net session >nul 2>&1
if %errorlevel% neq 0 (
  echo Requesting Administrator privileges...
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
echo ============================================================
echo  WTFOS-G3 v2 INSTALLER - DJI Goggles 3 (clean goggles, build 38460)
echo ============================================================
echo  Connect A SINGLE pair of goggles via USB, powered on and
echo  freshly rebooted (ADB off). The serial is detected
echo  automatically and you are asked to confirm before anything
echo  is written. The goggles reboot by SOFTWARE automatically;
echo  no manual power-cycle is needed in the normal flow.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install-thirdparty-v2.ps1" -EnableAdb -SoftReboot__PLUGINS__
echo.
echo ============================================================
echo  Done. Check the result above.
echo ============================================================
pause
'@
$cmd = $cmd.Replace('__PLUGINS__', $(if ($pluginFlags.Count) { ' ' + ($pluginFlags -join ' ') } else { '' }))
Set-Content -Path (Join-Path $bundle 'INSTALL.cmd') -Value $cmd -Encoding ASCII

# --- 6b) UNINSTALL.cmd (self-elevates + drives the official on-device remover) ---
if (Test-Path $uninstaller) {
    $ucmd = @'
@echo off
setlocal
cd /d "%~dp0"
net session >nul 2>&1
if %errorlevel% neq 0 (
  echo Requesting Administrator privileges...
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
echo ============================================================
echo  WTFOS-G3 v2 UNINSTALLER - DJI Goggles 3 (back to stock)
echo ============================================================
echo  Connect the goggles via USB, powered on. This removes the
echo  framework (any variant / any state) and reboots to stock by
echo  SOFTWARE automatically. It also unblocks DJI firmware updates
echo  and sets the USB driver so DJI Assistant 2 sees the goggles.
echo  You are asked to type YES before anything is changed.
echo  NOTE: after this, ADB turns OFF (that was the framework's) - normal.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall-thirdparty.ps1"
echo.
echo ============================================================
echo  Done. If the goggles did not come back, power them OFF then ON
echo  (DJI gesture: one short press, then one long press). Then open
echo  DJI Assistant 2: it should see the goggles and allow updating.
echo ============================================================
pause
'@
    Set-Content -Path (Join-Path $bundle 'UNINSTALL.cmd') -Value $ucmd -Encoding ASCII
    Ok 'UNINSTALL.cmd generated.'
}

# --- 7) README.txt (V2: automatic software reboot) ------------------------------
$sizeNote = if ($bWantAnalog -and $bWantFont) { 'includes analog-video AND font-engine' }
            elseif ($bWantAnalog) { 'includes the analog-video plugin' }
            elseif ($bWantFont)   { 'includes the font-engine plugin' }
            else { 'core only' }
$analogNote = if ($bWantAnalog) { @"

ANALOG VIDEO (analog-video plugin, included in this bundle)
  After the automatic reboot, select the Analog source in the goggles menu. In V2
  the plugin runs on-demand (triggered by the native source selection); the installer
  restores its clean on-demand state (var/state/runtime seed + lock with exact
  permissions) and copies NO identifier from the source unit.
"@ } else { '' }
$fontNote = if ($bWantFont) { @"

FONT ENGINE (font-engine plugin, included in this bundle)
  After the automatic reboot, pick a font family from the menu (the catalog has ~26
  families). In V2 the plugin runs on-demand (triggered by the native font system);
  the installer restores its on-demand state and keeps the font catalog + metadata
  with exact permissions; no identifier is copied from the source unit.
"@ } else { '' }
$readme = @"
WTFOS-G3 v2 - Portable installer for DJI Goggles 3 (CLEAN goggles, firmware build 38460)
========================================================================================

REQUIREMENTS (read first)
  YOU NEED:
    - A Windows 10 or 11 PC (nothing to pre-install; PowerShell is built in, and
      INSTALL.cmd asks for Administrator by itself).
    - DJI Goggles 3 on firmware build 38460. Other builds are refused on purpose
      (ABI safety). Only ONE pair connected by USB, powered on.
    - A USB cable. That is all.
  YOU DO NOT NEED:
    - DJI Assistant 2 -- NOT required and NOT used. This installer talks to the
      goggles directly with its own bundled adb.exe + toolya.exe.
    - To install any USB driver by hand -- the WinUSB driver is inside this bundle
      (tools\drivers\) and is installed automatically. (Only if that ever fails on
      your PC would you need the free Zadig tool, which is NOT DJI Assistant.)
    - An internet connection -- everything needed is already in this folder.
  This bundle is self-contained ($sizeNote).

WHAT IT DOES (in plain language, so you can see exactly what is touched)
  Installs the framework (V2) on a factory DJI Goggles 3, without encryption, by
  copying files + one text edit, with root privileges. Step by step:
    1. Verifies these are DJI Goggles 3 on the correct firmware (build 38460).
    2. Enables ADB with root (toolya) and sets SELinux to 'permissive' TEMPORARILY
       (reverts by itself on reboot; it is not permanent).
    3. Copies the framework files to /blackbox/system/thirdparty (on the DATA partition,
       not the system partition).
    4. Copies 2 libraries to /vendor/lib64 and ADDS 1 line to /vendor/default.prop
       (ro.boot.json=/vendor/lib64/thirdparty-gui.json) so the framework boots.
    5. Reboots the goggles automatically by SOFTWARE (kernel sysrq). ADB comes back
       on its own in ~26 s (the install sets adb.conf persistent=1). On power-up the
       menu should appear.
    6. (V2) Switches the selected feature plugins to their on-demand state and
       reboots once more by software to apply it.
  It does NOT touch /system (protected by dm-verity). It does NOT copy secrets from
  the source device (bulk.token, device.id). It is REVERSIBLE (see Uninstall below)
  and saves a local backup before writing anything.

  All the code is readable text: open install-thirdparty-v2.ps1 / install-thirdparty.ps1 or
  tools\*.ps1 in Notepad to audit every command before running it.
$analogNote$fontNote

HOW TO INSTALL
  1) Unzip this folder wherever you want.
  2) Power the goggles OFF and ON once so they boot clean, then connect ONLY this one
     pair by USB.
  3) Double-click  INSTALL.cmd  (it will request Administrator privileges: accept).
  4) Follow the screen: ADB is enabled, the serial is detected, and you are asked to
     type 'YES' to confirm before anything is modified. Then it installs and reboots
     the goggles automatically by software. On power-up, the menu should appear.

IF THE GOGGLES DO NOT COME BACK (backup only)
  The software reboot (sysrq) is the normal path and ADB returns on its own in ~26 s.
  ONLY if the goggles do not come back after ~60 s, power them OFF and ON with the DJI
  gesture (ONE SHORT press of the power button, then ONE LONG press/hold to turn them
  OFF; repeat short+long to turn them ON), keeping the USB connected. The installer
  continues on its own once it detects the device again.

IF THE USB DRIVER IS MISSING (new PC)
  The installer installs the WinUSB driver automatically (pnputil, built into
  Windows) from tools\drivers\. This is enough on almost every PC.
  ONLY if pnputil fails on your PC will you need ZADIG (this bundle does NOT ship it):
    1) Download Zadig (free): https://zadig.akeo.ie
    2) Options > List All Devices > pick the DJI MI_04 interface
    3) Install the WinUSB driver > close Zadig > run INSTALL.cmd again

UNINSTALL (back to stock, DJI-Assistant-ready)
  Double-click  UNINSTALL.cmd  (requests Administrator). It removes the framework from ANY
  install state (full / analog-only / font-only / partial), restores /vendor, unblocks DJI
  firmware updates (removes the dji_upgrade guard), sets the USB driver back to libusb, and
  reboots to stock by software; type YES to confirm. After it, ADB turns OFF on the goggles
  (that persistence was the framework's) - that is the normal clean-stock state.
  Then open DJI Assistant 2: it should recognize the goggles and allow a firmware update.
  (If the goggles do not come back after ~60 s, power-cycle them with the DJI gesture.)

WARNING
  toolya enables ADB/root on your own DJI Goggles 3 (an unauthorized device
  modification). It may violate DJI's Terms. Use at your own risk, on your own
  hardware only, with no warranty.
"@
Set-Content -Path (Join-Path $bundle 'README.txt') -Value $readme -Encoding UTF8

# --- 8) Privacy guard: the builder's user name must not appear anywhere ---------
# Scans every bundled file as Latin-1 and as UTF-16LE (both byte alignments) for the
# current Windows user name and its 8.3 short form (e.g. from %TEMP%). Aborts on any hit.
$who = @($env:USERNAME)
if ($env:TEMP -match '(?i)\\Users\\([^\\]+)\\') { $who += $Matches[1] }
$who = @($who | Where-Object { $_ -and $_.Length -ge 3 } | Sort-Object -Unique)
$latin1 = [Text.Encoding]::GetEncoding(28591)
$leaks = @()
foreach ($f in @(Get-ChildItem $bundle -Recurse -File)) {
    $b = [IO.File]::ReadAllBytes($f.FullName)
    $views = @($latin1.GetString($b), [Text.Encoding]::Unicode.GetString($b))
    if ($b.Length -gt 1) { $views += [Text.Encoding]::Unicode.GetString($b, 1, $b.Length - 1) }
    foreach ($w in $who) {
        foreach ($v in $views) {
            if ($v.IndexOf($w, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $leaks += "$($f.FullName) [$w]"; break }
        }
    }
}
if ($leaks.Count) { $leaks | ForEach-Object { Write-Host "   $_" }; Die 'The builder user name appears in the bundle (see above). Not shipping it.' }
Ok "Privacy guard: no trace of the builder user name ($($who -join ', ')) in $((Get-ChildItem $bundle -Recurse -File).Count) files."

# --- 8b) Dev-path guard: no absolute developer path may ship in the scripts ------
# The username guard above does NOT catch the repo root itself (e.g. the drive path the
# builder runs from), because that path contains no user name. A single hardcoded dev
# path makes the "self-contained" zip fail on any other PC (that is exactly what broke
# adb.exe). Scan every shipped TEXT file for the repo root literal or any
# '<drive>:\Users\<name>\' path, and ABORT the build on any hit.
$repoRootNorm = $RepoRoot.TrimEnd('\')
$devLeaks = @()
foreach ($f in @(Get-ChildItem $bundle -Recurse -File -Include '*.ps1', '*.cmd', '*.bat', '*.txt', '*.md', '*.json')) {
    $t = Get-Content -LiteralPath $f.FullName -Raw -ErrorAction SilentlyContinue
    if (-not $t) { continue }
    if ($t.IndexOf($repoRootNorm, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $devLeaks += "$($f.FullName) [repo root: $repoRootNorm]" }
    foreach ($m in [regex]::Matches($t, '(?i)[A-Z]:\\Users\\[^\\\r\n]+\\')) { $devLeaks += "$($f.FullName) [$($m.Value)]" }
}
$devLeaks = @($devLeaks | Sort-Object -Unique)
if ($devLeaks.Count) { $devLeaks | ForEach-Object { Write-Host "   $_" }; Die 'An absolute developer path appears in a shipped script (see above). The zip would NOT be self-contained. Fix the source and rebuild.' }
Ok 'Dev-path guard: no absolute developer path in the shipped scripts.'

# --- 9) Compress (metadata-scrubbed, deterministic) -----------------------------
# Build the zip by hand (not Compress-Archive) so every entry gets a FIXED timestamp
# (no build-time signal), a relative path only, deterministic ordering, and no archive
# comment / host fields. Result is byte-identical run to run for the same inputs.
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$zip = Join-Path $OutDir "wtfosG3v2-$variantTag.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Say "Compressing (metadata-scrubbed) -> $zip"
Add-Type -AssemblyName System.IO.Compression | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem | Out-Null
# Fixed epoch for every entry (neutral; matches the ThirdParty files' own 2023-11-14 era).
$fixedTime = New-Object System.DateTimeOffset (2023, 11, 14, 0, 0, 0, [TimeSpan]::Zero)
$bundleFull = (Resolve-Path $bundle).Path.TrimEnd('\')
$entries = @(Get-ChildItem $bundleFull -Recurse -File | Sort-Object { $_.FullName.ToLowerInvariant() })
# Compute each entry name with Resolve-Path -Relative, NOT Substring. %TEMP% is often an
# 8.3 short name (C:\Users\XXXXXX~1\...) and Resolve-Path may keep it short while
# Get-ChildItem returns the long name (C:\Users\<name>\...); subtracting their lengths
# then miscounts and injects a spurious path segment (memory powershell-ruta-relativa-8.3).
$fs = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
Push-Location $bundleFull
try {
    $za = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in $entries) {
            # Relative entry name with forward slashes, under the top 'wtfosG3v2/' folder.
            $rel = ((Resolve-Path -LiteralPath $f.FullName -Relative) -replace '^\.\\', '')
            $name = 'wtfosG3v2/' + ($rel -replace '\\', '/')
            $e = $za.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
            $e.LastWriteTime = $fixedTime
            $in = [System.IO.File]::OpenRead($f.FullName)
            try { $out = $e.Open(); try { $in.CopyTo($out) } finally { $out.Dispose() } } finally { $in.Dispose() }
        }
    } finally { $za.Dispose() }
} finally { Pop-Location; $fs.Dispose() }
$zipMB = [math]::Round((Get-Item $zip).Length / 1MB, 1)
# Scrub the NTFS owner so the local file's Properties do not show the builder's name
# (owner is NOT inside the zip; set it generic anyway). Requires elevation; warn on failure.
try {
    $acl = Get-Acl $zip
    $acl.SetOwner((New-Object System.Security.Principal.SecurityIdentifier 'S-1-5-32-544'))  # BUILTIN\Administrators
    Set-Acl -Path $zip -AclObject $acl
    Ok "NTFS owner set to BUILTIN\Administrators (no personal name on the local file)."
} catch {
    Warn "Could not change NTFS owner (run elevated to scrub it). It is local-only and never ships inside the zip anyway."
}
Ok "Bundle ready: $zip ($zipMB MB) -- entry timestamps normalized to 2023-11-14, deterministic order."
Say "Uncompressed contents in: $bundle (you can delete it; the .zip is the deliverable)."
Write-Host ''
Write-Host "Ship the .zip. Whoever receives it: unzip and double-click INSTALL.cmd." -ForegroundColor Green
