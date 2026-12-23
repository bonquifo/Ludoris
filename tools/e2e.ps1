# End-to-end run of the backend through the CLI, using the self-owned test renderer as the "game" (MASTER_PLAN B5.7).
# Needs real capture rights (Performance Log Users or elevation), an NVIDIA GPU and a visible, unlocked desktop.
# Launches only ludoris-cli.exe and ludoris-test-renderer.exe. All data goes under .data\e2e-<utc>\.
[CmdletBinding()]
param(
    [string]$Preset = 'x64-release',
    [int]$Seconds = 18,
    [int]$GpuLoad = 40000
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$bin = Join-Path $root "out\build\$Preset\bin"
$cli = Join-Path $bin 'ludoris-cli.exe'
$renderer = Join-Path $bin 'ludoris-test-renderer.exe'
foreach ($f in @($cli, $renderer)) { if (-not (Test-Path $f)) { throw "missing $f (build the $Preset preset first)" } }

$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMdd-HHmmss')
$work = Join-Path $root ".data\e2e-$stamp"
$data = Join-Path $work 'data'
$other = Join-Path $work 'import-data'
$exports = Join-Path $work 'exports'
New-Item -ItemType Directory -Force $work, $exports | Out-Null
$started = @()

function Write-Json($path, $value) { [IO.File]::WriteAllText($path, ($value | ConvertTo-Json -Depth 10)) }
function Assert-That($condition, $message) { if (-not $condition) { throw "E2E assertion failed: $message" } }

# Runs the CLI and returns the "data" object of its JSON envelope. Every call has a time limit: a command that hangs is
# stopped (it is our own process) and fails the run instead of consuming the machine.
function Invoke-Ludoris([string]$dataDir, [string[]]$arguments, [int]$timeoutSeconds = 120) {
    $outFile = Join-Path $work 'cli.stdout.txt'
    $errFile = Join-Path $work 'cli.stderr.txt'
    $quoted = @('--data-dir', $dataDir) + $arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }
    $p = Start-Process -FilePath $cli -ArgumentList $quoted -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $outFile -RedirectStandardError $errFile
    $null = $p.Handle
    if (-not $p.WaitForExit($timeoutSeconds * 1000)) {
        Stop-Process -Id $p.Id -Force
        throw "ludoris-cli $($arguments -join ' ') did not finish within $timeoutSeconds s"
    }
    $out = Get-Content $outFile -Raw -Encoding UTF8
    if ($p.ExitCode -ne 0) { throw "ludoris-cli $($arguments -join ' ') exited $($p.ExitCode): $(Get-Content $errFile -Raw) $out" }
    $doc = $out | ConvertFrom-Json
    Assert-That ($doc.ok -eq $true) "ludoris-cli $($arguments -join ' ') did not report ok"
    return $doc.data
}

# Arms a capture, then starts the renderer; the capture ends when the renderer exits. Returns the session id.
function Invoke-Capture([string]$gameId, [double]$renderScale, [string]$label) {
    $conditions = Join-Path $work "conditions-$label.json"
    Write-Json $conditions (New-Conditions $renderScale)
    $outFile = Join-Path $work "capture-$label.json"
    $errFile = Join-Path $work "capture-$label.stderr.txt"
    $captureArgs = @('--data-dir', $data, 'capture', 'start', '--game', $gameId, '--conditions', "@$conditions",
                     '--arm-timeout', '90', '--limit-seconds', '600')
    $capture = Start-Process -FilePath $cli -ArgumentList $captureArgs -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $outFile -RedirectStandardError $errFile
    $null = $capture.Handle
    $script:started += $capture
    $deadline = (Get-Date).AddSeconds(60)
    while (-not ((Test-Path $errFile) -and (Select-String -Path $errFile -Pattern 'Armed' -Quiet))) {
        Assert-That (-not $capture.HasExited) "capture $label exited before arming: $(Get-Content $errFile -Raw) $(Get-Content $outFile -Raw)"
        Assert-That ((Get-Date) -lt $deadline) "capture $label did not arm in time"
        Start-Sleep -Milliseconds 200
    }
    $rendererArgs = @('--duration-s', $Seconds, '--adapter-vendor', 'nvidia', '--width', '1280', '--height', '720', '--seed', '1',
                      '--gpu-load', $GpuLoad, '--render-scale', $renderScale, '--ground-truth', (Join-Path $work "truth-$label.csv"))
    $game = Start-Process -FilePath $renderer -ArgumentList $rendererArgs -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $work "renderer-$label.json") -RedirectStandardError (Join-Path $work "renderer-$label.stderr.txt")
    $null = $game.Handle
    $script:started += $game
    Assert-That ($capture.WaitForExit(($Seconds + 90) * 1000)) "capture $label did not finish"
    Assert-That ($game.WaitForExit(30000)) "renderer $label did not exit"
    Assert-That ($capture.ExitCode -eq 0) "capture $label exit code $($capture.ExitCode): $(Get-Content $errFile -Raw) $(Get-Content $outFile -Raw)"
    $doc = (Get-Content $outFile -Raw) | ConvertFrom-Json
    Assert-That ($doc.data.state -eq 'completed') "capture $label state is $($doc.data.state)"
    Write-Host "  captured $label (render scale $renderScale): $($doc.data.finalize.frames) frame rows, $($doc.data.completeness)"
    return $doc.data.sessionId
}

function New-Conditions([double]$renderScale) {
    $m = { param($v) @{ value = $v; source = 'manual' } }
    return @{
        schema = 'ludoris.conditions/1.0'; route_id = 'e2e-scene'; route_notes = 'self-owned test renderer'
        width = (& $m 1280); height = (& $m 720); quality_preset = (& $m 'standard'); render_scale = (& $m $renderScale)
        upscaler = (& $m 'native'); frame_generation = (& $m 'off'); ray_tracing = (& $m 'off')
        cap_mode = 'uncapped'; vsync = (& $m 'off'); warmup_s = 3
    }
}

function Step($text) { Write-Host "== $text" }

try {
    Step 'games add, inspect, hardware snapshot'
    $added = Invoke-Ludoris $data @('games', 'add', $renderer, '--title', 'E2E test renderer', '--consent-save-path')
    $gameId = $added.profile.id
    Assert-That $gameId 'no game id'
    $null = Invoke-Ludoris $data @('inspect', '--game', $gameId)
    $null = Invoke-Ludoris $data @('hardware', 'save', '--game-path', $renderer)

    Step 'capture, analyze, timeline, findings, retest plan'
    $a = @(Invoke-Capture $gameId 1.0 'a1')
    $analysis = Invoke-Ludoris $data @('sessions', 'analyze', $a[0])
    Assert-That $analysis.primaryDomain 'no frame domain analysed'
    Write-Host "  session class: $($analysis.sessionClass), domain: $($analysis.primaryDomain)"
    $timeline = Invoke-Ludoris $data @('sessions', 'timeline', $a[0], '--buckets', '50')
    Assert-That ($timeline.sensors.Count -gt 0) 'timeline has no sensor channels'
    $findings = Invoke-Ludoris $data @('sessions', 'findings', $a[0])
    Assert-That ($findings.Count -eq 12) "expected 12 findings, got $($findings.Count)"
    $plan = Invoke-Ludoris $data @('sessions', 'retest-plan', $a[0])
    Assert-That ($plan.keepTheSame.route -eq 'e2e-scene') 'retest plan does not keep the route'

    Step 'retest with a lower render scale, compare'
    $b = @(Invoke-Capture $gameId 0.5 'b1')
    $comparison = Invoke-Ludoris $data @('compare', '--baseline', $a[0], '--candidate', $b[0])
    Assert-That ($comparison.oneChange -eq 'render_scale') "expected one change (render_scale), got '$($comparison.oneChange)' unknown=$($comparison.unknownConditions) changed=$($comparison.changedConditions)"
    $fps = $comparison.deltas | Where-Object { $_.metric -eq 'avg_fps' }
    Write-Host ("  avg fps {0:N1} -> {1:N1} ({2:N1} %)" -f $fps.baseline, $fps.candidate, $fps.percent)
    $refs = Invoke-Ludoris $data @('references', 'list', '--target', $a[0])
    Assert-That ($refs.items.Count -ge 1) 'the retest is not listed as a reference'

    Step 'estimate with too little evidence'
    $conditionsB = Join-Path $work 'conditions-b1.json'
    $config = Join-Path $work 'estimate.json'
    Write-Json $config @{ game = $gameId; baselineSession = $a[0]; method = 'paired_scaling' }
    $first = Invoke-Ludoris $data @('estimate', '--config', "@$config", '--conditions', "@$conditionsB")
    Assert-That ($first.status -eq 'insufficient_evidence') "expected insufficient_evidence, got $($first.status)"
    Assert-That ($null -eq $first.avgFps) 'a number was given without evidence'
    Assert-That ($first.missingEvidence.Count -gt 0) 'no missing evidence listed'

    Step 'three more baseline runs and three more retests'
    foreach ($i in 2..4) {
        $a += Invoke-Capture $gameId 1.0 "a$i"
        $b += Invoke-Capture $gameId 0.5 "b$i"
    }

    Step 'estimate: measured range, then the scaling model'
    $auto = Join-Path $work 'estimate-auto.json'
    Write-Json $auto @{ game = $gameId; baselineSession = $a[0] }
    $measured = Invoke-Ludoris $data @('estimate', '--config', "@$auto", '--conditions', "@$conditionsB", '--target-fps', '60')
    Assert-That ($measured.status -eq 'measured_reference') "expected measured_reference, got $($measured.status): $($measured.reasons)"
    Assert-That ($measured.method -eq 'matched_range') "expected matched_range, got $($measured.method)"
    Write-Host ("  measured: {0:N1} fps median ({1:N1} - {2:N1}), {3} runs" -f $measured.avgFps.median, $measured.avgFps.low, $measured.avgFps.high, $measured.independentRuns)
    $scaled = Invoke-Ludoris $data @('estimate', '--config', "@$config", '--conditions', "@$conditionsB")
    Assert-That (@('estimated', 'insufficient_evidence') -contains $scaled.status) "unexpected scaling status $($scaled.status)"
    if ($scaled.status -eq 'estimated') {
        Write-Host ("  scaled: {0:N1} fps ({1:N1} - {2:N1}), held-out error {3:P1}" -f $scaled.avgFps.median, $scaled.avgFps.low, $scaled.avgFps.high, $scaled.avgFps.holdout.worstError)
    } else {
        Assert-That ($null -eq $scaled.avgFps) 'withheld estimate still carries a number'
        Write-Host "  scaling withheld: $($scaled.reasons -join '; ')"
    }
    foreach ($e in @($measured, $scaled)) {
        $again = Invoke-Ludoris $data @('estimate', 'reproduce', $e.id)
        Assert-That ($again.reproduced -eq $true) "estimate $($e.id) did not reproduce: $($again.differences)"
    }

    Step 'export, import into a second data folder, verify'
    $report = Join-Path $exports 'session.json'
    $null = Invoke-Ludoris $data @('sessions', 'export', $a[0], '--format', 'json', '--out', $report)
    $null = Invoke-Ludoris $data @('sessions', 'export', $a[0], '--format', 'csv', '--out', (Join-Path $exports 'frames.csv'))
    $null = Invoke-Ludoris $data @('sessions', 'export', $a[0], '--format', 'html', '--out', (Join-Path $exports 'session.html'))
    foreach ($f in @('session.json', 'frames.csv', 'frames.sensors.csv', 'session.html')) {
        $item = Get-Item (Join-Path $exports $f)
        Assert-That ($item.Length -gt 0) "$f is empty"
        Assert-That (-not (Select-String -Path $item.FullName -SimpleMatch $env:USERNAME -Quiet)) "$f contains the user name"
        Assert-That (-not (Select-String -Path $item.FullName -SimpleMatch $root -Quiet)) "$f contains a local path"
    }
    $imported = Invoke-Ludoris $other @('import', '--file', $report)
    Assert-That ($imported.sessionId -eq $a[0]) 'imported a different session'
    $shown = Invoke-Ludoris $other @('sessions', 'show', $a[0])
    $null = Invoke-Ludoris $other @('references', 'list', '--game', $imported.gameId)
    Assert-That ($shown.state -eq 'completed') 'imported session is not completed'
    $check = Invoke-Ludoris $data @('maintenance', 'check')
    $checkOther = Invoke-Ludoris $other @('maintenance', 'check')
    Write-Json (Join-Path $work 'maintenance-check.json') @{ source = $check; imported = $checkOther }

    Write-Json (Join-Path $work 'summary.json') @{
        utc = $stamp; preset = $Preset; game = $gameId; baseline = $a; retest = $b
        comparison = $comparison; measured = $measured; scaled = $scaled
    }
    Write-Host "E2E passed. Data and outputs: $work"
}
finally {
    # Stop only what this script started and that is still running.
    foreach ($p in $started) { if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } }
}
