<#
.SYNOPSIS
  Script-switch the USB driver of a DJI Goggles 3 interface between WinUSB
  (for toolya / WebUSB) and libusb-win32 (for thirdparty-companion), without manual Zadig.

.DESCRIPTION
  REQUIRES PowerShell as Administrator.
  Uses the driver packages ALREADY present in the Windows DriverStore (downloads nothing):
    - WinUSB: INF whose content references winusb.inf / WINUSB.NT for VID_2CA3&...&MI_xx
    - libusb: INF with Class "libusb-win32 devices" (libusb0_device) for the same hwid
  Forces the driver on the device with UpdateDriverForPlugAndPlayDevicesW (newdev.dll),
  the same thing `devcon update` does. It is REVERSIBLE: run again with the other -Driver.

.PARAMETER Driver
  winusb  -> for toolya (WinUSB backend)
  libusb  -> for thirdparty-companion (libusb0 backend)

.PARAMETER Mi
  Interface number (hex, e.g. 04). Defaults to 04 (main DUML pipe, EP 0x04/0x85).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File capture-kit\set-goggles-driver.ps1 -Driver winusb
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File capture-kit\set-goggles-driver.ps1 -Driver libusb -Mi 04
#>
param(
    [Parameter(Mandatory=$true)][ValidateSet('winusb','libusb')][string]$Driver,
    [string]$Vid = '2CA3',
    [string]$ProductId = '0020',
    [string]$Mi  = '04',
    [switch]$WhatIfOnly,
    # Portable bundle: folder with WinUSB/libusb INFs to install with pnputil if the
    # PC's DriverStore does not have them (a PC where the DJI driver was never used).
    # Defaults to 'drivers\' next to this script. Zadig is the manual fallback.
    [string]$BundledDrivers = '',
    [string]$ZadigPath = ''
)

$ErrorActionPreference = 'Stop'
# Admin is only required to APPLY the change; detection (-WhatIfOnly) is read-only.
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin -and -not $WhatIfOnly) { Write-Host "ERROR: run as Administrator to apply the change (use -WhatIfOnly without admin to only detect)." -ForegroundColor Red; exit 1 }

$hwid = "USB\VID_${Vid}&PID_${ProductId}&MI_${Mi}"
Write-Host "Target: $hwid  ->  driver '$Driver'" -ForegroundColor Cyan

# --- Locate the correct INF in C:\Windows\INF (dynamic, does not hardcode oemNN) ---
function Find-Inf {
    $cands = Get-ChildItem C:\Windows\INF\oem*.inf -ErrorAction SilentlyContinue | Where-Object {
        $txt = Get-Content $_.FullName -Raw -ErrorAction SilentlyContinue
        $txt -match "VID_${Vid}&PID_${ProductId}&MI_${Mi}"
    }
    foreach ($c in $cands) {
        $txt = Get-Content $c.FullName -Raw
        $isWinusb = ($txt -match '(?i)winusb\.inf' -or $txt -match '(?i)WINUSB\.NT')
        $isLibusb = ($txt -match '(?i)libusb0_device')
        if ($Driver -eq 'winusb' -and $isWinusb) { return $c.FullName }
        if ($Driver -eq 'libusb' -and $isLibusb) { return $c.FullName }
    }
    return $null
}

$inf = Find-Inf
if (-not $inf) {
    # BOOTSTRAP (bundle): the DriverStore does not have the INF (a PC where the DJI
    # driver was never used). Install the bundle INFs with pnputil and retry the search.
    if (-not $BundledDrivers) { $BundledDrivers = Join-Path $PSScriptRoot 'drivers' }
    $pkgs = @()
    if (Test-Path $BundledDrivers) {
        $pkgs = @(Get-ChildItem (Join-Path $BundledDrivers '*.inf') -Recurse -ErrorAction SilentlyContinue | Where-Object {
            $t = Get-Content $_.FullName -Raw -ErrorAction SilentlyContinue
            if ($Driver -eq 'winusb') { $t -match '(?i)winusb' } else { $t -match '(?i)libusb0_device' }
        })
    }
    if ($pkgs.Count -gt 0 -and -not $WhatIfOnly) {
        Write-Host "No '$Driver' INF in the DriverStore; installing the bundled one with pnputil..." -ForegroundColor Yellow
        foreach ($p in $pkgs) {
            # Pre-trust the driver's signing certificate so pnputil installs it SILENTLY on a PC
            # that has never trusted it. The bundled driver is self-signed (Zadig/libwdi style);
            # on a fresh PC pnputil fails with "...certificate chain ... root not trusted". We do
            # exactly what Zadig does internally: import the .cat signer cert into the machine's
            # TrustedPublisher (so driver install trusts it) and Root (so the self-signed chain
            # validates). Needs admin; if it fails, pnputil below just falls back to the Zadig path.
            $dir = Split-Path -Parent $p.FullName
            foreach ($cat in @(Get-ChildItem (Join-Path $dir '*.cat') -ErrorAction SilentlyContinue)) {
                try {
                    $sig = Get-AuthenticodeSignature $cat.FullName
                    if ($sig -and $sig.SignerCertificate) {
                        $cer = Join-Path $env:TEMP ('drvcert-' + [IO.Path]::GetRandomFileName() + '.cer')
                        [IO.File]::WriteAllBytes($cer, $sig.SignerCertificate.Export('Cert'))
                        foreach ($store in 'TrustedPublisher', 'Root') {
                            Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\LocalMachine\$store" -ErrorAction SilentlyContinue | Out-Null
                        }
                        Remove-Item $cer -Force -ErrorAction SilentlyContinue
                        Write-Host "  Pre-trusted driver signer: $($sig.SignerCertificate.Subject)" -ForegroundColor DarkGray
                    }
                } catch { Write-Host "  (could not pre-trust cert from $($cat.Name): $($_.Exception.Message))" -ForegroundColor DarkGray }
            }
            Write-Host "  pnputil /add-driver `"$($p.FullName)`" /install" -ForegroundColor DarkGray
            & pnputil.exe /add-driver "$($p.FullName)" /install 2>&1 | ForEach-Object { Write-Host "    $_" }
        }
        Start-Sleep -Seconds 2
        $inf = Find-Inf
    }
}
if (-not $inf) {
    Write-Host "ERROR: could not find a '$Driver' INF for $hwid (neither in the DriverStore nor in the bundle)." -ForegroundColor Red
    if (-not $ZadigPath) { $ZadigPath = Join-Path $PSScriptRoot 'zadig.exe' }
    if (Test-Path $ZadigPath) {
        Write-Host "MANUAL fallback with Zadig (included):" -ForegroundColor Yellow
        Write-Host "  1) Zadig will open. Menu Options -> List All Devices." -ForegroundColor Yellow
        Write-Host "  2) Pick the interface '$hwid' (DJI, MI_${Mi})." -ForegroundColor Yellow
        Write-Host "  3) Select the '$(if($Driver -eq 'winusb'){'WinUSB'}else{'libusb-win32'})' driver and click Install/Replace Driver." -ForegroundColor Yellow
        Write-Host "  4) Close Zadig and run this step again." -ForegroundColor Yellow
        if (-not $WhatIfOnly) { Start-Process $ZadigPath }
    } else {
        $drvName = if ($Driver -eq 'winusb') { 'WinUSB' } else { 'libusb-win32' }
        Write-Host "pnputil could not install the driver. You need ZADIG on this PC to do it once by hand:" -ForegroundColor Yellow
        Write-Host "  1) Download Zadig (free): https://zadig.akeo.ie  and run it (installs nothing)." -ForegroundColor Yellow
        Write-Host "  2) Menu Options -> List All Devices." -ForegroundColor Yellow
        Write-Host "  3) In the list pick the interface '$hwid' (DJI, interface MI_${Mi})." -ForegroundColor Yellow
        Write-Host "  4) Pick the '$drvName' driver and click Install Driver / Replace Driver." -ForegroundColor Yellow
        Write-Host "  5) Close Zadig and run the installer again." -ForegroundColor Yellow
    }
    exit 2
}
Write-Host "Selected INF: $inf" -ForegroundColor Green

if ($WhatIfOnly) { Write-Host "(WhatIfOnly) Change not applied." -ForegroundColor DarkGray; exit 0 }

# --- Force the driver on the device (native API, same as devcon update) ---
Add-Type -Namespace NewDev -Name Native -MemberDefinition @'
    [DllImport("newdev.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern bool UpdateDriverForPlugAndPlayDevicesW(
        System.IntPtr hwndParent, string HardwareId, string FullInfPath,
        uint InstallFlags, out bool bRebootRequired);
'@
# Returns the service name of the active driver on MI_$Mi (winusb / libusb0 / ...), or $null.
function Get-ActiveService {
    $d = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "VID_${Vid}&PID_${ProductId}&MI_${Mi}" } | Select-Object -First 1
    if (-not $d) { return $null }
    return (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction SilentlyContinue).Data
}
# True if the active service ($svc) matches the requested driver ($want).
function Test-ServiceMatches { param($svc, $want)
    if (-not $svc) { return $false }
    if ($want -eq 'winusb') { return ($svc -match '(?i)winusb') }
    else { return ($svc -match '(?i)libusb') }
}

$INSTALLFLAG_FORCE = 0x1
$reboot = $false
$ok = [NewDev.Native]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $hwid, $inf, $INSTALLFLAG_FORCE, [ref]$reboot)
if (-not $ok) {
    $err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
    if ($err -eq 0xe000020b) {
        Write-Host ("ERROR: UpdateDriver failed (Win32 0x{0:x8}): no devices with that hwid are connected right now." -f $err) -ForegroundColor Red
        exit 3
    }
    # FALSE + err=0 (ERROR_SUCCESS) usually means "nothing to update": the driver is
    # already current. Check the active service before declaring failure.
    $svc = Get-ActiveService
    if ($err -eq 0 -and (Test-ServiceMatches $svc $Driver)) {
        Write-Host ("OK: MI_${Mi} was already on '$Driver' (service=$svc); nothing to apply.") -ForegroundColor Green
        exit 0
    }
    Write-Host ("ERROR: UpdateDriver failed (Win32 {0} = 0x{0:x8}). Current active driver: service={1}" -f $err, $svc) -ForegroundColor Red
    if ($err -eq 0) { Write-Host "  (err=0 but the service does not match '$Driver': the change was not applied. Reconnect the goggles and retry, or use Zadig.)" -ForegroundColor Yellow }
    exit 3
}
Write-Host "OK: driver updated. Reboot required: $reboot" -ForegroundColor Green

# --- Verify resulting active driver ---
Start-Sleep -Seconds 2
$svc = Get-ActiveService
if ($svc) {
    Write-Host ("Active driver now: service={0}" -f $svc) -ForegroundColor Cyan
    if (-not (Test-ServiceMatches $svc $Driver)) { Write-Host "  WARNING: the active service does not match '$Driver'." -ForegroundColor Yellow }
} else {
    Write-Host "Device not found present to verify (reconnect the goggles)." -ForegroundColor Yellow
}
