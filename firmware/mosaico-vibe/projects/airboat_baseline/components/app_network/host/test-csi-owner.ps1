param([string]$Capture)
$ErrorActionPreference='Stop'
$project=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$runtime=Join-Path $project '../../.tools'
$zig=Join-Path $runtime 'host-compiler/ziglang/zig.exe'
$out=Join-Path $runtime 'airboat-csi-host-test'
New-Item -ItemType Directory -Path $out -Force | Out-Null
if (!$Capture) {$Capture=Join-Path $out 'runtime-test-only.jsonl'}
$env:ZIG_LOCAL_CACHE_DIR=Join-Path $runtime 'airboat-csi-zig-cache/local'
$env:ZIG_GLOBAL_CACHE_DIR=Join-Path $runtime 'airboat-csi-zig-cache/global'
$network=Join-Path $project 'components/app_network'
$csi=Join-Path $project 'components/app_csi_probe'
$test=Join-Path $out 'test_csi_owner.exe'
& $zig cc -std=c11 -O2 -UNDEBUG -Wall -Wextra -Werror "-I$PSScriptRoot/csi_fixture" "-I$network/include" "-I$csi/include" "-I$csi/host/compat" `
    "$network/network_csi.c" "$csi/app_csi_probe.c" "$csi/csi_s31.c" "$csi/csi_json.c" "$PSScriptRoot/test_csi_owner.c" -o $test
if ($LASTEXITCODE) {throw 'CSI owner test compilation failed'}
& $test $Capture
if ($LASTEXITCODE) {throw 'CSI owner test failed'}
python "$csi/host/analyze_capture.py" $Capture --output "$Capture.quality.json"
if ($LASTEXITCODE) {throw 'CSI owner fixture did not pass JSONL validation'}
