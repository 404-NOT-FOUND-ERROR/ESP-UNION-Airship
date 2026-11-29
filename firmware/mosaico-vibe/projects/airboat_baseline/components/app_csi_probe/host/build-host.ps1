param([string]$FixturePath)
$ErrorActionPreference='Stop'
$app=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$workspace=(Resolve-Path (Join-Path $app '../..')).Path
$zig=Join-Path $workspace '.tools/host-compiler/ziglang/zig.exe'
$output=Join-Path $workspace '.tools/airboat-csi-host-test'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$component=Split-Path $PSScriptRoot -Parent
$flags=@('-std=c11','-O2','-UNDEBUG','-Wall','-Wextra','-Werror',"-I$component/include", "-I$PSScriptRoot/compat")
$savedLocal=$env:ZIG_LOCAL_CACHE_DIR; $savedGlobal=$env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR=Join-Path $workspace '.tools/airboat-csi-zig-cache/local'
    $env:ZIG_GLOBAL_CACHE_DIR=Join-Path $workspace '.tools/airboat-csi-zig-cache/global'
    $test=Join-Path $output 'test_csi.exe'
    & $zig cc @flags "$component/app_csi_probe.c" "$component/csi_json.c" "$component/csi_s31.c" "$PSScriptRoot/test_csi.c" -o $test
    if($LASTEXITCODE){throw 'CSI host compilation failed'}
    & $test
    if($LASTEXITCODE){throw 'CSI host tests failed'}
    $threads=Join-Path $output 'test_threads.exe'
    & $zig cc @flags "$component/app_csi_probe.c" "$PSScriptRoot/test_threads.c" -o $threads
    if($LASTEXITCODE){throw 'CSI concurrency compilation failed'}
    & $threads
    if($LASTEXITCODE){throw 'CSI concurrency tests failed'}
    if($FixturePath){
        & $test --fixture | Set-Content -LiteralPath $FixturePath -Encoding utf8
        if($LASTEXITCODE){throw 'CSI fixture export failed'}
    }
}
finally { $env:ZIG_LOCAL_CACHE_DIR=$savedLocal; $env:ZIG_GLOBAL_CACHE_DIR=$savedGlobal }
