<#
.SYNOPSIS
  Inspecciona <REPO_ROOT>\captures\ y MUEVE a cuarentena las capturas fallidas o de selftest,
  protegiendo las capturas historicas confirmadas y las sesiones que si tienen datos utiles.

.DESCRIPTION
  Politica del repositorio (AGENTS.md): captures/ es evidencia a preservar. Por eso este script
  nunca borra: mueve las carpetas candidatas a captures\_quarantine\<fecha>\ para revision manual.
  Una carpeta solo es candidata automatica si su nombre empieza por selftest/test/dryrun, o si no
  contiene NINGUN archivo de datos (ver Get-DataSummary). Cualquier otra carpeta se conserva; para
  ponerla en cuarentena hay que nombrarla explicitamente con -Names.

.EXAMPLE
  # Solo ver diagnostico (NO mueve nada):
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\clean-failed-captures.ps1"
.EXAMPLE
  # Mover a cuarentena las marcadas como FAILED_OR_TEST:
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\clean-failed-captures.ps1" -Quarantine
.EXAMPLE
  # Mover a cuarentena carpetas especificas adicionales por nombre:
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\clean-failed-captures.ps1" -Quarantine -Names @("thirdparty-opera-20261203-01")
#>
param(
    [switch]$Quarantine,
    [string[]]$Names = @()
)

$CapturesRoot = "<REPO_ROOT>\captures"
$QuarantineName = "_quarantine"
if (-not (Test-Path $CapturesRoot)) {
    Write-Host "No existe $CapturesRoot" -ForegroundColor Red
    exit 1
}

# Capturas historicas inmutables (NUNCA mover)
$Protected = @(
    "session-20261124-04",
    "session-20261124-06",
    "session-20261124-clean",
    "dji-originalfirm-install",
    "dji-originalfirm-install2",
    "dji-originalfirm-install3",
    $QuarantineName
)

# Archivos que no cuentan como datos (generados aunque la sesion falle).
$NoiseNames = @("usb-bus.pcap")   # se evalua por tamano aparte (cabecera pcap = 24 B)

function Get-DataSummary([string]$dir) {
    $pcap = Join-Path $dir "usb-bus.pcap"
    $pcapBytes = if (Test-Path $pcap) { (Get-Item $pcap).Length } else { 0 }
    # Cualquier otro archivo no vacio (mitm, procmon, logs Frida, salidas WS, dumps, etc.) cuenta como dato.
    $others = @(Get-ChildItem -LiteralPath $dir -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Length -gt 0 -and $NoiseNames -notcontains $_.Name })
    [PSCustomObject]@{
        PcapBytes   = $pcapBytes
        OtherFiles  = $others.Count
        OtherBytes  = ($others | Measure-Object -Property Length -Sum).Sum
    }
}

$dirs = @(Get-ChildItem -Path $CapturesRoot -Directory | Where-Object { $_.Name -ne $QuarantineName } | Sort-Object LastWriteTime)
if ($dirs.Count -eq 0) {
    Write-Host "No hay carpetas en $CapturesRoot." -ForegroundColor Yellow
    exit 0
}

$rows = @()
foreach ($d in $dirs) {
    $s = Get-DataSummary $d.FullName

    $isProtected = $Protected -contains $d.Name
    $isRequested = $Names -contains $d.Name
    $isTestName  = $d.Name -match "^(selftest|test|dryrun)"
    $isEmpty     = ($s.PcapBytes -le 24) -and ($s.OtherFiles -eq 0)

    $status = if ($isProtected) {
        "PROTECTED"
    } elseif ($isRequested) {
        "TARGET_MANUAL"
    } elseif ($isTestName -or $isEmpty) {
        "FAILED_OR_TEST"
    } else {
        "HAS_DATA_KEEP"
    }

    $rows += [PSCustomObject]@{
        Name       = $d.Name
        Status     = $status
        Modified   = $d.LastWriteTime.ToString("yyyy-MM-dd HH:mm")
        PcapBytes  = $s.PcapBytes
        OtherFiles = $s.OtherFiles
        OtherBytes = [int64]$s.OtherBytes
        FullPath   = $d.FullName
    }
}

Write-Host "`n=== Estado de carpetas en $CapturesRoot ===" -ForegroundColor Cyan
$rows | Format-Table -AutoSize Name, Status, Modified, PcapBytes, OtherFiles, OtherBytes

$toMove = @($rows | Where-Object { $_.Status -eq "FAILED_OR_TEST" -or $_.Status -eq "TARGET_MANUAL" })
$missing = @($Names | Where-Object { $rows.Name -notcontains $_ })
foreach ($m in $missing) { Write-Host "[WARN] -Names '$m' no existe en $CapturesRoot." -ForegroundColor Yellow }

if ($toMove.Count -eq 0) {
    Write-Host "No hay capturas fallidas/test detectadas." -ForegroundColor Green
    Write-Host "Para poner en cuarentena una carpeta HAS_DATA_KEEP, pasala con -Quarantine -Names @('nombre')." -ForegroundColor Gray
    exit 0
}

if (-not $Quarantine) {
    Write-Host "MODO SIMULACION (nada movido). Se moverian a cuarentena $($toMove.Count) carpeta(s):" -ForegroundColor Yellow
    $toMove | ForEach-Object { Write-Host "  - $($_.Name) [$($_.Status)]" -ForegroundColor Yellow }
    Write-Host "`nEjecuta de nuevo con -Quarantine para moverlas a captures\$QuarantineName\." -ForegroundColor Cyan
    exit 0
}

$dest = Join-Path (Join-Path $CapturesRoot $QuarantineName) (Get-Date -Format "yyyyMMdd-HHmmss")
New-Item -ItemType Directory -Force -Path $dest | Out-Null
foreach ($item in $toMove) {
    Write-Host "Moviendo $($item.Name) -> $dest" -ForegroundColor Yellow
    Move-Item -LiteralPath $item.FullPath -Destination (Join-Path $dest $item.Name)
}
Write-Host "`nListo: $($toMove.Count) carpeta(s) en cuarentena: $dest" -ForegroundColor Green
Write-Host "Revisalas y borralas manualmente si confirmas que no tienen valor." -ForegroundColor Gray
