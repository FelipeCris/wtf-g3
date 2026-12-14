[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [System.Net.IPAddress]$MacAddress,

    [ValidateSet(131072, 196608, 262144)]
    [int]$Context = 131072,

    [ValidateSet('f16', 'q8_0', 'q4_0')]
    [string]$CacheType = 'f16',

    [switch]$Probe,

    [switch]$RestoreLegacy,

    [switch]$UseUpdatedWorker
)

$ErrorActionPreference = 'Stop'
if ($MacAddress.AddressFamily -ne [System.Net.Sockets.AddressFamily]::InterNetwork -or
    $MacAddress.Equals([System.Net.IPAddress]::Any)) {
    throw 'MacAddress must be the IPv4 address of the Mac Ethernet interface.'
}

$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$root = Join-Path $repo 'env\local-models\qwen4'
$server = Join-Path $root 'runtime\llama-server.exe'
$rpc = "${MacAddress}:50053"
if ($RestoreLegacy) {
    $legacyServer = 'D:\llama-rpc\llama-server.exe'
    $legacyRpc = "${MacAddress}:50052"
    if ($UseUpdatedWorker) {
        $legacyServer = $server
        $legacyRpc = $rpc
    }
    $legacyModel = 'D:\Models\Qwen\Qwen3.8-27B-Uncensored-v3-Q4_K_M\Qwen3.8-27B-Uncensored-v3-Q4_K_M.gguf'
    $legacyArgs = @(
        '-m', $legacyModel, '--rpc', $legacyRpc, '-ngl', '999', '-ts', '48,52',
        '-c', '131072', '-b', '2048', '-ub', '512', '--parallel', '1', '--cache-reuse', '256',
        '-lm', 'none', '--cache-ram', '0', '-fa', 'on', '-ctk', 'q4_0', '-ctv', 'q4_0',
        '--reasoning-budget', '1024', '--reasoning-budget-message', 'I have to answer now.',
        '--jinja', '--host', '127.0.0.1', '--port', '8080'
    )
    & $legacyServer @legacyArgs
    exit $LASTEXITCODE
}

if ($Probe) {
    & $server --rpc $rpc --list-devices
    exit $LASTEXITCODE
}

$model = Join-Path $root 'models\Qwen4-35B-A3B-abliterated-UD-Q4_K_M-00001-of-00002.gguf'
$secondShard = $model.Replace('00001-of-00002.gguf', '00002-of-00002.gguf')
if ((Get-Item -LiteralPath $model).Length -ne 23664328800 -or
    (Get-Item -LiteralPath $secondShard).Length -ne 11520258240) {
    throw 'The two Qwen 4 model shards must be complete before starting the server.'
}

$serverArgs = @(
    '--model', $model, '--alias', 'qwen4-35b-a3b-abliterated',
    '--rpc', $rpc, '--split-mode', 'layer', '--fit', 'on', '--fit-target', '1024',
    '--ctx-size', $Context, '--parallel', '1', '--batch-size', '512', '--ubatch-size', '256',
    '--load-mode', 'mmap', '--lazy-mode', 'on', '--flash-attn', 'on',
    '--cache-type-k', $CacheType, '--cache-type-v', $CacheType,
    '--jinja', '--metrics', '--host', '127.0.0.1', '--port', '8080'
)
& $server @serverArgs
exit $LASTEXITCODE
