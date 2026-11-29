$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
if (-not (Test-Path -LiteralPath $zig)) { throw "Zig compiler not found: $zig" }
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools\airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output, $cache | Out-Null
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $cache 'local'
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $cache 'global'
$component = Join-Path $projectRoot 'components\app_person_follow'
$exe = Join-Path $output 'app_person_follow_test.exe'
& $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
    "-I$component\include" (Join-Path $component 'app_person_follow.c') `
    (Join-Path $component 'host\test_app_person_follow.c') -o $exe
if ($LASTEXITCODE -ne 0) { throw "Person-follow host compilation failed: $LASTEXITCODE" }
& $exe
if ($LASTEXITCODE -ne 0) { throw "Person-follow host tests failed: $LASTEXITCODE" }
