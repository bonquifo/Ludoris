# Configures and builds a preset.  Usage: tools\build.ps1 -Preset x64-debug|x64-release|x64-asan
[CmdletBinding()]
param([string]$Preset = 'x64-debug', [switch]$Clean)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'dev-env.ps1') -Quiet
Set-Location $root

if (-not (Test-Path (Join-Path $root 'external\vcpkg\vcpkg.exe'))) { throw 'vcpkg is not bootstrapped. Run tools\bootstrap.ps1 first.' }
if ($Clean) { Remove-Item -Recurse -Force (Join-Path $root "out\build\$Preset") -ErrorAction SilentlyContinue }

& cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }
& cmake --build --preset $Preset
if ($LASTEXITCODE -ne 0) { throw "cmake build failed ($LASTEXITCODE)" }
Write-Host "build OK: $Preset"
