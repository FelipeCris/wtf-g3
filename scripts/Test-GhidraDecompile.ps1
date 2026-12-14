[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$scriptPath = Join-Path $PSScriptRoot 'ghidra'
$launcher = Join-Path $PSScriptRoot 'Invoke-GhidraHeadless.cmd'
$runId = [Guid]::NewGuid().ToString('N').Substring(0, 8)
$work = New-Item -ItemType Directory -Path (Join-Path $repo "REA-QWEN\work\ghidra-decompile-test-$runId")
$source = Join-Path $work.FullName 'fixture.c'
$binary = Join-Path $work.FullName 'fixture.dll'

@'
__declspec(dllexport) int answer(void) { return 42; }
__declspec(dllexport) int increment(int number) { return number + 1; }
'@ | Set-Content -Encoding Ascii -LiteralPath $source

$compiler = Get-Command gcc.exe -CommandType Application -ErrorAction Stop
& $compiler.Source -O0 -shared '-Wl,--entry,0' -nostdlib $source -o $binary
if ($LASTEXITCODE -ne 0) { throw "Fixture compilation failed in $($work.FullName)." }

function Invoke-DecompileTest {
    param([string]$Project, [string[]]$Names)

    $console = Join-Path $work.FullName "$Project.txt"
    $ghidraLog = Join-Path $work.FullName "$Project.log"
    $scriptLog = Join-Path $work.FullName "$Project-script.log"
    & $launcher $work.FullName $Project -import $binary -scriptPath $scriptPath `
        -postScript DecompileFunctions.java @Names -log $ghidraLog -scriptlog $scriptLog `
        -deleteProject *> $console
    Get-Content -Raw -LiteralPath $console
}

$success = Invoke-DecompileTest -Project 'Selected' -Names @('answer', 'increment')
if ($success -notmatch 'DECOMPILE_OK' -or $success -notmatch 'return (42|0x2a);' -or
        $success -notmatch 'return .*\+ 1;') {
    throw "Expected C for both selected functions. See $($work.FullName)\Selected.txt."
}

$missing = Invoke-DecompileTest -Project 'Missing' -Names @('absent_test_symbol')
if ($missing -notmatch 'Functions not found: absent_test_symbol' -or $missing -match 'DECOMPILE_OK') {
    throw "Expected a missing-symbol error. See $($work.FullName)\Missing.txt."
}

$empty = Invoke-DecompileTest -Project 'Empty' -Names @()
if ($empty -notmatch 'Specify at least one function name' -or $empty -match 'DECOMPILE_OK') {
    throw "Expected a missing-argument error. See $($work.FullName)\Empty.txt."
}

Write-Output "Ghidra decompile tests passed. Logs: $($work.FullName)"
