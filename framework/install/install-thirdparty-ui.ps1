<#
================================================================================
  install-thirdparty-ui.ps1  --  PUNTERO DE COMPATIBILIDAD hacia install-thirdparty.ps1
--------------------------------------------------------------------------------
  SUPERSEDIDO por: framework/install/install-thirdparty.ps1
  (que unifica Escenario A '-Mode ui', Escenario B '-Mode core' en gafas limpias,
   etiquetas SELinux, backup/rollback y restauración de driver libusb).

  Este wrapper mantiene compatibilidad con invocaciones existentes reenviando
  todos los parámetros a install-thirdparty.ps1 con -Mode ui.
================================================================================
#>

[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [Parameter(Mandatory = $true)]
    [string]$Serial,

    [string]$DumpRoot = '<REPO_ROOT>\captures\full-dump-20261204-160932\blackbox\blackbox\system\thirdparty',
    [string]$BackupDir = "<REPO_ROOT>\framework\install\backups\thirdparty-ui-$(Get-Date -Format yyyyMMdd-HHmmss)",

    [ValidateSet('reboot', 'service')]
    [string]$RestartMode = 'reboot',

    [switch]$DryRun,
    [switch]$Rollback,
    [switch]$IgnoreFingerprintMismatch,
    [switch]$SkipDriver
)

$target = Join-Path $PSScriptRoot 'install-thirdparty.ps1'
if (-not (Test-Path $target)) {
    Write-Host "[thirdparty-ui][ABORT] No encuentro el instalador unificado: $target" -ForegroundColor Red
    exit 1
}

Write-Host '[thirdparty-ui] Nota: install-thirdparty-ui.ps1 ha sido supersedido por install-thirdparty.ps1 (redirigiendo con -Mode ui).' -ForegroundColor Yellow

$fwd = @{
    Serial      = $Serial
    Mode        = 'ui'
    DumpRoot    = $DumpRoot
    BackupDir   = $BackupDir
    RestartMode = $RestartMode
}
if ($DryRun)                    { $fwd['DryRun']                    = $true }
if ($Rollback)                  { $fwd['Rollback']                  = $true }
if ($IgnoreFingerprintMismatch) { $fwd['IgnoreFingerprintMismatch'] = $true }
if ($SkipDriver)                { $fwd['SkipDriver']                = $true }

& $target @fwd
exit $LASTEXITCODE
