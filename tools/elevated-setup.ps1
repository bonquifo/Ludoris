# The ONE elevated run (MASTER_PLAN 2.0, rows 1 and 2). Run it yourself from an elevated PowerShell:
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\elevated-setup.ps1
#
# It prints every action first and waits for you to type YES. Ludoris itself never elevates, never prompts for UAC and
# never changes group membership; this script is the only place those things happen, and only because you start it.
#
#   (a) adds the CURRENT user to the local group "Performance Log Users" (needed once so normal, non-elevated captures can
#       start ETW sessions; takes effect after you sign out and back in),
#   (b) runs the elevated-only validation: the detailed-trace Tier K / Tier P tests, the PresentMon rights tests and one
#       elevated baseline capture (+ detailed trace) of the self-owned test renderer,
#   (c) writes docs\validation\elevated-run.md (paths and user names redacted).
#
# It never launches a game: the only program it starts besides the test binaries is ludoris-test-renderer.exe.
# Build the project first, WITHOUT elevation:  powershell -File tools\build.ps1 -Preset x64-debug
[CmdletBinding()]
param(
    [string]$Preset = 'x64-debug',
    [switch]$PlanOnly,      # print the plan and exit (works without elevation)
    [switch]$SkipGroup,     # do not touch group membership
    [switch]$Yes            # skip the typed confirmation (for transcripts you already reviewed)
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
$isElevated = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$userName = $identity.Name
$build = Join-Path $root "out\build\$Preset"
$cli = Join-Path $build 'bin\ludoris-cli.exe'
$renderer = Join-Path $build 'bin\ludoris-test-renderer.exe'
$dataDir = Join-Path $root '.data\elevated-run'
$report = Join-Path $root 'docs\validation\elevated-run.md'

Write-Host ''
Write-Host 'Ludoris elevated setup - the planned actions' -ForegroundColor Cyan
Write-Host '--------------------------------------------'
$step = 1
if (-not $SkipGroup) {
    Write-Host ("{0}. Add user '{1}' to the local group 'Performance Log Users' (S-1-5-32-559)." -f $step, $userName); $step++
}
Write-Host ("{0}. Run the capture_real tests from $build (includes the elevated-only detailed-trace Tier K/P tests and the PresentMon rights tests)." -f $step); $step++
Write-Host ("{0}. Start ONE self-owned test renderer (never a game), capture it once with PresentMon (+ the detailed trace) via ludoris-cli using the private data dir .data\elevated-run, and show the stored session." -f $step); $step++
Write-Host ("{0}. Verify no 'Ludoris-*' ETW session is left (logman query -ets)." -f $step); $step++
Write-Host ("{0}. Write docs\validation\elevated-run.md (user name and profile paths redacted)." -f $step); $step++
Write-Host ''
Write-Host 'Nothing else is changed: no services, no drivers, no registry edits, no game or driver settings.'
Write-Host ''

if ($PlanOnly) { Write-Host 'PlanOnly: nothing was done.'; return }
if (-not $isElevated) {
    Write-Host 'This terminal is NOT elevated. Open an elevated PowerShell yourself (Run as administrator) and run the script again.' -ForegroundColor Yellow
    Write-Host 'The script never relaunches itself elevated.'
    exit 1
}
foreach ($f in @($cli, $renderer)) { if (-not (Test-Path $f)) { throw "Missing $f. Build the project first (non-elevated): powershell -File tools\build.ps1 -Preset $Preset" } }

if (-not $Yes) {
    $answer = Read-Host "Type YES to run these steps"
    if ($answer -ne 'YES') { Write-Host 'Cancelled. Nothing was changed.'; exit 2 }
}

$log = New-Object System.Collections.Generic.List[string]
function Add-Log([string]$text) { $log.Add($text); Write-Host $text }
function Redact([string]$text) {
    $t = $text
    foreach ($pair in @(@($env:USERPROFILE, '<user-profile>'), @($env:LOCALAPPDATA, '<local-app-data>'), @($env:APPDATA, '<app-data>'), @($env:TEMP, '<temp>'), @($root, '<repo>'))) {
        if ($pair[0]) { $t = $t.Replace($pair[0], $pair[1]) }
    }
    if ($env:USERNAME) { $t = $t -replace [regex]::Escape($env:USERNAME), '<user>' }
    if ($env:COMPUTERNAME) { $t = $t -replace [regex]::Escape($env:COMPUTERNAME), '<machine>' }
    return $t
}

$started = (Get-Date).ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss') + ' UTC'
$results = [ordered]@{}

# (a) group membership --------------------------------------------------------------------------------------------
if (-not $SkipGroup) {
    $group = Get-LocalGroup -SID 'S-1-5-32-559'
    $members = Get-LocalGroupMember -Group $group -ErrorAction SilentlyContinue
    $already = $members | Where-Object { $_.SID -eq $identity.User }
    if ($already) {
        Add-Log "Group '$($group.Name)': the user is already a member."
        $results['group'] = 'already a member'
    } else {
        Add-LocalGroupMember -Group $group -Member $userName
        Add-Log "Group '$($group.Name)': added the current user. Sign out and back in for it to take effect."
        $results['group'] = 'added (effective after sign-out/in)'
    }
}

# Native tools below write progress and failures to stderr. Under 'Stop', Windows PowerShell 5.1 turns that into a
# terminating NativeCommandError, which aborted the first run right after the group change. From here on every native
# exit code is checked explicitly instead.
$ErrorActionPreference = 'Continue'

# (b1) elevated tests ---------------------------------------------------------------------------------------------
Add-Log ''
Add-Log '== capture_real tests (elevated token) =='
$ctestOut = & ctest --test-dir $build -L 'capture_real' --output-on-failure 2>&1 | Out-String
$ctestExit = $LASTEXITCODE
$tail = ($ctestOut -split "`r?`n" | Select-Object -Last 40) -join "`n"
Add-Log $tail
$results['capture_real ctest exit code'] = $ctestExit

# (b2) one elevated baseline capture of the self-owned renderer ----------------------------------------------------
Add-Log ''
Add-Log '== elevated baseline + detailed capture of the test renderer =='
if (Test-Path $dataDir) { Remove-Item -Recurse -Force $dataDir }
New-Item -ItemType Directory -Force $dataDir | Out-Null
$gt = Join-Path $dataDir 'ground-truth.csv'
$addOut = & $cli --data-dir $dataDir games add $renderer --title 'Ludoris test renderer' --consent-save-path 2>$null | Out-String
$gameId = ($addOut | ConvertFrom-Json).data.profile.id
Add-Log "game added: $gameId"
$proc = Start-Process -FilePath $renderer -ArgumentList @('--duration-s', '40', '--cap-fps', '60', '--gpu-load', '20000', '--adapter-vendor', 'nvidia', '--ground-truth', $gt) -PassThru -WindowStyle Hidden
try {
    Start-Sleep -Seconds 2
    $capOut = & $cli --data-dir $dataDir capture start --game $gameId --attach-pid $proc.Id --limit-seconds 20 --detailed --accept-system-trace 2>(Join-Path $dataDir 'capture.stderr.txt') | Out-String
    $capExit = $LASTEXITCODE
    Add-Log ("capture exit code: $capExit")
    Add-Log $capOut
    if (Test-Path (Join-Path $dataDir 'capture.stderr.txt')) { Add-Log ((Get-Content (Join-Path $dataDir 'capture.stderr.txt') -Raw)) }
    $results['elevated capture exit code'] = $capExit
    $outJson = $null
    try { $outJson = $capOut | ConvertFrom-Json } catch {}
    if ($outJson -and $outJson.data.sessionId) {
        $show = & $cli --data-dir $dataDir sessions show $outJson.data.sessionId 2>$null | Out-String
        Add-Log '-- stored session --'
        Add-Log $show
    }
}
finally {
    if ($proc -and -not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }   # our own renderer
}

# (b3) leftover ETW sessions --------------------------------------------------------------------------------------
$sessions = & logman query -ets 2>&1 | Out-String
$left = ($sessions -split "`r?`n") | Where-Object { $_ -match '^\s*Ludoris' }
if ($left) { Add-Log ("LEFTOVER ETW sessions:`n" + ($left -join "`n")); $results['leftover ETW sessions'] = ($left -join '; ') }
else { Add-Log 'No Ludoris-* ETW session is left.'; $results['leftover ETW sessions'] = 'none' }

# (c) report ------------------------------------------------------------------------------------------------------
$md = New-Object System.Collections.Generic.List[string]
$md.Add('# Elevated run')
$md.Add('')
$md.Add("- Started: $started")
$md.Add("- Script: tools/elevated-setup.ps1, preset $Preset, elevated terminal opened by the user")
$md.Add('- User names, machine name and profile paths are redacted.')
$md.Add('')
$md.Add('## Results')
$md.Add('')
foreach ($k in $results.Keys) { $md.Add("- ${k}: $($results[$k])") }
$md.Add('')
$md.Add('## Log')
$md.Add('')
$md.Add('```text')
$md.Add((Redact ($log -join "`n")))
$md.Add('```')
$md.Add('')
$md.Add('## Next')
$md.Add('')
$md.Add('Sign out and back in so the Performance Log Users membership applies, then run the non-elevated real suites: `powershell -File tools\test.ps1 -Preset x64-debug -Suite real`.')
New-Item -ItemType Directory -Force (Split-Path $report) | Out-Null
Set-Content -Path $report -Value ($md -join "`n") -Encoding UTF8
Write-Host ''
Write-Host "Wrote $report" -ForegroundColor Green
Write-Host 'Now sign out and sign back in (group membership applies to new logons), then tell Claude to continue.' -ForegroundColor Green
