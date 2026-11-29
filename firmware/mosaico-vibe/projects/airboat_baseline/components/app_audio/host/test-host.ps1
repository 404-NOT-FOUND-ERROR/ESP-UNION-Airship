$ErrorActionPreference = 'Stop'
$component = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$workspace = (Resolve-Path (Join-Path $component '..\..\..\..')).Path
$cmake = Join-Path $workspace '.tools\espressif-tools\tools\cmake\4.0.3\bin\cmake.exe'
$ninja = Join-Path $workspace '.tools\espressif-tools\tools\ninja\1.12.1\ninja.exe'
$compiler = Join-Path $workspace '.tools\host-compiler\zig-cc.cmd'
$archiver = Join-Path $workspace '.tools\host-compiler\zig-ar.cmd'
$ranlib = Join-Path $workspace '.tools\host-compiler\zig-ranlib.cmd'
$output = Join-Path $workspace '.tools\airboat-audio-opus-host'
$savedLocal = $env:ZIG_LOCAL_CACHE_DIR
$savedGlobal = $env:ZIG_GLOBAL_CACHE_DIR
$savedSettings = $env:AIRBOAT_SETTINGS_FILE
$settingsFixture = Join-Path $output ('settings-test-' + [Guid]::NewGuid().ToString('N') + '.txt')
try {
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $workspace '.tools\airboat-zig-cache\local'
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $workspace '.tools\airboat-zig-cache\global'
    & $cmake -S $PSScriptRoot -B $output -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_C_COMPILER=$compiler" "-DCMAKE_AR=$archiver" "-DCMAKE_RANLIB=$ranlib" -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw 'Audio/Opus host configuration failed' }
    & $cmake --build $output
    if ($LASTEXITCODE -ne 0) { throw 'Audio/Opus host compilation failed' }
    $env:AIRBOAT_SETTINGS_FILE = $settingsFixture
    foreach ($name in @('opus', 'engine', 'roundtrip', 'track', 'device', 'voice_core', 'voice_mailbox', 'service', 'voice_service', 'settings', 'wake_core', 'wake_service')) {
        & (Join-Path $output "test_$name.exe")
        if ($LASTEXITCODE -ne 0) { throw "Audio/Opus $name validation failed" }
    }
}
finally {
    $env:ZIG_LOCAL_CACHE_DIR = $savedLocal
    $env:ZIG_GLOBAL_CACHE_DIR = $savedGlobal
    $env:AIRBOAT_SETTINGS_FILE = $savedSettings
    if (Test-Path -LiteralPath $settingsFixture -PathType Leaf) {
        Remove-Item -LiteralPath $settingsFixture
    }
}
