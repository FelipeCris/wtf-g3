# Respaldo de emergencia: apaga proxy, Procmon, USBPcapCMD y mitmdump si cerraste la ventana con la X.
$ErrorActionPreference = "Continue"
Write-Host "=== Desactivando proxy del sistema ===" -ForegroundColor Yellow
powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\mitm\set_proxy.ps1" off
Write-Host "=== Cerrando Procmon, USBPcapCMD y mitmdump ===" -ForegroundColor Yellow
& "<REPO_ROOT>\env\downloads\Procmon.exe" /Terminate
Get-Process USBPcapCMD, mitmdump -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Host "Listo: todo detenido y proxy restaurado." -ForegroundColor Green
