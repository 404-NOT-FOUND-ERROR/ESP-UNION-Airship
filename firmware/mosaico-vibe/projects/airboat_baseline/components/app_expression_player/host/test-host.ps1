param([string]$Output)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $projectRoot '..\..')).Path
$python = Join-Path $workspaceRoot '.tools\espressif-tools\python_env\idf6.2_py3.11_env\Scripts\python.exe'
if (-not $Output) { $Output = Join-Path $workspaceRoot '.tools\airboat-host-test\expression-player' }
& $python (Join-Path $PSScriptRoot 'verify.py') --output $Output
if ($LASTEXITCODE -ne 0) { throw "Expression player verification failed: $LASTEXITCODE" }
