# set_proxy.ps1 — Activa/desactiva el proxy del sistema para mitmproxy (default localhost:8888).
# Uso: .\set_proxy.ps1 on [-Port 8888] | .\set_proxy.ps1 off
param(
    [Parameter(Mandatory=$true)]
    [ValidateSet("on", "off")]
    [string]$Mode,
    [int]$Port = 8888
)

$reg = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Internet Settings"

function Update-WinInetProxy {
    try {
        Add-Type -Namespace WinInet -Name Native -MemberDefinition @'
            [DllImport("wininet.dll", SetLastError = true)]
            public static extern bool InternetSetOption(IntPtr hInternet, int dwOption, IntPtr lpBuffer, int dwBufferLength);
'@ -ErrorAction SilentlyContinue
        # INTERNET_OPTION_SETTINGS_CHANGED (39) + INTERNET_OPTION_REFRESH (37)
        [void][WinInet.Native]::InternetSetOption([IntPtr]::Zero, 39, [IntPtr]::Zero, 0)
        [void][WinInet.Native]::InternetSetOption([IntPtr]::Zero, 37, [IntPtr]::Zero, 0)
    } catch {}
}

if ($Mode -eq "on") {
    Write-Host "Activando proxy del sistema -> 127.0.0.1:$Port (bypass <local>)"
    netsh winhttp set proxy "127.0.0.1:$Port" "<local>" | Out-Host
    Set-ItemProperty -Path $reg -Name "ProxyEnable" -Value 1
    Set-ItemProperty -Path $reg -Name "ProxyServer" -Value "127.0.0.1:$Port"
    Set-ItemProperty -Path $reg -Name "ProxyOverride" -Value "<local>"
    Update-WinInetProxy
} else {
    Write-Host "Desactivando proxy del sistema"
    netsh winhttp reset proxy | Out-Host
    Set-ItemProperty -Path $reg -Name "ProxyEnable" -Value 0
    Remove-ItemProperty -Path $reg -Name "ProxyServer","ProxyOverride" -ErrorAction SilentlyContinue
    Update-WinInetProxy
}
exit 0
