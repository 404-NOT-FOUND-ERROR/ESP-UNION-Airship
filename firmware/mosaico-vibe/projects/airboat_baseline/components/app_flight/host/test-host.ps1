param([string]$Evidence)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
$component = Join-Path $projectRoot 'components\app_flight'
$imu = Join-Path $projectRoot 'components\app_imu\include'
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools\airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output,$cache | Out-Null
$savedLocal=$env:ZIG_LOCAL_CACHE_DIR
$savedGlobal=$env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR=Join-Path $cache 'local'
    $env:ZIG_GLOBAL_CACHE_DIR=Join-Path $cache 'global'
    $sources=@((Join-Path $component 'app_flight.c'),(Join-Path $component 'flight_math.c'),(Join-Path $component 'flight_preview.c'))
    foreach ($name in @('test_flight','flight_trace')) {
        $exe=Join-Path $output "$name.exe"
        & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror "-I$component\include" "-I$component\private" "-I$imu" @sources (Join-Path $PSScriptRoot "$name.c") -o $exe
        if ($LASTEXITCODE) { throw "$name host compilation failed: $LASTEXITCODE" }
        if ($name -eq 'test_flight') {
            $result=& $exe
            if ($LASTEXITCODE) { throw "Flight host tests failed: $LASTEXITCODE" }
            $result
            if ($Evidence) { [IO.File]::WriteAllLines((Join-Path $Evidence 'host-test.log'),$result,[Text.UTF8Encoding]::new($false)) }
        }
    }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR=$savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR=$savedGlobal
}
