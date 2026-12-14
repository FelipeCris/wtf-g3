<#
.SYNOPSIS
  Prepara y lanza una sesion de captura de 5 capas para Opera (https://thirdparty.technology)
  + thirdparty-companion.exe (GUI + relay hijo bajo Frida recursivo).

.DESCRIPTION
  Verifica preflight (Admin, certificado CA de mitmproxy para Opera, estado USB de las gafas,
  instancias previas de Opera/thirdparty-companion), activa:
    - Capa 1: USBPcap (usb-bus.pcap)
    - Capa 2: mitmdump (mitm.session.flow + mitm-bodies/flows.jsonl)
    - Capa 3: Proxy del sistema 127.0.0.1:$Port (bypass <local> para 127.0.0.1:17843)
    - Capa 4: Procmon (procmon.pml, opcional con -NoProcmon)
    - Capa 5: Frida recursivo sobre thirdparty-companion.exe (GUI + relay + libusb0 + ws2_32)
  Al salir (Ctrl+C), apaga todas las capas, restaura el proxy y muestra resumen de artefactos.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-thirdparty-opera.ps1" -Session "thirdparty-opera-01"
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-thirdparty-opera.ps1" -Session "thirdparty-opera-02" -NoProcmon
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-thirdparty-opera.ps1" -Session "thirdparty-opera-03" -InstallMitmCert
.EXAMPLE
  # Sin matar adb y retirando el certificado mitmproxy al salir:
  powershell -ExecutionPolicy Bypass -File "<REPO_ROOT>\capture-kit\run-thirdparty-opera.ps1" -Session "thirdparty-opera-04" -KeepAdb -RemoveMitmCertOnExit
#>
param(
    [string]$Session = "",
    [string]$CompanionExe = "D:\Descargas\thirdparty-companion (2).exe",
    [int]$Port = 8888,
    [switch]$NoProcmon,
    [switch]$InstallMitmCert,
    [switch]$SkipCertCheck,
    # No matar adb al iniciar (permite observar si/cuando ThirdParty bloquea ADB; ver docs/temas/ADB_LOSS_DECISION.md T0).
    [switch]$KeepAdb,
    # Retirar el certificado CA de mitmproxy de Cert:\CurrentUser\Root al terminar la sesion.
    [switch]$RemoveMitmCertOnExit
)

$ErrorActionPreference = "Continue"

# 1. Verificar permisos de Administrador
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "ERROR: Ejecuta este script desde PowerShell como Administrador." -ForegroundColor Red
    exit 1
}

if ($Session -eq "") {
    $Session = "thirdparty-opera-" + (Get-Date -Format "yyyyMMdd-HHmmss")
}

$Root = "<REPO_ROOT>"
$SessionDir = Join-Path "$Root\captures" $Session

# 2. Verificar ejecutable thirdparty-companion (2).exe (fallback automatico a %USERPROFILE%\Downloads)
if (-not (Test-Path $CompanionExe)) {
    $altExe = Join-Path $env:USERPROFILE "Downloads\thirdparty-companion (2).exe"
    if (Test-Path $altExe) {
        $CompanionExe = $altExe
    } else {
        Write-Host "ERROR: No existe el ejecutable en: $CompanionExe" -ForegroundColor Red
        Write-Host "       Tampoco en: $altExe" -ForegroundColor Red
        Write-Host "Pasa la ruta correcta con -CompanionExe `"C:\ruta\thirdparty-companion (2).exe`"" -ForegroundColor Yellow
        exit 1
    }
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  PREFLIGHT — Captura Opera + ThirdParty Companion" -ForegroundColor Cyan
Write-Host "  Sesion : $Session" -ForegroundColor Cyan
Write-Host "  Salida : $SessionDir" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# 3. Verificar certificado CA de mitmproxy (necesario para HTTPS en Opera)
$mitmCert = Get-ChildItem Cert:\CurrentUser\Root -ErrorAction SilentlyContinue | Where-Object { $_.Subject -like "*mitmproxy*" }
if (-not $mitmCert) {
    $certFile = Join-Path $env:USERPROFILE ".mitmproxy\mitmproxy-ca-cert.cer"
    if ($InstallMitmCert -and (Test-Path $certFile)) {
        Write-Host "[preflight] Instalando certificado CA de mitmproxy en Cert:\CurrentUser\Root..." -ForegroundColor Yellow
        Import-Certificate -FilePath $certFile -CertStoreLocation Cert:\CurrentUser\Root | Out-Null
        $mitmCert = Get-ChildItem Cert:\CurrentUser\Root -ErrorAction SilentlyContinue | Where-Object { $_.Subject -like "*mitmproxy*" }
    }
}
if ($mitmCert) {
    Write-Host "[OK] Certificado CA mitmproxy instalado en CurrentUser\Root." -ForegroundColor Green
} elseif ($SkipCertCheck) {
    Write-Host "[WARN] Sin certificado CA mitmproxy (-SkipCertCheck): Opera dara error TLS en HTTPS." -ForegroundColor Yellow
} else {
    Write-Host "[ERROR] No se encontro el certificado CA de mitmproxy en Cert:\CurrentUser\Root." -ForegroundColor Red
    Write-Host "        Sin el, Opera bloqueara https://thirdparty.technology al activar el proxy." -ForegroundColor Yellow
    Write-Host "        Opciones:" -ForegroundColor Yellow
    Write-Host "          1) Reejecuta con -InstallMitmCert (si ya existe %USERPROFILE%\.mitmproxy\mitmproxy-ca-cert.cer)" -ForegroundColor Yellow
    Write-Host "          2) O abre una vez 'mitmdump' para generarlo y luego reejecuta con -InstallMitmCert" -ForegroundColor Yellow
    Write-Host "          3) O usa -SkipCertCheck si solo quieres USB/Frida sin MITM HTTPS." -ForegroundColor Yellow
    exit 1
}

# 4. Verificar dispositivo USB DJI Goggles 3 (VID_2CA3 PID_0020)
$usbDevs = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like "*VID_2CA3*" }
if ($usbDevs) {
    Write-Host "[OK] Dispositivo DJI detectado por USB:" -ForegroundColor Green
    $usbDevs | Format-Table -AutoSize Status, Class, FriendlyName, InstanceId | Out-String | Write-Host
} else {
    Write-Host "[INFO] No se detectan gafas DJI conectadas aun (puedes conectarlas durante la sesion)." -ForegroundColor Yellow
}

# 5. Avisar si Opera ya esta abierto (conexiones previas pueden no pasar por el proxy)
$operaProcs = @(Get-Process -Name "opera" -ErrorAction SilentlyContinue)
if ($operaProcs.Count -gt 0) {
    Write-Host "[WARN] Opera ya esta abierto ($($operaProcs.Count) procesos)." -ForegroundColor Yellow
    Write-Host "       Recomendado: cierra Opera antes de continuar o recarga thirdparty.technology con Ctrl+Shift+R" -ForegroundColor Yellow
    Write-Host "       y asegurate de tener DESACTIVADA la VPN integrada de Opera." -ForegroundColor Yellow
} else {
    Write-Host "[OK] Opera cerrado: al abrirlo tras iniciar las capas, todo HTTPS pasara por mitmproxy." -ForegroundColor Green
}

# 6. Limpiar procesos previos que interfieren
Write-Host "`n=== Limpiando procesos previos (thirdparty-companion*, adb, USBPcapCMD, Procmon) ===" -ForegroundColor Yellow
Get-Process "thirdparty-companion*" -ErrorAction SilentlyContinue | Stop-Process -Force
if ($KeepAdb) {
    Write-Host "[INFO] -KeepAdb: adb NO se detiene (servidor y sesion ADB intactos)." -ForegroundColor Yellow
} else {
    & "$Root\env\platform-tools\platform-tools\adb.exe" kill-server 2>$null
    Get-Process adb -ErrorAction SilentlyContinue | Stop-Process -Force
}
Get-Process USBPcapCMD -ErrorAction SilentlyContinue | Stop-Process -Force
& "$Root\env\downloads\Procmon.exe" /Terminate

New-Item -ItemType Directory -Force -Path $SessionDir | Out-Null
if (Test-Path "$SessionDir\usb-bus.pcap") { Remove-Item -Force "$SessionDir\usb-bus.pcap" }
Set-Location $Root
Start-Sleep -Seconds 2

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

    $remaining = @(Get-ChildItem Cert:\CurrentUser\Root -ErrorAction SilentlyContinue | Where-Object { $_.Subject -like "*mitmproxy*" })
    if ($RemoveMitmCertOnExit -and $remaining.Count -gt 0) {
        foreach ($c in $remaining) {
            try {
                Remove-Item -LiteralPath ("Cert:\CurrentUser\Root\" + $c.Thumbprint) -ErrorAction Stop
                Write-Host "[OK] Certificado mitmproxy retirado ($($c.Thumbprint))." -ForegroundColor Green
            } catch {
                Write-Host "[WARN] No se pudo retirar el certificado $($c.Thumbprint): $_" -ForegroundColor Yellow
            }
        }
    } elseif ($remaining.Count -gt 0) {
        Write-Host "[WARN] El certificado CA de mitmproxy sigue en Cert:\CurrentUser\Root (riesgo de seguridad)." -ForegroundColor Yellow
        Write-Host "       Usa -RemoveMitmCertOnExit o retiralo manualmente al terminar." -ForegroundColor Yellow
    }

    Write-Host "`n=== Resumen de artefactos capturados ($SessionDir) ===" -ForegroundColor Cyan
    foreach ($rel in @("usb-bus.pcap", "mitm.session.flow", "mitm-bodies\flows.jsonl", "procmon.pml")) {
        $p = Join-Path $SessionDir $rel
        if (Test-Path $p) {
            $sz = (Get-Item $p).Length
            Write-Host ("  [OK] {0,-26} {1:N0} bytes" -f $rel, $sz) -ForegroundColor Green
        } else {
            Write-Host ("  [--] {0,-26} (no generado)" -f $rel) -ForegroundColor DarkGray
        }
    }
    $dumpDir = Join-Path $SessionDir "frida\dumps"
    $logDir  = Join-Path $SessionDir "frida\logs"
    $nDumps = if (Test-Path $dumpDir) { @(Get-ChildItem $dumpDir -Filter "*.bin" -ErrorAction SilentlyContinue).Count } else { 0 }
    $nLogs  = if (Test-Path $logDir)  { @(Get-ChildItem $logDir  -Filter "*.jsonl" -ErrorAction SilentlyContinue | Where-Object { $_.Length -gt 0 }).Count } else { 0 }
    Write-Host ("  [OK] frida\dumps (*.bin)       {0} archivos" -f $nDumps) -ForegroundColor Green
    Write-Host ("  [OK] frida\logs (no vacios)    {0} archivos" -f $nLogs) -ForegroundColor Green
    Write-Host "`nListo. Proxy desactivado y capturas guardadas en: $SessionDir" -ForegroundColor Green
}

try {
    # Capa 2: mitmdump en ventana minimizada propia
    Write-Host "=== [Capa 2] Iniciando mitmdump en 127.0.0.1:$Port -> $SessionDir\mitm.session.flow ===" -ForegroundColor Cyan
    $mitmCmd = "`$env:THIRDPARTY_MITM_SAVEDIR = '$SessionDir\mitm-bodies'; mitmdump --mode regular --listen-host 127.0.0.1 -p $Port --set flow_detail=2 -s '$Root\capture-kit\mitm\mitm_addon.py' -w '$SessionDir\mitm.session.flow'"
    $mitmProc = Start-Process powershell.exe -WindowStyle Minimized -PassThru -ArgumentList "-NoProfile","-ExecutionPolicy","Bypass","-Command",$mitmCmd
    Start-Sleep -Seconds 2

    # Capa 3: Proxy del sistema (Opera usa este proxy; <local> deja libre 127.0.0.1:17843)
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

    # Instrucciones claras antes de bloquear en Capa 5
    Write-Host "`n============================================================" -ForegroundColor Green
    Write-Host "  CAPAS 1-4 ACTIVAS. Ahora:" -ForegroundColor Green
    Write-Host "  1) Abre Opera (normal, SIN VPN de Opera) y entra a https://thirdparty.technology" -ForegroundColor White
    Write-Host "     (si ya estaba abierto, recarga con Ctrl+Shift+R)." -ForegroundColor Gray
    Write-Host "  2) thirdparty-companion.exe se lanzara ahora bajo Frida recursivo (GUI + relay)." -ForegroundColor White
    Write-Host "  3) Al terminar, cierra thirdparty-companion y presiona Ctrl+C aqui." -ForegroundColor Yellow
    Write-Host "============================================================`n" -ForegroundColor Green

    # Capa 5: Frida recursivo en primer plano sobre thirdparty-companion.exe
    Write-Host "=== [Capa 5] Lanzando Frida recursivo + $CompanionExe ===" -ForegroundColor Green
    python "$Root\capture-kit\frida\frida_capture.py" spawn --exe "$CompanionExe" --session "$Session"
}
finally {
    Stop-AllLayers
}
