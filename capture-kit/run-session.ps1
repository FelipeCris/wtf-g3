<#
.SYNOPSIS
  Lanza TODAS las capas de captura (USBPcap + mitmproxy + Proxy sistema + Procmon + Frida recursivo)
  para cualquier ejecutable (spawn) o PID ya activo (attach) y limpia todo automaticamente al salir (Ctrl+C).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-session.ps1" -Session "prueba-01" -Exe "D:\Descargas\thirdparty-companion.exe"
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-session.ps1" -Session "prueba-02" -Exe "C:\ruta\app.exe" -AppArgs "--flag 1" -NoProcmon
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-session.ps1" -Session "logh-01" -AttachPid 12345
#>
param(
    [Parameter(Mandatory=$true)]
    [string]$Session,
    [string]$Exe = "",
    [int]$AttachPid = 0,
    [string]$AppArgs = "",
    [int]$Port = 8888,
    [switch]$NoProcmon
)

$ErrorActionPreference = "Continue"

# Verificar permisos de Administrador (necesarios para USBPcap, Procmon y netsh winhttp)
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "ERROR: Debes ejecutar este script desde PowerShell como Administrador." -ForegroundColor Red
    exit 1
}

if (($Exe -eq "" -and $AttachPid -le 0) -or ($Exe -ne "" -and $AttachPid -gt 0)) {
    Write-Host "ERROR: Debes especificar exactamente uno de -Exe o -AttachPid." -ForegroundColor Red
    exit 1
}

if ($Exe -ne "" -and -not (Test-Path $Exe)) {
    Write-Host "ERROR: No existe el ejecutable: $Exe" -ForegroundColor Red
    exit 1
}

if ($AttachPid -gt 0) {
    $procCheck = Get-Process -Id $AttachPid -ErrorAction SilentlyContinue
    if (-not $procCheck) {
        Write-Host "ERROR: No existe ningun proceso activo con PID $AttachPid." -ForegroundColor Red
        exit 1
    }
}

$Root = "<REPO_ROOT>"
$SessionDir = Join-Path "$Root\captures" $Session
New-Item -ItemType Directory -Force -Path $SessionDir | Out-Null
Set-Location $Root

$mitmProc = $null
$usbProc = $null

function Stop-AllLayers {
    Write-Host "`n=== Deteniendo todas las capas y restaurando proxy ===" -ForegroundColor Yellow
    powershell -ExecutionPolicy Bypass -File "$Root\capture-kit\mitm\set_proxy.ps1" off
    if (-not $NoProcmon) {
        & "$Root\env\downloads\Procmon.exe" /Terminate
    }
    Get-Process USBPcapCMD -ErrorAction SilentlyContinue | Stop-Process -Force
    if ($usbProc -and -not $usbProc.HasExited) {
        try { Stop-Process -Id $usbProc.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
    if ($mitmProc -and -not $mitmProc.HasExited) {
        try { Stop-Process -Id $mitmProc.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
    Write-Host "Listo. Proxy desactivado y capturas guardadas en: $SessionDir" -ForegroundColor Green
}

Write-Host "=== Limpiando procesos previos (adb, USBPcapCMD, Procmon) ===" -ForegroundColor Yellow
& "$Root\env\platform-tools\platform-tools\adb.exe" kill-server 2>$null
Get-Process adb, USBPcapCMD -ErrorAction SilentlyContinue | Stop-Process -Force
& "$Root\env\downloads\Procmon.exe" /Terminate
if (Test-Path "$SessionDir\usb-bus.pcap") { Remove-Item -Force "$SessionDir\usb-bus.pcap" }
Start-Sleep -Seconds 2

try {
    # Capa 2: mitmdump en ventana minimizada propia
    Write-Host "=== [Capa 2] Iniciando mitmdump en 127.0.0.1:$Port -> $SessionDir\mitm.session.flow ===" -ForegroundColor Cyan
    $mitmCmd = "`$env:THIRDPARTY_MITM_SAVEDIR = '$SessionDir\mitm-bodies'; mitmdump --mode regular --listen-host 127.0.0.1 -p $Port --set flow_detail=2 -s '$Root\capture-kit\mitm\mitm_addon.py' -w '$SessionDir\mitm.session.flow'"
    $mitmProc = Start-Process powershell.exe -WindowStyle Minimized -PassThru -ArgumentList "-NoProfile","-ExecutionPolicy","Bypass","-Command",$mitmCmd
    Start-Sleep -Seconds 2

    # Capa 3: Proxy del sistema
    Write-Host "=== [Capa 3] Activando proxy del sistema -> 127.0.0.1:$Port (bypass <local>) ===" -ForegroundColor Cyan
    powershell -ExecutionPolicy Bypass -File "$Root\capture-kit\mitm\set_proxy.ps1" on -Port $Port

    # Capa 4: Procmon (opcional)
    if (-not $NoProcmon) {
        Write-Host "=== [Capa 4] Iniciando Procmon minimizado -> $SessionDir\procmon.pml ===" -ForegroundColor Cyan
        Start-Process -FilePath "$Root\env\downloads\Procmon.exe" -ArgumentList "/AcceptEULA /Quiet /Minimized /BackingFile `"$SessionDir\procmon.pml`""
        Start-Sleep -Seconds 2
    } else {
        Write-Host "=== [Capa 4] Procmon omitido (-NoProcmon) ===" -ForegroundColor DarkGray
    }

    # Capa 1: USBPcap en ventana minimizada propia
    Write-Host "=== [Capa 1] Iniciando USBPcap -> $SessionDir\usb-bus.pcap ===" -ForegroundColor Cyan
    $usbCmd = "python '$Root\capture-kit\usbpacp\usbpacp.py' start --out '$SessionDir\usb-bus.pcap' --duration 0"
    $usbProc = Start-Process powershell.exe -WindowStyle Minimized -PassThru -ArgumentList "-NoProfile","-ExecutionPolicy","Bypass","-Command",$usbCmd
    Start-Sleep -Seconds 2

    # Capa 5: Frida recursivo en primer plano (spawn o attach)
    if ($AttachPid -gt 0) {
        Write-Host "=== [Capa 5] Adjuntando Frida recursivo a PID $AttachPid ===" -ForegroundColor Green
        Write-Host ">>> Cuando termines tu prueba, presiona Ctrl+C aqui para apagar TODO limpiamente. <<<" -ForegroundColor Yellow
        python "$Root\capture-kit\frida\frida_capture.py" attach --pid $AttachPid --session "$Session"
    } else {
        Write-Host "=== [Capa 5] Lanzando Frida recursivo + $Exe ===" -ForegroundColor Green
        Write-Host ">>> Cuando termines tu prueba, cierra la app y presiona Ctrl+C aqui para apagar TODO limpiamente. <<<" -ForegroundColor Yellow
        if ($AppArgs -ne "") {
            python "$Root\capture-kit\frida\frida_capture.py" spawn --exe "$Exe" --args "$AppArgs" --session "$Session"
        } else {
            python "$Root\capture-kit\frida\frida_capture.py" spawn --exe "$Exe" --session "$Session"
        }
    }
}
finally {
    Stop-AllLayers
}
