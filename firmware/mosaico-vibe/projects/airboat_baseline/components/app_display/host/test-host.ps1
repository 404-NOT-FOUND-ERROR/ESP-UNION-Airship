$ErrorActionPreference = 'Stop'
$ws = (Resolve-Path "$PSScriptRoot/../../../../..").Path
$component = (Resolve-Path "$PSScriptRoot/..").Path
$compiler = Join-Path $ws '.tools/host-compiler/ziglang/zig.exe'
$out = Join-Path $ws '.tools/airboat-display-host-test'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $ws '.tools/airboat-zig-cache/local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $ws '.tools/airboat-zig-cache/global'
    & $compiler cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror "-I$PSScriptRoot/fakes" "-I$component/private" `
        "$component/display_io_guard.c" "$PSScriptRoot/test_io_guard.c" -o "$out/io-guard.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Display guard compile failed' }
    & "$out/io-guard.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Display guard checks failed' }
} finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
}
