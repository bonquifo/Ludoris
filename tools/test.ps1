# Builds (unless -NoBuild) and runs tests. Writes JUnit XML and a Markdown summary to out\test-reports\<utc>\.
#   -Suite fast : everything that needs no special rights or hardware
#   -Suite real : only tests labeled *_real, cli_e2e, overhead (need ETW rights / NVIDIA GPU)
#   -Suite all  : everything (the backend gate uses this; skips are NOT acceptable for core requirements)
[CmdletBinding()]
param(
    [string]$Preset = 'x64-debug',
    [ValidateSet('fast', 'real', 'all')][string]$Suite = 'fast',
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'dev-env.ps1') -Quiet
Set-Location $root

& (Join-Path $PSScriptRoot 'check-placeholders.ps1')
if ($LASTEXITCODE -ne 0) { throw 'placeholder check failed' }
if (-not $NoBuild) { & (Join-Path $PSScriptRoot 'build.ps1') -Preset $Preset }

$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMdd-HHmmss')
$report = Join-Path $root "out\test-reports\$stamp-$Preset-$Suite"
New-Item -ItemType Directory -Force $report | Out-Null
$junit = Join-Path $report 'junit.xml'

$ctestArgs = @('--preset', $Preset, '--output-junit', $junit, '--no-tests=error')
$realPattern = '(_real$|^cli_e2e$|^overhead$|^package$)'
switch ($Suite) {
    'fast' { $ctestArgs += @('-LE', $realPattern) }
    'real' { $ctestArgs += @('-L', $realPattern) }
}
& ctest @ctestArgs
$ctestExit = $LASTEXITCODE

# Summarize from JUnit.
if (Test-Path $junit) {
    [xml]$x = Get-Content $junit
    $suites = $x.testsuite
    $tests = [int]$suites.tests; $fail = [int]$suites.failures; $err = [int]$suites.errors; $skip = [int]$suites.skipped
    $md = @(
        "# Test report",
        "",
        "- UTC: $stamp",
        "- Preset: $Preset",
        "- Suite: $Suite",
        "- Machine: $env:COMPUTERNAME ($([Environment]::OSVersion.VersionString))",
        "- MSVC: $env:VCToolsVersion",
        "- ctest exit code: $ctestExit",
        "",
        "| Tests | Failures | Errors | Skipped |",
        "|---|---|---|---|",
        "| $tests | $fail | $err | $skip |"
    )
    Set-Content -Path (Join-Path $report 'summary.md') -Value $md -Encoding utf8
    Write-Host "report: $report  (tests=$tests failures=$fail errors=$err skipped=$skip)"
}
exit $ctestExit
