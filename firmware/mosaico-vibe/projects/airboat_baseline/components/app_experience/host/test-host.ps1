$ErrorActionPreference='Stop'
$component=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$workspace=(Resolve-Path (Join-Path $component '..\..\..\..')).Path
$timeComponent=Join-Path (Split-Path $component) 'app_time'
$zig=Join-Path $workspace '.tools\host-compiler\ziglang\zig.exe'
$output=Join-Path $workspace '.tools\airboat-host-test\experience'
New-Item -ItemType Directory -Force -Path $output | Out-Null
$savedLocal=$env:ZIG_LOCAL_CACHE_DIR; $savedGlobal=$env:ZIG_GLOBAL_CACHE_DIR
try {
$env:ZIG_LOCAL_CACHE_DIR=Join-Path $workspace '.tools\airboat-zig-cache\local'
$env:ZIG_GLOBAL_CACHE_DIR=Join-Path $workspace '.tools\airboat-zig-cache\global'
$test=Join-Path $output 'test_experience.exe'
& $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror "-I$(Join-Path $component 'include')" `
    "-I$(Join-Path $timeComponent 'include')" (Join-Path $timeComponent 'app_time.c') `
    (Join-Path $component 'app_experience.c') (Join-Path $component 'host\test_experience.c') -o $test
if ($LASTEXITCODE) { throw 'Experience state compilation failed' }
& $test
if ($LASTEXITCODE) { throw 'Experience state assertions failed' }
} finally { $env:ZIG_LOCAL_CACHE_DIR=$savedLocal; $env:ZIG_GLOBAL_CACHE_DIR=$savedGlobal }
