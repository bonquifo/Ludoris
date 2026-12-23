# Capture overhead measurement (MASTER_PLAN B5.8). Alternates capture-off and capture-on segments of the self-owned
# renderer and compares them using the renderer's OWN frame log only, so both sides are measured the same way.
# Needs real capture rights, an NVIDIA GPU and a visible, unlocked desktop with the display on. Launches only
# ludoris-cli.exe and ludoris-test-renderer.exe; it samples only the processes it started (and PresentMon children of
# its own capture). Results: .data\overhead-<utc>\results.json and results.md.
#   -Mode lightweight | detailed   paired off/on segments
#   -Mode long                     one long capture to check that memory and disk stay bounded
[CmdletBinding()]
param(
    [string]$Preset = 'x64-release',
    [ValidateSet('lightweight', 'detailed', 'long')][string]$Mode = 'lightweight',
    [int]$Pairs = 5,
    [int]$WarmupSeconds = 20,
    [int]$SteadySeconds = 90,
    [int]$LongSeconds = 1790,
    [int]$GpuLoad = 20000,
    [int]$OrderSeed = 7
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$bin = Join-Path $root "out\build\$Preset\bin"
$cli = Join-Path $bin 'ludoris-cli.exe'
$renderer = Join-Path $bin 'ludoris-test-renderer.exe'
foreach ($f in @($cli, $renderer)) { if (-not (Test-Path $f)) { throw "missing $f (build the $Preset preset first)" } }

$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMdd-HHmmss')
$work = Join-Path $root ".data\overhead-$stamp-$Mode"
$data = Join-Path $work 'data'
New-Item -ItemType Directory -Force $work | Out-Null
$started = @()

function Invoke-Ludoris([string[]]$arguments) {
    $previous = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $out = & $cli --data-dir $data @arguments 2>(Join-Path $work 'cli.stderr.txt')
    $code = $LASTEXITCODE
    $ErrorActionPreference = $previous
    if ($code -ne 0) { throw "ludoris-cli $($arguments -join ' ') exited ${code}: $($out -join "`n")" }
    return (($out -join "`n") | ConvertFrom-Json).data
}

function Start-Owned([string]$exe, [object[]]$arguments, [string]$name) {
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $work "$name.out.txt") -RedirectStandardError (Join-Path $work "$name.err.txt")
    $null = $p.Handle
    $script:started += $p
    return $p
}

# CPU seconds, working set and bytes written of the capture process and its own children.
function Get-CollectorUse([int]$capturePid) {
    $rows = @(Get-CimInstance Win32_Process -Filter "ProcessId=$capturePid OR ParentProcessId=$capturePid")
    $cpu = 0.0; $ws = 0.0; $written = 0.0; $seen = @{}
    foreach ($r in $rows) {
        $seen[[string]$r.ProcessId] = @{
            cpu = ($r.KernelModeTime + $r.UserModeTime) / 1e7
            ws = [double]$r.WorkingSetSize
            written = [double]$r.WriteTransferCount
            name = $r.Name
        }
    }
    return $seen
}

# Frame statistics of the steady window from the renderer's own log (QPC before each Present).
function Measure-Truth([string]$csv, [long]$frequency, [long]$startQpc, [double]$from, [double]$to) {
    $intervals = New-Object 'System.Collections.Generic.List[double]'
    $previous = $null
    $reader = [IO.File]::OpenText($csv)
    try {
        $null = $reader.ReadLine()
        while ($null -ne ($line = $reader.ReadLine())) {
            $parts = $line.Split(',')
            if ($parts.Length -lt 2) { continue }
            $qpc = [long]$parts[1]
            $t = ($qpc - $startQpc) / [double]$frequency
            if ($t -ge $from -and $t -le $to) {
                if ($null -ne $previous) { $intervals.Add(($qpc - $previous) * 1000.0 / $frequency) }
                $previous = $qpc
            }
        }
    } finally { $reader.Close() }
    if ($intervals.Count -lt 100) { throw "too few frames in $csv" }
    $sorted = $intervals.ToArray()
    [Array]::Sort($sorted)
    $sum = 0.0; foreach ($v in $sorted) { $sum += $v }
    $median = $sorted[[int][Math]::Floor($sorted.Length / 2)]
    $p99 = $sorted[[int][Math]::Ceiling(0.99 * $sorted.Length) - 1]
    $limit = [Math]::Max(25.0, 2 * $median)
    $hitches = @($sorted | Where-Object { $_ -ge $limit }).Count
    return @{ frames = $sorted.Length; avgFps = 1000.0 * $sorted.Length / $sum; low1Fps = 1000.0 / $p99; hitches = $hitches }
}

function Get-RendererArguments([string]$truth, [int]$seconds) {
    return @('--duration-s', $seconds, '--adapter-vendor', 'nvidia', '--width', '1280', '--height', '720', '--seed', '1',
             '--gpu-load', $GpuLoad, '--ground-truth', $truth)
}

# One segment. With capture: arm first, then start the renderer, and sample the collector once a second.
function Invoke-Segment([string]$name, [bool]$capture, [int]$seconds, [string]$gameId) {
    $truth = Join-Path $work "$name.csv"
    $collector = $null
    if ($capture) {
        $arguments = @('--data-dir', $data, 'capture', 'start', '--game', $gameId, '--arm-timeout', '90', '--limit-seconds', '1800')
        if ($Mode -eq 'detailed') { $arguments += @('--detailed', '--accept-system-trace') }
        $collector = Start-Owned $cli $arguments "$name.capture"
        $deadline = (Get-Date).AddSeconds(60)
        $err = Join-Path $work "$name.capture.err.txt"
        while (-not ((Test-Path $err) -and (Select-String -Path $err -Pattern 'Armed' -Quiet))) {
            if ($collector.HasExited) { throw "capture exited before arming: $(Get-Content $err -Raw)" }
            if ((Get-Date) -ge $deadline) { throw 'capture did not arm in time' }
            Start-Sleep -Milliseconds 200
        }
    }
    $game = Start-Owned $renderer (Get-RendererArguments $truth $seconds) "$name.renderer"
    $samples = @()
    $begin = Get-Date
    while (-not $game.HasExited) {
        if ($collector -and -not $collector.HasExited) {
            $samples += @{ t = ((Get-Date) - $begin).TotalSeconds; use = (Get-CollectorUse $collector.Id) }
        } elseif (-not $capture) {
            # The same query while capture is off, so the sampling itself does not count against the capture.
            $null = Get-CollectorUse $PID
        }
        Start-Sleep -Milliseconds 1000
    }
    $startup = Get-Content (Join-Path $work "$name.renderer.out.txt") -TotalCount 1 | ConvertFrom-Json
    $result = @{ name = $name; capture = $capture }
    $from = if ($Mode -eq 'long') { 5 } else { $WarmupSeconds }
    $result.truth = Measure-Truth $truth $startup.qpcFrequency $startup.startQpc $from ($seconds - 0.5)
    if ($collector) {
        if (-not $collector.WaitForExit(120000)) { throw 'capture did not finish' }
        $output = (Get-Content (Join-Path $work "$name.capture.out.txt") -Raw) | ConvertFrom-Json
        if ($collector.ExitCode -ne 0 -or $output.data.state -ne 'completed') { throw "capture failed: $(Get-Content (Join-Path $work "$name.capture.out.txt") -Raw)" }
        $session = Invoke-Ludoris @('sessions', 'show', $output.data.sessionId)
        $result.session = $output.data.sessionId
        $result.completeness = $output.data.completeness
        $result.framesLost = $session.framesLost
        $result.framesReceived = $session.framesReceived

        # Steady-state collector use: between the first and last sample inside the steady window, per process.
        $steady = @($samples | Where-Object { $_.t -ge $from -and $_.t -le $seconds })
        $cpu = 0.0; $written = 0.0; $peakWs = 0.0; $span = 0.0
        if ($steady.Count -ge 2) {
            $first = $steady[0]; $last = $steady[-1]; $span = $last.t - $first.t
            foreach ($id in $last.use.Keys) {
                if ($first.use.ContainsKey($id)) {
                    $cpu += $last.use[$id].cpu - $first.use[$id].cpu
                    $written += $last.use[$id].written - $first.use[$id].written
                }
            }
            foreach ($s in $steady) {
                $total = 0.0; foreach ($p in $s.use.Values) { $total += $p.ws }
                $peakWs = [Math]::Max($peakWs, $total)
            }
        }
        $result.collector = @{
            samples = $steady.Count
            processes = @($steady | ForEach-Object { $_.use.Values } | ForEach-Object { $_.name } | Sort-Object -Unique)
            cores = if ($span -gt 0) { $cpu / $span } else { $null }
            peakWorkingSetMiB = if ($peakWs -gt 0) { $peakWs / 1MB } else { $null }
            writtenMiBPerMinute = if ($span -gt 0) { $written / 1MB / ($span / 60.0) } else { $null }
        }
        $result.workingSetSeriesMiB = @($steady | ForEach-Object { $t = 0.0; foreach ($p in $_.use.Values) { $t += $p.ws }; [Math]::Round($t / 1MB, 1) })
    }
    return $result
}

function Get-Median([double[]]$values) {
    $s = [double[]]($values | Sort-Object)
    if ($s.Length -eq 0) { return $null }
    $m = [int][Math]::Floor($s.Length / 2)
    if ($s.Length % 2) { return $s[$m] }
    return ($s[$m - 1] + $s[$m]) / 2
}

try {
    $added = Invoke-Ludoris @('games', 'add', $renderer, '--title', 'Overhead renderer', '--consent-save-path')
    $gameId = $added.profile.id
    $idle = Invoke-Ludoris @('doctor', '--idle-check')
    $segments = @()
    $results = @{ utc = $stamp; mode = $Mode; preset = $Preset; gpuLoad = $GpuLoad; warmupSeconds = $WarmupSeconds
                  steadySeconds = $SteadySeconds; idle = $idle }

    if ($Mode -eq 'long') {
        Write-Host "== one capture of $LongSeconds s"
        $segments += Invoke-Segment 'long' $true $LongSeconds $gameId
        $results.staging = @(Get-ChildItem (Join-Path $data 'sessions\staging') -ErrorAction SilentlyContinue).Count
        $results.check = Invoke-Ludoris @('maintenance', 'check')
        $results.usage = Invoke-Ludoris @('maintenance', 'usage')
        Start-Sleep -Seconds 2
        $results.leftoverProcesses = @($started | Where-Object { -not $_.HasExited }).Count
    } else {
        # Balanced, seeded order: half of the pairs start with capture off, half with capture on.
        $random = New-Object System.Random $OrderSeed
        $onFirst = @(0..($Pairs - 1) | ForEach-Object { $_ % 2 -eq 1 } | Sort-Object { $random.Next() })
        $seconds = $WarmupSeconds + $SteadySeconds
        for ($i = 0; $i -lt $Pairs; $i++) {
            $order = if ($onFirst[$i]) { @($true, $false) } else { @($false, $true) }
            foreach ($on in $order) {
                $name = "pair$($i + 1)-$(if ($on) { 'on' } else { 'off' })"
                Write-Host "== $name"
                $segment = Invoke-Segment $name $on $seconds $gameId
                $segment.pair = $i + 1
                $segments += $segment
                Write-Host ("  {0:N1} fps, 1% low {1:N1}" -f $segment.truth.avgFps, $segment.truth.low1Fps)
                Start-Sleep -Seconds 5
            }
        }
        $avgChange = @(); $lowChange = @()
        for ($i = 1; $i -le $Pairs; $i++) {
            $off = $segments | Where-Object { $_.pair -eq $i -and -not $_.capture }
            $on = $segments | Where-Object { $_.pair -eq $i -and $_.capture }
            $avgChange += 100.0 * ($on.truth.avgFps - $off.truth.avgFps) / $off.truth.avgFps
            $lowChange += 100.0 * ($on.truth.low1Fps - $off.truth.low1Fps) / $off.truth.low1Fps
        }
        $offFps = [double[]]($segments | Where-Object { -not $_.capture } | ForEach-Object { $_.truth.avgFps })
        $results.summary = @{
            pairs = $Pairs
            medianAvgFpsChangePercent = Get-Median $avgChange
            medianLow1ChangePercent = Get-Median $lowChange
            avgFpsChangePercent = $avgChange
            low1ChangePercent = $lowChange
            offSpreadPercent = 100.0 * (($offFps | Measure-Object -Maximum).Maximum - ($offFps | Measure-Object -Minimum).Minimum) / (Get-Median $offFps)
            hitchesOff = ($segments | Where-Object { -not $_.capture } | ForEach-Object { $_.truth.hitches } | Measure-Object -Sum).Sum
            hitchesOn = ($segments | Where-Object { $_.capture } | ForEach-Object { $_.truth.hitches } | Measure-Object -Sum).Sum
        }
    }
    $results.segments = $segments
    [IO.File]::WriteAllText((Join-Path $work 'results.json'), ($results | ConvertTo-Json -Depth 8))

    $md = @("# Overhead run $stamp ($Mode)", '', '| Segment | Capture | Frames | Avg FPS | 1% low | Hitches | Cores | Peak WS MiB | Written MiB/min | Lost |',
            '|---|---|---|---|---|---|---|---|---|---|')
    foreach ($s in $segments) {
        $c = $s.collector
        $md += '| {0} | {1} | {2} | {3:N1} | {4:N1} | {5} | {6} | {7} | {8} | {9} |' -f $s.name, $(if ($s.capture) { 'on' } else { 'off' }), $s.truth.frames,
            $s.truth.avgFps, $s.truth.low1Fps, $s.truth.hitches, $(if ($c) { '{0:N3}' -f $c.cores }), $(if ($c) { '{0:N0}' -f $c.peakWorkingSetMiB }),
            $(if ($c) { '{0:N2}' -f $c.writtenMiBPerMinute }), $(if ($s.capture) { if ($null -eq $s.framesLost) { 'not reported' } else { $s.framesLost } })
    }
    [IO.File]::WriteAllLines((Join-Path $work 'results.md'), [string[]]$md)
    Write-Host "Done. Results: $work"
}
finally {
    foreach ($p in $started) { if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } }
}
