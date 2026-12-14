# diag-space.ps1 - READ-ONLY: muestra que ocupa /blackbox (para decidir que liberar).
param(
  [string]$Session = ("space-{0}" -f (Get-Date -Format "HHmmss")),
  [string]$Adb     = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe",
  [string]$Toolya  = "<REPO_ROOT>\env\toolya\toolya.exe",
  [string]$SetDrv  = "<REPO_ROOT>\capture-kit\set-goggles-driver.ps1"
)
$ErrorActionPreference = 'Continue'
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
$out = "<REPO_ROOT>\captures\$Session"; New-Item -ItemType Directory -Force -Path $out | Out-Null
Write-Host "=== Salida: $out ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver winusb -Mi 04 | Write-Host
Write-Host "=== toolya adb --yes (0x64) ===" -ForegroundColor Cyan
Start-Job -ScriptBlock {
    param($t,$o)
    $_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $OutputEncoding = $_utf8NoBom
    try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
    & $t adb --yes *>&1 | Out-File -FilePath "$o\toolya.log" -Encoding UTF8
} -ArgumentList $Toolya,$out | Out-Null
Write-Host "[space] wait-for-device..." -ForegroundColor Yellow
& $Adb wait-for-device
Write-Host "[space] >>> du read-only <<<" -ForegroundColor Green
$cmd = @"
echo '##df'; df -h /blackbox 2>&1
echo '##top'; du -sh /blackbox/* 2>/dev/null | sort -rh | head -25
echo '##flights'; ls -d /blackbox/flight* 2>/dev/null | wc -l; du -sh /blackbox/flight* 2>/dev/null | sort -rh | head -8
echo '##sys'; du -sh /blackbox/system/* 2>/dev/null | sort -rh | head -15
echo '##done'
"@
$res = (& $Adb shell $cmd 2>&1 | Out-String)
$res | Out-File "$out\space-result.txt"
Write-Host $res
Write-Host "=== Revirtiendo MI_04 a libusb ===" -ForegroundColor Cyan
& powershell -ExecutionPolicy Bypass -File $SetDrv -Driver libusb -Mi 04 2>&1 | Write-Host
Write-Host "`nGuardado en $out\space-result.txt" -ForegroundColor Green
