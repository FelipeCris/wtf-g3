<#
.SYNOPSIS
  UNIVERSAL, agnostic uninstaller for the framework (ThirdParty) on a DJI Goggles 3.
  Returns the goggles to stock AND leaves them recognizable/updatable by DJI Assistant 2,
  regardless of what was installed (v1 full/analog/font, v2 full/analog, or a partial
  / inconsistent install). No firmware reflash.

.DESCRIPTION
  Two paths, picked automatically (superset of the previous behavior):

  PRIMARY (clean): if the on-device official remover is present
  ($THIRDPARTY/libexec/thirdparty-removal + thirdparty-gui-files), drive it. Layout is DETECTED, not
  assumed: first try THIRDPARTY_REMOVAL_LAYOUT=gui and, if that does not report success, retry
  letting the remover auto-detect its layout (the v2 remover sets GUI_LAYOUT=1 when
  $ROOT/etc/boot-entry exists). On G3 FW 38460 the layout is gui-v1.

  FALLBACK (forced cleanup, the key to agnosticity): when the official remover is ABSENT
  (partial install / a variant without libexec) OR it reports failure, this script does
  NOT abort. It performs a manual cleanup equivalent to the remover + clean-goggles:
    a. Restore /vendor: remount rw; restore /vendor/default.prop from
       /vendor/lib64/thirdparty-default.prop.stock if present, else strip the single
       'ro.boot.json=...' line; delete thirdparty-gui.json + thirdparty-default.prop.stock and any
       *thirdparty*/*pluginloader* .so in /vendor/lib64; remount ro. (gps.default.so is NOT
       touched: gui-v1 keeps it stock.)
    b. Stop framework services (pluginloaderd, pluginloader-{bulk,webui,log-tcp}),
       unmount the dji_* and shim bind-mounts and the run/ tmpfs.
    c. Delete /blackbox/system/thirdparty (incl. *_exec files: SELinux Permissive via toolya
       if needed, like clean-goggles), /blackbox/system/thirdparty-update and /dev/.thirdparty_*.
    d. Purge plugin state so reinstalling is clean. All of var/state/{enabled,runtime},
       var/cache/resource-io, font-engine-active/metadata/.conf, analog-video.state and
       *.s2.lock live INSIDE /blackbox/system/thirdparty, so deleting that tree covers them;
       this is verified explicitly.

  DJI-ASSISTANT-READY (both paths, before the reboot):
    - UPGRADE-GUARD: libthirdparty-upgrade-guard.so bind-mounts /system/bin/dji_upgrade (the
      DJI error 1-214-2 / 0xd6bc00 "uninstall ThirdParty and reboot before updating"). The bind
      is a RUNTIME mount (it does NOT persist in /system, which is dm-verity ro), so a
      reboot clears it; this script also unmounts it explicitly and verifies it is gone.
    - USB DRIVER: the script does NOT assume the current MI_04 driver. If it needs toolya
      (no-ADB fallback or SELinux permissive) it detects the bound driver and switches to
      WinUSB only when it is not already there; at the finish it restores MI_04 to libusb
      (DJIService/fs_usb.dll uses libusb0_dji.dll; WinUSB is only for toolya) and verifies
      the bound driver. Keep -SkipDriver to skip the libusb restore.
    - Verifies no framework processes remain and the stock dji_glasses is the one running.

  IDEMPOTENT: if the unit is already stock (no /blackbox/system/thirdparty, no ro.boot.json in
  default.prop, no dji_upgrade bind), it ensures the libusb driver and EXITS 0 ("nothing
  to do"), never an error.

  REBOOT: software reboot via the kernel sysrq hard trigger (the only software reboot that
  works on this G3; SESION_ADB_FRAMEWORK_V2_20261211.md §5.1), with a manual power-cycle
  fallback. IMPORTANT: after uninstalling, ADB does NOT persist on the next boot (that
  persistence was the framework's). The goggles boot STOCK with ADB OFF -- expected, not a
  failure. Anything that needs ADB (driver restore, on-device verification) is done BEFORE
  the reboot; confirming the stock boot in DJI Assistant is a manual post-reboot step.

.PARAMETER Serial     ADB serial (auto-detected if a single device is connected).
.PARAMETER Yes        Skip the interactive 'type YES to confirm' prompt.
.PARAMETER NoReboot   Do everything except the final reboot (you reboot manually).
.PARAMETER SkipDriver Do not restore the MI_04 USB driver to libusb at the end.
.PARAMETER ForceClean Skip the official remover and go straight to the forced cleanup
                      (useful for an inconsistent/partial install).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File uninstall-thirdparty.ps1
#>
param(
    [string]$Serial = '',
    [string]$AdbPath = '',
    [string]$ToolyaPath = '',
    [switch]$Yes,
    [switch]$NoReboot,
    [switch]$SkipDriver,
    [switch]$ForceClean,
    [string]$DriverMi = '04'
)

# 'Continue', not 'Stop': this script shells out to adb/toolya, and PowerShell 5.1 turns a
# native command's stderr (e.g. adb's "* daemon not running; starting now") into a terminating
# NativeCommandError under 'Stop'. All real error handling here is explicit (result checks).
$ErrorActionPreference = 'Continue'
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$THIRDPARTY    = '/blackbox/system/thirdparty'
$REMOVER  = "$THIRDPARTY/libexec/thirdparty-removal"
$GUIFILES = "$THIRDPARTY/libexec/thirdparty-gui-files"

function Ts   { Get-Date -Format 'HH:mm:ss' }
function Say  ($m) { Write-Host "[$(Ts)][uninstall] $m" }
function Ok   ($m) { Write-Host "[$(Ts)][uninstall][OK] $m" -ForegroundColor Green }
function Warn ($m) { Write-Host "[$(Ts)][uninstall][WARN] $m" -ForegroundColor Yellow }
function Die  ($m) { Write-Host "[$(Ts)][uninstall][ABORT] $m" -ForegroundColor Red; exit 1 }

# ---- Resolve tool paths (standalone in repo, or inside the portable bundle) ----
$here = $PSScriptRoot
if (-not $AdbPath) {
    foreach ($c in @((Join-Path $here 'tools\adb.exe'), (Join-Path $here 'adb.exe'),
                     (Join-Path $here '..\..\env\platform-tools\platform-tools\adb.exe'))) {
        if (Test-Path $c) { $AdbPath = (Resolve-Path $c).Path; break }
    }
    if (-not $AdbPath) { $AdbPath = 'adb' }
}
if (-not $ToolyaPath) {
    foreach ($c in @((Join-Path $here 'tools\toolya.exe'), (Join-Path $here 'toolya.exe'),
                     (Join-Path $here '..\..\env\toolya\toolya.exe'))) {
        if (Test-Path $c) { $ToolyaPath = (Resolve-Path $c).Path; break }
    }
}

function Adb-Read {
    param([string[]]$A)
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $AdbPath -s $Serial @A 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $prev }
    return ($out -join "`n")
}
# Runs a (best-effort) mutating shell line and prints output; never aborts on nonzero.
function Adb-Shell {
    param([string]$Cmd, [string]$What)
    if ($What) { Say "-> $What" }
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & $AdbPath -s $Serial shell $Cmd 2>&1 | ForEach-Object { if ("$_".Trim()) { Write-Host "   $_" } } }
    finally { $ErrorActionPreference = $prev }
}
function Dev-Exists ($p) { return ((Adb-Read @('shell', "[ -e '$p' ] && echo YES || echo NO")).Trim() -eq 'YES') }
function Dev-Getprop ($p) { return (Adb-Read @('shell', "getprop $p")).Trim() }
function Dev-Uptime {
    $o = (Adb-Read @('shell', 'cat /proc/uptime 2>/dev/null')).Trim()
    if ($o -match '^([0-9]+)') { return [int]$Matches[1] }
    return -1
}
# Count of default.prop lines that set the boot hook (0 = stock).
function Dev-HookInProp { return (Adb-Read @('shell', "grep -c '^ro.boot.json=' /vendor/default.prop 2>/dev/null")).Trim() }
# Count of /vendor/lib64 files that look like framework artifacts (0 = clean).
function Dev-VendorLeftover { return (Adb-Read @('shell', "ls /vendor/lib64/ 2>/dev/null | grep -iE 'thirdparty|pluginloader' | wc -l")).Trim() }
# Count of /proc/mounts entries binding /system/bin/dji_upgrade (0 = no upgrade-guard).
function Dev-UpgradeGuardMounts { return (Adb-Read @('shell', "grep -c ' /system/bin/dji_upgrade ' /proc/mounts 2>/dev/null")).Trim() }
# Count of running framework processes (pluginloader*; excludes grep itself).
function Dev-FrameworkProcs { return (Adb-Read @('shell', "ps -A -o NAME 2>/dev/null | grep -iE 'pluginloader' | grep -v grep | wc -l")).Trim() }

# ---- MI_04 USB driver detection (PC side). We do NOT assume a driver: detect it and
#      switch to WinUSB ONLY when toolya is actually needed; the finish restores libusb. ----
function Get-Mi04Service {
    try {
        $d = Get-PnpDevice -PresentOnly -ErrorAction Stop | Where-Object { $_.InstanceId -match "VID_2CA3.*MI_$DriverMi" } | Select-Object -First 1
        if (-not $d) { return $null }
        return "$(( $d | Get-PnpDeviceProperty -KeyName 'DEVPKEY_Device_Service' -ErrorAction Stop).Data)"
    } catch { return $null }
}
function Test-IsAdmin { return ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) }
# toolya drives MI_04 over DUML and REQUIRES the WinUSB backend. Detect the current driver
# and switch to WinUSB only if it is not already WinUSB. Returns $true if WinUSB is in place.
function Ensure-WinUsbForToolya {
    $svc = Get-Mi04Service
    if ($svc -match '(?i)winusb') { Say "MI_$DriverMi already on WinUSB (service '$svc')."; return $true }
    $drv = Join-Path $here 'tools\set-goggles-driver.ps1'
    if (-not (Test-Path $drv)) { $drv = Join-Path $here '..\..\capture-kit\set-goggles-driver.ps1' }
    if (-not (Test-Path $drv)) { Warn "MI_$DriverMi driver is '$svc' (not WinUSB) and set-goggles-driver.ps1 is missing; toolya may fail."; return $false }
    if (-not (Test-IsAdmin)) { Warn "MI_$DriverMi is '$svc'; toolya needs WinUSB. Re-run as Administrator so the driver can be switched."; return $false }
    $bundled = Join-Path $here 'tools\drivers\winusb'   # bundle INF fallback for a fresh PC
    $dargs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',$drv,'-Driver','winusb','-Mi',$DriverMi)
    if (Test-Path $bundled) { $dargs += @('-BundledDrivers', $bundled) }
    Say "MI_$DriverMi is '$svc'; switching to WinUSB for toolya..."
    & powershell @dargs 2>&1 | ForEach-Object { Write-Host "   $_" }
    $svc = Get-Mi04Service
    if ($svc -match '(?i)winusb') { Ok "MI_$DriverMi now on WinUSB."; return $true }
    Warn "Could not confirm MI_$DriverMi on WinUSB (now '$svc'); toolya may fail."; return $false
}

# ---- Detect the device ----
function Get-OnlineSerials {
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $raw = & $AdbPath devices 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $prev }
    return @($raw | Where-Object { $_ -match '^\S+\s+device$' } | ForEach-Object { ($_ -split '\s+')[0] })
}
& $AdbPath start-server *> $null
if (-not $Serial) {
    $serials = @(Get-OnlineSerials)
    if ($serials.Count -eq 0) {
        if ($ToolyaPath -and (Test-Path $ToolyaPath)) {
            [void](Ensure-WinUsbForToolya)   # toolya needs WinUSB; detect + switch only if needed
            Warn 'No ADB device. Trying to enable root ADB with toolya (up to 30s)...'
            & $AdbPath kill-server *> $null
            $tj = Start-Job -ScriptBlock {
                param($t)
                $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
                $OutputEncoding = $_utf8NoBom
                try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
                & $t adb --yes 2>&1
            } -ArgumentList $ToolyaPath
            if (Wait-Job $tj -Timeout 30) { Receive-Job $tj | ForEach-Object { Write-Host "   $_" } }
            else { Warn '   toolya timed out (device not reachable over USB DUML).'; Stop-Job $tj -ErrorAction SilentlyContinue }
            Remove-Job $tj -Force -ErrorAction SilentlyContinue
            Get-Process toolya -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 3; & $AdbPath start-server *> $null
            $serials = @(Get-OnlineSerials)
        }
    }
    if ($serials.Count -eq 0) { Die 'No goggles over ADB. Connect ONE pair (powered on) and retry. (If they are already stock, ADB is OFF by design; nothing to uninstall.)' }
    if ($serials.Count -gt 1) { Die "More than one ADB device: $($serials -join ', '). Pass -Serial." }
    $Serial = $serials[0]
}
Say "Device: $Serial"

# ---- MI_04 -> libusb (robust, idempotent). Shared by the stock-exit and the finish. ----
function Restore-LibusbDriver {
    if ($SkipDriver) { Say '(-SkipDriver) USB driver not touched.'; return }
    $drv = Join-Path $here 'tools\set-goggles-driver.ps1'
    if (-not (Test-Path $drv)) { $drv = Join-Path $here '..\..\capture-kit\set-goggles-driver.ps1' }
    if (-not (Test-Path $drv)) { Warn 'set-goggles-driver.ps1 not found; cannot restore the libusb driver. Install it manually for DJI Assistant.'; return }
    $bundled = Join-Path $here 'tools\drivers\libusb'   # bundle INF fallback for a fresh PC
    $dargs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',$drv,'-Driver','libusb','-Mi',$DriverMi)
    if (Test-Path $bundled) { $dargs += @('-BundledDrivers', $bundled) }
    Say "Restoring MI_$DriverMi USB driver to libusb (for DJI Assistant)..."
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & powershell @dargs 2>&1 | ForEach-Object { Write-Host "   $_" }; $rc = $LASTEXITCODE } finally { $ErrorActionPreference = $prev }
    if ($rc -ne 0) { Warn "set-goggles-driver libusb returned $rc (needs Administrator, or use Zadig)." }
    # Verify the bound driver service (libusb0 => OK). Non-fatal if the query is unavailable.
    $svc = Get-Mi04Service
    if ($null -eq $svc) { Warn "Could not query MI_$DriverMi driver (Get-PnpDevice unavailable or device busy). Verify in Device Manager that DJI Assistant sees the goggles." }
    elseif ($svc -match '(?i)libusb') { Ok "MI_$DriverMi bound to libusb driver (service '$svc'). DJI Assistant will recognize the goggles." }
    else { Warn "MI_$DriverMi bound to '$svc' (not libusb). DJI Assistant may not recognize the goggles; run set-goggles-driver.ps1 -Driver libusb as Administrator." }
}

# ---- Root? (gentle: if already stock and we can tell, exit 0; else require root) ----
$uid = (Adb-Read @('shell', 'id -u')).Trim()
if ($uid -ne '0') {
    # Not root: try a read-only stock probe. If clearly stock, there is nothing to do.
    $vp = Dev-Exists $THIRDPARTY
    $hk = Dev-Getprop 'ro.boot.json'
    if (-not $vp -and (-not $hk -or $hk -eq '')) {
        Ok "Goggles appear to be stock already (no $THIRDPARTY, no ro.boot.json) and ADB is not root. Nothing to uninstall."
        Restore-LibusbDriver
        exit 0
    }
    Die "ADB is not root (uid=$uid). The framework's ADB is root; if a framework is installed, open root ADB (toolya) and retry."
}

# ---- State snapshot (drives idempotency + path choice) ----
$thirdpartyPresent = Dev-Exists $THIRDPARTY
$hookInProp   = Dev-HookInProp
$guardMounts  = Dev-UpgradeGuardMounts
Say "State: $THIRDPARTY present=$thirdpartyPresent ; ro.boot.json in default.prop=$hookInProp ; dji_upgrade bind-mounts=$guardMounts"

# ---- Idempotency: already stock -> ensure driver + exit 0 (never an error) ----
if (-not $thirdpartyPresent -and $hookInProp -eq '0' -and $guardMounts -eq '0') {
    Ok "Already stock: no $THIRDPARTY, no ro.boot.json in default.prop, no dji_upgrade bind. Nothing to uninstall."
    # Still remove any inert /vendor leftover + ensure libusb, so DJI Assistant is ready.
    Adb-Shell 'mount -o remount,rw /vendor 2>/dev/null; rm -f /vendor/lib64/thirdparty-gui.json /vendor/lib64/thirdparty-default.prop.stock 2>/dev/null; mount -o remount,ro /vendor 2>/dev/null; true' 'sweep inert /vendor leftovers (idempotent)'
    Restore-LibusbDriver
    exit 0
}

# ---- Confirm ----
Write-Host ''
Write-Host "This will UNINSTALL the framework from $Serial and reboot to stock." -ForegroundColor Cyan
Write-Host "It deletes $THIRDPARTY (Core + goggles-ui + any plugins), restores /vendor, and" -ForegroundColor Cyan
Write-Host "unblocks DJI firmware updates (removes the dji_upgrade guard)." -ForegroundColor Cyan
Write-Host "ADB will be OFF after the reboot (that persistence was the framework's) - normal." -ForegroundColor Cyan
if (-not $Yes) {
    $ans = Read-Host "Type YES to proceed"
    if ($ans -ne 'YES') { Die 'Not confirmed. Nothing was changed.' }
}

# ---- SELinux must be Permissive (for the /vendor remount and deleting *_exec files) ----
$enf = (Adb-Read @('shell', 'getenforce 2>/dev/null')).Trim()
Say "SELinux: $enf"
if ($enf -ne 'Permissive') {
    Adb-Read @('shell', 'setenforce 0 2>/dev/null') | Out-Null
    $enf = (Adb-Read @('shell', 'getenforce 2>/dev/null')).Trim()
    if ($enf -ne 'Permissive' -and $ToolyaPath -and (Test-Path $ToolyaPath)) {
        Warn 'Switching SELinux to Permissive with toolya (needed to remount /vendor rw and delete *_exec)...'
        [void](Ensure-WinUsbForToolya)   # toolya needs WinUSB; detect + switch only if needed
        & $AdbPath kill-server *> $null
        & $ToolyaPath selinux permissive --yes 2>&1 | ForEach-Object { Write-Host "   $_" }
        Start-Sleep -Seconds 2; & $AdbPath start-server *> $null
        $enf = (Adb-Read @('shell', 'getenforce 2>/dev/null')).Trim()
    }
    if ($enf -ne 'Permissive') { Warn "SELinux still '$enf'. Continuing best-effort; some deletes/remounts may fail and need a manual retry." }
    else { Ok 'SELinux Permissive.' }
}

# ================================================================================
# PRIMARY PATH: drive the official remover (layout detected, not assumed).
# ================================================================================
function Invoke-OfficialRemover([string]$LayoutEnv) {
    # $LayoutEnv = 'gui' to force gui layout, or '' to let thirdparty-removal auto-detect
    # (the v2 remover sets GUI_LAYOUT=1 from $ROOT/etc/boot-entry). Single-line, ';'-joined
    # and quote-free on purpose: a multi-line script loses its newlines through 'adb shell'
    # and PowerShell 5.1 mangles embedded double quotes.
    $envp = if ($LayoutEnv) { "THIRDPARTY_REMOVAL_LAYOUT=$LayoutEnv " } else { '' }
    $script = @(
        'W=/data/local/tmp/thirdparty-removal',
        'rm -rf $W; mkdir -p $W || exit 20',
        'cp /blackbox/system/thirdparty/libexec/thirdparty-gui-files $W/gui-files || exit 20',
        'chmod 0755 $W/gui-files || exit 20',
        'TOKEN=$(head -c 32 /dev/urandom | od -An -tx1 | tr -dc a-f0-9)',
        '[ ${#TOKEN} -eq 64 ] || exit 21',
        'echo $TOKEN > $W/ticket || exit 20',
        ($envp + '/blackbox/system/thirdparty/libexec/thirdparty-removal remove $TOKEN; rc=$?'),
        'echo REMOVAL_RC=$rc',
        'cat $W/result.json 2>/dev/null',
        'exit $rc'
    ) -join '; '
    $out = Adb-Read @('shell', $script)
    $out -split "`n" | ForEach-Object { if ($_.Trim()) { Write-Host "   $_" } }
    return (($out -match '"state":"removed"') -and ($out -match 'REMOVAL_RC=0'))
}

# ================================================================================
# FALLBACK PATH: forced manual cleanup (remover absent/failed or -ForceClean).
# ================================================================================
function Invoke-ForcedClean {
    Say 'Forced cleanup: restoring /vendor, stopping services, deleting the framework tree...'
    $fc = @(
        # a) restore /vendor (default.prop + remove the two inert files + any framework .so)
        'mount -o remount,rw /vendor 2>/dev/null',
        'if [ -f /vendor/lib64/thirdparty-default.prop.stock ]; then cp -f /vendor/lib64/thirdparty-default.prop.stock /vendor/default.prop; else grep -v ^ro.boot.json= /vendor/default.prop > /vendor/default.prop.tmp 2>/dev/null && cat /vendor/default.prop.tmp > /vendor/default.prop && rm -f /vendor/default.prop.tmp; fi',
        'umount /vendor/lib64/libpluginloader-shim.so 2>/dev/null',
        'rm -f /vendor/lib64/thirdparty-gui.json /vendor/lib64/thirdparty-default.prop.stock 2>/dev/null',
        'for so in /vendor/lib64/*thirdparty*.so /vendor/lib64/*pluginloader*.so; do [ -e $so ] && rm -f $so; done',
        'mount -o remount,ro /vendor 2>/dev/null',
        # b) stop framework services + unmount the bind-mounts and the run/ tmpfs
        'for s in pluginloaderd pluginloader-bulk pluginloader-webui pluginloader-log-tcp; do stop $s 2>/dev/null; setprop ctl.stop $s 2>/dev/null; done',
        'for b in /system/bin/dji_glasses /system/bin/dji_sys /system/bin/dji_media_server /vendor/lib64/libpluginloader-shim.so; do umount $b 2>/dev/null; done',
        'umount /blackbox/system/thirdparty/run 2>/dev/null',
        # c) delete the framework tree + update tree + markers
        'rm -rf /blackbox/system/thirdparty 2>/dev/null',
        'rm -rf /blackbox/system/thirdparty-update 2>/dev/null',
        'rm -f /dev/.thirdparty_* 2>/dev/null',
        'rm -rf /data/local/tmp/thirdparty-removal 2>/dev/null',
        'echo FORCECLEAN_DONE'
    ) -join '; '
    Adb-Shell $fc ''
    # d) *_exec files may survive if SELinux blocked the rm: retry under toolya permissive.
    if (Dev-Exists $THIRDPARTY) {
        if ($ToolyaPath -and (Test-Path $ToolyaPath)) {
            Warn 'Framework tree still present (likely *_exec labels). Setting SELinux Permissive via toolya and retrying...'
            [void](Ensure-WinUsbForToolya)   # toolya needs WinUSB; detect + switch only if needed
            & $AdbPath kill-server *> $null
            & $ToolyaPath selinux permissive --yes 2>&1 | ForEach-Object { Write-Host "   $_" }
            Start-Sleep -Seconds 2; & $AdbPath start-server *> $null
            Adb-Shell 'rm -rf /blackbox/system/thirdparty 2>/dev/null; true' 'retry delete of the framework tree'
        }
        if (Dev-Exists $THIRDPARTY) { Warn "$THIRDPARTY still present after retry; the reboot + a second run will finish it." }
    }
}

$removerPresent = (Dev-Exists $REMOVER) -and (Dev-Exists $GUIFILES)
$didPrimary = $false
if ($removerPresent -and -not $ForceClean) {
    Say 'Primary: official on-device remover (thirdparty-removal), detecting layout...'
    if (Invoke-OfficialRemover 'gui') { Ok 'thirdparty-removal reported state=removed (layout=gui).'; $didPrimary = $true }
    else {
        Warn 'Remover with LAYOUT=gui did not report success; retrying with auto-detected layout...'
        if (Invoke-OfficialRemover '') { Ok 'thirdparty-removal reported state=removed (auto-detected layout).'; $didPrimary = $true }
        else { Warn 'Official remover did not report success; falling back to forced cleanup (NOT an error).' }
    }
}
elseif ($ForceClean) { Say '(-ForceClean) skipping the official remover.' }
else { Say "Official remover not present ($REMOVER absent): partial/variant install -> forced cleanup." }

if (-not $didPrimary) { Invoke-ForcedClean }

# ================================================================================
# UNIVERSAL FINISH (runs in both paths; idempotent): inert /vendor leftovers +
# unmount the dji_upgrade upgrade-guard bind + sweep markers.
# ================================================================================
Adb-Shell 'mount -o remount,rw /vendor 2>/dev/null; rm -f /vendor/lib64/thirdparty-gui.json /vendor/lib64/thirdparty-default.prop.stock 2>/dev/null; for so in /vendor/lib64/*thirdparty*.so /vendor/lib64/*pluginloader*.so; do [ -e $so ] && rm -f $so; done; mount -o remount,ro /vendor 2>/dev/null; true' 'remove inert /vendor leftovers'
# Upgrade-guard: unmount the (possibly stacked) bind over /system/bin/dji_upgrade so DJI
# updates are unblocked. Runtime mount only; /system is dm-verity ro so nothing persists.
Adb-Shell 'i=0; while grep -q " /system/bin/dji_upgrade " /proc/mounts && [ $i -lt 6 ]; do umount /system/bin/dji_upgrade 2>/dev/null; i=$((i+1)); done; rm -rf /data/local/tmp/thirdparty-removal 2>/dev/null; true' 'unmount dji_upgrade upgrade-guard bind (unblock DJI updates)'

# ================================================================================
# VERIFY (DJI-Assistant-ready; on-device, BEFORE the reboot while ADB is still up)
# ================================================================================
Write-Host ''
Say 'Verification (DJI-Assistant-ready state):'
$vGone  = -not (Dev-Exists $THIRDPARTY)
$vHook  = Dev-HookInProp
$vLeft  = Dev-VendorLeftover
$vGuard = Dev-UpgradeGuardMounts
$vProc  = Dev-FrameworkProcs
$vGlass = (Adb-Read @('shell', "ps -A -o NAME 2>/dev/null | grep -c '^dji_glasses$'")).Trim()
if ($vGone)         { Ok "$THIRDPARTY deleted." }                                   else { Warn "$THIRDPARTY still present." }
if ($vHook -eq '0') { Ok 'No ro.boot.json in /vendor/default.prop.' }          else { Warn "ro.boot.json still in default.prop ($vHook). (getprop ro.boot.json only updates after reboot.)" }
if ($vLeft -eq '0') { Ok 'No thirdparty/pluginloader files in /vendor/lib64.' }     else { Warn "$vLeft framework file(s) left in /vendor/lib64." }
if ($vGuard -eq '0'){ Ok '/system/bin/dji_upgrade has NO bind-mount (DJI updates unblocked).' } else { Warn "/system/bin/dji_upgrade still bind-mounted ($vGuard); a reboot will clear it." }
if ($vProc -eq '0') { Ok 'No pluginloader framework processes running.' }      else { Warn "$vProc framework process(es) still running (a reboot clears them)." }
if ($vGlass -ne '0'){ Ok 'Stock dji_glasses is running.' }                      else { Warn 'dji_glasses not seen running yet (normal mid-teardown; it returns on the stock boot).' }

# ---- Restore MI_04 -> libusb BEFORE the reboot (ADB will not return after it) ----
Restore-LibusbDriver

# ---- Reboot to stock (kernel sysrq; ADB does NOT persist afterwards) ----
function Invoke-StockReboot {
    $before = Dev-Uptime
    Say 'Rebooting to stock via kernel sysrq (software reboot; SESION_ADB_FRAMEWORK_V2_20261211.md §5.1)...'
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & $AdbPath -s $Serial shell 'echo 1 > /proc/sys/kernel/sysrq ; sync ; sync ; echo b > /proc/sysrq-trigger' 2>&1 | ForEach-Object { Write-Host "   $_" } } catch {} finally { $ErrorActionPreference = $prev }
    $t = Get-Date
    while (((Get-Date) - $t).TotalSeconds -lt 30) {
        Start-Sleep -Seconds 2
        $st = ''; try { $st = ("$(& $AdbPath -s $Serial get-state 2>$null)").Trim() } catch { $st = '' }
        $u = if ($st -eq 'device') { Dev-Uptime } else { -1 }
        if ($st -ne 'device' -or ($before -ge 0 -and $u -ge 0 -and $u -lt $before)) {
            Ok 'Reboot triggered (device dropped off ADB).'
            Warn 'NOTE: ADB does NOT persist on the next boot (that was the framework). The goggles boot STOCK with ADB OFF - expected, not a failure.'
            return $true
        }
    }
    Warn 'Software reboot (sysrq) did not take within 30s. MANUAL ACTION:'
    Write-Host '   Power-cycle with the DJI gesture: one short press, then one long press (hold) to turn OFF; repeat to turn ON.' -ForegroundColor Yellow
    Write-Host '   The goggles will boot STOCK (no framework, ADB off).' -ForegroundColor Yellow
    return $false
}
if ($NoReboot) {
    Warn 'Skipping reboot (-NoReboot). Power-cycle the goggles manually to finish booting stock.'
} else {
    [void](Invoke-StockReboot)
}

Write-Host ''
Ok 'Framework uninstalled. After the reboot the goggles are back to STOCK and DJI-Assistant-ready.'
Say 'Post-reboot (manual, no ADB): open DJI Assistant 2 - it should see the goggles and allow a firmware update.'
exit 0
