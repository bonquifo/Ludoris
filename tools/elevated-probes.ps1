# GAME_INSIGHT_PLAN WP5: the probes that need an elevated terminal. Run it yourself, from a PowerShell you opened as
# administrator, after building without elevation (powershell -File tools\build.ps1 -Preset x64-release):
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\elevated-probes.ps1
#
# It prints every action first and waits for you to type YES. It never elevates itself, starts no game and changes no
# setting. It only starts and stops trace sessions whose names begin with Ludoris-, runs the self-owned test renderer,
# and writes docs\validation\insight-probes.md (user name, machine name and profile paths redacted). Raw trace files
# hold events of the whole system: they stay in .data\insight-probes (never committed) and are deleted once counted.
[CmdletBinding()]
param(
    [string]$Preset = 'x64-release',
    [int]$Seconds = 6,       # length of each provider probe
    [switch]$PlanOnly,
    [switch]$Yes
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$build = Join-Path $root "out\build\$Preset"
$cli = Join-Path $build 'bin\ludoris-cli.exe'
$renderer = Join-Path $build 'bin\ludoris-test-renderer.exe'
$dataDir = Join-Path $root '.data\insight-probes'
$report = Join-Path $root 'docs\validation\insight-probes.md'
$providers = @('Microsoft-Windows-DxgKrnl', 'Microsoft-Windows-Direct3D11', 'Microsoft-Windows-Direct3D12', 'Microsoft-Windows-DXGI')
$rendererArgs = @('--duration-s', '40', '--cap-fps', '60', '--gpu-load', '20000', '--thread-names', '--wake-chain', '--worker-threads', '2',
                  '--worker-load-ms', '4', '--load-dll', '8', '--alloc', 'arena:512:32', '--runtime-shaders', '32@12')

Write-Host ''
Write-Host 'Ludoris trace probes - the planned actions' -ForegroundColor Cyan
Write-Host "1. For each of $($providers -join ', '):"
Write-Host "   start the test renderer, open a session Ludoris-Probe for that provider for $Seconds s, stop it, count the events per id, delete the trace file."
Write-Host '2. Record the test renderer once with the detailed trace (Tier K and P) and print what was learned about it.'
Write-Host '3. Check that no Ludoris-* trace session is left and write docs\validation\insight-probes.md.'
Write-Host ''
if ($PlanOnly) { Write-Host 'PlanOnly: nothing was done.'; return }

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not (New-Object Security.Principal.WindowsPrincipal($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host 'This terminal is NOT elevated. Open an elevated PowerShell yourself (Run as administrator) and run the script again.' -ForegroundColor Yellow
    exit 1
}
foreach ($f in @($cli, $renderer)) { if (-not (Test-Path $f)) { throw "Missing $f. Build first (non-elevated): powershell -File tools\build.ps1 -Preset $Preset" } }
if (-not $Yes) {
    if ((Read-Host 'Type YES to run these steps') -ne 'YES') { Write-Host 'Cancelled. Nothing was changed.'; exit 2 }
}

$log = New-Object System.Collections.Generic.List[string]
function Add-Log([string]$text) { $log.Add($text); Write-Host $text }
function Hide-Personal([string]$text) {
    $t = $text
    foreach ($pair in @(@($env:USERPROFILE, '<user-profile>'), @($env:LOCALAPPDATA, '<local-app-data>'), @($env:APPDATA, '<app-data>'), @($env:TEMP, '<temp>'), @($root, '<repo>'))) {
        if ($pair[0]) { $t = $t.Replace($pair[0], $pair[1]) }
    }
    if ($env:USERNAME) { $t = $t -replace [regex]::Escape($env:USERNAME), '<user>' }
    if ($env:COMPUTERNAME) { $t = $t -replace [regex]::Escape($env:COMPUTERNAME), '<machine>' }
    return $t
}

if (Test-Path $dataDir) { Remove-Item -Recurse -Force $dataDir }
New-Item -ItemType Directory -Force $dataDir | Out-Null
$ErrorActionPreference = 'Continue'   # native tools write to stderr; every exit code is checked by hand

# 1. provider probes ------------------------------------------------------------------------------------------------
foreach ($name in $providers) {
    Add-Log ''
    Add-Log "== $name =="
    $short = $name -replace '^Microsoft-Windows-', ''
    $etl = Join-Path $dataDir "$short.etl"
    $summary = Join-Path $dataDir "$short.summary.txt"
    $dump = Join-Path $dataDir "$short.csv"
    $game = Start-Process -FilePath $renderer -ArgumentList @('--duration-s', ($Seconds + 4), '--cap-fps', '60', '--runtime-shaders', '16@3') -PassThru -WindowStyle Hidden
    try {
        Start-Sleep -Seconds 1
        $started = & logman start Ludoris-Probe -p $name 0xFFFFFFFFFFFFFFFF 5 -o $etl -ets 2>&1 | Out-String
        if ($LASTEXITCODE -ne 0) { Add-Log "the session did not start: $($started.Trim())"; continue }
        try { Start-Sleep -Seconds $Seconds }
        finally {
            & logman stop Ludoris-Probe -ets 2>&1 | Out-Null
        }
        # -of CSV is the dump tracerpt insists on; only the summary (counts per event id) is kept.
        $file = Get-ChildItem -Path $dataDir -Filter "$short*.etl" | Select-Object -First 1
        if (-not $file) { Add-Log 'no trace file was written'; continue }
        & tracerpt $file.FullName -of CSV -o $dump -summary $summary -y 2>&1 | Out-Null
        if (Test-Path $summary) {
            Add-Log "events in $Seconds s (all processes):"
            Add-Log ((Get-Content $summary -TotalCount 80) -join "`n")
        } else { Add-Log "tracerpt produced no summary (exit code $LASTEXITCODE)" }
    }
    finally {
        if ($game -and -not $game.HasExited) { Stop-Process -Id $game.Id -Force }   # our own renderer
        Get-ChildItem -Path $dataDir -Filter "$short*.etl" -ErrorAction SilentlyContinue | Remove-Item -Force
        Remove-Item -Force $dump -ErrorAction SilentlyContinue
    }
}

# 2. the kernel flags, through Ludoris itself -------------------------------------------------------------------------
Add-Log ''
Add-Log '== detailed recording of the test renderer (kernel flags, sampling) =='
$added = & $cli --data-dir $dataDir games add $renderer --title 'Ludoris test renderer' --consent-save-path 2>$null | Out-String
$gameId = $null
try { $gameId = ($added | ConvertFrom-Json).data.profile.id } catch { Add-Log "games add failed: $added" }
if ($gameId) {
    $proc = Start-Process -FilePath $renderer -ArgumentList $rendererArgs -PassThru -WindowStyle Hidden
    try {
        Start-Sleep -Seconds 2
        $errFile = Join-Path $dataDir 'capture.stderr.txt'
        $out = & $cli --data-dir $dataDir capture start --game $gameId --attach-pid $proc.Id --limit-seconds 25 --detailed --accept-system-trace 2>$errFile | Out-String
        Add-Log "capture exit code: $LASTEXITCODE"
        $doc = $null
        try { $doc = $out | ConvertFrom-Json } catch { Add-Log $out }
        if ($doc -and $doc.data.sessionId) {
            Add-Log '-- what was observed (sessions facts) --'
            Add-Log (& $cli --data-dir $dataDir sessions facts $doc.data.sessionId 2>$null | Out-String)
            Add-Log '-- stored session (sessions show) --'
            Add-Log (& $cli --data-dir $dataDir sessions show $doc.data.sessionId 2>$null | Out-String)
        }
    }
    finally {
        if ($proc -and -not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
    }
}

# 3. leftovers and report ----------------------------------------------------------------------------------------------
$sessions = & logman query -ets 2>&1 | Out-String
$left = @(($sessions -split "`r?`n") | Where-Object { $_ -match '^\s*Ludoris' })
Add-Log ''
if ($left.Count -gt 0) { Add-Log ("LEFTOVER trace sessions:`n" + ($left -join "`n")) } else { Add-Log 'No Ludoris-* trace session is left.' }

$md = @('# WP5 probes (elevated)', '',
        "- Run: $((Get-Date).ToUniversalTime().ToString('yyyy-MM-dd HH:mm')) UTC, preset $Preset, elevated terminal opened by the user",
        '- User names, machine name and profile paths are redacted.', '',
        '```text', (Hide-Personal ($log -join "`n")), '```')
New-Item -ItemType Directory -Force (Split-Path $report) | Out-Null
Set-Content -Path $report -Value ($md -join "`n") -Encoding UTF8
Write-Host "Wrote $report" -ForegroundColor Green
