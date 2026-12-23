# Rewrites third_party\rea\files.txt, then rebuilds external\rea from it. Needed only when the REA version or the options
# Ludoris passes to it change. Needs tools\bootstrap-rea.ps1 and tools\build-unity-fixture.ps1 first.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$node = Join-Path $root 'external\rea\node.exe'
if (-not (Test-Path $node)) { throw 'run tools\bootstrap-rea.ps1 first' }
& $node (Join-Path $PSScriptRoot 'trim-rea.mjs')
if ($LASTEXITCODE -ne 0) { throw 'trimming failed' }
& (Join-Path $PSScriptRoot 'bootstrap-rea.ps1')
