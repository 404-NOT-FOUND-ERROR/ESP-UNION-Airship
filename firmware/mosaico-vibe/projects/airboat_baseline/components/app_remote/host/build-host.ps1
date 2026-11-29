$ErrorActionPreference = 'Stop'
$app = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspace = (Resolve-Path (Join-Path $app '..\..')).Path
$zig = Join-Path $workspace '.tools\host-compiler\ziglang\zig.exe'
$output = Join-Path $workspace '.tools\airboat-hotspot-host-test'
New-Item -ItemType Directory -Force -Path $output | Out-Null
$savedLocal=$env:ZIG_LOCAL_CACHE_DIR; $savedGlobal=$env:ZIG_GLOBAL_CACHE_DIR
try {
    $env:ZIG_LOCAL_CACHE_DIR=Join-Path $workspace '.tools\airboat-zig-cache\local'
    $env:ZIG_GLOBAL_CACHE_DIR=Join-Path $workspace '.tools\airboat-zig-cache\global'
    $components=Join-Path $app 'components'
    $flags=@('-std=c11','-O2','-UNDEBUG','-Wall','-Wextra','-Werror')
    foreach ($name in @('app_remote','app_radio_probe','app_motor_control','app_motor_safety','app_motor_output_gate','app_motor_drv8833','app_network','app_experience','app_time')) {
        $flags += "-I$components\$name\include"
        if (Test-Path "$components\$name\private") { $flags += "-I$components\$name\private" }
    }
    $sources=@('app_remote/remote_service.c','app_remote/remote_protocol.c','app_remote/remote_journal.c','app_remote/remote_radio.c','app_radio_probe/app_radio_probe.c','app_remote/host/platform_pc.c',
        'app_remote/host/remote_http_pc.c','app_remote/host/harness.c',
        'app_motor_control/app_motor_control_core.c','app_motor_control/app_motor_control_manual.c',
        'app_motor_control/app_motor_control_inbox.c','app_motor_control/app_motor_control_task_pc.c',
        'app_motor_safety/app_motor_safety.c','app_motor_output_gate/app_motor_output_gate.c',
        'app_motor_drv8833/app_motor_drv8833.c','app_motor_drv8833/host/platform_pc.c') |
        ForEach-Object { Join-Path $components $_ }
    $sources+=@(& (Join-Path $components 'app_motor_control/host/motion-dependencies.ps1') -ProjectRoot $app)
    & $zig cc @flags @sources -lws2_32 -lbcrypt -o (Join-Path $output 'airboat_remote_harness.exe')
    if ($LASTEXITCODE) { throw 'Remote host compilation failed' }
    Write-Output 'Remote real-owner HTTP harness built'
    $radioTest=Join-Path $output 'airboat_radio_probe_test.exe'
    & $zig cc @flags (Join-Path $components 'app_radio_probe/app_radio_probe.c') `
        (Join-Path $components 'app_radio_probe/host/test_probe.c') -o $radioTest
    if ($LASTEXITCODE) { throw 'Radio probe test compilation failed' }
    & $radioTest
    if ($LASTEXITCODE) { throw 'Radio probe tests failed' }
    $linkTest=Join-Path $output 'airboat_network_link_test.exe'
    & $zig cc "-I$components\app_network\host\link_fixture" @flags `
        (Join-Path $components 'app_network/network_link.c') `
        (Join-Path $components 'app_network/host/test_link.c') -o $linkTest
    if ($LASTEXITCODE) { throw 'Network link test compilation failed' }
    & $linkTest
    if ($LASTEXITCODE) { throw 'Network link tests failed' }
    $test=Join-Path $output 'airboat_remote_protocol_test.exe'
    & $zig cc @flags (Join-Path $components 'app_remote/remote_protocol.c') `
        (Join-Path $components 'app_remote/remote_journal.c') `
        (Join-Path $components 'app_remote/remote_radio.c') `
        (Join-Path $components 'app_radio_probe/app_radio_probe.c') `
        (Join-Path $components 'app_remote/host/test_protocol.c') -o $test
    if ($LASTEXITCODE) { throw 'Remote protocol test compilation failed' }
    & $test
    if ($LASTEXITCODE) { throw 'Remote protocol tests failed' }
    $journalTest=Join-Path $output 'airboat_journal_test.exe'
    & $zig cc @flags (Join-Path $components 'app_remote/remote_journal.c') `
        (Join-Path $components 'app_remote/host/test_journal.c') -o $journalTest
    if ($LASTEXITCODE) { throw 'Journal test compilation failed' }
    & $journalTest
    if ($LASTEXITCODE) { throw 'Journal tests failed' }
    $addressTest=Join-Path $output 'airboat_remote_address_test.exe'
    & $zig cc @flags (Join-Path $components 'app_remote/host/test_address.c') -lws2_32 -o $addressTest
    if ($LASTEXITCODE) { throw 'Remote address test compilation failed' }
    & $addressTest
    if ($LASTEXITCODE) { throw 'Remote address tests failed' }
}
finally { $env:ZIG_LOCAL_CACHE_DIR=$savedLocal; $env:ZIG_GLOBAL_CACHE_DIR=$savedGlobal }
