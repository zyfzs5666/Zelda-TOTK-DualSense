param(
    [string]$Compiler = "",
    [string]$OutputDirectory = "bin"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location -LiteralPath $root

if (-not $Compiler) {
    $candidates = @(
        $env:TOTK_DS5_CLANG,
        (Get-Command clang.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) }
    if (-not $candidates) {
        throw "clang.exe not found. Pass -Compiler C:\path\to\clang.exe"
    }
    $Compiler = [string]($candidates | Select-Object -First 1)
}

New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$out = (Resolve-Path -LiteralPath $OutputDirectory).Path

$common = @(
    "--target=x86_64-w64-windows-gnu", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
    "-D_WIN32_WINNT=0x0A00", "-I", "source"
)
$core = @(
    "source\ds5_types.c",
    "source\ds5_engine.c",
    "source\ds5_feedback.c",
    "source\ds5_hid_output.c",
    "source\ds5_attack.c",
    "source\ds5_ipc.c",
    "source\ds5_paths.c",
    "source\ds5_controller.c",
    "source\ds5_pcm.c"
)

Write-Host "Building haptic engine tests..."
& $Compiler @common source\ds5_types.c source\ds5_engine.c source\ds5_feedback.c source\ds5_attack.c source\ds5_engine_test.c `
    -o "$out\ds5_engine_test.exe"
if ($LASTEXITCODE -ne 0) { throw "Engine tests did not compile" }

Write-Host "Building DualSense control panel..."
& $Compiler @common @core source\ds5_gui.c -o "$out\TotKDualSenseHaptics.exe" `
    -mwindows -lsetupapi -lhid -luser32 -lole32 -luuid -lmmdevapi -lavrt -lgdi32 -lcomctl32 -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw "GUI did not compile" }

Write-Host "Building hardware CLI..."
& $Compiler @common @core source\ds5_cli.c -o "$out\ds5_cli.exe" `
    -lsetupapi -lhid -luser32 -lole32 -luuid -lmmdevapi -lavrt
if ($LASTEXITCODE -ne 0) { throw "CLI did not compile" }

Write-Host "Building isolated trigger test..."
& $Compiler @common @core source\ds5_trigger_cli.c `
    -o "$out\ds5_trigger_test.exe" -lsetupapi -lhid -luser32 -lole32 -luuid -lmmdevapi -lavrt
if ($LASTEXITCODE -ne 0) { throw "Trigger test did not compile" }

Write-Host "Building game bridge DLL..."
& $Compiler @common @core source\ds5_audio.c source\ds5_bridge.c -shared `
    -o "$out\ds5_bridge.dll" -lsetupapi -lhid -luser32 -lole32 -luuid -lmmdevapi -lavrt
if ($LASTEXITCODE -ne 0) { throw "Bridge DLL did not compile" }

Write-Host "Building console launcher..."
& $Compiler @common source\ds5_types.c source\ds5_ipc.c source\ds5_paths.c source\ds5_launcher.c `
    -o "$out\TotKDualSenseLauncher.exe" -municode -luser32
if ($LASTEXITCODE -ne 0) { throw "Console launcher did not compile" }

Write-Host "Building Windows game launcher..."
& $Compiler @common -DUNICODE -D_UNICODE source\ds5_types.c source\ds5_ipc.c `
    source\ds5_paths.c source\ds5_ui_launcher.c `
    -o "$out\TotKDualSenseGame.exe" -municode -mwindows -luser32 -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw "Windows launcher did not compile" }

Write-Host "Building trigger release watchdog..."
& $Compiler @common -DUNICODE -D_UNICODE source\ds5_paths.c source\ds5_hid_output.c source\ds5_watchdog.c `
    -o "$out\TotKDualSenseWatchdog.exe" -lsetupapi -lhid -luser32
if ($LASTEXITCODE -ne 0) { throw "Trigger watchdog did not compile" }

Write-Host "Building Windows compatibility tests..."
& $Compiler @common @core tests\compatibility.c -o "$out\ds5_compatibility_test.exe" `
    -municode -lsetupapi -lhid -luser32 -lole32 -luuid -lmmdevapi -lavrt
if ($LASTEXITCODE -ne 0) { throw "Compatibility tests did not compile" }

Write-Host ""
Write-Host "Build complete:"
Get-ChildItem -LiteralPath $out | Select-Object Name, Length | Format-Table -Auto
