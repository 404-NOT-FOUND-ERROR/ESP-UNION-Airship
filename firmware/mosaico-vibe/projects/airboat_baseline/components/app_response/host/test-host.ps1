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
    $component = Join-Path $projectRoot 'components\app_response'
    $state = Join-Path $projectRoot 'components\app_companion_state'
    $timeline = Join-Path $projectRoot 'components\app_expression_timeline'
    $exe = Join-Path $output 'app_response_test.exe'
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
        "-I$component\include" "-I$state\include" "-I$timeline\include" `
        (Join-Path $component 'app_response.c') `
        (Join-Path $timeline 'app_expression_timeline.c') `
        (Join-Path $component 'host\test_app_response.c') -o $exe
    if ($LASTEXITCODE -ne 0) { throw "Response host compilation failed: $LASTEXITCODE" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Response host tests failed: $LASTEXITCODE" }
    $triggerExe = Join-Path $output 'app_response_triggers_test.exe'
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror `
        "-I$component\include" "-I$state\include" "-I$timeline\include" `
        (Join-Path $component 'app_response_triggers.c') `
        (Join-Path $component 'host\test_app_response_triggers.c') -o $triggerExe
    if ($LASTEXITCODE -ne 0) { throw "Trigger host compilation failed: $LASTEXITCODE" }
    & $triggerExe
    if ($LASTEXITCODE -ne 0) { throw "Trigger host tests failed: $LASTEXITCODE" }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
