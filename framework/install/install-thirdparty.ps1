<#
================================================================================
  install-thirdparty.ps1  --  Unified ThirdParty installer (UI Mod and/or FULL Core)
                         on ANOTHER identical DJI Goggles 3 (model zv902 + build 38460).
--------------------------------------------------------------------------------
  Installation is plain file copy + text edit with root. Confirmed on hardware.

  Supersedes install-thirdparty-ui.ps1 (kept as a compatibility pointer to this
  script with -Mode ui).

  SAFETY NOTICE (READ BEFORE RUNNING):
    - This script MODIFIES A PHYSICAL DEVICE (a DJI Goggles 3 headset).
    - Run it ONLY with the EXPLICIT approval of the goggles' owner and ONLY
      after reviewing the -DryRun output (in -DryRun it writes NOT a single byte
      to the goggles or the PC; it only reads properties and prints each command).
    - To avoid touching the main goggles by mistake, -Serial is MANDATORY.
    - Every real (non -DryRun) run asks for an exact 'YES' before writing a single
      byte and ABORTS otherwise (fail-closed, including when stdin is not a console).
      Pass -Yes to confirm non-interactively (deliberate automation only).

  WHY IT USES NO ENCRYPTION OR TEE:
    - The whole install is file copy + text edit using root.
    - It does NOT use the sealed installer or the TEE (/dev/tee0). ThirdParty
      compatibility on the goggles depends on the ABI and hash of DJI's stock
      binaries (same model + same build), NOT on cryptography or the serial.
    - Full evidence in:
        docs/02_CONOCIMIENTO_CONFIRMADO.md §6/§6.1
        docs/temas/RE_BOOT_HOOK_THIRDPARTY.md
        docs/temas/INSTALL_THIRDPARTY_UI_OTRAS_GAFAS.md

  PRECONDITIONS (the script VERIFIES these in Phase 0 and ABORTS if any fails):
    1. adb available (in PATH or in the repo's env/platform-tools) and the device
       with the given -Serial in 'device' state.
    2. Root shell on the target (adb shell id -> uid=0).
       - If the clean goggles do NOT have ADB enabled yet, pass -EnableAdb:
         the script runs PHASE 0A first (switches MI_04 to WinUSB ->
         launches env/toolya/toolya.exe adb --yes -> waits for the device to
         appear in ADB -> asks you to confirm the serial before writing).
       - On clean goggles (no ThirdParty) there is NO watchdog, so ADB stays up for
         the whole install; by installing ThirdParty with etc/adb.conf = persistent=1,
         after the reboot ADB stays PERSISTENT automatically.
    3. Portability gate (same model + same build):
       - ro.product.device / ro.build.product == zv902
       - ro.build.version.incremental         == 38460
       - sha256(/system/bin/dji_glasses)      == source hash (.verified)
       If any does not match, it ABORTS without touching anything.

  OPERATION MODES (-Mode):
    auto (def)  Inspects the goggles (read-only):
                  - If they already have ThirdParty Core + /vendor/lib64/thirdparty-gui.json -> ui
                  - If they are clean goggles (no ThirdParty)                           -> core
    ui          Scenario A: installs/updates ONLY the goggles-ui plugin
                (requires ThirdParty Core already installed). Does NOT touch /vendor or /system.
    core        Scenario B (clean unit): installs full ThirdParty Core
                (/blackbox/system/thirdparty) + the boot hook in /vendor
                (thirdparty-gui.json + 2 boot libraries + SELinux labels + 1 line
                in /vendor/default.prop). Includes goggles-ui.

  WHAT IT INSTALLS IN CORE MODE:
    - By default (closure of the pluginloader-standard meta-package):
        pluginloader-core + goggles-ui + bulk + log-tcp (~5.8 MB, 164 files).
    - Optional feature plugins (pick per plugin):
        -IncludeAnalog      adds analog-video  (~10 MB)  -- the analog VRX source.
        -IncludeFontEngine  adds font-engine   (~99 MB)  -- custom OSD fonts.
        -IncludePlugins     both (back-compat alias).
      Each selected plugin is fully provisioned so it works out of the box:
        * analog-video: var/state/enabled/analog-video marker, a clean (identifier-free)
          durable-state seed etc/plugins/analog-video.state, and etc/plugins/
          analog-video.s2.lock at mode 0600 (receiver-gate of libanalog_loader.so).
        * font-engine: var/state/enabled/font-engine marker, fonts + catalog kept from
          the dump, its VFR stores at mode 0600, and var/cache/resource-io created
          (0700) so font ingestion works.
      Plugins NOT selected are pruned from dji-glasses.list and var/opkg/status.

  WHAT IT ALWAYS EXCLUDES (SO IT DOES NOT SHIP SECRETS OR JUNK FROM THE MAIN UNIT):
    - etc/bulk.token           -> per-device unique secret (the target generates
                                  its own when pluginloader-bulk starts).
    - var/security/device.id   -> per-device unique ID (thirdparty-security creates a
                                  new one using /dev/urandom on the target).
    - var/log/                 -> logs from the main unit (copying them would make
                                  preload-shim.log give a false OK).
    - var/cache/ (100 MB)      -> regenerable cache.
    - var/install/ (82 MB)     -> transient sealed blobs from the other unit.
    - var/originals/ and       -> stock copies and receipts from the source unit;
      var/recovery/               the target regenerates its own on boot.
    - *.lock, bulk.pid, etc.   -> transient runtime state.
    - It DOES install etc/keys/*.pub (PUBLIC Ed25519 keys = trust anchors shipped
      inside pluginloader-core, identical on every unit, NOT secrets) and forces
      etc/adb.conf = persistent=1 so ThirdParty's watchdog does NOT close ADB after the
      target goggles reboot.

  EXACT SUMMARY OF WHAT IT MODIFIES ON THE GOGGLES (core mode):
    + /blackbox/system/thirdparty/**                  (new, clean tree)
    + /vendor/lib64/libthirdparty-gui-boot-<sha>.so   (0644, u:object_r:vendor_file:s0)
    + /vendor/lib64/libthirdparty-boot-prep-<sha>.so  (0644, u:object_r:vendor_file:s0)
    + /vendor/lib64/thirdparty-gui.json               (0644, u:object_r:system_file:s0)
    + /vendor/lib64/thirdparty-default.prop.stock     (in-device backup of the stock)
    ~ /vendor/default.prop                       (+1 line: ro.boot.json=...)
    ~ SELinux -> temporary permissive during the copy (setenforce 0; if the clean
      unit blocks it by policy, toolya selinux permissive --yes is used via
      devmem). It is session-only: after the reboot ThirdParty's boot-prep manages it.

  EXACT SUMMARY OF WHAT IT MODIFIES ON YOUR PC:
    - Creates a temp folder %TEMP%\thirdparty-stage-<stamp> (deleted after installing).
    - Saves a local backup in framework\install\backups\thirdparty-<stamp>\.
    - In Phase 7 (unless you pass -SkipDriver): restores the USB driver of the
      DUML interface (MI_04) to libusb using capture-kit\set-goggles-driver.ps1 so
      DJI Assistant recognizes the goggles again. Requires Administrator ONLY for
      that step; if you run without Admin, it prints the exact command and does not fail.

  SIBLING DOCUMENT (recommended reading):
    docs/temas/INSTALL_THIRDPARTY_UI_OTRAS_GAFAS.md
================================================================================
#>

[CmdletBinding(SupportsShouldProcess = $true)]
param(
    # ADB serial of the TARGET goggles (mandatory unless you use -EnableAdb for
    # clean goggles that do not have ADB enabled yet).
    # Get the serial with: .\env\platform-tools\platform-tools\adb.exe devices
    [string]$Serial = '',

    # Enable root ADB BEFORE starting (for clean goggles without ADB):
    #   1) Switch the PC driver of MI_04 to WinUSB (requires PowerShell as Administrator)
    #   2) Run env\toolya\toolya.exe adb --yes (cmd_id 0x64)
    #   3) Wait for the device to appear in ADB, detect the serial and ask for
    #      explicit confirmation (type 'YES') before modifying anything.
    #   4) Then install ThirdParty with etc/adb.conf = persistent=1 (ADB persists after
    #      reboot) and at the end (Phase 7) restore MI_04 to libusb.
    [switch]$EnableAdb,

    # Path to the toolya.exe binary used by -EnableAdb (built in the repo).
    # Empty by default; resolved in the body relative to $PSScriptRoot (NOT in this
    # param() default: $PSScriptRoot is not reliably populated during param binding
    # across every invocation style, which broke the bundle staging call).
    [string]$ToolyaPath = '',

    # Install mode:
    #   auto = detect whether the target already has Core (pick 'ui') or is clean ('core')
    #   ui   = only install/update goggles-ui (Scenario A, does not touch /vendor)
    #   core = install full ThirdParty Core + /vendor boot hook (Scenario B)
    [ValidateSet('auto', 'ui', 'core')]
    [string]$Mode = 'auto',

    # SOURCE folder of the 'thirdparty' tree extracted from the decrypted dump.
    # The script ONLY READS from here; it never modifies anything under captures\.
    [string]$DumpRoot = '',

    # SOURCE folder of the dump's /vendor (where thirdparty-gui.json and the two
    # libthirdparty-*-boot-*.so libraries come from). Also READ-ONLY.
    [string]$VendorDir = '',

    # Explicit path to adb.exe. If left empty, looks for 'adb' in PATH and if not
    # present uses the adb bundled with the repository (env\platform-tools\...).
    [string]$AdbPath = '',

    # Local folder on your PC where the backup of the target's files is saved
    # BEFORE modifying anything. Needed later if you use -Rollback.
    [string]$BackupDir = '',

    # Local temp folder in %TEMP% where the clean ThirdParty tree is assembled
    # (no secrets, no logs, no cache) before uploading it with adb push.
    [string]$StageDir  = "$env:TEMP\thirdparty-stage-$(Get-Date -Format yyyyMMdd-HHmmss)",

    # By default 'core' mode only installs the minimal functional package
    # (core + goggles-ui + bulk + log-tcp = ~5.8 MB). These switches add the
    # optional feature plugins. -IncludePlugins = both (back-compat alias);
    # -IncludeAnalog = analog-video only (~10 MB); -IncludeFontEngine = font-engine
    # only (~99 MB). Combine the two granular switches for both.
    [switch]$IncludePlugins,
    [switch]$IncludeAnalog,
    [switch]$IncludeFontEngine,

    # Only applies to 'ui' mode:
    #   reboot  = full goggles reboot (confirmed and safe)
    #   service = setprop ctl.restart dji_glasses (faster, unverified)
    # In 'core' mode a full reboot is always mandatory.
    [ValidateSet('reboot', 'service')]
    [string]$RestartMode = 'reboot',

    # Max seconds Phase 6 waits after the reboot polling gui-boot.log until it
    # confirms pluginloaderd and goggles-ui loaded (usually takes ~25-30s).
    [int]$BootWaitSeconds = 45,

    # If set, skips Phase 7 (does not touch the MI_04 USB driver on Windows).
    [switch]$SkipDriver,

    # DUML USB interface on which libusb is restored in Phase 7 (default 04).
    [string]$DriverMi = '04',

    # If /blackbox is low on space, free flight logs + coredumps + crash_log
    # (does NOT touch thirdparty/adb/bootstrap/upgrade) WITHOUT asking. Without this switch
    # the script ASKS; if not authorized and there is no space, it aborts without installing.
    [switch]$FreeBlackbox,

    # Simulation mode: runs ONLY the preflight reads and prints every command it
    # would run, WITHOUT writing anything on the goggles or the PC.
    [switch]$DryRun,

    # Confirms a real (non-DryRun) install non-interactively, bypassing the
    # "Type exactly YES" prompt. The owner has acknowledged they are modifying a
    # PHYSICAL device. WITHOUT this switch, every real run asks for confirmation and
    # ABORTS if it is not an exact YES (fail-closed, also when stdin is not a console).
    [switch]$Yes,

    # Reverts a previous install using the files and markers saved in -BackupDir
    # (you must pass the same -BackupDir as the original install).
    [switch]$Rollback,

    # DANGEROUS: ignores the portability gate if model/build/hash does not match.
    # Leave off unless expressly authorized and aware that the hooks may fail.
    [switch]$IgnoreFingerprintMismatch,

    # Opt-in software reboot (framework V2). On this G3 the ONLY software reboot that
    # actually reboots is the kernel sysrq hard trigger; 'adb reboot' / 'reboot' /
    # 'setprop sys.powerctl reboot' return "success" but do NOT reboot (see
    # docs/temas/SESION_ADB_FRAMEWORK_V2_20261211.md §5.1). With -SoftReboot the
    # reboot helper tries sysrq FIRST and, only if that does not reboot, falls back to
    # the current methods + manual prompt. WITHOUT -SoftReboot the behavior is
    # unchanged (v1 intact): sysrq is never attempted.
    [switch]$SoftReboot,

    # Internal use by the packager (Build-InstallerBundle.ps1): only stages the clean
    # thirdparty tree from -DumpRoot into this folder and exits (touches neither goggles nor
    # PC). This way the bundle ships the payload already filtered with the SAME exclusion logic.
    [string]$StageOnly = ''
)

# On any unexpected error, stop execution immediately instead of continuing half-done.
$ErrorActionPreference = 'Stop'
# UTF-8 for native binary output in Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}

# Which optional feature plugins to install (core mode). -IncludePlugins = both.
$WantAnalog     = [bool]($IncludePlugins -or $IncludeAnalog)
$WantFontEngine = [bool]($IncludePlugins -or $IncludeFontEngine)
$AnyPlugin      = [bool]($WantAnalog -or $WantFontEngine)
# -DryRun is handled by the $DryRun switch in Adb-Write and in the write blocks.
# (Do NOT use a global $WhatIfPreference: it breaks read-only cmdlets like Get-FileHash,
#  which under WhatIf return $null and made Resolve-VendorSo fail with "method on null".)

# ---- BUNDLE mode: if the script runs INSIDE a portable bundle (there are 'payload'
# and 'tools' folders next to it), resolve paths RELATIVE to the bundle instead of to
# the developer repo root. This way it works on any PC/folder without passing flags. Values the
# user passes explicitly (-DumpRoot, etc.) take priority. ----------
$BundleRoot = $PSScriptRoot
$InBundle = (Test-Path (Join-Path $BundleRoot 'payload\thirdparty')) -and (Test-Path (Join-Path $BundleRoot 'tools'))
if ($InBundle) {
    if (-not $PSBoundParameters.ContainsKey('DumpRoot'))   { $DumpRoot   = Join-Path $BundleRoot 'payload\thirdparty' }
    if (-not $PSBoundParameters.ContainsKey('VendorDir'))  { $VendorDir  = Join-Path $BundleRoot 'payload\vendor' }
    if (-not $PSBoundParameters.ContainsKey('ToolyaPath')) { $ToolyaPath = Join-Path $BundleRoot 'tools\toolya.exe' }
    if (-not $PSBoundParameters.ContainsKey('BackupDir'))  { $BackupDir  = Join-Path $BundleRoot "backups\thirdparty-$(Get-Date -Format yyyyMMdd-HHmmss)" }
    if (-not $AdbPath) { $AdbPath = Join-Path $BundleRoot 'tools\adb.exe' }
}

# ---- REPO mode defaults: when NOT in a bundle and the user did not pass them, resolve
# the source/tool/backup paths RELATIVE to this script ($PSScriptRoot is reliably set
# here in the body; using it in a param() default is not portable and broke staging).
# Bundle mode and explicit -DumpRoot/-VendorDir/... already set these above, so the
# '-not' guards leave those untouched. No absolute developer path is hardcoded anywhere.
if (-not $ToolyaPath) { $ToolyaPath = Join-Path $PSScriptRoot '..\..\env\toolya\toolya.exe' }
if (-not $DumpRoot)   { $DumpRoot   = Join-Path $PSScriptRoot '..\..\captures\full-dump-20261204-160932\blackbox\blackbox\system\thirdparty' }
if (-not $VendorDir)  { $VendorDir  = Join-Path $PSScriptRoot '..\..\captures\full-dump-20261204-160932\vendor' }
if (-not $BackupDir)  { $BackupDir  = Join-Path $PSScriptRoot "backups\thirdparty-$(Get-Date -Format yyyyMMdd-HHmmss)" }

# Safety: always require -Serial, except with -EnableAdb (clean goggles without ADB) or -StageOnly (packaging).
if (-not $Serial -and -not $EnableAdb -and -not $StageOnly) {
    Write-Host '[thirdparty][ABORT] You must pass -Serial <SERIAL> (or use -EnableAdb for clean goggles without ADB enabled).' -ForegroundColor Red
    exit 1
}
if ($Rollback -and -not $Serial) {
    Write-Host '[thirdparty][ABORT] With -Rollback you must pass -Serial <SERIAL> explicitly.' -ForegroundColor Red
    exit 1
}
$serialAutoDetected = $false

# ---- Locate the adb.exe binary --------------------------------------------------
if (-not $AdbPath) {
    $c = Get-Command adb -ErrorAction SilentlyContinue
    if ($c) { $AdbPath = $c.Source }
    else {
        # Ultimo recurso PORTABLE: el adb del repo, relativo a este script
        # (nunca una ruta absoluta del repo de desarrollo, que rompe en otro PC/carpeta).
        $repoAdb = Join-Path $PSScriptRoot '..\..\env\platform-tools\platform-tools\adb.exe'
        if (Test-Path $repoAdb) { $AdbPath = (Resolve-Path $repoAdb).Path }
    }
}
if (-not (Test-Path $AdbPath)) {
    Write-Host "[thirdparty][ABORT] adb not found: $AdbPath (use -AdbPath)." -ForegroundColor Red
    exit 1
}

# ---- Canonical paths inside the goggles (PLUGINLOADER_PREFIX prefix) ----------
$THIRDPARTY         = '/blackbox/system/thirdparty'                             # ThirdParty root on the persistent /blackbox partition
$THIRDPARTY_PARENT  = '/blackbox/system'                                   # Parent directory where adb push drops 'thirdparty/'
$DEST_LIB      = "$THIRDPARTY/lib/core/components/goggles-ui/libgoggles_ui.so"  # Main UI plugin (preload in dji_glasses)
$DEST_SHARE    = "$THIRDPARTY/share/core/components/goggles-ui"            # goggles-ui manifests, plan and graphic resources
$DEST_THEME    = "$THIRDPARTY/etc/native-ui-theme.json"                    # Color/dimension theme of the ThirdParty menu
$DEST_PIPCAM   = "$THIRDPARTY/bin/thirdparty-pip-camera"                        # PiP CLI utility shipped in pluginloader-goggles-ui
$PRELOAD_LIST  = "$THIRDPARTY/run/preload/dji-glasses.list"                # List of .so the shim injects into dji_glasses
$ENABLED_MARK  = "$THIRDPARTY/var/state/enabled/goggles-ui"                # Enabled-component marker for lifecycle
$LIFECYCLE     = "$THIRDPARTY/libexec/pluginloader-lifecycle"              # ThirdParty script that manages enable/refresh/reconcile
$GUI_FILES     = "$THIRDPARTY/libexec/thirdparty-gui-files"                     # Official ThirdParty ELF helper to validate the /vendor hook
$PLCTL         = "$THIRDPARTY/bin/pluginloaderctl"                         # CLI to query the pluginloaderd daemon
$SHIM_LOG      = "$THIRDPARTY/var/log/preload-shim.log"                    # Log written by libpluginloader-shim when loading plugins
$GUI_BOOT_LOG  = "$THIRDPARTY/var/log/gui-boot.log"                        # Step-by-step ThirdParty boot log (phase=begin..complete)
$BULK_TOKEN    = "$THIRDPARTY/etc/bulk.token"                              # Per-device secret (NEVER copied; the target creates it)
$DEVICE_ID     = "$THIRDPARTY/var/security/device.id"                      # Per-device unique ID (NEVER copied; thirdparty-security creates it)
$VERIFIED_SRC  = Join-Path $DumpRoot 'run/services/dji_glasses.verified'  # SHA-256 hash of the source /system/bin/dji_glasses

# ---- /vendor boot-hook paths (only touched in core mode) --------
$VENDOR_LIB64  = '/vendor/lib64'
$VENDOR_PROP   = '/vendor/default.prop'                               # Vendor properties; 1 line ro.boot.json is added here
$PROP_STOCK    = "$VENDOR_LIB64/thirdparty-default.prop.stock"             # Stock copy of /vendor/default.prop (thirdparty-gui-files convention)
$BOOT_JSON     = "$VENDOR_LIB64/thirdparty-gui.json"                       # Copy of /system/etc/dji.json + self_lib (line 657)
$SHIM_TARGET   = "$VENDOR_LIB64/libpluginloader-shim.so"              # Shim bind-mount point (created by shim-manager at boot)
$ROBOOT_LINE   = 'ro.boot.json=/vendor/lib64/thirdparty-gui.json'          # The single line ThirdParty adds to /vendor/default.prop

# ---- Local paths on the PC (repo or bundle) -------------------------------------
if ($InBundle) {
    $DriverScript = Join-Path $BundleRoot 'tools\set-goggles-driver.ps1'
} else {
    $RepoRoot     = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
    $DriverScript = Join-Path $RepoRoot 'capture-kit\set-goggles-driver.ps1'
}

# ================================================================================
# Output, ADB and validation helpers
# ================================================================================
function Ts    { Get-Date -Format 'HH:mm:ss' }
function Say   ($m) { Write-Host "[$(Ts)][thirdparty] $m" }
function Ok    ($m) { Write-Host "[$(Ts)][thirdparty][OK] $m" -ForegroundColor Green }
function Warn  ($m) { Write-Host "[$(Ts)][thirdparty][WARN] $m" -ForegroundColor Yellow }
function Die   ($m) { Write-Host "[$(Ts)][thirdparty][ABORT] $m" -ForegroundColor Red; exit 1 }
function Phase ($n, $t) {
    Write-Host ''
    Write-Host "================ [$(Ts)] PHASE $n : $t ================" -ForegroundColor Cyan
}

# Returns the list of serials currently in 'device' state per adb devices.
# PowerShell 5.1 note: adb writes informational messages to stderr (e.g. "daemon started"
# or pull/push progress). With $ErrorActionPreference='Stop' and '2>&1', PS 5.1 turns them
# into NativeCommandError even when the exit code is 0; that is why it is wrapped with
# 'Continue' and $LASTEXITCODE is checked explicitly.
function Get-AdbOnlineSerials {
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $lines = & $AdbPath devices 2>&1 } finally { $ErrorActionPreference = $prev }
    $res = @()
    foreach ($l in $lines) {
        $txt = "$l"
        if ($txt -match '^(\S+)\s+device\s*$') { $res += $Matches[1] }
    }
    return $res
}

# Adb-Read: runs a READ-ONLY ADB command (getprop/id/sha256 queries, file existence,
# log reads). It also runs under -DryRun so the preflight validates the real device
# before simulating the write commands.
# When $script:AdbTimeoutSec > 0 the command runs in a background job and is abandoned
# if it exceeds the budget (returns ''). This matters in Phase 6: right after the ThirdParty
# reboot, thirdparty-device-access re-applies sys.usb.config=...,adb which RESETS the USB/ADB
# transport; an 'adb shell' in flight at that moment can block forever. The timeout keeps
# the verification (and the whole installer) from hanging. Fast phases keep $AdbTimeoutSec=0.
$script:AdbTimeoutSec = 0
function Adb-Read {
    param([string[]]$A)
    if ($script:AdbTimeoutSec -le 0) {
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try { $out = & $AdbPath -s $Serial @A 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $prev }
        return ($out -join "`n")
    }
    $j = Start-Job -ScriptBlock {
        param($adb, $ser, $a)
        $ErrorActionPreference = 'Continue'
        $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
        $OutputEncoding = $_utf8NoBom
        try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
        (& $adb -s $ser @a 2>&1 | ForEach-Object { "$_" }) -join "`n"
    } -ArgumentList $AdbPath, $Serial, $A
    if (Wait-Job $j -Timeout $script:AdbTimeoutSec) {
        $r = Receive-Job $j; Remove-Job $j -Force -ErrorAction SilentlyContinue
        return (($r -join "`n"))
    }
    Stop-Job $j -ErrorAction SilentlyContinue; Remove-Job $j -Force -ErrorAction SilentlyContinue
    return ''
}

# Adb-Write: runs an ADB command that WRITES or REBOOTS (push, mutating shell,
# reboot, backup pull).
# - Respects -DryRun / -WhatIf: under -DryRun it runs NOTHING, only prints the command.
# - When it does run, it shows the output LIVE line by line (unbuffered) so you see
#   the real progress of adb push and of each step.
# - If adb returns a non-zero code, it aborts immediately (avoiding PS 5.1 false
#   errors from adb pull/push informational messages on stderr).
function Adb-Write {
    param([string[]]$A, [string]$What)
    if (-not $DryRun) {
        Say "-> $What"
        Say "   adb -s $Serial $($A -join ' ')"
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try {
            & $AdbPath -s $Serial @A 2>&1 | ForEach-Object { Write-Host "   $_" }
            $rc = $LASTEXITCODE
        } finally {
            $ErrorActionPreference = $prev
        }
        if ($rc -ne 0) { Die "adb failed (exit $rc) at: $What" }
    } else {
        Say "(dry-run) adb -s $Serial $($A -join ' ')   # $What"
    }
}

# Waits for the device to reconnect over ADB (tolerant of stderr in PS 5.1).
function Adb-WaitDevice {
    # Waits for the device to return to 'device' after a reboot, WITH A TIMEOUT.
    # We do NOT use 'adb wait-for-device' because it blocks forever: on a clean unit
    # ADB only reappears if ThirdParty booted and its watchdog re-enabled it
    # (adb.conf=persistent=1); if the boot failed, it would hang the script. Returns
    # $true if it reconnected in time, $false otherwise (the caller decides how to proceed).
    param([int]$TimeoutSec = 150)
    $t = Get-Date
    while (((Get-Date) - $t).TotalSeconds -lt $TimeoutSec) {
        Start-Sleep -Seconds 3
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try { $st = (& $AdbPath -s $Serial get-state 2>$null) -join '' } finally { $ErrorActionPreference = $prev }
        if ($st -match 'device') { return $true }
    }
    return $false
}

# Device uptime in seconds (read-only); -1 if it does not respond / is offline.
function Dev-Uptime {
    $o = (Adb-Read @('shell', 'cat /proc/uptime 2>/dev/null')).Trim()
    if ($o -match '^([0-9]+)') { return [int]$Matches[1] }
    return -1
}

# True if the device rebooted relative to $before: ADB dropped (-1) or uptime decreased.
function Test-Rebooted ($before) {
    $u = Dev-Uptime
    if ($u -lt 0) { return $true }
    if ($before -ge 0 -and $u -lt $before) { return $true }
    return $false
}

# ROBUST reboot. CONFIRMED on hardware (2026-12-05): on some G3 units SOFTWARE reboot
# is VETOED -- 'adb reboot' gives "reboot,adb failed"; 'reboot' via shell prints
# "Success" but does NOT reboot (uptime keeps climbing); 'setprop sys.powerctl reboot'
# gives "failed to set property". This helper tries the 3 methods and, if NONE reboots,
# asks for a PHYSICAL reboot and waits to detect it (by ADB drop or uptime reset). This
# way the installer neither hangs nor gives a false OK thinking it rebooted. Returns
# $true if the reboot was confirmed, $false otherwise (timeout).
function Invoke-DeviceReboot {
    if ($DryRun) { Say '(dry-run) reboot skipped.'; return $true }
    $before = Dev-Uptime
    Say ("Current uptime: {0}s. Attempting software reboot..." -f $before)
    # -SoftReboot (opt-in, framework V2): the ONLY software reboot that works on this G3 is
    # the kernel sysrq hard trigger. The 3 methods below ('adb reboot', 'reboot',
    # 'setprop sys.powerctl reboot') return "success" but do NOT reboot (uptime keeps
    # climbing) -- confirmed in docs/temas/SESION_ADB_FRAMEWORK_V2_20261211.md §5.1. sysrq
    # needs root + SELinux permissive (both present during install) and ADB returns on its
    # own in ~26 s via adb.conf persistent=1. If sysrq does NOT reboot, we fall through to
    # the standard methods + manual prompt. When -SoftReboot is absent this block is skipped
    # and the behavior is byte-identical to v1 (sysrq is never attempted).
    if ($SoftReboot) {
        Say 'SoftReboot: trying kernel sysrq hard reboot first (SESION_ADB_FRAMEWORK_V2_20261211.md §5.1)...'
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try { & $AdbPath -s $Serial shell 'echo 1 > /proc/sys/kernel/sysrq ; sync ; sync ; echo b > /proc/sysrq-trigger' 2>&1 | ForEach-Object { Write-Host "   [sysrq] $_" } } catch {} finally { $ErrorActionPreference = $prev }
        Start-Sleep -Seconds 5
        if (Test-Rebooted $before) { Ok 'Reboot triggered by sysrq hard (SoftReboot).'; return $true }
        Warn 'sysrq hard did not reboot yet; falling back to the standard methods...'
    }
    $methods = @(
        @{ d = 'adb reboot';                  a = @('reboot') },
        @{ d = 'adb shell reboot';            a = @('shell', 'reboot') },
        @{ d = 'setprop sys.powerctl reboot'; a = @('shell', 'setprop sys.powerctl reboot') }
    )
    foreach ($m in $methods) {
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try { & $AdbPath -s $Serial @($m.a) 2>&1 | ForEach-Object { Write-Host "   [$($m.d)] $_" } } catch {} finally { $ErrorActionPreference = $prev }
        Start-Sleep -Seconds 5
        if (Test-Rebooted $before) { Ok "Reboot triggered by '$($m.d)'."; return $true }
        Warn "'$($m.d)' did not reboot (uptime still climbing). Trying next method..."
    }
    Warn ''
    Warn '================= MANUAL ACTION REQUIRED ================='
    Warn 'Software reboot is vetoed on these goggles. Power-cycle them'
    Warn 'with the DJI power button gesture: one short press, then one'
    Warn 'long press (press and hold) to turn them OFF; repeat (short,'
    Warn 'then long) to turn them back ON. KEEP THEM CONNECTED via USB.'
    Warn 'The installer will continue on its own once it detects it.'
    Warn '========================================================='
    Say  'Waiting for the physical reboot (up to 180s)...'
    $t = Get-Date
    while (((Get-Date) - $t).TotalSeconds -lt 180) {
        Start-Sleep -Seconds 3
        if (Test-Rebooted $before) { Ok 'Physical reboot detected.'; return $true }
    }
    Warn 'Reboot not detected within 180s; continuing, but check the goggles screen.'
    return $false
}

# Computes the SHA-256 of a file inside the goggles (read-only).
function Dev-Sha256 ($path) {
    $o = Adb-Read @('shell', "sha256sum '$path' 2>/dev/null || toybox sha256sum '$path' 2>/dev/null")
    if ($o -match '([0-9a-f]{64})') { return $Matches[1] }
    return $null
}

# Checks whether a path exists inside the goggles (read-only).
function Dev-Exists ($path) { return ((Adb-Read @('shell', "[ -e '$path' ] && echo YES || echo NO")).Trim() -eq 'YES') }

# Reads an Android property with getprop inside the goggles (read-only).
function Dev-Getprop ($prop) { return (Adb-Read @('shell', "getprop $prop")).Trim() }

# Returns the SELinux state on the goggles: 'Enforcing' / 'Permissive' (read-only).
function Dev-Getenforce { return (Adb-Read @('shell', 'getenforce 2>/dev/null')).Trim() }

# Ensures the PC's MI_$DriverMi is on WinUSB (the backend toolya.exe uses).
# Required for ANY toolya operation (adb --yes, selinux permissive). It is
# idempotent: if already on WinUSB, set-goggles-driver does no harm. Requires
# Administrator; if not elevated, it warns with the exact command and returns $false.
function Ensure-WinUsb {
    if ($SkipDriver) { return $false }
    if (-not (Test-Path $DriverScript)) { Warn "Cannot find $DriverScript to set MI_$DriverMi to WinUSB."; return $false }
    $isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $isAdmin) {
        Warn "Administrator required to set MI_$DriverMi to WinUSB (toolya needs it). Run it separately and retry:"
        Write-Host "    powershell -ExecutionPolicy Bypass -File `"$DriverScript`" -Driver winusb -Mi $DriverMi" -ForegroundColor Green
        return $false
    }
    Say "Setting MI_$DriverMi to WinUSB (for toolya)..."
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & powershell -ExecutionPolicy Bypass -File $DriverScript -Driver winusb -Mi $DriverMi 2>&1 | ForEach-Object { Write-Host "   $_" }; $rc = $LASTEXITCODE } finally { $ErrorActionPreference = $prev }
    # Exit codes of set-goggles-driver.ps1: 0 = WinUSB applied or already correct; 2 = the INF
    # could not be found/installed (bundled driver is self-signed and not trusted on THIS PC ->
    # Zadig needed); 3 = UpdateDriver failed (device not connected / other).
    if ($rc -eq 0) { Ok "MI_$DriverMi on WinUSB." } else { Warn "set-goggles-driver winusb returned $rc." }
    return $rc
}

# Restores the PC's MI_$DriverMi back to libusb (the backend DJI Assistant uses). If it
# was switched to WinUSB to run toolya, DJI Assistant does not recognize the goggles
# until it is reverted. Idempotent; respects -SkipDriver and -DryRun. If not elevated,
# it prints the exact command to run elevated later. Used by Phase 7 and -Rollback.
function Restore-PcDriver {
    $drvCmd = "powershell -ExecutionPolicy Bypass -File `"$DriverScript`" -Driver libusb -Mi $DriverMi"
    if ($SkipDriver) { Say '(-SkipDriver) driver not touched.'; return }
    if (-not (Test-Path $DriverScript)) { Warn "Cannot find $DriverScript; skipping the driver step."; return }
    if ($DryRun) { Say "(dry-run) would run: $drvCmd"; return }
    $isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $isAdmin) {
        Warn 'No Administrator privileges: cannot change the driver automatically.'
        Say  'Run this in an Administrator PowerShell so DJI Assistant recognizes the goggles:'
        Write-Host "    $drvCmd" -ForegroundColor Green
        return
    }
    $prevD = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & powershell -ExecutionPolicy Bypass -File $DriverScript -Driver libusb -Mi $DriverMi 2>&1 | ForEach-Object { Write-Host "   $_" }; $drc = $LASTEXITCODE } finally { $ErrorActionPreference = $prevD }
    if ($drc -ne 0) { Warn "set-goggles-driver.ps1 finished with code $drc (already on libusb or goggles disconnected?)." }
    else { Ok "Driver MI_$DriverMi restored to libusb." }
}

# Ensures SELinux Permissive on the goggles (required to write /vendor and /blackbox on
# a CLEAN unit, where SELinux boots Enforcing).
#   1) Tries 'setenforce 0' over adb (works if the adb root domain allows it).
#   2) If still Enforcing, uses toolya (devmem) which WRITES selinux_state directly,
#      bypassing policy. Requires MI_$DriverMi on WinUSB (-EnableAdb sets it).
# It is session-only: on reboot, ThirdParty's boot-prep sets it permissive again.
# With -Mandatory it aborts if it cannot (toolya says: "Cannot write to /vendor
# without SELinux permissive"); without it, it only warns (for best-effort rollback).
function Set-Permissive {
    param([switch]$Mandatory)
    if ($DryRun) { Say '(dry-run) would set SELinux permissive (setenforce 0; if not, toolya selinux permissive --yes)'; return }
    $cur = Dev-Getenforce
    if ($cur -eq 'Permissive') { Ok 'SELinux is already Permissive'; return }
    Say "SELinux is '$cur'; trying setenforce 0 over adb..."
    Adb-Read @('shell', 'setenforce 0 2>/dev/null') | Out-Null
    if ((Dev-Getenforce) -eq 'Permissive') { Ok 'SELinux -> Permissive (setenforce 0)'; return }
    # setenforce blocked by policy (typical on a clean unit): fall back to toolya/devmem.
    if (Test-Path $ToolyaPath) {
        # KEY (discovered on the clean 2nd G3; see SESION_GAFAS_20261204 Paso 20):
        # 'toolya selinux' does NOT talk over DUML/MI_$DriverMi, but over the ADB INTERFACE.
        #   - It needs ADB ON. With ADB off toolya says: "cannot find USB devices matching
        #     the signature of an ADB device". By this phase ADB is already active
        #     (guaranteed by preflight / Phase 0A), so we are fine.
        #   - The Windows adb server keeps the handle of that interface OPEN; it must be
        #     released with 'adb kill-server' BEFORE toolya or it gives "Access denied
        #     (insufficient permissions)". The next adb command restarts the server by itself.
        # (That is why the driver is NOT touched here: MI_$DriverMi/DUML is for 'toolya adb', not this.)
        Say 'setenforce 0 was not enough; releasing the adb handle (kill-server) and using toolya selinux permissive --yes...'
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        try {
            & $AdbPath kill-server 2>&1 | ForEach-Object { Write-Host "   $_" }
            Start-Sleep -Milliseconds 500
            & $ToolyaPath selinux permissive --yes 2>&1 | ForEach-Object { Write-Host "   $_" }
        } finally { $ErrorActionPreference = $prev }
        # After 'kill-server' the adb daemon is dead: we must wait for it to restart and
        # RECONNECT the device BEFORE verifying. Otherwise the first getenforce runs with
        # the server down and returns empty -> false negative (even though toolya ALREADY
        # set permissive). We wait for reconnection + retry.
        [void](Adb-WaitDevice -TimeoutSec 30)
        $gf = ''
        for ($i = 0; $i -lt 6; $i++) { $gf = Dev-Getenforce; if ($gf) { break }; Start-Sleep -Seconds 1 }
        if ($gf -eq 'Permissive') { Ok 'SELinux -> Permissive (toolya via ADB interface + kill-server)'; return }
    } else { Warn "toolya.exe not found at $ToolyaPath for the devmem method." }
    $msg = "Could not set SELinux to Permissive (still '$(Dev-Getenforce)'). Without this /vendor CANNOT be written. Make sure ADB is ON and retry; by hand: adb kill-server; `"$ToolyaPath`" selinux permissive --yes."
    if ($Mandatory) { Die $msg } else { Warn $msg }
}

# Reads the available KB on /blackbox (toybox df -k; parses Available = the third-from-last
# column, robust even if the device name wraps the line).
function Get-BlackboxAvailKB {
    $line = (Adb-Read @('shell', 'df -k /blackbox 2>/dev/null | tail -1')).Trim()
    $cols = @($line -split '\s+')
    if ($cols.Count -lt 4) { return $null }
    $kb = 0
    if ([int64]::TryParse($cols[$cols.Count - 3], [ref]$kb)) { return $kb }
    return $null
}

# Ensures enough space on /blackbox BEFORE writing. /blackbox fills up with flight
# logs/coredumps up to 100% and then writes (including the persistence etc/adb.conf)
# fail with ENOSPC (see the blackbox-full memory).
# If space is short: it offers to delete ONLY disposable data (flight/coredump/crash_log,
# NEVER thirdparty/adb/bootstrap/upgrade). With -FreeBlackbox it does so without asking; if
# not authorized and still short, it ABORTS without installing.
function Ensure-BlackboxSpace {
    param([int]$NeedMB)
    $marginMB = 20
    $needKB = ($NeedMB + $marginMB) * 1024
    $availKB = Get-BlackboxAvailKB
    if ($null -eq $availKB) { Warn 'Could not read df of /blackbox; skipping the space check.'; return }
    Say ("/blackbox: {0} MB free (need ~{1} MB = {2} for the tree + {3} margin)" -f [math]::Round($availKB / 1024), ($NeedMB + $marginMB), $NeedMB, $marginMB)
    if ($availKB -ge $needKB) { Ok 'Enough space on /blackbox.'; return }

    Warn "Low space on /blackbox to install safely."
    $usage = Adb-Read @('shell', 'du -sh /blackbox/flight[0-9]* /blackbox/flight_record /blackbox/system/coredump /blackbox/system/crash_log 2>/dev/null')
    if ($usage.Trim()) { Say 'Disposable (flight logs / coredumps / crash_log):'; $usage -split "`n" | ForEach-Object { if ($_.Trim()) { Write-Host "    $_" -ForegroundColor DarkGray } } }
    # Safe deletion (same set as capture-kit/free-and-persist.ps1): does NOT touch thirdparty/adb/bootstrap/upgrade.
    $rm = 'rm -rf /blackbox/flight[0-9]* /blackbox/flight_record /blackbox/system/coredump/* /blackbox/system/crash_log/*'
    if ($DryRun) { Say "(dry-run) if space were short, would free: adb shell $rm"; return }

    $doFree = [bool]$FreeBlackbox
    if (-not $doFree) {
        $ans = Read-Host "  Delete flight logs + coredumps + crash_log to free space? (does NOT touch thirdparty/adb/bootstrap/upgrade) Type YES"
        $doFree = ($ans -eq 'YES')
    }
    if (-not $doFree) { Die 'Insufficient space on /blackbox and freeing was not authorized. Aborted without installing anything.' }

    Adb-Write @('shell', $rm) 'free /blackbox (flight/coredump/crash_log)'
    Adb-Write @('shell', 'sync') 'sync'
    $availKB2 = Get-BlackboxAvailKB
    Say ("After freeing: {0} MB free" -f [math]::Round(($availKB2 / 1024)))
    if ($null -eq $availKB2 -or $availKB2 -lt $needKB) { Die "Even after cleanup there is not enough space on /blackbox. Aborted without installing." }
    Ok 'Freed enough space; continuing.'
}

# Locates exactly 1 '<prefix>*.so' library in $VendorDir\lib64 and verifies its
# integrity: ThirdParty names these .so with their own SHA-256 (content-addressed), so we
# check that the real SHA-256 of the file on disk matches its name.
function Resolve-VendorSo ($prefix) {
    $hits = @(Get-ChildItem (Join-Path $VendorDir 'lib64') -Filter "$prefix*.so" -ErrorAction SilentlyContinue)
    if ($hits.Count -ne 1) { Die "Expected 1 '$prefix*.so' in $VendorDir\lib64 (found $($hits.Count))." }
    $f = $hits[0]
    if ($f.BaseName -match '([0-9a-f]{64})$') {
        $want = $Matches[1]
        $got  = (Get-FileHash $f.FullName -Algorithm SHA256).Hash.ToLower()
        if ($got -ne $want) { Die "Integrity: $($f.Name) sha256=$got != name." }
        Ok "Integrity OK (name==sha256): $($f.Name.Substring(0, [Math]::Min(36, $f.Name.Length)))..."
    } else {
        Warn "$($f.Name) does not embed a sha256; no name-based verification."
    }
    return $f.FullName
}

# Get-Crc32Ieee: standard CRC-32 (zlib/IEEE 802.3, reflected poly 0xEDB88320) over the
# first $Count bytes of $Bytes. Implemented with [long] + decimal constants because in
# Windows PowerShell 5.1 hex literals above 0x7FFFFFFF are parsed as negative Int32.
function Get-Crc32Ieee {
    param([byte[]]$Bytes, [int]$Count)
    $poly = [long]3988292384      # 0xEDB88320
    $mask = [long]4294967295      # 0xFFFFFFFF
    $crc  = $mask
    for ($i = 0; $i -lt $Count; $i++) {
        $crc = $crc -bxor [long]$Bytes[$i]
        for ($k = 0; $k -lt 8; $k++) {
            if (($crc -band 1) -ne 0) { $crc = ($crc -shr 1) -bxor $poly } else { $crc = $crc -shr 1 }
        }
    }
    return [uint32](($crc -bxor $mask) -band $mask)
}

# New-AnalogStateSeed: builds a CLEAN, identifier-free durable-state file for the
# analog-video plugin (etc/plugins/analog-video.state, "AVSTATE1").
# Why: the analog loader (libanalog_loader.so) opens this file WITHOUT O_CREAT during its
# session preflight and treats ENOENT as fatal ("S2 durable state read failed rc=-2"), so
# the receiver never starts. The sealed vendor installer seeds it; a file-copy install
# must seed it too. The dump's copy must NOT be reused: its second slot carries the
# source unit's boot_id (a per-unit identifier) and a durable record of another unit.
# Format (reverse-engineered, validated on hardware 2026-12-05): 8192 bytes = two
# identical 4096-byte slots; each slot = "AVSTATE1" @0x00, version=1 (u32 LE) @0x08,
# freq_mhz (u32 LE) @0x18, scale_percent (u32 LE) @0x1C, zeros elsewhere, and CRC-32 of
# the first 0xFFC bytes (u32 LE) @0xFFC. Two identical slots with zero @0x0C/@0x10 are
# read as a clean "no pending session" state. Byte-identical to
# framework/install/make-analog-state-seed.py (sha256 93997723...).
function New-AnalogStateSeed {
    param([string]$Path, [int]$FreqMhz = 5658, [int]$ScalePercent = 225)
    $slot = New-Object byte[] 4096
    [Array]::Copy([Text.Encoding]::ASCII.GetBytes('AVSTATE1'), 0, $slot, 0x00, 8)
    [Array]::Copy([BitConverter]::GetBytes([uint32]1),             0, $slot, 0x08, 4)
    [Array]::Copy([BitConverter]::GetBytes([uint32]$FreqMhz),      0, $slot, 0x18, 4)
    [Array]::Copy([BitConverter]::GetBytes([uint32]$ScalePercent), 0, $slot, 0x1C, 4)
    $crc = Get-Crc32Ieee -Bytes $slot -Count 0xFFC
    [Array]::Copy([BitConverter]::GetBytes($crc), 0, $slot, 0xFFC, 4)
    $state = New-Object byte[] 8192
    [Array]::Copy($slot, 0, $state, 0,      4096)
    [Array]::Copy($slot, 0, $state, 0x1000, 4096)
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    [System.IO.File]::WriteAllBytes($Path, $state)
}

# Build-ThirdPartyStage: assembles a CLEAN copy of the ThirdParty tree in a local temp folder
# ($TargetThirdPartyDir) without touching the original dump.
# Why stage instead of pushing the raw dump directly:
#   1. The dump is ~293 MB (100 MB cache + 82 MB sealed installer + 77 MB fonts).
#   2. The dump contains secrets/IDs/logs from the main unit that must NOT go to
#      another unit (bulk.token, var/security/device.id, var/log/preload-shim.log).
#   3. If extra plugins are not requested, dji-glasses.list and opkg/status must be
#      cleaned so the shim does not try to load .so that were not copied.
function Build-ThirdPartyStage {
    param(
        [string]$SourceRoot,
        [string]$TargetThirdPartyDir,
        [bool]$WithAnalog,
        [bool]$WithFontEngine
    )

    # Directories ALWAYS excluded (they belong to the source unit or are regenerable):
    $xd = @(
        (Join-Path $SourceRoot 'var\cache'),      # ~100 MB regenerable opkg/download cache
        (Join-Path $SourceRoot 'var\install'),    # ~82 MB VARTD001 sealed blobs tied to the source unit
        (Join-Path $SourceRoot 'var\log'),        # Source-unit logs (copying preload-shim.log would give a false OK)
        (Join-Path $SourceRoot 'var\recovery'),   # pc-link-install session receipts from the source unit
        (Join-Path $SourceRoot 'var\originals'),  # Source-unit stock backups (the target captures its own on boot)
        (Join-Path $SourceRoot 'var\security')    # Contains the source unit's unique device.id
    )

    # Exclude the heavy plugins that were NOT requested, so only the selected closure ships
    # (base = pluginloader-standard ~5.8 MB; +analog-video ~10 MB; +font-engine ~99 MB).
    $xdPlug = @()
    if (-not $WithFontEngine) {
        $xdPlug += @('lib\plugins\font-engine', 'share\plugins\font-engine', 'share\fonts',
                     'var\lib\font-engine', 'var\state\font-engine-active', 'var\state\font-engine-metadata')
    }
    if (-not $WithAnalog) {
        $xdPlug += @('lib\plugins\analog-video', 'share\plugins\analog-video')
    }
    if ($xdPlug.Count) { $xd += ($xdPlug | ForEach-Object { Join-Path $SourceRoot $_ }) }

    # Loose files ALWAYS excluded (per-device secrets, pids/status and runtime locks):
    $xf = @('bulk.token', 'device.id', 'bulk.pid', 'bulk.status', 'gui-adopted',
            'upgrade-guard.lock', 'upgrade-guard.status', '*.lock')

    New-Item -ItemType Directory -Force -Path $TargetThirdPartyDir | Out-Null
    # robocopy returns codes 0..7 on successful copies (1 = files copied); >= 8 is a real error.
    & robocopy $SourceRoot $TargetThirdPartyDir /E /NFL /NDL /NJH /NJS /NP /R:1 /W:1 /XF @xf /XD @xd | Out-Null
    if ($LASTEXITCODE -ge 8) { Die "robocopy failed (code $LASTEXITCODE)." }
    $global:LASTEXITCODE = 0

    # Double safety check: abort if any secret, ID or log slipped through.
    if (Get-ChildItem $TargetThirdPartyDir -Recurse -Filter 'bulk.token' -ErrorAction SilentlyContinue) {
        Die 'bulk.token ended up in staging (it should not).'
    }
    if (Get-ChildItem $TargetThirdPartyDir -Recurse -Filter 'device.id' -ErrorAction SilentlyContinue) {
        Die 'device.id ended up in staging (it should not).'
    }
    if (Test-Path (Join-Path $TargetThirdPartyDir 'var\log')) {
        Die 'var\log ended up in staging (would cause false positives in verification).'
    }

    # Force etc/adb.conf = persistent=1 (LF, no BOM):
    # On the first ThirdParty boot, thirdparty-device-access boot reads this file.
    # With persistent=1 the pluginloaderd watchdog KEEPS ADB open after the reboot
    # (without it, ADB would close instantly and you would need toolya again to verify or roll back).
    $adbConf = Join-Path $TargetThirdPartyDir 'etc\adb.conf'
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $adbConf) | Out-Null
    [System.IO.File]::WriteAllText($adbConf, "persistent=1`n")

    if ($WithAnalog) {
        # analog-video provisioning (the sealed installer does this; a file copy does not).
        # Without these three items the plugin is either not loaded or its receiver session
        # aborts in the loader preflight ("Starting receiver" forever). Validated on hardware
        # 2026-12-05 (SESION_GAFAS_20261204.md Pasos 28c-28e, memory analog-video-gate-s2-loader).
        # 1) Persistent enabled marker: run/ is a tmpfs and run/preload/dji-glasses.list is
        #    regenerated on every boot from var/state/enabled/<id>; the dump has no marker for
        #    analog-video, so without it the plugin would be copied but never loaded.
        $mark = Join-Path $TargetThirdPartyDir 'var\state\enabled\analog-video'
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $mark) | Out-Null
        [System.IO.File]::WriteAllBytes($mark, [byte[]]@())
        # 2) Replace the source unit's durable state (contains its boot_id) with a clean seed.
        New-AnalogStateSeed -Path (Join-Path $TargetThirdPartyDir 'etc\plugins\analog-video.state')
        # 3) Drop the source unit's runtime record; the plugin regenerates it.
        $rt = Join-Path $TargetThirdPartyDir 'var\state\runtime\analog-video'
        if (Test-Path $rt) { Remove-Item -Force $rt }
        # (etc/plugins/analog-video.s2.lock is created on the device in Phase 3 with mode
        #  0600: '*.lock' files are excluded from staging and the mode must be exact.)
        Say 'analog-video provisioned in staging: enabled marker + clean durable-state seed'
    }

    if ($WithFontEngine) {
        # font-engine provisioning (feature plugin, service dji-glasses, like analog-video).
        # Its fileset (lib, share/plugins/font-engine, share/fonts ~74 MB, var/state/font-engine-active
        # ~25 MB, var/state/font-engine-metadata, var/state/font-engine.conf) is kept from the dump by
        # the WithPlugins branch; it has no per-unit identifiers (font=Default). It needs its enabled
        # marker to get into run/preload/dji-glasses.list, and its VFR stores set to 0600 in Phase 3.
        $femark = Join-Path $TargetThirdPartyDir 'var\state\enabled\font-engine'
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $femark) | Out-Null
        [System.IO.File]::WriteAllBytes($femark, [byte[]]@())
        $fert = Join-Path $TargetThirdPartyDir 'var\state\runtime\font-engine'
        if (Test-Path $fert) { Remove-Item -Force $fert }   # source-unit runtime record; regenerated
        Say 'font-engine provisioned in staging: enabled marker (fonts + catalog kept from dump)'
    }

    # For each plugin NOT requested, remove its preload-list line, orphan files and opkg metadata
    # so the package database and dji-glasses.list stay 100% consistent with what actually shipped.
    $excluded = @()
    if (-not $WithAnalog)     { $excluded += 'analog-video' }
    if (-not $WithFontEngine) { $excluded += 'font-engine' }
    if ($excluded.Count) {
        # 1) Prune run/preload/dji-glasses.list (prevents the shim from dlopen-ing missing .so).
        $excRe = '/lib/plugins/(' + ($excluded -join '|') + ')/'
        $list = Join-Path $TargetThirdPartyDir 'run\preload\dji-glasses.list'
        if (Test-Path $list) {
            $keep = @(Get-Content $list | Where-Object { $_ -and $_ -notmatch $excRe })
            [System.IO.File]::WriteAllText($list, (($keep -join "`n") + "`n"))   # LF, no BOM (Android sh)
            Say "dji-glasses.list pruned -> $($keep.Count) entry(ies): $($keep -join ', ')"
        }

        # 2) Remove orphan files + opkg metadata of each excluded plugin.
        $drop = @()
        if (-not $WithFontEngine) {
            $drop += @('var\state\font-engine.conf', 'var\state\runtime\font-engine',
                       'libexec\font_converter', 'share\licenses\font-engine',
                       'var\opkg\info\pluginloader-font-engine.list',
                       'var\opkg\info\pluginloader-font-engine.control')
        }
        if (-not $WithAnalog) {
            $drop += @('var\state\runtime\analog-video', 'etc\plugins\analog-video.state',
                       'var\opkg\info\pluginloader-analog-video.list',
                       'var\opkg\info\pluginloader-analog-video.control')
        }
        foreach ($d in $drop) {
            $p = Join-Path $TargetThirdPartyDir $d
            if (Test-Path $p) { Remove-Item -Recurse -Force $p }
        }

        # 3) Remove the excluded plugins' stanzas from var/opkg/status.
        $status = Join-Path $TargetThirdPartyDir 'var\opkg\status'
        if (Test-Path $status) {
            $stanzaRe = '(?m)^Package: pluginloader-(' + ($excluded -join '|') + ')\s*$'
            $raw = [System.IO.File]::ReadAllText($status) -replace "`r`n", "`n"
            $st = @($raw -split "`n`n" | Where-Object { $_.Trim() -and $_ -notmatch $stanzaRe })
            [System.IO.File]::WriteAllText($status, (($st -join "`n`n").TrimEnd() + "`n`n"))
            Say "opkg status pruned -> $($st.Count) package(s)"
        }
    }

    $files = @(Get-ChildItem $TargetThirdPartyDir -Recurse -File)
    $mb = ($files | Measure-Object Length -Sum).Sum / 1MB
    return [pscustomobject]@{ FileCount = $files.Count; SizeMB = $mb }
}

# ---- Utility -StageOnly mode (packager): stage and exit, without touching goggles/PC ----
if ($StageOnly) {
    if (-not (Test-Path (Join-Path $DumpRoot 'lib/core/components/goggles-ui/libgoggles_ui.so'))) {
        Write-Host "[thirdparty][ABORT] DumpRoot does not contain the thirdparty tree: $DumpRoot" -ForegroundColor Red; exit 1
    }
    if (Test-Path $StageOnly) { Remove-Item -Recurse -Force $StageOnly -ErrorAction SilentlyContinue }
    $info = Build-ThirdPartyStage -SourceRoot $DumpRoot -TargetThirdPartyDir $StageOnly -WithAnalog $WantAnalog -WithFontEngine $WantFontEngine
    Write-Host ("[thirdparty][OK] Staging ready in {0} ({1} MB, {2} files)." -f $StageOnly, [math]::Round($info.SizeMB,2), $info.FileCount) -ForegroundColor Green
    exit 0
}

# ================================================================================
# ROLLBACK BRANCH (-Rollback -BackupDir <original_run_folder>)
# Reverts the changes using the copies and NEW-*.txt markers saved before installing.
# Only deletes files that did NOT exist before the installation.
# ================================================================================
if ($Rollback) {
    Phase 'R' 'ROLLBACK'
    if (-not (Test-Path $BackupDir)) { Die "BackupDir does not exist: $BackupDir (pass the one from the original run)." }
    Say "Using backup: $BackupDir"

    # --- Rollback of a CORE install (Scenario B) ---
    if (Test-Path (Join-Path $BackupDir 'MODE-CORE.txt')) {
        Warn 'Rollback of a CORE install: reverting the /vendor boot hook + thirdparty tree.'
        Set-Permissive   # best-effort: if it fails, it warns (ThirdParty may have already set permissive)
        # If pluginloader-shim-manager bind-mounted the shim over /vendor/lib64, unmount it first.
        Adb-Write @('shell', "umount '$SHIM_TARGET' 2>/dev/null; true") 'unmount shim if active'
        Adb-Write @('shell', 'mount -o remount,rw /vendor') 'remount rw /vendor'

        # Restore the original /vendor/default.prop.
        # We use 'cat >' instead of a direct 'adb push' onto /vendor/default.prop to
        # preserve the inode and the original SELinux label of the system file.
        $propBak = Join-Path $BackupDir 'vendor-default.prop'
        if (Test-Path $propBak) {
            Adb-Write @('push', $propBak, '/data/local/tmp/thirdparty-dp.tmp') 'upload /vendor/default.prop backup'
            Adb-Write @('shell', "cat /data/local/tmp/thirdparty-dp.tmp > '$VENDOR_PROP' && rm -f /data/local/tmp/thirdparty-dp.tmp") 'restore /vendor/default.prop (preserving SELinux context)'
        } else {
            # Fallback if there was no backup: remove only the added ro.boot.json line.
            Adb-Write @('shell', "grep -vxF '$ROBOOT_LINE' '$VENDOR_PROP' > /data/local/tmp/thirdparty-dp.tmp && cat /data/local/tmp/thirdparty-dp.tmp > '$VENDOR_PROP' && rm -f /data/local/tmp/thirdparty-dp.tmp") 'remove ro.boot.json line'
        }

        # Delete ONLY the /vendor/lib64 files marked as new during the installation.
        foreach ($mk in (Get-ChildItem $BackupDir -Filter 'NEW-vendor-*.txt' -ErrorAction SilentlyContinue)) {
            $t = (Get-Content $mk.FullName -Raw).Trim()
            if ($t) { Adb-Write @('shell', "rm -f '$t'") "rm $t (did not exist before)" }
        }
        # If shim-manager created the empty target file /vendor/lib64/libpluginloader-shim.so, remove it too.
        if (Dev-Exists "$THIRDPARTY/var/state/preload-target-created") {
            Adb-Write @('shell', "rm -f '$SHIM_TARGET'") "rm $SHIM_TARGET (created by shim-manager)"
        }
        # Always leave /vendor back as read-only.
        Adb-Write @('shell', 'sync; mount -o remount,ro /vendor') 'remount ro /vendor'

        # Delete /blackbox/system/thirdparty ONLY if it did not exist before installing.
        if (Test-Path (Join-Path $BackupDir 'NEW-thirdparty-tree.txt')) {
            Adb-Write @('shell', "rm -rf '$THIRDPARTY'") "rm -rf $THIRDPARTY (did not exist before)"
        } else {
            Warn "The tree $THIRDPARTY existed before installing: NOT deleting it."
        }

        Adb-Write @('reboot') 'reboot (rollback core)'
        # If the install switched the PC driver to WinUSB, restore it to libusb.
        Phase 'R/drv' "PC DRIVER (restore libusb on MI_$DriverMi for DJI Assistant)"
        Restore-PcDriver
        Ok 'Core rollback requested.'
        exit 0
    }

    # --- Rollback of a UI install (Scenario A) ---
    if (Dev-Exists $LIFECYCLE) { Adb-Write @('shell', "$LIFECYCLE disable goggles-ui") 'lifecycle disable goggles-ui' }
    $listBak = Join-Path $BackupDir 'dji-glasses.list'
    if (Test-Path $listBak) { Adb-Write @('push', $listBak, $PRELOAD_LIST) 'restore dji-glasses.list' }
    foreach ($p in @($DEST_LIB, $DEST_THEME, $DEST_PIPCAM)) { Adb-Write @('shell', "rm -f '$p'") "rm $p" }
    Adb-Write @('shell', "rm -rf '$DEST_SHARE'") "rm -rf $DEST_SHARE"
    Adb-Write @('shell', "rm -f '$ENABLED_MARK'") 'rm marker enabled/goggles-ui'
    if ($RestartMode -eq 'reboot') { Adb-Write @('reboot') 'reboot (rollback ui)' }
    else { Adb-Write @('shell', 'setprop ctl.restart dji_glasses') 'restart dji_glasses (rollback ui)' }
    # If the install switched the PC driver to WinUSB, restore it to libusb.
    Phase 'R/drv' "PC DRIVER (restore libusb on MI_$DriverMi for DJI Assistant)"
    Restore-PcDriver
    Ok 'UI rollback requested.'
    exit 0
}

# ================================================================================
# PHASE 0A -- PRE-ENABLE ADB (only if you passed -EnableAdb)
# Intended for clean goggles without ThirdParty (that boot without ADB):
#   1) Checks there are no other goggles connected over ADB by accident.
#   2) Switches the MI_04 driver to WinUSB (so toolya can talk over USB DUML).
#   3) Launches toolya.exe adb --yes (cmd_id 0x64) -> opens root ADB in this session.
#   4) Waits up to 25 s for the device to appear in 'adb devices' and captures its
#      serial to continue with Phase 0 (which will ask for explicit confirmation).
# ================================================================================
if ($EnableAdb) {
    Phase '0A' 'PRE-ENABLE ROOT ADB (clean goggles without ADB: WinUSB + toolya)'
    $already = @(Get-AdbOnlineSerials)

    if ($Serial -and ($already -contains $Serial)) {
        Ok "Device '$Serial' ALREADY has ADB active: skipping toolya (adb-enable)."
        # With ADB already on, MI_$DriverMi (DUML) is NOT present and is NOT needed:
        # the Phase 3 permissive ('toolya selinux') talks over the ADB interface and only
        # needs 'adb kill-server' first (see Set-Permissive). The driver is not touched here.
    } elseif (-not $Serial -and $already.Count -eq 1) {
        # Exactly ONE device already has ADB on (e.g. ThirdParty still installed, or ADB left on
        # from a prior session / an uninstall not yet rebooted). No ambiguity -> adopt it and
        # skip toolya. (Multi-device is the only case we refuse, just below.)
        $Serial = $already[0]
        Ok "A single device already has ADB active ($Serial): using it (skipping toolya)."
    } elseif (-not $Serial -and $already.Count -gt 1) {
        Die ("More than one device has ADB active ($($already -join ', ')). For safety, disconnect the others or pass -Serial <SERIAL> explicitly.")
    } else {
        if (-not (Test-Path $ToolyaPath)) { Die "toolya.exe not found at: $ToolyaPath (use -ToolyaPath)." }
        if ($DryRun) {
            if (-not $SkipDriver) {
                Say "(dry-run) powershell -ExecutionPolicy Bypass -File `"$DriverScript`" -Driver winusb -Mi $DriverMi"
            }
            Say "(dry-run) & `"$ToolyaPath`" adb --yes"
            Say '(dry-run) Would wait up to 25 s for the device to appear in adb devices and ask to confirm the serial.'
            Warn 'DRY-RUN stopped after Phase 0A: since ADB is not open yet on the clean goggles, Phase 0 cannot read getprop/sha256 yet.'
            Say  'To enable ADB and see the real plan: run first without -DryRun, or open ADB with toolya and then run -DryRun with -Serial <SERIAL>.'
            exit 0
        }

        # Step 1: Set MI_$DriverMi to WinUSB so toolya.exe (WinUSB backend) can see the goggles.
        if (-not $SkipDriver) {
            $isAdmin0 = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
            if (-not $isAdmin0) {
                Die "To enable ADB with -EnableAdb I need to switch MI_$DriverMi to WinUSB. Open PowerShell as Administrator (or switch the driver beforehand and pass -SkipDriver)."
            }
            $drvRc = Ensure-WinUsb
            if ($drvRc -eq 2) {
                # The WinUSB driver could not be installed on THIS PC (the bundled driver is
                # self-signed and its root is not trusted here). toolya WILL fail, so stop now
                # with a clear one-time Zadig step instead of waiting 25 s for ADB that never comes.
                $zp = Join-Path $BundleRoot 'tools\zadig.exe'
                if (-not (Test-Path $zp)) { $zp = Join-Path $BundleRoot 'zadig.exe' }
                Warn ''
                Warn '================= ONE-TIME DRIVER STEP (Zadig) ================='
                Warn "Windows will not auto-install the bundled WinUSB driver on this PC"
                Warn "(its signature is not trusted here). Install it ONCE with Zadig:"
                Warn '  1) Open Zadig (free: https://zadig.akeo.ie - installs nothing).'
                Warn '  2) Menu Options -> List All Devices.'
                Warn "  3) Select the DJI interface  USB\VID_2CA3&PID_0020&MI_$DriverMi."
                Warn '  4) Choose the WinUSB driver and click Install Driver / Replace Driver.'
                Warn '  5) Close Zadig and run INSTALL.cmd again.'
                if (Test-Path $zp) { Say "Launching the bundled Zadig ($zp)..."; Start-Process $zp }
                else { Warn 'Zadig is NOT bundled here; download it from the link above.' }
                Warn '==============================================================='
                Die 'WinUSB driver not installed on this PC. Do the one-time Zadig step above, then re-run INSTALL.cmd.'
            }
        }

        # Step 2: Send DUML command 0x64 with toolya.exe adb --yes in the background
        # (same pattern tested in capture-kit/apply-persistent.ps1).
        New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
        $toolyaLog = Join-Path $BackupDir 'toolya-adb.log'
        Say "Launching toolya.exe adb --yes (log at $toolyaLog)..."
        $tJob = Start-Job -ScriptBlock {
            param($t, $log)
            $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
            $OutputEncoding = $_utf8NoBom
            try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
            & $t adb --yes *>&1 | Out-File -FilePath $log -Encoding utf8
        } -ArgumentList $ToolyaPath, $toolyaLog

        # Step 3: Wait for the device to enumerate the ADB interface (up to 25 s).
        Say 'Waiting for the goggles to enumerate ADB (up to 25 s)...'
        $found = @(); $waited = 0
        while ($waited -lt 25) {
            Start-Sleep -Seconds 1
            $waited++
            $found = @(Get-AdbOnlineSerials)
            if ($Serial) {
                if ($found -contains $Serial) { break }
            } elseif ($found.Count -gt 0) {
                break
            }
            if (($waited % 5) -eq 0) { Say "  [+${waited}s] waiting for the ADB interface..." }
        }
        Stop-Job $tJob -ErrorAction SilentlyContinue | Out-Null
        Remove-Job $tJob -Force -ErrorAction SilentlyContinue | Out-Null

        if ($Serial) {
            if ($found -notcontains $Serial) {
                Die "After 25 s '$Serial' did not appear in adb devices (seen: $($found -join ', ')). Check $toolyaLog."
            }
            Ok "ADB enabled on '$Serial' (+${waited}s)."
        } else {
            if ($found.Count -eq 0) {
                Die "After 25 s no device appeared in adb devices. Check the cable, that the goggles are on, and $toolyaLog."
            }
            if ($found.Count -gt 1) {
                Die "Multiple devices appeared ($($found -join ', ')). Disconnect the extras and run again."
            }
            $Serial = $found[0]
            $serialAutoDetected = $true
            Ok "ADB enabled and serial auto-detected: $Serial (+${waited}s)."
        }
    }
}

# ================================================================================
# PHASE 0 -- PREFLIGHT (100% READ-ONLY; runs the same under -DryRun)
# Checks that the source dump exists, that the target goggles are in ADB root,
# that model/build/stock hash match (portability gate) and whether the target
# has ThirdParty Core or is a clean unit.
# ================================================================================
Phase '0/7' 'PREFLIGHT (source, device, root, portability gate, scenario)'
Say "adb           : $AdbPath"
if (-not (Test-Path (Join-Path $DumpRoot 'lib/core/components/goggles-ui/libgoggles_ui.so'))) {
    Die "DumpRoot does not contain the thirdparty tree: $DumpRoot"
}
if (-not (Test-Path $VERIFIED_SRC)) { Warn 'No source .verified; stock-hash gate is partial.' }

# 1) Verify the serial is connected and in 'device' state.
$state = (Adb-Read @('get-state')).Trim()
if ($state -ne 'device') { Die "Target '$Serial' is not in 'device' state (current state: '$state')." }

# 2) Verify root shell (uid=0). Without root you cannot write to /blackbox/system or /vendor.
$id = (Adb-Read @('shell', 'id')).Trim()
if ($id -notmatch 'uid=0') { Die "The target shell is NOT root: '$id'. Get ADB root first." }
Ok "Device online + Root OK: $id"

# 3) Portability gate: check model, incremental build and SHA-256 of /system/bin/dji_glasses.
#    If the target firmware differs, the ABI hooks of libgoggles_ui.so and the wrapper would fail.
$EXPECT_DEVICE = 'zv902'; $EXPECT_INCREMENTAL = '38460'
$devModel = Dev-Getprop 'ro.product.device'; if (-not $devModel) { $devModel = Dev-Getprop 'ro.build.product' }
$devIncr  = Dev-Getprop 'ro.build.version.incremental'
$devFp    = Dev-Getprop 'ro.build.fingerprint'
Say "Target        : device='$devModel' incremental='$devIncr' fp='$devFp'"

$gateOk = $true
if ($devModel -notmatch $EXPECT_DEVICE) { Warn "Model '$devModel' != '$EXPECT_DEVICE'"; $gateOk = $false }
if ($devIncr -ne $EXPECT_INCREMENTAL)   { Warn "Incremental '$devIncr' != '$EXPECT_INCREMENTAL'"; $gateOk = $false }

$expectStockSha = $null
if (Test-Path $VERIFIED_SRC) {
    foreach ($l in (Get-Content $VERIFIED_SRC)) {
        if ($l.Trim() -match '^[0-9a-f]{64}$') { $expectStockSha = $l.Trim(); break }
    }
}
$devStockSha = Dev-Sha256 '/system/bin/dji_glasses'
if ($expectStockSha -and $devStockSha) {
    if ($devStockSha -ne $expectStockSha) { Warn "stock dji_glasses sha256 does NOT match ($devStockSha)."; $gateOk = $false }
    else { Ok 'stock dji_glasses sha256 MATCHES: ABI compatible.' }
} else { Warn 'Could not compare the stock dji_glasses sha256.' }

if (-not $gateOk) {
    if ($IgnoreFingerprintMismatch) { Warn 'Gate FAILED, -IgnoreFingerprintMismatch active: continuing at your own risk.' }
    else { Die 'Portability gate FAILED (not the same model+build).' }
}

# 4) Auto-detect whether the goggles already have ThirdParty Core + /vendor hook (Scenario A)
#    or are clean goggles without ThirdParty (Scenario B).
$coreBits = @("$THIRDPARTY/sbin/pluginloaderd", "$THIRDPARTY/lib/libpluginloader.so", "$THIRDPARTY/libexec/pluginloader-service-wrapper",
              "$THIRDPARTY/lib/libpluginloader-shim.so", "$THIRDPARTY/libexec/pluginloader-shim-manager")
$missing = @($coreBits | Where-Object { -not (Dev-Exists $_) })
$coreTarget = ($missing.Count -eq 0)
$hookTarget = (Dev-Exists $BOOT_JSON)
Say "Target state: Core=$coreTarget | /vendor hook=$hookTarget"

switch ($Mode) {
    'auto' { $effMode = if ($coreTarget -and $hookTarget) { 'ui' } else { 'core' } }
    'ui'   { if (-not $coreTarget) { Die 'Mode=ui but the target has NO ThirdParty Core. Use -Mode core.' }; $effMode = 'ui' }
    'core' { if ($coreTarget) { Warn 'The target ALREADY has Core: reinstalling tree + hook (repair/upgrade).' }; $effMode = 'core' }
}

# Show the full plan before touching anything.
Write-Host ''
Say "================ EXECUTION PLAN ================"
Say "Target serial  : $Serial"
Say "Effective mode : $effMode"
Say "ThirdParty source   : $DumpRoot"
if ($effMode -eq 'core') { Say "Vendor source  : $VendorDir" }
Say "Local backup   : $BackupDir"
$pluginList = @(); if ($WantAnalog) { $pluginList += 'analog-video' }; if ($WantFontEngine) { $pluginList += 'font-engine' }
Say "Extra plugins  : $(if ($AnyPlugin) { 'YES (' + ($pluginList -join ' + ') + ')' } else { 'NO (standard closure only: core + goggles-ui + bulk + log-tcp)' })"
Say "Target ADB     : persistent=1 (keeps ADB after reboot)"
Say "PC driver      : $(if ($SkipDriver) { 'do not touch (-SkipDriver)' } else { "restore libusb on MI_$DriverMi at the end" })"

# --- PLAIN-LANGUAGE summary of what will be done (transparency for the user) ---
Write-Host ''
Write-Host "  ================ THIS IS WHAT WILL BE DONE ON YOUR GOGGLES ================" -ForegroundColor Cyan
if ($effMode -eq 'core') {
    Write-Host "   1. Verify these are DJI Goggles 3 on the correct firmware (build 38460)." -ForegroundColor Gray
    Write-Host "   2. Set SELinux to 'permissive' TEMPORARILY (reverts on reboot)." -ForegroundColor Gray
    Write-Host "   3. Copy the ThirdParty files to /blackbox/system/thirdparty (~5.8 MB, data partition)." -ForegroundColor Gray
    Write-Host "   4. Copy 2 libraries to /vendor/lib64 and ADD 1 line to /vendor/default.prop" -ForegroundColor Gray
    Write-Host "      (ro.boot.json=...) so ThirdParty boots. /system is NOT touched." -ForegroundColor Gray
    Write-Host "   5. Power-cycle the goggles (DJI gesture: short press, then long press to turn" -ForegroundColor Gray
    Write-Host "      off; repeat to turn on). On power-up the ThirdParty menu should appear." -ForegroundColor Gray
    Write-Host "   * A local backup is saved to UNDO everything with -Rollback." -ForegroundColor Gray
    Write-Host "   * No secrets from the source device are copied (bulk.token, device.id)." -ForegroundColor Gray
} else {
    Write-Host "   1. Verify the goggles already have ThirdParty Core." -ForegroundColor Gray
    Write-Host "   2. Copy the UI files (goggles-ui) to /blackbox/system/thirdparty." -ForegroundColor Gray
    Write-Host "   3. Enable the component and restart dji_glasses. /vendor and /system are NOT touched." -ForegroundColor Gray
    Write-Host "   * A local backup is saved to UNDO with -Rollback." -ForegroundColor Gray
}
Write-Host "  ===========================================================================" -ForegroundColor Cyan
Write-Host ''

if ($DryRun) { Warn 'DRY-RUN MODE ACTIVE: nothing will be written on the goggles or the PC.' }
else {
    # Confirmation gate BEFORE writing a single byte (protects against touching the
    # main goggles by mistake). Applies to EVERY real run (auto-detected OR explicit
    # -Serial). -Yes bypasses the prompt for deliberate non-interactive automation.
    Write-Host ''
    if ($serialAutoDetected -and $coreTarget) {
        Write-Host "  !! ALERT: '$Serial' ALREADY HAS THIRDPARTY CORE INSTALLED -- MAKE SURE THESE ARE NOT YOUR MAIN GOGGLES !!" -ForegroundColor Red
    } elseif ($serialAutoDetected) {
        Write-Host "  Safety confirmation: '$Serial' appears to be CLEAN GOGGLES (no ThirdParty)." -ForegroundColor Yellow
    } else {
        Write-Host "  About to perform the ($effMode) install on '$Serial' -- a PHYSICAL DJI Goggles 3. Make sure these are NOT your main goggles." -ForegroundColor Yellow
    }
    if ($Yes) {
        Say "Confirmation bypassed with -Yes (owner acknowledged); proceeding with the ($effMode) install on '$Serial'."
    } else {
        $ans = Read-Host "  Type exactly YES to continue with the ($effMode) install on '$Serial'"
        if ($ans -ne 'YES') { Die 'Cancelled before writing anything (no explicit YES, or stdin is not interactive). Pass -Yes to confirm non-interactively.' }
    }
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    # Full log of the real run (to diagnose if something fails on hardware).
    try { Start-Transcript -Path (Join-Path $BackupDir 'install.log') -Append | Out-Null; $script:Transcript = $true; Say "Full log at: $(Join-Path $BackupDir 'install.log')" } catch { Warn "Could not start the file log: $($_.Exception.Message)" }
}

# ================================================================================
# UI MODE (Scenario A: the goggles already have ThirdParty Core; only installs goggles-ui)
# Does NOT touch /vendor or /system. Only writes the 13 files of the goggles-ui package
# inside /blackbox/system/thirdparty, adds it to dji-glasses.list and restarts.
# ================================================================================
if ($effMode -eq 'ui') {
    Phase '1/7' 'BACKUP (current goggles-ui state)'
    if (Dev-Exists $PRELOAD_LIST) { Adb-Write @('pull', $PRELOAD_LIST, (Join-Path $BackupDir 'dji-glasses.list')) 'backup dji-glasses.list' }
    if (Dev-Exists $ENABLED_MARK) { Adb-Write @('pull', $ENABLED_MARK, (Join-Path $BackupDir 'enabled-goggles-ui')) 'backup enabled marker' }
    if (Dev-Exists $DEST_LIB)     { Adb-Write @('pull', $DEST_LIB, (Join-Path $BackupDir 'libgoggles_ui.so.prev')) 'backup previous libgoggles_ui.so' }

    Phase '2/7' 'PUSH (exact fileset of the pluginloader-goggles-ui package)'
    Ensure-BlackboxSpace -NeedMB 3   # goggles-ui ~1.6 MB; margin for adb.conf/state
    Adb-Write @('shell', "mkdir -p '$THIRDPARTY/lib/core/components/goggles-ui' '$DEST_SHARE/native-theme' '$THIRDPARTY/etc' '$THIRDPARTY/bin'") 'mkdir goggles-ui tree'
    $theme = 'share/core/components/goggles-ui/native-theme'
    $fileset = @(
        @('lib/core/components/goggles-ui/libgoggles_ui.so', $DEST_LIB),
        @('share/core/components/goggles-ui/plugin.json', "$DEST_SHARE/plugin.json"),
        @('share/core/components/goggles-ui/runtime.plan', "$DEST_SHARE/runtime.plan"),
        @('share/core/components/goggles-ui/external-display.vsrg', "$DEST_SHARE/external-display.vsrg"),
        @("$theme/DuImageAlbumIcon.vsrb", "$DEST_SHARE/native-theme/DuImageAlbumIcon.vsrb"),
        @("$theme/DuImageFocusBorder.vsrb", "$DEST_SHARE/native-theme/DuImageFocusBorder.vsrb"),
        @("$theme/DuImageMoreIcon.vsrb", "$DEST_SHARE/native-theme/DuImageMoreIcon.vsrb"),
        @("$theme/DuImageSettingsIcon.vsrb", "$DEST_SHARE/native-theme/DuImageSettingsIcon.vsrb"),
        @("$theme/DuImageStatusIcon.vsrb", "$DEST_SHARE/native-theme/DuImageStatusIcon.vsrb"),
        @("$theme/DuImageTransmissionIcon.vsrb", "$DEST_SHARE/native-theme/DuImageTransmissionIcon.vsrb"),
        @("$theme/background_disconnect.jpg", "$DEST_SHARE/native-theme/background_disconnect.jpg"),
        @('etc/native-ui-theme.json', $DEST_THEME),
        @('bin/thirdparty-pip-camera', $DEST_PIPCAM)
    )
    $i = 0
    foreach ($f in $fileset) {
        $i++
        $local = Join-Path $DumpRoot $f[0]
        if (-not (Test-Path $local)) { Die "Missing in source: $local" }
        Adb-Write @('push', $local, $f[1]) "[$i/$($fileset.Count)] push $($f[0])"
    }
    Adb-Write @('shell', "chmod 0644 '$DEST_LIB' '$DEST_THEME' '$DEST_SHARE/plugin.json' '$DEST_SHARE/runtime.plan' '$DEST_SHARE/external-display.vsrg' $DEST_SHARE/native-theme/*") 'chmod 0644 assets'
    Adb-Write @('shell', "chmod 0755 '$DEST_PIPCAM'") 'chmod 0755 thirdparty-pip-camera'
    # Defensive: if this unit already had goggles-ui settings stores (sound/warnings/design) left
    # at 0644 by an earlier install, the Settings toggles would fail ("handler failed (-1)") because
    # the VFR writer requires mode EXACTLY 0600. Fix any present. (Paso 30, hardware-validated.)
    $uiConfs = @('etc/goggles-ui-audio.conf', 'etc/goggles-ui-warnings.conf', 'etc/ui-design.json') |
               ForEach-Object { "'$THIRDPARTY/$_'" }
    Adb-Write @('shell', "for f in $($uiConfs -join ' '); do [ -f `"`$f`" ] && chmod 0600 `"`$f`"; done; true") 'chmod 0600 goggles-ui VFR settings stores (audio/warnings/design)'

    Phase '3/7' 'WIRING (register libgoggles_ui.so in run/preload/dji-glasses.list)'
    if (Dev-Exists $LIFECYCLE) {
        Adb-Write @('shell', "$LIFECYCLE enable goggles-ui") 'lifecycle enable goggles-ui'
        Adb-Write @('shell', "$LIFECYCLE refresh goggles-ui") 'lifecycle refresh goggles-ui'
    } else {
        Warn 'No pluginloader-lifecycle: editing the .list by hand (idempotent fallback).'
        Adb-Write @('shell', "grep -qxF '$DEST_LIB' '$PRELOAD_LIST' 2>/dev/null || echo '$DEST_LIB' >> '$PRELOAD_LIST'") 'append goggles-ui to the .list (idempotent)'
        Adb-Write @('shell', "mkdir -p '$THIRDPARTY/var/state/enabled' && : > '$ENABLED_MARK'") 'enabled/goggles-ui marker'
    }

    Phase '5/7' "RESTART ($RestartMode)"
    if ($RestartMode -eq 'reboot') {
        Adb-Write @('reboot') 'reboot'
        if (-not $DryRun) {
            Say 'Waiting for the goggles to reboot and reappear in ADB...'
            if (Adb-WaitDevice) { Ok 'Device reconnected over ADB.' }
            else { Warn 'ADB did not come back in time. goggles-ui is already copied; check the menu on screen. If you need ADB, reopen it with toolya.' }
        }
    } else {
        Adb-Write @('shell', 'setprop ctl.restart dji_glasses') 'restart dji_glasses'
    }
}

# ================================================================================
# CORE MODE (Scenario B: clean unit without ThirdParty -> installs Core + /vendor hook)
# Steps:
#   Phase 1: Validate /vendor artifacts by SHA-256 and build a clean local staging.
#   Phase 2: Back up /vendor/default.prop and save rollback markers.
#   Phase 3: Upload /blackbox/system/thirdparty, sanity-check and permissions (0755 / 0700).
#   Phase 4: Mount /vendor rw, copy the hook + chcon + 1 line in default.prop,
#            remount /vendor ro and validate with thirdparty-gui-files inspect.
#   Phase 5: Reboot the goggles and wait for ADB reconnection.
# ================================================================================
if ($effMode -eq 'core') {
    # Validate the 3 source artifacts in /vendor before making any copy.
    $srcJson = Join-Path $VendorDir 'lib64\thirdparty-gui.json'
    if (-not (Test-Path $srcJson)) { Die "Missing source boot JSON: $srcJson" }
    if ((Select-String -Path $srcJson -Pattern 'libthirdparty-gui-boot-' -SimpleMatch -Quiet) -ne $true) {
        Die "$srcJson does not contain the libthirdparty-gui-boot self_lib entry."
    }
    $srcGuiBoot   = Resolve-VendorSo 'libthirdparty-gui-boot-'
    $srcBootPrep  = Resolve-VendorSo 'libthirdparty-boot-prep-'
    $guiBootName  = Split-Path -Leaf $srcGuiBoot
    $bootPrepName = Split-Path -Leaf $srcBootPrep

    Phase '1/7' 'LOCAL STAGING (clean thirdparty tree WITHOUT secrets, logs or cache)'
    $stageThirdParty = Join-Path $StageDir 'thirdparty'
    if ($DryRun) {
        Say "(dry-run) clean staging of $DumpRoot -> $stageThirdParty"
        Say '(dry-run) excludes: bulk.token, device.id, var/{cache,install,log,recovery,originals,security}, *.lock, pids/status'
        if (-not $AnyPlugin) {
            Say '(dry-run) excludes extra plugins (font-engine, analog-video) and prunes dji-glasses.list + opkg/status'
        } else {
            Say ("(dry-run) plugins: {0}. analog -> enabled marker + clean durable seed (+ .s2.lock 0600 in Phase 3); font-engine -> enabled marker + VFR 0600" -f ($pluginList -join ' + '))
        }
        Say '(dry-run) ensures etc/adb.conf = persistent=1'
    } else {
        $stInfo = Build-ThirdPartyStage -SourceRoot $DumpRoot -TargetThirdPartyDir $stageThirdParty -WithAnalog $WantAnalog -WithFontEngine $WantFontEngine
        Ok ("Staging ready: {0} files ({1:N2} MB) -- no secrets, no logs, adb.conf=persistent=1" -f $stInfo.FileCount, $stInfo.SizeMB)
    }

    Phase '2/7' 'BACKUP (target /vendor + rollback markers)'
    # We save MODE-CORE.txt so -Rollback knows it must also revert /vendor.
    if (-not $DryRun) { Set-Content -Path (Join-Path $BackupDir 'MODE-CORE.txt') -Value 'core' -Encoding ascii }
    if (Dev-Exists $VENDOR_PROP) { Adb-Write @('pull', $VENDOR_PROP, (Join-Path $BackupDir 'vendor-default.prop')) 'backup /vendor/default.prop' }
    if (Dev-Exists $BOOT_JSON)   { Adb-Write @('pull', $BOOT_JSON, (Join-Path $BackupDir 'thirdparty-gui.json.prev')) 'backup previous thirdparty-gui.json' }

    # Record which files did NOT yet exist in /vendor/lib64: -Rollback will delete
    # only those that have a NEW-vendor-*.txt marker.
    $marks = @(
        @($BOOT_JSON, 'NEW-vendor-json.txt'),
        @("$VENDOR_LIB64/$guiBootName", 'NEW-vendor-guiboot.txt'),
        @("$VENDOR_LIB64/$bootPrepName", 'NEW-vendor-bootprep.txt'),
        @($PROP_STOCK, 'NEW-vendor-propstock.txt')
    )
    foreach ($m in $marks) {
        if (-not (Dev-Exists $m[0])) {
            if (-not $DryRun) { Set-Content -Path (Join-Path $BackupDir $m[1]) -Value $m[0] -Encoding ascii }
            Say "Will be created (rollback will delete it): $($m[0])"
        } else { Warn "Already existed on target: $($m[0]) (rollback will NOT delete it)" }
    }
    # "Fresh" = there is no REAL ThirdParty installed. We check a canonical file
    # (sbin/pluginloaderd), not just the $THIRDPARTY folder: this way a PARTIAL/junk tree from
    # a failed attempt (e.g. the nested 'or/') counts as fresh and Phase 3 cleans it with
    # rm -rf instead of writing on top of the junk.
    if (-not (Dev-Exists "$THIRDPARTY/sbin/pluginloaderd")) {
        if (-not $DryRun) { Set-Content -Path (Join-Path $BackupDir 'NEW-thirdparty-tree.txt') -Value $THIRDPARTY -Encoding ascii }
    } else {
        Warn "$THIRDPARTY already has a ThirdParty installed: writing on top (the target's bulk.token/device.id are preserved)."
    }

    Phase '3/7' "PUSH the thirdparty tree -> $THIRDPARTY"
    # /blackbox space check BEFORE writing (if full, it offers to free flight
    # logs/coredumps or aborts). NeedMB = real staging size (or estimated in dry-run).
    $needMB = if ($DryRun) { 7 + $(if ($WantAnalog) { 10 } else { 0 }) + $(if ($WantFontEngine) { 100 } else { 0 }) } else { [int][math]::Ceiling($stInfo.SizeMB) }
    Ensure-BlackboxSpace -NeedMB $needMB
    # Set SELinux to permissive (MANDATORY: a clean unit boots Enforcing and without
    # this 'mount -o remount,rw /vendor' + writes fail -> abort here, before touching
    # anything, if it cannot be achieved).
    Set-Permissive -Mandatory
    # FRESH install (the tree did not exist before this run; marked in Phase 2):
    # clean any partial leftovers from previous attempts (e.g. the nested 'or/' left by
    # the 8.3 short-name path bug) so the push is clean. Only if fresh (if there was a
    # legitimate ThirdParty, it is NOT touched: the marker would not have been written).
    if (Test-Path (Join-Path $BackupDir 'NEW-thirdparty-tree.txt')) {
        Adb-Write @('shell', "rm -rf '$THIRDPARTY'") 'clean partial thirdparty tree from previous attempts (fresh install)'
    }
    Adb-Write @('shell', "mkdir -p '$THIRDPARTY_PARENT'") "mkdir $THIRDPARTY_PARENT"
    # Push file by file with a progress bar: 'adb push <dir>' without a TTY shows no
    # progress and the user would not know how it is going. (It also avoids nesting thirdparty/thirdparty.)
    # Under -DryRun the staging was not created: we do not enumerate (only describe).
    if ($DryRun) {
        Say "(dry-run) adb push of the staged tree -> $THIRDPARTY (file by file with a progress bar)"
    } else {
        $pFiles = @(Get-ChildItem $stageThirdParty -Recurse -File)
        $pTotal = [Math]::Max(1, ($pFiles | Measure-Object Length -Sum).Sum)
        # ROBUST relative path with Resolve-Path -Relative: immune to the mismatch between
        # the SHORT 8.3 name of %TEMP% (e.g. 'USERNA~1', 8 chars) and the LONG one returned
        # by Get-ChildItem (e.g. 'UserName', 10) -- which with Substring cut 'thirdparty' -> 'or' and
        # nested everything under /blackbox/system/thirdparty/or/. Resolve-Path works on resolved
        # paths, not on string lengths, so it gives the correct relative path.
        Push-Location $stageThirdParty
        try {
            $pDirs = @($THIRDPARTY) + @(Get-ChildItem -Recurse -Directory | ForEach-Object {
                        "$THIRDPARTY/" + ((Resolve-Path -LiteralPath $_.FullName -Relative) -replace '^\.[\\/]+', '' -replace '\\', '/') })
            Say ("Tree to copy: {0} files, {1:N1} MB, {2} folders" -f $pFiles.Count, ($pTotal / 1MB), $pDirs.Count)
            $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
            try {
                for ($k = 0; $k -lt $pDirs.Count; $k += 40) {
                    $chunk = $pDirs[$k..([Math]::Min($k + 39, $pDirs.Count - 1))] | ForEach-Object { "'$_'" }
                    & $AdbPath -s $Serial shell "mkdir -p $($chunk -join ' ')" 2>&1 | Out-Null
                }
                $pi = 0; $pSent = 0
                foreach ($pf in $pFiles) {
                    $pi++
                    $rel = (Resolve-Path -LiteralPath $pf.FullName -Relative) -replace '^\.[\\/]+', '' -replace '\\', '/'
                    Write-Progress -Id 2 -Activity 'Copying ThirdParty to the goggles' `
                        -Status ("{0}/{1}  {2:N1}/{3:N1} MB  {4}" -f $pi, $pFiles.Count, ($pSent / 1MB), ($pTotal / 1MB), $rel) `
                        -PercentComplete ([int](100 * $pSent / $pTotal))
                    $o = & $AdbPath -s $Serial push $pf.FullName "$THIRDPARTY/$rel" 2>&1
                    if ($LASTEXITCODE -ne 0) { $o | ForEach-Object { Write-Host "   $_" }; Die "adb push failed at $rel (exit $LASTEXITCODE)" }
                    $pSent += $pf.Length
                    if ($pi % 25 -eq 0 -or $pi -eq $pFiles.Count) {
                        Say ("   {0,4}/{1} files  {2,6:N1}/{3:N1} MB" -f $pi, $pFiles.Count, ($pSent / 1MB), ($pTotal / 1MB))
                    }
                }
            } finally { $ErrorActionPreference = $prev }
        } finally { Pop-Location }
        Write-Progress -Id 2 -Activity 'Copying ThirdParty to the goggles' -Completed
    }

    # Sanity check BEFORE touching /vendor: confirm adb push dropped the tree at
    # /blackbox/system/thirdparty and not nested at /blackbox/system/thirdparty/thirdparty.
    if (-not $DryRun) {
        if (-not (Dev-Exists "$THIRDPARTY/sbin/pluginloaderd")) {
            Die "Sanity check FAILED: $THIRDPARTY/sbin/pluginloaderd not found after adb push (possible nesting). Aborting BEFORE touching /vendor."
        }
        Ok "Sanity check OK: $THIRDPARTY/sbin/pluginloaderd present on target."
    }

    # Create the empty subfolders we excluded from the source so ThirdParty boots clean.
    Adb-Write @('shell', "mkdir -p '$THIRDPARTY/var/log' '$THIRDPARTY/var/recovery' '$THIRDPARTY/var/originals' '$THIRDPARTY/var/security' '$THIRDPARTY/var/cache' '$THIRDPARTY/run/preload' '$THIRDPARTY/run/services'") 'create empty var/ and run/ subfolders'
    # Adjust permissions. CRITICAL: 'a+rX' is NOT enough because it only ADDS bits; adb push/mkdir
    # leave the tree at 0777 (world/group-writable) and 'thirdparty_runtime_prepare' (libexec/thirdparty-gui-worker)
    # does an anti-tampering validation of the path /blackbox/system/thirdparty/{,run}: if any component is
    # group/other-writable (mode & 0o22) it aborts with -1 -> 'main' logs in gui-boot.log
    # "runtime-prepare code=6" and does NOT launch pluginloaderd (dead daemon -> empty settings, ADB
    # does not persist). That is why we use u=rwX,go=rX (REMOVES go-w): dirs 0755, files 0644, execs 0755.
    # 'run/' is re-set to 0700 just below (a check requirement). Confirmed on hardware 2026-12-05
    # (SESION_GAFAS_20261204.md Paso 26, memory thirdparty-perms-0777-runtime-prepare).
    Adb-Write @('shell', "chmod -R u=rwX,go=rX '$THIRDPARTY' 2>/dev/null; true") 'chmod -R u=rwX,go=rX (removes go-w: runtime-prepare anti-tampering requirement)'
    Adb-Write @('shell', "find '$THIRDPARTY/sbin' '$THIRDPARTY/bin' '$THIRDPARTY/libexec' -type f -exec chmod 0755 {} + 2>/dev/null; true") 'chmod 0755 executables'
    Adb-Write @('shell', "chmod 0700 '$THIRDPARTY/run' '$THIRDPARTY/run/preload' '$THIRDPARTY/run/services'") 'chmod 0700 runtime directories'
    Adb-Write @('shell', "rm -f $THIRDPARTY/run/*.pid $THIRDPARTY/run/*.lock $THIRDPARTY/run/*.sock $THIRDPARTY/run/gui-adopted $THIRDPARTY/run/bulk.status $THIRDPARTY/run/upgrade-guard.status 2>/dev/null; true") 'clean transient state'
    # goggles-ui settings persistence (sound, warnings, design): these are VFR stores that
    # goggles-ui REWRITES when the user toggles a setting. Its writer (vfr_save_path -> vfr_latest)
    # rejects the file unless its mode is EXACTLY 0600 ((mode & 0o77)==0); any group/other bit
    # (e.g. the 0644 left by 'chmod -R u=rwX,go=rX' above) makes every Settings toggle fail with
    # "handler failed (-1)" even though the menu renders. The files are copied from the source unit,
    # so fix their mode here. Validated on hardware 2026-12-05 (SESION_GAFAS_20261204.md Paso 30).
    $vfrConfs = @('etc/goggles-ui-audio.conf', 'etc/goggles-ui-warnings.conf', 'etc/ui-design.json') |
                ForEach-Object { "'$THIRDPARTY/$_'" }
    Adb-Write @('shell', "for f in $($vfrConfs -join ' '); do [ -f `"`$f`" ] && chmod 0600 `"`$f`"; done; true") 'chmod 0600 goggles-ui VFR settings stores (audio/warnings/design)'
    if ($WantAnalog) {
        # analog-video receiver gate (libanalog_loader.so session preflight):
        # - etc/plugins/analog-video.s2.lock must EXIST (opened without O_CREAT), be a regular
        #   empty file with mode EXACTLY 0600; any other mode (e.g. 0644/0666) makes the loader
        #   report a synthetic "S2 lock open/ownership errno=1 (EPERM)" and the session never starts.
        # - etc/plugins/analog-video.state (seeded in staging) must not be group/other-writable;
        #   0600 root matches what was validated on hardware.
        $avLock  = "$THIRDPARTY/etc/plugins/analog-video.s2.lock"
        $avState = "$THIRDPARTY/etc/plugins/analog-video.state"
        Adb-Write @('shell', "mkdir -p '$THIRDPARTY/etc/plugins' && rm -f '$avLock' && : > '$avLock' && chmod 0600 '$avLock' '$avState' && chown root:root '$avLock' '$avState'") 'analog-video: create .s2.lock (0600) + durable state 0600 (receiver gate)'
    }
    if ($WantFontEngine) {
        # font-engine VFR stores (settings/catalog/active font) also require mode EXACTLY 0600,
        # same writer family as goggles-ui/analog (vfr_save_path -> vfr_latest). The blanket chmod
        # above left them 0644. Set them (if present) so font selection / night toggle persist.
        $feVfr = @('var/state/font-engine.conf',
                   'var/state/font-engine-metadata/index.json',
                   'var/state/font-engine-metadata/settings.json',
                   'var/state/font-engine-active/manifest.record') |
                 ForEach-Object { "'$THIRDPARTY/$_'" }
        Adb-Write @('shell', "for f in $($feVfr -join ' '); do [ -f `"`$f`" ] && chmod 0600 `"`$f`"; done; true") 'chmod 0600 font-engine VFR stores (conf/catalog/active)'
        # The core 'thirdparty-resource-io' helper needs its cache dir to ingest/render fonts; without it
        # font selection fails with 'resource-io.session.open failed rc=-1'. var/cache is excluded
        # from staging (regenerable), so create the dir here (0700 root). Validated 2026-12-05.
        Adb-Write @('shell', "mkdir -p '$THIRDPARTY/var/cache/resource-io/objects' '$THIRDPARTY/var/cache/resource-io/slots' && chown -R root:root '$THIRDPARTY/var/cache/resource-io' && chmod 0700 '$THIRDPARTY/var/cache/resource-io' '$THIRDPARTY/var/cache/resource-io/objects' '$THIRDPARTY/var/cache/resource-io/slots'") 'font-engine: create var/cache/resource-io (0700) for font ingestion'
    }

    Phase '4/7' 'BOOT HOOK in /vendor (files + SELinux labels + default.prop)'
    # The only moment in the whole script where /vendor is mounted writable (restored to ro at the end of this phase).
    Adb-Write @('shell', 'mount -o remount,rw /vendor') 'remount rw /vendor'
    # Verify /vendor actually became rw (if SELinux was not permissive, the remount
    # "succeeds" but writes fail -> abort here with a clear message).
    if (-not $DryRun) {
        $vmnt = Adb-Read @('shell', "grep -F ' /vendor ' /proc/mounts | head -n1")
        if ($vmnt -notmatch '\brw\b') { Die "Could not mount /vendor rw ('$($vmnt.Trim())'). Check SELinux permissive (toolya) and try again." }
        Ok '/vendor mounted rw'
    }
    # In-device backup /vendor/lib64/thirdparty-default.prop.stock (same convention as thirdparty-gui-files / thirdparty-removal).
    if (-not (Dev-Exists $PROP_STOCK)) {
        Adb-Write @('shell', "cp '$VENDOR_PROP' '$PROP_STOCK' && chmod 0644 '$PROP_STOCK' && chcon u:object_r:vendor_file:s0 '$PROP_STOCK'") 'save backup /vendor/lib64/thirdparty-default.prop.stock'
    }
    Adb-Write @('push', $srcGuiBoot,  "$VENDOR_LIB64/$guiBootName")  "push $guiBootName"
    Adb-Write @('push', $srcBootPrep, "$VENDOR_LIB64/$bootPrepName") "push $bootPrepName"
    Adb-Write @('push', $srcJson,     $BOOT_JSON)                    'push thirdparty-gui.json (dji.json + self_lib)'
    Adb-Write @('shell', "chmod 0644 '$BOOT_JSON' '$VENDOR_LIB64/$guiBootName' '$VENDOR_LIB64/$bootPrepName'") 'chmod 0644 vendor artifacts'

    # Exact SELinux labels (confirmed in libexec/thirdparty-gui-files and libexec/thirdparty-removal):
    # They are critical because on cold boot, dji_glasses reads thirdparty-gui.json and loads
    # libthirdparty-gui-boot-*.so WHILE SELinux is still enforcing (before boot-prep sets it permissive).
    Adb-Write @('shell', "chcon u:object_r:vendor_file:s0 '$VENDOR_LIB64/$guiBootName' '$VENDOR_LIB64/$bootPrepName'") 'chcon vendor_file on the boot libraries'
    Adb-Write @('shell', "chcon u:object_r:system_file:s0 '$BOOT_JSON'") 'chcon system_file on thirdparty-gui.json'

    # Add the single line ro.boot.json=... to the end of /vendor/default.prop (if not already there).
    # Using '>>' preserves the inode and the original SELinux context of /vendor/default.prop.
    Adb-Write @('shell', "grep -qxF '$ROBOOT_LINE' '$VENDOR_PROP' || echo '$ROBOOT_LINE' >> '$VENDOR_PROP'") 'add ro.boot.json to /vendor/default.prop (idempotent)'
    Adb-Write @('shell', 'sync; mount -o remount,ro /vendor') 'sync + remount ro /vendor'

    # Self-check with ThirdParty's own binary helper (read-only): it should return 'installed'.
    if (-not $DryRun -and (Dev-Exists $GUI_FILES)) {
        $insp = (Adb-Read @('shell', "'$GUI_FILES' inspect 2>&1")).Trim()
        if ($insp -eq 'installed') { Ok "thirdparty-gui-files inspect -> '$insp' (hook validated by ThirdParty)." }
        else { Warn "thirdparty-gui-files inspect returned '$insp' (expected 'installed'). Review before continuing if the boot fails." }
    }

    Phase '5/7' 'REBOOT (mandatory to activate the boot hook)'
    # Robust reboot: if software reboot is vetoed (typical on these G3 units),
    # Invoke-DeviceReboot asks for a physical reboot and waits to detect it (no hang, no false OK).
    [void](Invoke-DeviceReboot)
    if (-not $DryRun) {
        Say 'Waiting for the goggles to finish booting and come back over ADB...'
        if (Adb-WaitDevice) {
            Ok 'Device reconnected over ADB.'
        } else {
            Warn 'ADB did NOT return within the timeout. The ThirdParty tree and the /vendor hook ARE already installed.'
            Warn 'Look at the goggles SCREEN: if the ThirdParty menu appears, the install worked (ADB is only for verify/rollback).'
            Warn 'To recover ADB: reconnect via USB and reopen it with toolya (MI_04 WinUSB + toolya adb --yes). Then you can re-verify or -Rollback.'
        }
        # Clean up the temp staging folder in %TEMP%.
        if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir -ErrorAction SilentlyContinue }
    }
}

# ================================================================================
# PHASE 6 -- POST-BOOT VERIFICATION (100% READ-ONLY)
# Polls every 3 s (up to $BootWaitSeconds) showing live the real phases of
# var/log/gui-boot.log (begin -> plans-ready -> gui-adopted -> usb-ready -> complete)
# and checks ro.boot.json, pluginloaderd, bulk.token, device.id and preload-shim.log.
# ================================================================================
Phase '6/7' 'POST-BOOT VERIFICATION'
$verSummary = [ordered]@{}
if ($DryRun) {
    Say '(dry-run) on-device verification skipped.'
} else {
    Say "Waiting for ThirdParty to finish booting (up to ${BootWaitSeconds}s; gui-boot usually takes ~25-30s)..."
    # Cap every adb read from here on: after a ThirdParty reboot the ADB transport is reset
    # when sys.usb.config is re-applied, and an in-flight 'adb shell' can hang forever.
    $script:AdbTimeoutSec = 10
    $start = Get-Date; $step = 3; $bootDone = $false; $lastPhase = ''
    while (((Get-Date) - $start).TotalSeconds -lt $BootWaitSeconds) {
        Start-Sleep -Seconds $step
        $elapsed = [int]((Get-Date) - $start).TotalSeconds
        $glog = Adb-Read @('shell', "tail -n 15 '$GUI_BOOT_LOG' 2>/dev/null")
        $slog = Adb-Read @('shell', "tail -n 20 '$SHIM_LOG' 2>/dev/null")
        $ps   = Adb-Read @('shell', 'ps -A 2>/dev/null | grep -E "pluginloader|dji_glasses"')
        $phaseHit = ''
        foreach ($line in ($glog -split "`n")) {
            if ($line -match 'gui-boot: (phase=\S+|complete)') { $phaseHit = $line.Trim() }
        }
        if ($phaseHit -and $phaseHit -ne $lastPhase) {
            Say "  [+${elapsed}s] $phaseHit"
            $lastPhase = $phaseHit
        } else {
            Say "  [+${elapsed}s] checking processes/logs..."
        }
        if (($glog -match 'gui-boot: complete') -or ($ps -match 'pluginloaderd' -and $slog -match 'libgoggles_ui\.so')) {
            $bootDone = $true
            break
        }
    }
    if (-not $bootDone) { Warn "Reached the ${BootWaitSeconds}s timeout; showing the observed state:" }

    if ($effMode -eq 'core') {
        $rb = Dev-Getprop 'ro.boot.json'
        if ($rb -eq $BOOT_JSON) { Ok "ro.boot.json = '$rb'"; $verSummary['ro.boot.json'] = 'OK' }
        else { Warn "ro.boot.json = '$rb' (expected $BOOT_JSON)"; $verSummary['ro.boot.json'] = "WARN ($rb)" }

        $ps = Adb-Read @('shell', 'ps -A 2>/dev/null | grep -E "pluginloader|dji_glasses"')
        if ($ps -match 'pluginloaderd') { Ok 'pluginloaderd running.'; $verSummary['pluginloaderd'] = 'OK' }
        else { Warn 'pluginloaderd does NOT appear to be running.'; $verSummary['pluginloaderd'] = 'WARN' }

        if (Dev-Exists $BULK_TOKEN) { Ok 'The target generated its own etc/bulk.token.'; $verSummary['bulk.token'] = 'OK' }
        else { Warn 'etc/bulk.token does not exist yet (pluginloader-bulk creates it).'; $verSummary['bulk.token'] = 'PENDING' }

        if (Dev-Exists $DEVICE_ID) { Ok 'The target generated its own var/security/device.id.'; $verSummary['device.id'] = 'OK' }
        else { Say 'var/security/device.id will be created on first use of thirdparty-security.'; $verSummary['device.id'] = 'ON-DEMAND' }
    }

    # Since we excluded var/log in staging, any appearance of libgoggles_ui.so here
    # comes 100% from this real boot on the target goggles (no false positives).
    $log = Adb-Read @('shell', "tail -n 40 '$SHIM_LOG' 2>/dev/null")
    if ($log -match 'libgoggles_ui\.so') { Ok 'preload-shim.log confirms libgoggles_ui.so loaded (fresh log).'; $verSummary['goggles-ui'] = 'OK' }
    else { Warn 'libgoggles_ui.so not visible in preload-shim.log yet.'; $verSummary['goggles-ui'] = 'WARN' }

    if ($effMode -eq 'core' -and $WantAnalog) {
        # analog-video: confirm the plugin loaded and the receiver-gate files are as required.
        # (The live receiver session itself starts only when the user selects the Analog source.)
        if ($log -match 'libanalog_video\.so') { Ok 'preload-shim.log confirms libanalog_video.so loaded.'; $verSummary['analog-video'] = 'OK' }
        else { Warn 'libanalog_video.so not visible in preload-shim.log yet.'; $verSummary['analog-video'] = 'WARN' }
        $gate = Adb-Read @('shell', "stat -c '%a %s %U' '$THIRDPARTY/etc/plugins/analog-video.s2.lock' '$THIRDPARTY/etc/plugins/analog-video.state' 2>&1")
        $gl = @($gate -split "`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ })
        if ($gl.Count -eq 2 -and $gl[0] -eq '600 0 root' -and $gl[1] -eq '600 8192 root') {
            Ok 'analog-video gate files OK (.s2.lock 0600 empty, .state 0600 8192 B). Select the Analog source to start the receiver.'
            $verSummary['analog-gate'] = 'OK'
        } else { Warn "analog-video gate files not as expected: $($gl -join ' | ')"; $verSummary['analog-gate'] = 'WARN' }
    }
    if ($effMode -eq 'core' -and $WantFontEngine) {
        # font-engine: confirm the OSD font plugin loaded.
        if ($log -match 'libfont_engine\.so') { Ok 'preload-shim.log confirms libfont_engine.so loaded.'; $verSummary['font-engine'] = 'OK' }
        else { Warn 'libfont_engine.so not visible in preload-shim.log yet.'; $verSummary['font-engine'] = 'WARN' }
    }

    if (Dev-Exists $PLCTL) {
        $cmds = Adb-Read @('shell', "'$PLCTL' command list 2>/dev/null || '$PLCTL' commands 2>/dev/null")
        if ($cmds -match 'goggles-ui') { Ok 'pluginloaderctl lists goggles-ui.* commands'; $verSummary['pluginloaderctl'] = 'OK' }
        else { Warn 'pluginloaderctl did not show goggles-ui.* (check syntax/state by hand).'; $verSummary['pluginloaderctl'] = 'WARN' }
    }
    $script:AdbTimeoutSec = 0   # back to the fast (untimed) path for anything after verification
}

# ================================================================================
# PHASE 7 -- PC DRIVER (restore libusb on MI_04 for DJI Assistant)
# If MI_04 was switched to WinUSB to run toolya, DJI Assistant does not recognize the
# goggles until MI_04 is restored to libusb. Only applied if you are Administrator; if
# not, it prints the exact command so you can run it elevated whenever you want.
# ================================================================================
Phase '7/7' "PC DRIVER (restore libusb on MI_$DriverMi for DJI Assistant)"
Restore-PcDriver

# ================================================================================
# FINAL SUMMARY + EXACT ROLLBACK COMMAND
# ================================================================================
Write-Host ''
Write-Host '================ FINAL SUMMARY ================' -ForegroundColor Cyan
Say "Installed mode : $effMode $(if ($DryRun) { '(DRY-RUN -- no changes)' })"
foreach ($k in $verSummary.Keys) { Say ("  {0,-16} : {1}" -f $k, $verSummary[$k]) }
Say 'Check on the goggles screen that the ThirdParty menu appears.'
Say "Local backup   : $BackupDir"
Say "To revert      : .\framework\install\install-thirdparty.ps1 -Serial $Serial -Rollback -BackupDir `"$BackupDir`""
if ($script:Transcript) { try { Stop-Transcript | Out-Null } catch {} }
