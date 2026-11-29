$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools/host-compiler/ziglang/zig.exe'
$output = Join-Path $workspaceRoot '.tools/airboat-host-test'
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $workspaceRoot '.tools/airboat-zig-cache/local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $workspaceRoot '.tools/airboat-zig-cache/global'
    $names = @('app_idle_play','app_response','app_expression_timeline','app_companion_state',
        'app_body_response','app_flight','app_imu')
    $includes = @($names | ForEach-Object { '-I' + (Join-Path $projectRoot "components/$_/include") })
    $sources = @('app_idle_play/app_idle_play.c','app_body_response/app_body_response.c',
        'app_response/app_response.c','app_expression_timeline/app_expression_timeline.c') |
        ForEach-Object { Join-Path $projectRoot "components/$_" }
    $exe = Join-Path $output 'app_idle_play_test.exe'
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror @includes @sources `
        (Join-Path $PSScriptRoot 'test_idle_play.c') -o $exe
    if ($LASTEXITCODE) { throw 'Idle play compilation failed' }
    & $exe
    if ($LASTEXITCODE) { throw 'Idle play scenarios failed' }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
