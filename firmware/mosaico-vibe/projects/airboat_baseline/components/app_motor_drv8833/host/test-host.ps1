$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools\airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output,$cache | Out-Null
$savedLocal=$env:ZIG_LOCAL_CACHE_DIR
$savedGlobal=$env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR=Join-Path $cache 'local'
    $env:ZIG_GLOBAL_CACHE_DIR=Join-Path $cache 'global'
    $driver=Join-Path $projectRoot 'components\app_motor_drv8833'
    $control=Join-Path $projectRoot 'components\app_motor_control'
    $safety=Join-Path $projectRoot 'components\app_motor_safety'
    $gate=Join-Path $projectRoot 'components\app_motor_output_gate'
    $exe=Join-Path $output 'app_motor_drv8833_test.exe'
    $motionDependencies=@(& (Join-Path $control 'host\motion-dependencies.ps1') -ProjectRoot $projectRoot)
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
        "-I$driver\include" "-I$driver\private" "-I$control\include" "-I$control\private" `
        "-I$safety\include" "-I$gate\include" `
        (Join-Path $driver 'app_motor_drv8833.c') (Join-Path $driver 'host\platform_pc.c') `
        (Join-Path $control 'app_motor_control_core.c') (Join-Path $control 'app_motor_control_manual.c') (Join-Path $control 'app_motor_control_inbox.c') `
        (Join-Path $safety 'app_motor_safety.c') (Join-Path $gate 'app_motor_output_gate.c') `
        (Join-Path $driver 'host\test_drv8833.c') @motionDependencies -o $exe
    if ($LASTEXITCODE) { throw 'DRV8833 host compilation failed' }
    & $exe
    if ($LASTEXITCODE) { throw 'DRV8833 host tests failed' }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR=$savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR=$savedGlobal
}
