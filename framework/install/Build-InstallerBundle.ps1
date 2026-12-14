<#
.SYNOPSIS
  Packages a portable, self-contained BUNDLE to install ThirdParty Core on a CLEAN
  DJI Goggles 3 (same model/build) from ANY PC, by anyone, without knowing the
  serial or having anything pre-installed.

.DESCRIPTION
  Produces dist\ThirdPartyInstaller-<stamp>.zip with EVERYTHING needed:
    ThirdPartyInstaller\
      INSTALL.cmd             <- launcher: self-elevates to Administrator and runs everything
      install-thirdparty.ps1       <- installer (detects "bundle mode" and uses relative paths)
      tools\
        set-goggles-driver.ps1
        adb.exe + AdbWinApi.dll + AdbWinUsbApi.dll
        toolya.exe
        drivers\winusb\*       <- WinUSB INF for MI_04 (pnputil if the PC lacks it)
        drivers\libusb\*       <- libusb INF for MI_04 (to restore at the end)
        zadig.exe (optional)   <- manual fallback if pnputil fails
      payload\
        thirdparty\...              <- ThirdParty tree ALREADY staged (no secrets/logs/cache)
        vendor\lib64\*.so + thirdparty-gui.json + thirdparty-default.prop.stock
      README.txt

  The thirdparty tree is staged with the SAME logic as the installer (install-thirdparty.ps1
  -StageOnly), so the bundle ships the filtered payload (no bulk.token, device.id,
  logs, cache), ~6 MB instead of the ~295 MB of the raw dump.

  REQUIRES Administrator (pnputil /export-driver exports the INFs from the DriverStore).

.PARAMETER OutDir
  Folder where the .zip is written (defaults to <repo>\dist).

.PARAMETER IncludePlugins
  Includes font-engine and analog-video in the payload (much larger bundle).

.PARAMETER ZadigExe
  Path to zadig.exe to include as the manual driver fallback (optional).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File framework\install\Build-InstallerBundle.ps1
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
$bWantAnalog = [bool]($IncludePlugins -or $IncludeAnalog)
$bWantFont   = [bool]($IncludePlugins -or $IncludeFontEngine)
# Flags passed through to install-thirdparty.ps1 (staging now, and INSTALL.cmd at install time).
$pluginFlags = @()
if ($bWantAnalog) { $pluginFlags += '-IncludeAnalog' }
if ($bWantFont)   { $pluginFlags += '-IncludeFontEngine' }
# Short suffix for the output .zip name so the three variants are distinguishable.
$variantTag = if ($bWantAnalog -and $bWantFont) { 'full' }
              elseif ($bWantAnalog) { 'analog' }
              elseif ($bWantFont)   { 'fontengine' }
              else { 'core' }

$ErrorActionPreference = 'Stop'
function Say  ($m) { Write-Host "[bundle] $m" -ForegroundColor Cyan }
function Ok   ($m) { Write-Host "[bundle][OK] $m" -ForegroundColor Green }
function Warn ($m) { Write-Host "[bundle][WARN] $m" -ForegroundColor Yellow }
function Die  ($m) { Write-Host "[bundle][ABORT] $m" -ForegroundColor Red; exit 1 }

# --- Resolve repo paths ---------------------------------------------------------
if (-not $RepoRoot)  { $RepoRoot  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot) }
if (-not $DumpRoot)  { $DumpRoot  = Join-Path $RepoRoot 'captures\full-dump-20261204-160932\blackbox\blackbox\system\thirdparty' }
if (-not $VendorDir) { $VendorDir = Join-Path $RepoRoot 'captures\full-dump-20261204-160932\vendor' }
if (-not $ToolyaExe) { $ToolyaExe = Join-Path $RepoRoot 'env\toolya\toolya.exe' }
if (-not $AdbDir)    { $AdbDir    = Join-Path $RepoRoot 'env\platform-tools\platform-tools' }
if (-not $OutDir)    { $OutDir    = Join-Path $RepoRoot 'dist' }

$installer = Join-Path $PSScriptRoot 'install-thirdparty.ps1'
$driverPs  = Join-Path $RepoRoot 'capture-kit\set-goggles-driver.ps1'

foreach ($p in @($installer, $driverPs, $ToolyaExe, $DumpRoot, $VendorDir)) {
    if (-not (Test-Path $p)) { Die "Not found: $p" }
}
$adbExe = Join-Path $AdbDir 'adb.exe'
if (-not (Test-Path $adbExe)) { Die "adb.exe not found in: $AdbDir" }

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { Warn 'Not Administrator: pnputil /export-driver may fail. Reopen as Administrator if the INFs are not exported.' }

# --- Work folder ----------------------------------------------------------------
$stamp   = Get-Date -Format 'yyyyMMdd-HHmmss'
$work    = Join-Path $env:TEMP "thirdparty-bundle-$stamp"
$bundle  = Join-Path $work 'ThirdPartyInstaller'
$tools   = Join-Path $bundle 'tools'
$payload = Join-Path $bundle 'payload'
$drvDir  = Join-Path $tools 'drivers'
New-Item -ItemType Directory -Force -Path $bundle, $tools, $payload, $drvDir | Out-Null
Say "Working in: $work"

# --- 1) Payload: stage the thirdparty tree (reuses install-thirdparty -StageOnly) ----------
Say 'Staging the thirdparty tree (same secret-exclusion logic as the installer)...'
$stageThirdParty = Join-Path $payload 'thirdparty'
& powershell -NoProfile -ExecutionPolicy Bypass -File $installer -StageOnly $stageThirdParty -DumpRoot $DumpRoot @pluginFlags
if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $stageThirdParty 'lib\core\components\goggles-ui\libgoggles_ui.so'))) {
    Die "Staging failed (install-thirdparty -StageOnly returned $LASTEXITCODE)."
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

# --- 3) tools: scripts + adb + toolya -------------------------------------------
Copy-Item $installer (Join-Path $bundle 'install-thirdparty.ps1') -Force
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
Ok 'tools: install-thirdparty, set-goggles-driver, adb(+dll), toolya.'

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

# --- 6) INSTALL.cmd (self-elevates + launches) ----------------------------------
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
echo  THIRDPARTY INSTALLER - DJI Goggles 3 (clean goggles, build 38460)
echo ============================================================
echo  Connect A SINGLE pair of goggles via USB, powered on and
echo  freshly rebooted (ADB off). The serial is detected
echo  automatically and you are asked to confirm before anything
echo  is written.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install-thirdparty.ps1" -EnableAdb -SoftReboot -FreeBlackbox__PLUGINS__
echo.
echo ============================================================
echo  Done. Check the result above.
echo ============================================================
pause
'@
# The installer re-stages payload\thirdparty at install time; if the bundle carries the extra
# plugins, INSTALL.cmd must pass -IncludePlugins too, otherwise that re-staging would prune
# font-engine/analog-video (and skip the analog-video provisioning) on the target.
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
echo  THIRDPARTY UNINSTALLER - DJI Goggles 3 (back to stock)
echo ============================================================
echo  Connect the goggles via USB, powered on. This removes ThirdParty
echo  using its own official remover and reboots to stock. You are
echo  asked to type YES before anything is changed.
echo  NOTE: after this, ADB turns OFF (that was ThirdParty's) - normal.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall-thirdparty.ps1"
echo.
echo ============================================================
echo  Done. If asked, power the goggles OFF then ON (DJI gesture:
echo  one short press, then one long press) to finish.
echo ============================================================
pause
'@
    Set-Content -Path (Join-Path $bundle 'UNINSTALL.cmd') -Value $ucmd -Encoding ASCII
    Ok 'UNINSTALL.cmd generated.'
}

# --- 7) README.txt --------------------------------------------------------------
$sizeNote = if ($bWantAnalog -and $bWantFont) { '~111 MB, includes analog-video AND font-engine' }
            elseif ($bWantAnalog) { '~16 MB, includes the analog-video plugin' }
            elseif ($bWantFont)   { '~105 MB, includes the font-engine plugin' }
            else { '~5.8 MB' }
$analogNote = if ($bWantAnalog) { @"

ANALOG VIDEO (analog-video plugin, included in this bundle)
  After the install reboot, select the Analog source in the goggles menu. The
  analog receiver starts immediately: you will see background noise and the
  analog interface even without a transmitter. The installer provisions what the
  receiver needs (enabled marker, a clean durable-state file and a lock file with
  the exact permissions); it copies NO identifier from the source unit.
"@ } else { '' }
$fontNote = if ($bWantFont) { @"

FONT ENGINE (font-engine plugin, included in this bundle)
  After the install reboot, the custom OSD font engine loads automatically. Pick a
  font family from the ThirdParty menu (the catalog has ~26 families). The new font is
  applied over the FPV OSD. The installer provisions the enabled marker, the font
  catalog and the resource cache with the exact permissions; no identifier is copied
  from the source unit.
"@ } else { '' }
$readme = @"
THIRDPARTY - Portable installer for DJI Goggles 3 (CLEAN goggles, firmware build 38460)
==================================================================================

REQUIREMENTS (read first)
  YOU NEED:
    - A Windows 10 or 11 PC (nothing to pre-install; PowerShell is built in, and
      INSTALL.cmd asks for Administrator by itself).
    - DJI Goggles 3 on firmware build 38460. Other builds are refused on purpose
      (ABI safety). Only ONE pair connected by USB, powered on.
    - A USB cable. That is all.
  YOU DO NOT NEED:
    - DJI Assistant 2 (Consumer series) -- NOT required and NOT used. This installer
      talks to the goggles directly with its own bundled adb.exe + toolya.exe.
    - To install any USB driver by hand -- the WinUSB driver is inside this bundle
      (tools\drivers\) and is installed automatically. (Only if that ever fails on
      your PC would you need the free Zadig tool, which is NOT DJI Assistant.)
    - An internet connection -- everything needed is already in this folder.
  This bundle is self-contained: $sizeNote.

WHAT IT DOES (in plain language, so you can see exactly what is touched)
  Installs ThirdParty Core on a factory DJI Goggles 3 (no ThirdParty), without encryption,
  by copying files + one text edit, with root privileges. Step by step:
    1. Verifies these are DJI Goggles 3 on the correct firmware (build 38460).
    2. Enables ADB with root (toolya) and sets SELinux to 'permissive' TEMPORARILY
       (reverts by itself on reboot; it is not permanent).
    3. Copies the ThirdParty files to /blackbox/system/thirdparty ($sizeNote, on the
       DATA partition, not the system partition).
    4. Copies 2 libraries to /vendor/lib64 and ADDS 1 line to /vendor/default.prop
       (ro.boot.json=/vendor/lib64/thirdparty-gui.json) so ThirdParty boots.
    5. Reboots the goggles automatically by software (kernel sysrq). On power-up the
       ThirdParty menu should appear. (If the reboot ever does not take, it asks you to
       power-cycle manually with the DJI gesture.)
  It does NOT touch /system (protected by dm-verity). It does NOT copy secrets from
  the source device (bulk.token, device.id). It is REVERSIBLE (see Rollback below)
  and saves a local backup before writing anything.

  All the code is readable text: open install-thirdparty.ps1 or tools\*.ps1 in Notepad
  to audit every command before running it.
$analogNote$fontNote

POWERING THE GOGGLES OFF / ON (DJI gesture)
  DJI Goggles 3 turn on/off like every DJI product: ONE SHORT press of the power
  button, then ONE LONG press (press and hold). Do that to turn them OFF; repeat
  (short, then long) to turn them ON. A "reboot" = power OFF, then power ON again.

BEFORE YOU START
  - Power the goggles OFF and ON once (DJI gesture above) so they boot clean with
    ADB off. Connect ONLY this one pair by USB.
  - (Requirements are listed at the top of this file.)

HOW TO INSTALL
  1) Unzip this folder wherever you want.
  2) Double-click  INSTALL.cmd  (it will request Administrator privileges: accept).
  3) Follow the screen: ADB is enabled, the serial is detected, and you are asked
     to type 'YES' to confirm before anything is modified. Then it installs and
     reboots the goggles automatically by software.
  4) Keep the USB connected. On power-up, the ThirdParty menu should appear on the goggles
     screen. (Only if the software reboot does not take will it ask you to power the
     goggles OFF and ON with the DJI gesture above.)

IF THE USB DRIVER IS MISSING (new PC)
  The installer installs the WinUSB driver automatically (pnputil, built into
  Windows) from tools\drivers\. This is enough on almost every PC.
  ONLY if pnputil fails on your PC will you need ZADIG (this bundle does NOT ship it):
    1) Download Zadig (free): https://zadig.akeo.ie
    2) Options > List All Devices > pick the DJI MI_04 interface
    3) Install the WinUSB driver > close Zadig > run INSTALL.cmd again
  The installer will show you these same steps if it ever becomes necessary.

UNINSTALL (back to stock)
  Double-click  UNINSTALL.cmd  (requests Administrator). It removes ThirdParty using the
  goggles' own official remover and reboots to stock; type YES to confirm. Works for
  any ThirdParty install, not only one made by this bundle. After it, ADB turns OFF on the
  goggles (that persistence was ThirdParty's) - that is the normal clean-stock state.
  (Advanced: to undo ONLY an install made by this exact bundle using its saved backup,
   you can instead run:  install-thirdparty.ps1 -Serial <SERIAL> -Rollback -BackupDir "backups\thirdparty-<stamp>")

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
# adb.exe in the v2 bundle). Scan every shipped TEXT file for the repo root literal or any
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
# Do NOT use Compress-Archive: it stamps every entry with the file's real mtime, which
# leaks WHEN/where the bundle was built. Build the zip by hand so that every entry gets:
#   - a FIXED timestamp (no build-time signal),
#   - a relative path only (no absolute/user path),
#   - deterministic ordering,
#   - no archive comment / no extra host fields.
# The result is byte-identical run to run for the same inputs.
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$zip = Join-Path $OutDir "wtfosG3-$variantTag.zip"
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
# Get-ChildItem returns the long name; subtracting their lengths then miscounts and injects
# a spurious path segment (it produced 'ThirdPartyInstaller/er/...'). Same fix as the v2 builder.
$fs = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
Push-Location $bundleFull
try {
    $za = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in $entries) {
            # Relative entry name with forward slashes, under the top 'ThirdPartyInstaller/' folder.
            $rel = ((Resolve-Path -LiteralPath $f.FullName -Relative) -replace '^\.\\', '')
            $name = 'ThirdPartyInstaller/' + ($rel -replace '\\', '/')
            $e = $za.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
            $e.LastWriteTime = $fixedTime
            $in = [System.IO.File]::OpenRead($f.FullName)
            try { $out = $e.Open(); try { $in.CopyTo($out) } finally { $out.Dispose() } } finally { $in.Dispose() }
        }
    } finally { $za.Dispose() }
} finally { Pop-Location; $fs.Dispose() }
$zipMB = [math]::Round((Get-Item $zip).Length / 1MB, 1)
# Scrub the NTFS owner so the local file's Properties do not show the builder's name
# (owner is NOT inside the zip and does not travel when shared, but set it generic anyway).
# Requires elevation; if it fails we just warn (the name still never ships inside the zip).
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
