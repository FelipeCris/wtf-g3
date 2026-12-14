# install_ca.ps1 — Instala el CA de mitmproxy en el almacén raíz de Windows (usuario + máquina).
# Ejecutar en PowerShell (idealmente como Administrador para el almacén local).
$ErrorActionPreference = "Stop"

$ca = Join-Path $env:USERPROFILE ".mitmproxy\mitmproxy-ca.pem"
if (-not (Test-Path $ca)) {
    Write-Error "No existe el CA de mitmproxy en $ca. Ejecuta primero: mitmdump (lo genera)."
    exit 1
}

Write-Host "CA de mitmproxy: $ca"
Write-Host "Instalando en el almacén ROOT del usuario..."
certutil -addstore -user ROOT $ca

Write-Host "Instalando en el almacén ROOT de la máquina (requiere admin)..."
certutil -addstore ROOT $ca
if ($LASTEXITCODE -ne 0) {
    Write-Warning "No se pudo instalar en la máquina (¿ejecutar como admin?). El almacén de usuario sí quedó instalado."
}

# Verificar
Write-Host "Verificando instalación..."
Get-ChildItem Cert:\LocalMachine\Root | Where-Object { $_.Subject -like "*mitmproxy*" }
Get-ChildItem Cert:\CurrentUser\Root | Where-Object { $_.Subject -like "*mitmproxy*" }

Write-Host "OK — CA instalado. Nota: las apps Rust con rustls/webpki embebido (como thirdparty-companion.exe) podrían NO confiar en este CA; se documenta en runbook.md."
exit 0
