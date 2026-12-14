param(
    [Parameter(Mandatory=$true)][string]$VersionDir,
    [string]$Sev = "system"
)
# Reconstruct system.new.dat via sdat2img, list with 7z, scan for targets.
$ErrorActionPreference = "Stop"
$base = (Resolve-Path $VersionDir).Path
$zip = Join-Path $base "zip"
$newDat = Join-Path $zip "$Sev.new.dat"
$tList = Join-Path $zip "$Sev.transfer.list"
$outImg = Join-Path $base "${Sev}_recon.img"
$sevenZip = "C:\Program Files\7-Zip\7z.exe"
$sdat2img = "$env:USERPROFILE\.local\bin\sdat2img.cmd"

if (-not (Test-Path $newDat)) { throw "missing $newDat" }
if (-not (Test-Path $tList)) { throw "missing $tList" }

# WSL path conversion for sdat2img
function ToWslPath([string]$w) {
    $w = $w.Replace("\", "/")
    if ($w -match '^([A-Za-z]):') {
        $drive = ($w.Substring(0,1)).ToLower()
        return "/mnt/$drive" + $w.Substring(2)
    }
    return $w
}

Write-Host "=== sdat2img $Sev for $base ==="
& $sdat2img (ToWslPath $tList) (ToWslPath $newDat) (ToWslPath $outImg) 2>&1 | Select-Object -Last 3
if (-not (Test-Path $outImg)) { throw "reconstruction failed" }
Write-Host "Reconstructed: $outImg ($((Get-Item $outImg).Length) bytes)"

Write-Host "=== 7z type check ==="
$hdr = & $sevenZip l $outImg 2>$null | Select-String "Type =|Label ="
$hdr | ForEach-Object { Write-Host "  $_" }

Write-Host "=== full inventory saved ==="
$inv = Join-Path $base "${Sev}_inventory.txt"
& $sevenZip l $outImg 2>$null | Out-File -FilePath $inv -Encoding utf8
$lines = (Get-Content $inv | Measure-Object -Line).Lines
Write-Host "  inventory lines: $lines"

Write-Host "=== target scan ==="
$targets = @("libeagle_md_up", "dji_sys", "dji_system")
foreach ($t in $targets) {
    $hits = & $sevenZip l $outImg 2>$null | Select-String ($t)
    if ($hits) {
        Write-Host "  [$t] FOUND:"
        $hits | ForEach-Object { Write-Host "    $_" }
    } else {
        Write-Host "  [$t] NOT FOUND"
    }
}

# Extract targets if present
$extDir = Join-Path $base "extracted"
New-Item -ItemType Directory -Force -Path $extDir | Out-Null
foreach ($rel in @("lib64/libeagle_md_up.so","bin/dji_sys","bin/start_dji_system.sh","etc/init/dji_system.rc")) {
    & $sevenZip e -y -o$extDir $outImg $rel 2>$null | Out-Null
}
Write-Host "=== extracted files ==="
Get-ChildItem $extDir -File -ErrorAction SilentlyContinue | Select-Object Name,Length | Format-Table -AutoSize
