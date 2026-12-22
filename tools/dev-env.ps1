# Imports the MSVC x64 developer environment (VS 2026 / MSVC 14.50) into the current PowerShell process
# and puts CMake/Ninja/vcpkg on PATH. Dot-source this file:  . tools\dev-env.ps1
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'
$script:LudorisRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

function Find-VisualStudio {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $p = & $vswhere -products '*' -version '[18.0,19.0)' -latest -property installationPath 2>$null
        if ($p -and (Test-Path $p)) { return $p }
    }
    foreach ($c in @('C:\Program Files\Microsoft Visual Studio\18\Community',
                     'C:\Program Files\Microsoft Visual Studio\18\Professional',
                     'C:\Program Files\Microsoft Visual Studio\18\Enterprise')) {
        if (Test-Path "$c\VC\Auxiliary\Build\vcvars64.bat") { return $c }
    }
    throw 'Visual Studio 2026 (v18) with the C++ workload was not found.'
}

$vs = Find-VisualStudio
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found under $vs" }

# Run vcvars64 in cmd and import the resulting environment.
$envDump = & cmd.exe /c "`"$vcvars`" >nul 2>&1 && set"
foreach ($line in $envDump) {
    $i = $line.IndexOf('=')
    if ($i -gt 0) {
        $name = $line.Substring(0, $i); $value = $line.Substring($i + 1)
        Set-Item -Path "Env:$name" -Value $value
    }
}

# Prefer the standalone CMake; fall back to the VS-bundled one. Ninja comes from VS.
$cmakeDir = 'C:\Program Files\CMake\bin'
$vsCmake  = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake'
$extra = @()
if (Test-Path "$cmakeDir\cmake.exe") { $extra += $cmakeDir } else { $extra += "$vsCmake\CMake\bin" }
if (Test-Path "$vsCmake\Ninja\ninja.exe") { $extra += "$vsCmake\Ninja" }
$env:PATH = (($extra + $env:PATH) -join ';')

$env:VCPKG_ROOT = Join-Path $script:LudorisRoot 'external\vcpkg'
$env:VCPKG_DISABLE_METRICS = '1'
$env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $script:LudorisRoot 'external\vcpkg-binary-cache'
New-Item -ItemType Directory -Force $env:VCPKG_DEFAULT_BINARY_CACHE | Out-Null

if (-not $Quiet) {
    Write-Host "VS root : $vs"
    Write-Host ("MSVC    : " + $env:VCToolsVersion)
    Write-Host ("cmake   : " + ((& cmake --version)[0]))
    Write-Host ("ninja   : " + (& ninja --version))
}
