param([string]$Evidence)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$zig = Join-Path $workspaceRoot '.tools\host-compiler\ziglang\zig.exe'
$output = Join-Path $workspaceRoot '.tools\airboat-host-test'
$cache = Join-Path $workspaceRoot '.tools\airboat-zig-cache'
New-Item -ItemType Directory -Force -Path $output,$cache | Out-Null
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $cache 'local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $cache 'global'
    $names = @('app_body_response','app_response','app_expression_timeline',
        'app_companion_state','app_flight','app_imu','app_expression_player','app_companion_assets')
    $includes = @($names | ForEach-Object { '-I' + (Join-Path $projectRoot "components\$_\include") })
    $sources = @('app_body_response/app_body_response.c','app_response/app_response.c',
        'app_expression_timeline/app_expression_timeline.c','app_flight/app_flight.c',
        'app_flight/flight_math.c','app_flight/flight_preview.c') |
        ForEach-Object { Join-Path $projectRoot "components/$_" }
    $exe = Join-Path $output 'test_body_response.exe'
    $private = '-I' + (Join-Path $projectRoot 'components/app_flight/private')
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror @includes $private @sources `
        (Join-Path $PSScriptRoot 'test_body_response.c') -o $exe
    if ($LASTEXITCODE) { throw "Body host compilation failed: $LASTEXITCODE" }
    $result = & $exe
    if ($LASTEXITCODE) { throw "Body host tests failed: $LASTEXITCODE" }
    $result
    if ($Evidence) {
        [IO.File]::WriteAllLines((Join-Path $Evidence 'host-test.log'),$result,[Text.UTF8Encoding]::new($false))
    }
    $assets = Join-Path $output 'body-assets.c'
    $python = Join-Path $workspaceRoot '.tools/espressif-tools/python_env/idf6.2_py3.11_env/Scripts/python.exe'
    & $python -X utf8 (Join-Path $projectRoot 'components/app_companion_assets/tools/embed.py') --output $assets
    if ($LASTEXITCODE) { throw 'Asset generation failed' }
    $playerSources = @('app_expression_player/app_expression_player.c','app_expression_player/eaf_decoder.c') |
        ForEach-Object { Join-Path $projectRoot "components/$_" }
    $playerPrivate = '-I' + (Join-Path $projectRoot 'components/app_expression_player/private')
    & $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror @includes $private $playerPrivate `
        @sources @playerSources (Join-Path $projectRoot 'components/app_expression_player/afm_renderer.c') `
        $assets (Join-Path $PSScriptRoot 'response_trace.c') `
        -o (Join-Path $output 'response_trace.exe')
    if ($LASTEXITCODE) { throw "Trace host compilation failed: $LASTEXITCODE" }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
