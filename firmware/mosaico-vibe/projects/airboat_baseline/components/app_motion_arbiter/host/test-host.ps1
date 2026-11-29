param([string]$Evidence)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools/host-compiler/ziglang/zig.exe'
$output = Join-Path $workspaceRoot '.tools/airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools/airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output,$cache | Out-Null
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $cache 'local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $cache 'global'
    $names = @('app_motion_arbiter','app_body_response','app_response',
        'app_expression_timeline','app_companion_state','app_flight','app_imu')
    $includes = @($names | ForEach-Object { '-I' + (Join-Path $projectRoot "components/$_/include") })
    $includes += '-I' + (Join-Path $projectRoot 'components/app_flight/private')
    $includes += '-I' + (Join-Path $projectRoot 'components/app_body_response/host')
    $sources = @('app_motion_arbiter/app_motion_arbiter.c','app_body_response/app_body_response.c',
        'app_response/app_response.c','app_expression_timeline/app_expression_timeline.c',
        'app_flight/app_flight.c','app_flight/flight_math.c','app_flight/flight_preview.c') |
        ForEach-Object { Join-Path $projectRoot "components/$_" }
    $exe = Join-Path $output 'test_motion_arbiter.exe'
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror @includes @sources `
        (Join-Path $PSScriptRoot 'test_motion_arbiter.c') -o $exe
    if ($LASTEXITCODE) { throw "Motion arbiter compilation failed: $LASTEXITCODE" }
    $result = & $exe
    $testExit = $LASTEXITCODE
    if ($Evidence) {
        New-Item -ItemType Directory -Force -Path $Evidence | Out-Null
        [IO.File]::WriteAllLines((Join-Path $Evidence 'host-test.log'),$result,[Text.UTF8Encoding]::new($false))
    }
    $result
    if ($testExit) { throw "Motion arbiter tests failed: $testExit" }
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror @includes @sources `
        (Join-Path $PSScriptRoot 'motion_trace.c') -o (Join-Path $output 'motion_trace.exe')
    if ($LASTEXITCODE) { throw "Motion trace compilation failed: $LASTEXITCODE" }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
