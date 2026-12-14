[CmdletBinding()]
param([string]$Distribution = 'Ubuntu')

$ErrorActionPreference = 'Stop'
$bin = Join-Path $env:USERPROFILE '.local\bin'
if ($bin -notin ($env:Path -split ';' | ForEach-Object { $_.TrimEnd('\') })) {
    throw "Anade $bin al PATH del usuario que ejecuta Paseo antes de instalar."
}
if ($Distribution -notmatch '^[a-zA-Z0-9._-]+$') {
    throw 'Nombre de distribucion WSL no valido.'
}

function Invoke-OtaWsl {
    & wsl.exe -d $Distribution --exec @args
    if ($LASTEXITCODE -ne 0) { throw "Fallo en WSL: $($args[0]) ($LASTEXITCODE)" }
}

function Save-VerifiedFile {
    param([string]$Uri, [string]$Target, [string]$BlobId, [switch]$Base64)

    if ((Test-Path -LiteralPath $Target) -and ((& git hash-object -- $Target) -ceq $BlobId)) {
        return
    }
    if ($Base64) {
        $response = Invoke-WebRequest -UseBasicParsing -Uri $Uri -TimeoutSec 60
        [IO.File]::WriteAllBytes($Target, [Convert]::FromBase64String($response.Content))
    } else {
        Invoke-WebRequest -UseBasicParsing -Uri $Uri -OutFile $Target -TimeoutSec 60
    }
    if ((& git hash-object -- $Target) -cne $BlobId) {
        throw "Hash Git inesperado: $Target"
    }
}

function Install-PythonPackage {
    & python.exe -m pip install --user @args
    if ($LASTEXITCODE -ne 0) { throw "Fallo al instalar $($args[-1]) en Python." }
}

$linuxHome = (Invoke-OtaWsl /usr/bin/printenv HOME).Trim()
if ($linuxHome -notmatch '^/[a-zA-Z0-9/._-]+$') { throw 'HOME de WSL no valido.' }
Invoke-OtaWsl /usr/bin/test -x /usr/sbin/debugfs
Invoke-OtaWsl /usr/bin/test -x /usr/sbin/mke2fs
Invoke-OtaWsl /usr/bin/test -x /usr/bin/python3

$stage = Join-Path (Split-Path -Parent $PSScriptRoot) 'REA-QWEN\work\paseo-ota-staging'
$linuxRoot = "$linuxHome/.local/lib/visualrea-ota"
$installations = @(
    @{
        Name = 'aosp'
        Uri = 'https://android.googlesource.com/kernel/prebuilts/build-tools/+/010d8a83d84ced4beef7779453766350db8c08cd/linux-x86'
        Files = @{
            'bin/e2fsdroid' = 'a54c7d979aeea39a126f226e355570b719b40c3b'
            'bin/img2simg' = '23d945217ff19fcd78abc5eb9a25cc617e981dc3'
            'bin/simg2img' = '30adf0211cd8ad77013b55469ac7eae867815355'
            'lib64/libc++.so' = '4ac92caaef5ae7d5d4e9eae71e547b4684da4480'
        }
    }
    @{
        Name = 'sdat2img'
        Uri = 'https://raw.githubusercontent.com/xpirt/sdat2img/0eec6c264645ad610169b3c807175c437e1f3aa4'
        Files = @{
            'sdat2img.py' = '71384f9f156444d51fefe8bcbe291fa0df4852ce'
            'LICENSE' = '4ff5192ee1198e1823a545a4aaacef7a3cb9f5dd'
        }
    }
    @{
        Name = 'img2sdat'
        Uri = 'https://raw.githubusercontent.com/UN1CA/external_img2sdat/fc05bbf92bc0218d86145e85145a3fbdcbad0ce6'
        Files = @{
            'img2sdat' = 'a7a1355b59af2e907ef58b46cf44c89849354c4d'
            'blockimgdiff.py' = '8087fcde290d3aa628aa641047a8e2fa131ff384'
            'common.py' = '1ea01d7de8d1fc0ded676dd11abae6db9faffbae'
            'images.py' = 'd06b9792a8a26b523b49f566900b75eb3a91c763'
            'rangelib.py' = '9d6e9fb17653236718077a0505860c5436b627e7'
            'sparse_img.py' = 'a2f7e9ed7d6ebebc8d1099102cab00bd8408aa53'
            'LICENSE' = '4ff5192ee1198e1823a545a4aaacef7a3cb9f5dd'
        }
    }
)

$tools = [ordered]@{
    debugfs = '/usr/sbin/debugfs'
    mke2fs = '/usr/sbin/mke2fs'
    e2fsdroid = "$linuxRoot/aosp/bin/e2fsdroid"
    img2simg = "$linuxRoot/aosp/bin/img2simg"
    simg2img = "$linuxRoot/aosp/bin/simg2img"
    sdat2img = "/usr/bin/python3 $linuxRoot/sdat2img/sdat2img.py"
    img2sdat = "/usr/bin/python3 $linuxRoot/img2sdat/img2sdat"
}

$launcherMarker = 'rem Instalado por visualRea Install-OtaTools.ps1'
foreach ($name in $tools.Keys) {
    $launcher = Join-Path $bin "$name.cmd"
    if ((Test-Path -LiteralPath $launcher) -and $launcherMarker -notin (Get-Content -LiteralPath $launcher)) {
        throw "Ya existe un lanzador de otro origen: $launcher"
    }
}

foreach ($package in $installations) {
    $isAosp = $package.Name -eq 'aosp'
    foreach ($file in $package.Files.Keys) {
        $target = Join-Path $stage "$($package.Name)/$file"
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        $uri = "$($package.Uri)/$file"
        if ($isAosp) { $uri = "${uri}?format=TEXT" }
        Save-VerifiedFile -Uri $uri -Target $target -BlobId $package.Files[$file] -Base64:$isAosp

        $linuxSource = (Invoke-OtaWsl /usr/bin/wslpath -a -u $target).Trim()
        $mode = if ($isAosp -and $file.StartsWith('bin/')) { '0755' } else { '0644' }
        Invoke-OtaWsl /usr/bin/install -D -m $mode $linuxSource "$linuxRoot/$($package.Name)/$file"
    }
}

Install-PythonPackage --no-deps 'crcmod==1.7'
Install-PythonPackage --only-binary=:all: 'ext4==1.4.1'

New-Item -ItemType Directory -Force -Path $bin | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'visualrea-ota-wsl.py') -Destination $bin
foreach ($name in $tools.Keys) {
    $launcher = Join-Path $bin "$name.cmd"
    @(
        '@echo off'
        $launcherMarker
        'setlocal DisableDelayedExpansion'
        ('python.exe "%~dp0visualrea-ota-wsl.py" {0} {1} %*' -f $Distribution, $tools[$name])
        'exit /b %errorlevel%'
    ) | Set-Content -LiteralPath $launcher -Encoding Ascii
}
Write-Output "Herramientas OTA disponibles en $bin"
