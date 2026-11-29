param([switch]$Observer)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
if (-not (Test-Path -LiteralPath $zig)) { throw "Zig compiler not found: $zig" }
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools\airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output, $cache | Out-Null
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $cache 'local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $cache 'global'
    $component = Join-Path $projectRoot 'components\app_motor_control'
    $safety = Join-Path $projectRoot 'components\app_motor_safety'
    $driver = Join-Path $projectRoot 'components\app_motor_drv8833'
    $gate = Join-Path $projectRoot 'components\app_motor_output_gate'
    $exe = Join-Path $output $(if ($Observer) { 'app_motor_observer_test.exe' } else { 'app_motor_motion_test.exe' })
    $platform = if ($Observer) { 'app_motor_control_task_idf.c' } else { 'app_motor_control_task_pc.c' }
    $test = if ($Observer) { 'test_observer.c' } else { 'test_motion_control.c' }
    $observerArgs = @(if ($Observer) { "-I$PSScriptRoot/observer_fakes" })
    $motionArgs=@(& (Join-Path $PSScriptRoot 'motion-dependencies.ps1') -ProjectRoot $projectRoot)
    & $zig cc @observerArgs @motionArgs -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
        "-I$component\include" "-I$component\private" "-I$safety\include" "-I$driver\include" "-I$driver\private" "-I$gate\include" `
        (Join-Path $component 'app_motor_control_core.c') (Join-Path $component 'app_motor_control_manual.c') `
        (Join-Path $component 'app_motor_control_inbox.c') `
        (Join-Path $component $platform) `
        (Join-Path $safety 'app_motor_safety.c') `
        (Join-Path $gate 'app_motor_output_gate.c') `
        (Join-Path $driver 'app_motor_drv8833.c') `
        (Join-Path $driver 'host\platform_pc.c') `
        (Join-Path $PSScriptRoot $test) -o $exe
    if ($LASTEXITCODE -ne 0) { throw "Motor control host compilation failed: $LASTEXITCODE" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Motor control host tests failed: $LASTEXITCODE" }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
