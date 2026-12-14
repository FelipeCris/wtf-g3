$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$modelDirectory = Join-Path $repo 'env\local-models\qwen4\models'
$source = 'https://huggingface.co/SC117/Qwen4-35B-A3B-abliterated-UD-GGUF/resolve/317dd24/UD-Q4_K_M'
$shards = @(
    @{ Part = '00001'; Length = 23664328800; Sha256 = '93808e18f16e4b34ed3a40d016f1eaa4464e520ccc4b247cba1d842d71137f4a' },
    @{ Part = '00002'; Length = 11520258240; Sha256 = '419b93856e79a6f2338160d98d3b6b75042c57786af92c3010405b7b808dc4b4' }
)

New-Item -ItemType Directory -Force -Path $modelDirectory | Out-Null
foreach ($shard in $shards) {
    $name = "Qwen4-35B-A3B-abliterated-UD-Q4_K_M-$($shard.Part)-of-00002.gguf"
    $file = Join-Path $modelDirectory $name
    if (Test-Path -LiteralPath $file) {
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $shard.Sha256) {
            throw "SHA-256 mismatch for $file. Keep it aside before retrying."
        }
        Write-Output "$name verified"
        continue
    }

    $partial = "$file.part"
    $bytes = if (Test-Path -LiteralPath $partial) { (Get-Item -LiteralPath $partial).Length } else { 0 }
    if ($bytes -gt $shard.Length) { throw "Unexpected size for $partial" }
    if ($bytes -lt $shard.Length) {
        & curl.exe --fail --location --silent --show-error --retry 2 --connect-timeout 20 `
            --speed-limit 65536 --speed-time 45 --continue-at - --output $partial "$source/$name"
        if ($LASTEXITCODE -ne 0) { throw "Download stopped for $name. Run this script again to resume." }
    }
    if ((Get-Item -LiteralPath $partial).Length -ne $shard.Length -or
        (Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash -ne $shard.Sha256) {
        throw "Size or SHA-256 mismatch for $partial"
    }
    Move-Item -LiteralPath $partial -Destination $file
    Write-Output "$name verified"
}
