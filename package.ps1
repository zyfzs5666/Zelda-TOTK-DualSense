param(
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$')][string]$Version,
    [string]$OutputDirectory = "dist"
)

$ErrorActionPreference = "Stop"
Push-Location -LiteralPath $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
    $destination = (Resolve-Path -LiteralPath $OutputDirectory).Path
    $name = "Zelda-TOTK-DualSense-$Version-windows-x64"
    $staging = Join-Path $destination ($name + '-staging-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $staging | Out-Null
    $programs = @(
        'TotKDualSenseGame.exe',
        'TotKDualSenseHaptics.exe',
        'TotKDualSenseWatchdog.exe',
        'TotKDualSenseLauncher.exe',
        'ds5_bridge.dll',
        'ds5_cli.exe',
        'ds5_trigger_test.exe'
    )
    foreach ($program in $programs) {
        Copy-Item -LiteralPath (Join-Path 'bin' $program) -Destination $staging
    }
    Copy-Item -LiteralPath README.md,LICENSE,THIRD_PARTY_NOTICES.md,CHANGELOG.md,CONTRIBUTING.md -Destination $staging
    $docs = Join-Path $staging 'docs'
    New-Item -ItemType Directory -Path $docs | Out-Null
    Copy-Item -LiteralPath docs/control-panel.jpg,docs/architecture.md,docs/verification.md,docs/usage.md,docs/llvm-license.txt -Destination $docs
    $zip = Join-Path $destination "$name.zip"
    Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $zip -Force
    $digest = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant()
    Set-Content -LiteralPath (Join-Path $destination "$name.sha256") -Encoding ascii -Value "$digest  $name.zip"
    Write-Output $zip
} finally {
    Pop-Location
}
