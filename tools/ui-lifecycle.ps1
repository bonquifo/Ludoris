# U2: one capture driven through the desktop interface, using the self-owned test renderer as the "game".
# ludoris.exe (developer build) arms from its capture screen and stops from its tray panel; this script starts the
# renderer and watches from outside: Ludoris must never be the foreground window and must show no window while recording.
# -CloseWhileRecording checks the other way out: closing the window asks first, saves the recording and ends Ludoris.
# -Watch turns on "Watch for game launches" instead: nothing is armed, no window may appear at any time, the recording
# starts when the renderer runs, ends when it exits and does not start again; a second start of Ludoris just leaves.
# Needs real capture rights, an NVIDIA GPU and an unlocked desktop. All data goes under .data\ui-lifecycle-<utc>\.
[CmdletBinding()]
param(
    [string]$Preset = 'x64-desktop-dev',
    [int]$RecordSeconds = 20,
    [int]$GpuLoad = 40000,
    [switch]$CloseWhileRecording,   # end the recording with the window's close button and "Stop & save" instead
    [switch]$Watch                  # let Ludoris start the recording by itself
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$bin = Join-Path $root "out\build\$Preset\bin"
$app = Join-Path $bin 'ludoris.exe'
$cli = Join-Path $bin 'ludoris-cli.exe'
$renderer = Join-Path $bin 'ludoris-test-renderer.exe'
foreach ($f in @($app, $cli, $renderer)) { if (-not (Test-Path $f)) { throw "missing $f (build the $Preset preset first)" } }

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class Windows {
    delegate bool Proc(IntPtr hwnd, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(Proc proc, IntPtr l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    public static uint ForegroundProcess() { uint pid; GetWindowThreadProcessId(GetForegroundWindow(), out pid); return pid; }
    public static int VisibleWindows(uint process) {
        int count = 0;
        EnumWindows((hwnd, l) => { uint pid; GetWindowThreadProcessId(hwnd, out pid);
                                   if (pid == process && IsWindowVisible(hwnd)) count++; return true; }, IntPtr.Zero);
        return count;
    }
}
'@

function Assert-That($condition, $message) { if (-not $condition) { throw "UI lifecycle assertion failed: $message" } }

$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMdd-HHmmss')
$work = Join-Path $root ".data\ui-lifecycle-$stamp"
$data = Join-Path $work 'data'
$out = Join-Path $work 'out'
New-Item -ItemType Directory -Force $work, $out | Out-Null

$added = & $cli --data-dir $data games add $renderer --title 'Test renderer' --consent-save-path
Assert-That ($LASTEXITCODE -eq 0) "could not add the renderer: $added"

if ($Watch) {
    $set = & $cli --data-dir $data prefs set background.watch_for_games true
    Assert-That ($LASTEXITCODE -eq 0) "could not turn watching on: $set"
}

$started = @()
try {
    $appArgs = @('--data-dir', "`"$data`"", '--dev-lifecycle', "`"$out`"", '--dev-record-seconds', $RecordSeconds)
    if ($CloseWhileRecording) { $appArgs += '--dev-close-while-recording' }
    if ($Watch) { $appArgs += '--dev-watch' }
    $ui = Start-Process -FilePath $app -PassThru -ArgumentList $appArgs
    $null = $ui.Handle
    $started += $ui
    $deadline = (Get-Date).AddSeconds(90)
    while (-not (Test-Path (Join-Path $out 'armed'))) {
        Assert-That (-not $ui.HasExited) "ludoris exited before arming: $(Get-Content (Join-Path $out 'result.json') -Raw -ErrorAction SilentlyContinue)"
        Assert-That ((Get-Date) -lt $deadline) 'the interface did not arm in time'
        Start-Sleep -Milliseconds 200
    }
    if ($Watch) {
        $second = Start-Process -FilePath $app -PassThru -ArgumentList @('--data-dir', "`"$data`"", '--background')
        $null = $second.Handle
        $started += $second
        Assert-That ($second.WaitForExit(20000)) 'a second start did not leave'
        Assert-That ($second.ExitCode -eq 0) "the second start exited with $($second.ExitCode)"
    }
    $duration = if ($Watch) { $RecordSeconds } else { $RecordSeconds + 25 }
    $game = Start-Process -FilePath $renderer -PassThru -ArgumentList @('--duration-s', $duration, '--adapter-vendor', 'nvidia',
        '--width', '1280', '--height', '720', '--seed', '1', '--gpu-load', $GpuLoad) `
        -RedirectStandardOutput (Join-Path $work 'renderer.json') -RedirectStandardError (Join-Path $work 'renderer.stderr.txt')
    $null = $game.Handle
    $started += $game

    $samples = 0; $foreground = 0; $visible = 0
    $deadline = (Get-Date).AddSeconds($duration + 90)
    while (-not $ui.HasExited) {
        Assert-That ((Get-Date) -lt $deadline) 'the interface did not finish in time'
        # While recording only: after "Stop & review" the window is meant to come back.
        if ($Watch -or (-not $CloseWhileRecording -and (Test-Path (Join-Path $out 'recording')) -and
            -not (Test-Path (Join-Path $out 'tray-recording.png')))) {
            $samples++
            if ([Windows]::ForegroundProcess() -eq $ui.Id) { $foreground++ }
            if ([Windows]::VisibleWindows($ui.Id) -gt 0) { $visible++ }
        }
        Start-Sleep -Milliseconds 250
    }
    $result = Get-Content (Join-Path $out 'result.json') -Raw | ConvertFrom-Json
    Assert-That ($ui.ExitCode -eq 0) "ludoris exit code $($ui.ExitCode): $($result.error)"
    if (-not $Watch) { Assert-That ($result.hiddenOnArm) 'the window did not go to the tray when armed' }
    $gameId = ($added | ConvertFrom-Json).data.profile.id
    $sessions = (& $cli --data-dir $data sessions list --game $gameId | ConvertFrom-Json).data
    if ($CloseWhileRecording) {
        Assert-That ($result.askedBeforeClosing) 'closing during a capture did not ask first'
        Assert-That ($sessions.items.Count -eq 1) "expected one saved session, got $($sessions.items.Count)"
        Assert-That ($sessions.items[0].state -eq 'completed') "the session is $($sessions.items[0].state)"
        Write-Host "UI close-while-recording passed: asked first, saved $($sessions.items[0].framesReceived) frames, Ludoris exited."
        return
    }
    Assert-That ($result.windowVisibleSamples -eq 0) 'the window was shown while recording'
    if ($Watch) {
        Assert-That ($samples -gt 20) "only $samples outside samples"
        Assert-That ($foreground -eq 0) "Ludoris was the foreground window in $foreground of $samples samples"
        Assert-That ($visible -eq 0) "Ludoris had a visible window in $visible of $samples samples"
        Assert-That ($sessions.items.Count -eq 1) "expected one recording, got $($sessions.items.Count)"
        Assert-That ($sessions.items[0].state -eq 'completed') "the session is $($sessions.items[0].state)"
        Write-Host "UI watch passed: recorded by itself, ended with the game, showed no window."
        Write-Host ("  {0} frames, {1:N1} s after detection, stop reason {2}; {3} outside samples" -f `
            $sessions.items[0].framesReceived, $result.recordingSeconds, $sessions.items[0].stopReason, $samples)
        Write-Host ("  ludoris.exe CPU {0:N2} % of one core while recording, {1:N2} % while only watching" -f `
            $result.processCpuPercentOfOneCore, $result.watchingCpuPercentOfOneCore)
        Write-Host "  results: .data\ui-lifecycle-$stamp\out"
        return
    }
    Assert-That ($samples -gt 20) "only $samples outside samples"
    Assert-That ($foreground -eq 0) "Ludoris was the foreground window in $foreground of $samples samples"
    Assert-That ($visible -eq 0) "Ludoris had a visible window in $visible of $samples samples"
    Assert-That ($result.reportShown) 'the session report did not open after Stop & review'

    Write-Host "UI lifecycle passed."
    Write-Host ("  outside samples while recording: {0} (foreground: {1}, visible windows: {2})" -f $samples, $foreground, $visible)
    Write-Host ("  recorded {0:N1} s; ludoris.exe CPU {1:N2} % of one core (interface thread {2:N2} %)" -f `
        $result.recordingSeconds, $result.processCpuPercentOfOneCore, $result.uiThreadCpuPercentOfOneCore)
    Write-Host "  results: .data\ui-lifecycle-$stamp\out"
    [IO.File]::WriteAllText((Join-Path $out 'summary.json'), (@{ samples = $samples; foreground = $foreground; visible = $visible
        sessions = $sessions; result = $result } | ConvertTo-Json -Depth 8))
}
finally {
    foreach ($p in $started) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force } }
}
