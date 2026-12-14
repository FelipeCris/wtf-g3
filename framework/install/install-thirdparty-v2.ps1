<#
================================================================================
  install-thirdparty-v2.ps1  --  Instalador del "framework V2" (dump framework-V2).
--------------------------------------------------------------------------------
  Es un WRAPPER FINO sobre install-thirdparty.ps1 (el motor, verificado en hardware).
  NO reemplaza ni modifica install-thirdparty.ps1: son versiones distintas del
  framework. Este script solo fija las rutas FUENTE al dump `framework-V2`
  (capturado el 2026-12-11 de la G3 e3t_zv902, build 38460) y reenvia TODO lo
  demas al motor tal cual.

  Fuente (solo lectura; nunca se modifica nada bajo captures\):
    -DumpRoot  = captures\framework-V2\blackbox\system\thirdparty
    -VendorDir = captures\framework-V2\vendor
  El gate de portabilidad del motor compara el sha256 del dji_glasses stock del
  TARGET contra run/services/dji_glasses.verified del dump:
    build 38460 / sha256 79a38d1c38e782e08e3aa33b5034c7f9ac4949e761921fbc1ccf0efdbb92a426.

  USO (identico al motor; ver install-thirdparty.ps1 para TODOS los parametros):
    # Simulacion (no escribe nada):
    powershell -File framework\install\install-thirdparty-v2.ps1 -Serial <SN> -DryRun
    # Instalacion real en OTRA G3 identica (pide 'YES'):
    powershell -File framework\install\install-thirdparty-v2.ps1 -Serial <SN> -Mode core
    # Gafas limpias sin ADB (como Administrador):
    powershell -File framework\install\install-thirdparty-v2.ps1 -EnableAdb -Mode core
  Puedes pasar -DumpRoot/-VendorDir explicitos para apuntar a otro dump; si los
  pasas, se respetan (este wrapper NO los sobreescribe).

  FEATURES EN v2 (on-demand, por defecto): cuando instalas -IncludeAnalog y/o
  -IncludeFontEngine, el motor los deja en modelo enabled/preload (el de v1). En
  v2 la unidad que FUNCIONA los tiene en var/state/runtime/<feature> (seed VFR
  8192 B) + .lock, SIN marcador en var/state/enabled/ (se disparan por la via
  nativa de seleccion de fuente / sistema de fuentes). Por eso, tras la instalacion
  del motor, este wrapper los CONVIERTE a disabled/on-demand (quita el marcador
  enabled/, restaura el seed runtime/ + .lock 0600 desde el dump) y REINICIA.
    -NoOnDemand   deja el modelo enabled/preload del motor (solo para comparar).
  Nota: el motor SI empuja los binarios y perms (.s2.lock 0600, resource-io 0700)
  bajo -IncludeAnalog/-IncludeFontEngine; core-only NO instala los features.

  SEGURIDAD: hereda TODAS las salvaguardas del motor (-Serial obligatorio salvo
  -EnableAdb, confirmacion 'YES', gate de modelo/build/hash, -DryRun, backup +
  -Rollback). Modifica un dispositivo fisico: revisa el -DryRun antes.
================================================================================
#>
# Sin param()/[CmdletBinding]: asi PowerShell NO intenta enlazar -Mode/-Serial/etc.
# como parametros de ESTE wrapper; todo llega crudo en $args y se reenvia al motor.
$ErrorActionPreference = 'Stop'

$engine = Join-Path $PSScriptRoot 'install-thirdparty.ps1'
if (-not (Test-Path $engine)) { Write-Host "[v2][ABORT] No se encuentra el motor: $engine" -ForegroundColor Red; exit 1 }

# ---- MODO BUNDLE vs MODO REPO -------------------------------------------------
# Si el wrapper corre DENTRO de un bundle portatil (hay 'payload\thirdparty' y 'tools'
# junto a el, igual que detecta el motor), la fuente V2 es el PAYLOAD empaquetado,
# no el dump del repo (captures\framework-V2 es evidencia local git-ignored que NO
# viaja en el .zip). En modo repo (desarrollo) la fuente sigue siendo el dump.
$bundleRoot = $PSScriptRoot
$inBundle   = (Test-Path (Join-Path $bundleRoot 'payload\thirdparty')) -and (Test-Path (Join-Path $bundleRoot 'tools'))

# Dump del repo (fuente en desarrollo; tambien es el FALLBACK de seeds en bundle).
$repoDump   = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')) 'captures\framework-V2\blackbox\system\thirdparty'
$repoVendor = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')) 'captures\framework-V2\vendor'

if ($inBundle) {
    $v2Dump   = Join-Path $bundleRoot 'payload\thirdparty'
    $v2Vendor = Join-Path $bundleRoot 'payload\vendor'
} else {
    $v2Dump   = $repoDump
    $v2Vendor = $repoVendor
}

if (-not (Test-Path (Join-Path $v2Dump 'lib\core\components\goggles-ui\libgoggles_ui.so'))) {
    Write-Host "[v2][ABORT] La fuente V2 no esta o esta incompleta: $v2Dump" -ForegroundColor Red
    if ($inBundle) {
        Write-Host "           (modo bundle: el payload empaquetado esta incompleto; re-genera el .zip con Build-InstallerBundle-v2.ps1)" -ForegroundColor Gray
    } else {
        Write-Host "           (modo repo: dump ignorado por git; re-genera con capture-kit\dump-goggles.ps1 -Session framework-V2)" -ForegroundColor Gray
    }
    exit 1
}

# --------------------------------------------------------------------------------
# POST-PASO v2: provision disabled/on-demand de los FEATURES (analog-video/font-engine).
# --------------------------------------------------------------------------------
# El motor v1 activa los features con marcador `var/state/enabled/<feature>`
# (modelo PRELOAD). En v2, la unidad que FUNCIONA los tiene en
# `var/state/runtime/<feature>` (seed VFR 8192 B) + `.lock`, SIN marcador en
# enabled/ (modelo ON-DEMAND; se disparan por la via nativa de seleccion de
# fuente / sistema de fuentes). Forzar enabled/preload da un TOGGLE INERTE
# (sobre todo en analog-video: su activacion real necesita la receiver
# transaction del host analogico; ver docs/temas/SESION_ADB_FRAMEWORK_V2_*.md
# §8/§13 y la memoria plugins-disabled-ondemand-vs-enabled-preload).
#
# Este wrapper reusa TODO lo que el motor hace bien (binarios, perms .s2.lock
# 0600 / resource-io 0700, opkg, core) y SOLO cambia el bit de activacion:
# tras la instalacion del motor (que ya reinicio con ADB persistente), quita los
# marcadores enabled/ de los features instalados, restaura sus seeds runtime/
# (8192 B, sin identificadores de unidad: solo registros VFR/VRT) + `.lock`
# (0600 root:root) desde el dump, y REINICIA para que run/preload/dji-glasses.list
# se regenere sin esos features (quedan on-demand).
#
# -NoOnDemand  deja el modelo enabled/preload del motor (solo para comparar).
# adb.exe: resolver PORTABLE. NUNCA una ruta absoluta de la maquina de compilacion:
# el bundle es autocontenido y trae su propio adb en tools\. Orden de resolucion:
#   1) en bundle -> tools\adb.exe junto a este script
#   2) en repo   -> env\platform-tools\platform-tools\adb.exe (relativo al script)
#   3) adb del PATH
# El usuario siempre puede forzar con -AdbPath. (Antes esto era un literal
# una ruta absoluta del repo de desarrollo que rompia el .zip en otro PC; ver bitacora WTFOSG3V2_BUNDLE.)
function Resolve-AdbExe {
    param([string]$BundleRoot, [bool]$InBundle)
    if ($InBundle) {
        $b = Join-Path $BundleRoot 'tools\adb.exe'
        if (Test-Path $b) { return $b }
    }
    $repoAdb = Join-Path $PSScriptRoot '..\..\env\platform-tools\platform-tools\adb.exe'
    if (Test-Path $repoAdb) { return (Resolve-Path $repoAdb).Path }
    $c = Get-Command adb -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    return $null
}
$ADB_DEFAULT = Resolve-AdbExe -BundleRoot $bundleRoot -InBundle $inBundle

function Get-ArgValue {
    param([string[]]$A, [string]$Name)
    for ($i = 0; $i -lt $A.Count; $i++) {
        if ($A[$i] -match "(?i)^-$Name$")        { if ($i + 1 -lt $A.Count) { return $A[$i + 1] } }
        elseif ($A[$i] -match "(?i)^-${Name}:(.+)$") { return $Matches[1] }
    }
    return $null
}

function Wait-DeviceState {
    param([string]$Adb, [string]$Ser, [string]$Want, [int]$TimeoutSec)
    $start = Get-Date
    while (((Get-Date) - $start).TotalSeconds -lt $TimeoutSec) {
        $st = ''
        try { $st = (& $Adb -s $Ser get-state 2>$null); $st = ("$st").Trim() } catch { $st = '' }
        if ($Want -eq 'offline') { if ($st -ne 'device') { return $true } }
        else                     { if ($st -eq 'device') { return $true } }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Invoke-V2OnDemand {
    param(
        [string]$Adb, [string]$Ser, [string]$ThirdParty, [string]$DumpRoot,
        [bool]$WithAnalog, [bool]$WithFont, [bool]$DryRun,
        # Fuente de FALLBACK para los seeds on-demand (dump del repo) cuando el
        # $DumpRoot primario (payload empaquetado en modo bundle) no los tenga.
        [string]$DumpFallback = ''
    )
    $feats = @()
    if ($WithAnalog) { $feats += 'analog-video' }
    if ($WithFont)   { $feats += 'font-engine' }
    if (-not $feats.Count) { return $true }

    Write-Host ''
    Write-Host "=== v2 on-demand: $($feats -join ' + ') (enabled/preload -> disabled/on-demand) ===" -ForegroundColor Cyan

    # 1) Quitar marcadores enabled/ de los features instalados.
    $rm = ($feats | ForEach-Object { "rm -f '$ThirdParty/var/state/enabled/$_'" }) -join ' ; '
    # Dir runtime/ a 0700 root:root (verificado en v2; la manta go=rX del motor lo dejaria 0755).
    $shell1 = "$rm ; mkdir -p '$ThirdParty/var/state/runtime' ; chmod 0700 '$ThirdParty/var/state/runtime'"
    Write-Host "  [1] quitar marcadores enabled/ + runtime/ dir 0700" -ForegroundColor Gray
    Write-Host "      adb -s $Ser shell $shell1" -ForegroundColor DarkGray
    if (-not $DryRun) { & $Adb -s $Ser shell $shell1 | Out-Null }

    # 2) Restaurar seeds runtime/<feature> (dump) + .lock. Modos VERIFICADOS en la unidad v2
    #    (2026-12-11): archivos 0600 root:root, contexto u:object_r:system_data_file:s0.
    #    (En v2 el etc/plugins/analog-video.state queda 0644, no 0600 como lo pone el motor; no
    #     lo tocamos aqui -- lo gestiona el motor en Phase 3.)
    foreach ($f in $feats) {
        # Resolver el seed: primero el $DumpRoot primario (payload empaquetado en modo
        # bundle, o dump del repo en modo desarrollo); si no esta ahi, el $DumpFallback
        # (dump del repo). El staging del motor PODA var/state/runtime/<feature>, por eso
        # el builder v2 los REPONE en payload\thirdparty\var\state\runtime\; ver la bitacora.
        $src = Join-Path $DumpRoot "var\state\runtime\$f"
        if (-not (Test-Path $src) -and $DumpFallback) {
            $alt = Join-Path $DumpFallback "var\state\runtime\$f"
            if (Test-Path $alt) { $src = $alt }
        }
        $dst = "$ThirdParty/var/state/runtime/$f"
        if (-not (Test-Path $src)) {
            Write-Host "  [2][WARN] seed ausente (ni payload ni dump): $f (se omite; el plugin podria regenerarlo)" -ForegroundColor Yellow
            continue
        }
        Write-Host "      (seed desde: $src)" -ForegroundColor DarkGray
        Write-Host "  [2] seed on-demand de $f (8192 B) + .lock -> 0600 root:root, ctx system_data_file:s0" -ForegroundColor Gray
        Write-Host "      adb -s $Ser push `"$src`" $dst" -ForegroundColor DarkGray
        $perm = "chmod 0600 '$dst' '$dst.lock' ; chown root:root '$dst' '$dst.lock' ; chcon u:object_r:system_data_file:s0 '$dst' '$dst.lock' 2>/dev/null"
        Write-Host "      adb -s $Ser shell : > $dst.lock ; $perm" -ForegroundColor DarkGray
        if (-not $DryRun) {
            & $Adb -s $Ser push "$src" $dst | Out-Null
            & $Adb -s $Ser shell ": > '$dst.lock' ; $perm" | Out-Null
        }
    }

    # 3) Reinicio para regenerar la preload del loader sin los features.
    #    En este firmware G3, 'adb reboot', 'setprop sys.powerctl reboot', '/system/bin/reboot'
    #    y 'toolya reboot' devuelven "exito" pero NO reinician (verificado en
    #    docs/temas/SESION_ADB_FRAMEWORK_V2_20261211.md §5.1). El unico reinicio por software
    #    que SI funciona es el sysrq hard (kernel); ADB vuelve solo por adb.conf persistent=1.
    if ($DryRun) { Write-Host "  [3] (dry-run) reinicio omitido." -ForegroundColor Gray; return $true }
    Write-Host "  [3] reiniciando (sysrq hard) para aplicar el modelo on-demand..." -ForegroundColor Gray
    & $Adb -s $Ser shell "echo 1 > /proc/sys/kernel/sysrq ; sync ; sync ; echo b > /proc/sysrq-trigger" 2>$null | Out-Null
    [void](Wait-DeviceState -Adb $Adb -Ser $Ser -Want 'offline' -TimeoutSec 30)
    if (-not (Wait-DeviceState -Adb $Adb -Ser $Ser -Want 'device' -TimeoutSec 120)) {
        Write-Host ''
        Write-Host "  [3][ACCION FISICA] El reinicio por software no regreso en 120 s." -ForegroundColor Yellow
        Write-Host "      1. Manten pulsado el boton de encendido de las gafas ~5 s hasta que se apaguen." -ForegroundColor Yellow
        Write-Host "      2. Vuelve a encenderlas (boton de encendido)." -ForegroundColor Yellow
        Write-Host "      3. Espera a que arranque la interfaz (~30 s)." -ForegroundColor Yellow
        Write-Host "      Esperando a que ADB vuelva (ADB persiste por adb.conf persistent=1)..." -ForegroundColor Yellow
        if (-not (Wait-DeviceState -Adb $Adb -Ser $Ser -Want 'device' -TimeoutSec 180)) {
            Write-Host "  [3][WARN] ADB no regreso; verifica manualmente el estado on-demand tras arrancar." -ForegroundColor Yellow
            return $false
        }
    }

    # 4) Verificacion: enabled/ ausente, runtime/ presente.
    Start-Sleep -Seconds 5
    foreach ($f in $feats) {
        $chk = & $Adb -s $Ser shell "([ -e '$ThirdParty/var/state/enabled/$f' ] && echo EN=PRESENT || echo EN=absent) ; stat -c 'RT=%a/%s' '$ThirdParty/var/state/runtime/$f' 2>/dev/null || echo RT=missing"
        Write-Host ("  [4] {0}: {1}" -f $f, (("$chk") -replace '\s+', ' ').Trim()) -ForegroundColor Green
    }
    return $true
}

# Args del usuario tal cual (array splat). Las rutas v2 van por hashtable splat
# (enlace por NOMBRE, deterministico) e SOLO si el usuario no las dio ya, para
# no provocar "parameter specified more than once".
$userArgs = @($args)

# -NoOnDemand: switch SOLO del wrapper. Se consume aqui para NO pasarlo al motor
# (el motor v1 no lo conoce y abortaria). Por defecto v2 convierte los features a
# disabled/on-demand (replica la unidad v2 buena).
$NoOnDemand = $false
$userArgs = @($userArgs | Where-Object {
    if ($_ -match '(?i)^-NoOnDemand$') { $script:NoOnDemand = $true; $false } else { $true }
})

$joined   = ($userArgs -join ' ')
$v2 = @{}
if ($joined -notmatch '(?i)(^|\s)-DumpRoot(\s|:|$)')  { $v2['DumpRoot']  = $v2Dump }
if ($joined -notmatch '(?i)(^|\s)-VendorDir(\s|:|$)') { $v2['VendorDir'] = $v2Vendor }

# Flags que el post-paso necesita conocer (sin re-enlazar nada del motor).
$dryRun     = [bool]($joined -match '(?i)(^|\s)-DryRun(\s|:|$)')
$withAnalog = [bool]($joined -match '(?i)(^|\s)-Include(Plugins|Analog)(\s|:|$)')
$withFont   = [bool]($joined -match '(?i)(^|\s)-Include(Plugins|FontEngine)(\s|:|$)')

# -SoftReboot: la Fase 5 core del motor debe reiniciar por software (sysrq hard,
# el unico que funciona en esta G3). El wrapper lo fuerza al motor si el usuario no
# lo paso ya; en el bundle, INSTALL.cmd tambien lo pasa explicitamente (idempotente).
if ($joined -notmatch '(?i)(^|\s)-SoftReboot(\s|:|$)') { $userArgs += '-SoftReboot' }

Write-Host "=== install-thirdparty-v2 (framework V2) ===" -ForegroundColor Cyan
Write-Host "  motor    : $engine" -ForegroundColor Gray
Write-Host "  thirdparty    : $v2Dump" -ForegroundColor Gray
Write-Host "  vendor   : $v2Vendor" -ForegroundColor Gray
if ($withAnalog -or $withFont) {
    $modo = if ($NoOnDemand) { 'enabled/preload (motor v1; -NoOnDemand)' } else { 'disabled/on-demand (replica unidad v2)' }
    Write-Host "  features : analog=$withAnalog font-engine=$withFont  ->  $modo" -ForegroundColor Gray
}

& $engine @userArgs @v2
$engineExit = $LASTEXITCODE

# Post-paso on-demand: solo si el motor termino OK, hay features y no se pidio -NoOnDemand.
if ($engineExit -eq 0 -and -not $NoOnDemand -and ($withAnalog -or $withFont)) {
    $adbExe = Get-ArgValue -A $userArgs -Name 'AdbPath'
    if (-not $adbExe) { $adbExe = $ADB_DEFAULT }
    if (-not $adbExe -or -not (Test-Path $adbExe)) {
        Write-Host "  [on-demand][WARN] no encuentro adb.exe (ni -AdbPath, ni tools\, ni PATH); omito el post-paso on-demand." -ForegroundColor Yellow
        Write-Host "      Pasa -AdbPath <ruta a adb.exe> o deja el adb del bundle en tools\." -ForegroundColor Yellow
        exit $engineExit
    }
    $ser = Get-ArgValue -A $userArgs -Name 'Serial'
    if (-not $ser -and -not $dryRun) {
        $devs = @(& $adbExe devices 2>$null | Select-String "`tdevice$" | ForEach-Object { (("$_") -split "`t")[0] })
        $ser = @($devs)[0]
    }
    if (-not $ser) { $ser = '<serial>' }
    # DumpRoot primario = fuente V2 (payload en bundle, dump en repo). DumpFallback =
    # dump del repo, por si el payload no trajera algun seed runtime/<feature>.
    [void](Invoke-V2OnDemand -Adb $adbExe -Ser $ser -ThirdParty '/blackbox/system/thirdparty' -DumpRoot $v2Dump -DumpFallback $repoDump -WithAnalog $withAnalog -WithFont $withFont -DryRun $dryRun)
}

exit $engineExit
