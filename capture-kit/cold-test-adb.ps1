# cold-test-adb.ps1 - verifica si ADB sube SOLO (sin toolya/0x64) tras un arranque en frio.
# Read-only: observa 'adb devices' Y la composicion USB. No escribe nada en el dispositivo.
param(
  [int]$Seconds = 120,
  [string]$Adb = "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe"
)
# UTF-8 para la salida de binarios nativos en Windows PowerShell 5.1.
$_utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = $_utf8NoBom
try { [Console]::OutputEncoding = $_utf8NoBom } catch {}
if (-not (Test-Path $Adb)) { Write-Host "No existe adb.exe en $Adb" -ForegroundColor Red; exit 1 }
& $Adb kill-server 2>$null | Out-Null

function Get-Comp {
  $items = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -match 'VID_2CA3&PID_0020' }
  if (-not $items) { return '(sin dispositivo 2CA3)' }
  ($items | ForEach-Object {
    $svc = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction SilentlyContinue).Data
    $mi  = if ($_.InstanceId -match 'MI_(\w+)') { $Matches[1] } else { 'xx' }
    "MI_${mi}:$svc"
  } | Sort-Object) -join ' '
}

$t0 = Get-Date
Write-Host ""
Write-Host "==================================================================" -ForegroundColor Cyan
Write-Host " COLD-TEST ($Seconds s): desconecta y reconecta el USB de las gafas" -ForegroundColor Cyan
Write-Host " (o reinicialas) AHORA. SIN toolya. Vigilo adb + composicion USB."   -ForegroundColor Cyan
Write-Host "==================================================================" -ForegroundColor Cyan
$vistoAdb = $false; $vistoAcmAdb = $false; $prevComp = ''
while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
  $ms   = [int]((Get-Date) - $t0).TotalMilliseconds
  $out  = (& $Adb devices 2>&1 | Out-String)
  $comp = Get-Comp
  $adbUp = ($out -match '987654321ABCDEF' -or $out -match '\tdevice')
  if ($adbUp) { $vistoAdb = $true }
  if ($comp -match 'adb' -or $comp -match 'acm') { $vistoAcmAdb = $true }
  if ($comp -ne $prevComp) {
    Write-Host "[$ms ms] COMPOSICION CAMBIO -> $comp" -ForegroundColor Yellow
    $prevComp = $comp
  }
  if ($adbUp) { Write-Host "[$ms ms] >>> ADB VISIBLE SIN TOOLYA <<<  $($out.Trim())" -ForegroundColor Green }
  else        { Write-Host "[$ms ms] adb: nada | comp: $comp" }
  Start-Sleep -Milliseconds 1500
}
Write-Host ""
Write-Host "---------------- RESULTADO ----------------" -ForegroundColor Cyan
if     ($vistoAdb)    { Write-Host "ADB subio SOLO -> PERSISTENCIA POR FLAG LOGRADA." -ForegroundColor Green }
elseif ($vistoAcmAdb) { Write-Host "Aparecio interfaz acm/adb pero adb.exe no la vio -> tema de DRIVER (switch), no de flag." -ForegroundColor Yellow }
else                  { Write-Host "Nunca aparecio acm/adb -> el flag NO basta en boot (Paso 2: RPC device.adb.persistent)." -ForegroundColor Yellow }
