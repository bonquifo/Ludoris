# Checks the game summary against the self-owned test renderer (GAME_SUMMARY_PLAN §9): graphics-bound, processor-bound,
# capped and hitching, each one recording of just over two minutes in its own data folder. About 12 minutes.
# Needs the same rights as tools\e2e.ps1. Launches only ludoris-cli.exe and ludoris-test-renderer.exe.
[CmdletBinding()]
param(
    [string]$Preset = 'x64-release',
    [int]$Seconds = 140,
    [string[]]$Cases = @('gpu', 'cpu', 'capped', 'hitches')
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$bin = Join-Path $root "out\build\$Preset\bin"
$cli = Join-Path $bin 'ludoris-cli.exe'
$renderer = Join-Path $bin 'ludoris-test-renderer.exe'
foreach ($f in @($cli, $renderer)) { if (-not (Test-Path $f)) { throw "missing $f (build the $Preset preset first)" } }
$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMdd-HHmmss')
$work = Join-Path $root ".data\summary-$stamp"
New-Item -ItemType Directory -Force $work | Out-Null
$started = @()
$failures = @()

function Write-Json($path, $value) { [IO.File]::WriteAllText($path, ($value | ConvertTo-Json -Depth 10)) }

function Invoke-Ludoris([string]$dataDir, [string[]]$arguments) {
    $outFile = Join-Path $work 'cli.stdout.txt'
    $errFile = Join-Path $work 'cli.stderr.txt'
    $quoted = @('--data-dir', $dataDir) + $arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }
    $p = Start-Process -FilePath $cli -ArgumentList $quoted -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $outFile -RedirectStandardError $errFile
    $null = $p.Handle
    if (-not $p.WaitForExit(180000)) { Stop-Process -Id $p.Id -Force; throw "ludoris-cli $($arguments -join ' ') timed out" }
    $out = Get-Content $outFile -Raw -Encoding UTF8
    if ($p.ExitCode -ne 0) { throw "ludoris-cli $($arguments -join ' ') exited $($p.ExitCode): $(Get-Content $errFile -Raw) $out" }
    return ($out | ConvertFrom-Json).data
}

# One recording of the renderer with these options; returns the summary of the game's analysis.
function Measure-Case([string]$name, [string[]]$options, [hashtable]$cap) {
    $data = Join-Path $work "$name\data"
    New-Item -ItemType Directory -Force (Join-Path $work $name) | Out-Null
    $game = (Invoke-Ludoris $data @('games', 'add', $renderer, '--title', "Summary $name", '--consent-save-path')).profile.id
    $null = Invoke-Ludoris $data @('inspect', '--game', $game)   # threads are sampled only once anti-cheat was looked for
    $m = { param($v) @{ value = $v; source = 'manual' } }
    $conditions = @{
        schema = 'ludoris.conditions/1.0'; route_id = "summary-$name"; route_notes = 'self-owned test renderer'
        width = (& $m 1280); height = (& $m 720); quality_preset = (& $m 'standard'); render_scale = (& $m 1.0)
        upscaler = (& $m 'native'); frame_generation = (& $m 'off'); ray_tracing = (& $m 'off')
        cap_mode = 'uncapped'; vsync = (& $m 'off'); warmup_s = 3
    }
    if ($cap) { $conditions.cap_mode = 'capped'; $conditions.fps_cap = (& $m $cap.fps) }
    $conditionsFile = Join-Path $work "$name\conditions.json"
    Write-Json $conditionsFile $conditions
    $outFile = Join-Path $work "$name\capture.json"
    $errFile = Join-Path $work "$name\capture.stderr.txt"
    $capture = Start-Process -FilePath $cli -PassThru -WindowStyle Hidden -RedirectStandardOutput $outFile -RedirectStandardError $errFile `
        -ArgumentList @('--data-dir', $data, 'capture', 'start', '--game', $game, '--conditions', "@$conditionsFile",
                        '--arm-timeout', '90', '--limit-seconds', '600')
    $null = $capture.Handle
    $script:started += $capture
    $deadline = (Get-Date).AddSeconds(60)
    while (-not ((Test-Path $errFile) -and (Select-String -Path $errFile -Pattern 'Armed' -Quiet))) {
        if ($capture.HasExited) { throw "capture $name exited before arming: $(Get-Content $errFile -Raw)" }
        if ((Get-Date) -ge $deadline) { throw "capture $name did not arm in time" }
        Start-Sleep -Milliseconds 200
    }
    $run = Start-Process -FilePath $renderer -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $work "$name\renderer.json") -RedirectStandardError (Join-Path $work "$name\renderer.stderr.txt") `
        -ArgumentList (@('--duration-s', $Seconds, '--adapter-vendor', 'nvidia', '--width', '1280', '--height', '720', '--seed', '1') + $options)
    $null = $run.Handle
    $script:started += $run
    if (-not $capture.WaitForExit(($Seconds + 120) * 1000)) { throw "capture $name did not finish" }
    if ($capture.ExitCode -ne 0) { throw "capture $name failed: $(Get-Content $errFile -Raw)" }
    $analysis = Invoke-Ludoris $data @('games', 'analysis', $game)
    Write-Json (Join-Path $work "$name\summary.json") $analysis.summary
    return $analysis.summary
}

function Check([string]$name, $condition, [string]$message) {
    if ($condition) { Write-Host "  ok   $message" }
    else { Write-Host "  FAIL $message"; $script:failures += "${name}: $message" }
}

try {
    foreach ($case in $Cases) {
        Write-Host "== $case"
        switch ($case) {
            'gpu' {
                $s = Measure-Case 'gpu' @('--gpu-load', '40000') $null
                Check $case $s.available 'a summary was made'
                Write-Host "  $($s.headline)"
                Check $case ($s.label -eq 'mostly_gpu') "label is $($s.label)"
                Check $case ([math]::Abs($s.ceilings.gpu - $s.ceilings.delivered) -le 0.10 * $s.ceilings.delivered) `
                    "graphics ceiling $([math]::Round($s.ceilings.gpu)) within 10 % of delivered $([math]::Round($s.ceilings.delivered))"
            }
            'cpu' {
                # A fixed amount of work is as even as a limiter, so it is kept away from the rates limiters are set to.
                $s = Measure-Case 'cpu' @('--gpu-load', '1000', '--cpu-work-ms', '11.3') $null
                Check $case $s.available 'a summary was made'
                Write-Host "  $($s.headline)"
                Check $case ($s.label -eq 'mostly_cpu') "label is $($s.label)"
                Check $case ($s.ceilings.gpu -gt 1.5 * $s.ceilings.delivered) `
                    "graphics ceiling $([math]::Round($s.ceilings.gpu)) well above delivered $([math]::Round($s.ceilings.delivered))"
                $high = if ($s.ceilings.cpuHigh) { $s.ceilings.cpuHigh } else { [double]::MaxValue }
                Check $case ($s.ceilings.cpuLow -le 1.10 * $s.ceilings.delivered -and $high -ge 0.90 * $s.ceilings.delivered) `
                    "processor range $([math]::Round($s.ceilings.cpuLow)) to $($s.ceilings.cpuHigh) covers the delivered rate"
            }
            'capped' {
                $s = Measure-Case 'capped' @('--gpu-load', '4000', '--cap-fps', '60') @{ fps = 60 }
                Check $case $s.available 'a summary was made'
                Write-Host "  $($s.headline)"
                Check $case ($s.goal.fps -and [math]::Abs($s.goal.fps - 60) -le 2) "goal is $($s.goal.fps) from $($s.goal.source)"
                Check $case ($s.meetsGoal -eq $true) "holds its goal ($($s.goalHeldShare))"
            }
            'hitches' {
                $list = (1..65 | ForEach-Object { "$($_ * 2 + 4):80" }) -join ','
                $s = Measure-Case 'hitches' @('--gpu-load', '20000', '--hitch', $list) $null
                Check $case $s.available 'a summary was made'
                Write-Host "  $($s.headline)"
                Check $case ($s.grade -ne 'smooth') "grade is $($s.grade) with $([math]::Round($s.hitchesPerHour)) hitches an hour"
                # The injected stalls are on the processor side.
                Check $case (@($s.parts | Where-Object { $_.part -eq 'cpu' -and $_.state -eq 'bottleneck' }).Count -eq 1) 'the processor is behind the stalls'
            }
        }
    }
}
finally {
    foreach ($p in $started) { if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force } }
}
if ($failures.Count) { throw "summary checks failed:`n$($failures -join "`n")" }
Write-Host "summary checks passed. Data: $work"
