param([string]$OutputDirectory = "bin")

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$bin = (Resolve-Path -LiteralPath (Join-Path $root $OutputDirectory)).Path
& (Join-Path $bin 'ds5_engine_test.exe')
if ($LASTEXITCODE -ne 0) { throw "Haptic engine test failed" }

$testRoot = Join-Path $root ('build\qa-' + [guid]::NewGuid().ToString('N'))
$fixtureDirectory = Join-Path $testRoot ('Game ' + [char]0x9A57 + [char]0x8B49)
New-Item -ItemType Directory -Path $fixtureDirectory -Force | Out-Null
$fixture = Join-Path $fixtureDirectory 'totk.exe'
Copy-Item -LiteralPath (Join-Path $bin 'ds5_engine_test.exe') -Destination $fixture
$process = [System.Diagnostics.ProcessStartInfo]::new((Join-Path $bin 'ds5_compatibility_test.exe'))
$process.UseShellExecute = $false
$process.Environment['LOCALAPPDATA'] = $testRoot
$process.ArgumentList.Add($fixture)
$test = [System.Diagnostics.Process]::Start($process)
try {
    if (!$test.WaitForExit(15000)) {
        $test.Kill()
        throw "Compatibility test timed out"
    }
    if ($test.ExitCode -ne 0) { throw "Compatibility test failed ($($test.ExitCode))" }
} finally {
    $test.Dispose()
}
