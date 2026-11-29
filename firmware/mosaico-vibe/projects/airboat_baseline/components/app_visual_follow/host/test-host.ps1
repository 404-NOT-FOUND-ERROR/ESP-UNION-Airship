$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
if (-not (Test-Path -LiteralPath $zig)) { throw "Zig compiler not found: $zig" }
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
New-Item -ItemType Directory -Force -Path $output | Out-Null
$component = Join-Path $projectRoot 'components\app_visual_follow'
$personFollow = Join-Path $projectRoot 'components\app_person_follow'
$flight = Join-Path $projectRoot 'components\app_flight'
$exe = Join-Path $output 'app_visual_follow_test.exe'
& $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
    "-I$projectRoot\components\app_imu\include" `
    "-I$flight\include" "-I$personFollow\include" "-I$component\include" `
    (Join-Path $personFollow 'app_person_follow.c') `
    (Join-Path $component 'app_visual_follow.c') `
    (Join-Path $component 'host\test_visual_follow.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw "Visual-follow host compilation failed: $LASTEXITCODE" }
& $exe
if ($LASTEXITCODE -ne 0) { throw "Visual-follow host tests failed: $LASTEXITCODE" }
