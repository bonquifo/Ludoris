# R1 smoke test of the portable ZIP, run from a fresh temporary folder (its path has spaces and non-English letters) with
# only Windows on the PATH. The capture uses the self-owned test renderer as the "game"; it needs real capture rights, an
# NVIDIA GPU and an unlocked desktop. The deeper analysis reads copies of the self-built Unity fixtures, which are never
# started (tools\build-unity-fixture.ps1).
[CmdletBinding()]
param(
    [string]$Zip,
    [string]$Renderer,
    [string]$Fixtures,
    [int]$Seconds = 12
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Zip) { $Zip = (Get-ChildItem (Join-Path $root 'out\package') -Filter 'Ludoris-*-win64.zip' | Select-Object -First 1).FullName }
if (-not $Renderer) { $Renderer = Join-Path $root 'out\build\x64-release-desktop\bin\ludoris-test-renderer.exe' }
if (-not $Fixtures) { $Fixtures = Join-Path $root 'out\fixtures\unity' }
foreach ($f in $Zip, $Renderer) { if (-not $f -or -not (Test-Path $f)) { throw "missing $f (run tools\package.ps1 first)" } }
foreach ($kind in 'Mono2x', 'IL2CPP') {
    $f = Join-Path $Fixtures "$kind\LudorisUnityFixture.exe"
    if (-not (Test-Path $f)) { throw "missing $f (run tools\build-unity-fixture.ps1 first)" }
}

function Assert-That($condition, $message) { if (-not $condition) { throw "smoke assertion failed: $message" } }
# The real data folder must not be created or touched.
function Get-RealDataState {
    $dir = Join-Path $env:LOCALAPPDATA 'Ludoris'
    if (-not (Test-Path $dir)) { return 'absent' }
    $items = Get-ChildItem $dir -Recurse -Force
    return "{0} items, newest {1:o}" -f $items.Count, ($items | Measure-Object LastWriteTimeUtc -Maximum).Maximum
}

# Spaces and letters outside English, written as codes so the script's own encoding does not matter.
$letters = -join [char[]](0x00E9, 0x00FC, 0x00F1, 0x6E2C)
$work = Join-Path ([IO.Path]::GetTempPath()) ("ludoris smoke $letters " + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work, (Join-Path $work 'game') | Out-Null
$before = Get-RealDataState
$oldPath = $env:PATH
$started = @()
try {
    Expand-Archive -Path $Zip -DestinationPath (Join-Path $work 'app')
    $app = (Get-ChildItem (Join-Path $work 'app') -Directory | Select-Object -First 1).FullName
    $game = Join-Path $work 'game\ludoris-test-renderer.exe'
    Copy-Item $Renderer $game
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $cli = Join-Path $app 'ludoris-cli.exe'
    $data = Join-Path $work 'data'

    $doctor = & $cli --data-dir (Join-Path $work 'doctor') doctor | ConvertFrom-Json
    Assert-That ($LASTEXITCODE -eq 0 -and $doctor.ok) 'doctor failed'
    Write-Host '  doctor: ok'

    $shell = Start-Process -FilePath (Join-Path $app 'ludoris.exe') -PassThru `
        -ArgumentList @('--data-dir', "`"$(Join-Path $work 'shell')`"", '--smoke')
    $null = $shell.Handle; $started += $shell
    Assert-That ($shell.WaitForExit(60000)) 'ludoris.exe --smoke did not exit'
    Assert-That ($shell.ExitCode -eq 0) "ludoris.exe --smoke exit code $($shell.ExitCode)"
    Write-Host '  window: opened, library loaded, exited'

    $added = & $cli --data-dir $data games add $game --title 'Smoke renderer' --consent-save-path | ConvertFrom-Json
    Assert-That ($added.ok) 'could not add the renderer'
    $gameId = $added.data.profile.id
    $errFile = Join-Path $work 'capture.stderr.txt'
    $capture = Start-Process -FilePath $cli -PassThru -WindowStyle Hidden -ArgumentList @('--data-dir', "`"$data`"", 'capture', 'start',
        '--game', $gameId, '--arm-timeout', '60', '--limit-seconds', '600') `
        -RedirectStandardOutput (Join-Path $work 'capture.json') -RedirectStandardError $errFile
    $null = $capture.Handle; $started += $capture
    $deadline = (Get-Date).AddSeconds(60)
    while (-not ((Test-Path $errFile) -and (Select-String -Path $errFile -Pattern 'Armed' -Quiet))) {
        Assert-That (-not $capture.HasExited) "capture exited before arming: $(Get-Content $errFile -Raw)"
        Assert-That ((Get-Date) -lt $deadline) 'capture did not arm'
        Start-Sleep -Milliseconds 200
    }
    $run = Start-Process -FilePath $game -PassThru -WindowStyle Hidden -ArgumentList @('--duration-s', $Seconds, '--adapter-vendor', 'nvidia')
    $null = $run.Handle; $started += $run
    Assert-That ($capture.WaitForExit(($Seconds + 90) * 1000)) 'capture did not finish'
    $result = (Get-Content (Join-Path $work 'capture.json') -Raw | ConvertFrom-Json).data
    Assert-That ($capture.ExitCode -eq 0 -and $result.state -eq 'completed') "capture state $($result.state): $(Get-Content $errFile -Raw)"
    Assert-That ($result.finalize.frames -gt 100) "only $($result.finalize.frames) timing samples"
    Write-Host "  capture: completed, $($result.finalize.frames) timing samples stored"

    $report = Join-Path $work 'report.html'
    $null = & $cli --data-dir $data sessions analyze $result.sessionId
    Assert-That ($LASTEXITCODE -eq 0) 'analysis failed'
    $null = & $cli --data-dir $data sessions export $result.sessionId --out $report --format html
    Assert-That ($LASTEXITCODE -eq 0 -and (Test-Path $report)) 'export failed'
    Assert-That (-not (Select-String -Path $report -SimpleMatch -Pattern $work -Quiet)) 'the export contains the folder path'
    Write-Host '  analyze and export: ok, no paths in the export'

    # Deeper analysis with the packaged reader: Mono uses one REA command, IL2CPP the other.
    foreach ($kind in 'Mono2x', 'IL2CPP') {
        $copy = Join-Path $work "game\$kind"
        Copy-Item -Recurse (Join-Path $Fixtures $kind) $copy
        $hashes = { (Get-ChildItem $copy -Recurse -File | Sort-Object FullName | Get-FileHash).Hash -join ',' }
        $untouched = & $hashes
        $entry = & $cli --data-dir $data games add (Join-Path $copy 'LudorisUnityFixture.exe') --title "Fixture $kind" `
            --consent-save-path | ConvertFrom-Json
        Assert-That ($entry.ok) "could not add the $kind fixture"
        $inspected = & $cli --data-dir $data inspect --game $entry.data.profile.id --deep --confirm-authorized | ConvertFrom-Json
        $deep = $inspected.data.inspection.facts.deep
        Assert-That ($LASTEXITCODE -eq 0 -and $deep.status -eq 'ok') "$kind analysis: $($deep.status) $($deep.reason)"
        Assert-That ($deep.reader -like 'REA *') "$kind was not read by REA"
        $found = @($inspected.data.evidence | Where-Object {
                $_.source -eq 'game_code' -and $_.observed -like 'EnemySpawner.Update > *GC.Collect' })
        Assert-That ($found.Count -eq 1) "$kind analysis did not find the per-frame memory cleanup"
        Assert-That ((& $hashes) -eq $untouched) "$kind fixture files changed"
        Write-Host "  deeper analysis ($kind): $($deep.evidenceRows) rows by $($deep.reader)"
    }

    Assert-That ((Get-RealDataState) -eq $before) "the real data folder changed: was $before, is $(Get-RealDataState)"
    Write-Host "  real data folder untouched ($before)"
    Write-Host 'smoke passed.'
}
finally {
    $env:PATH = $oldPath
    foreach ($p in $started) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force } }
    Start-Sleep -Milliseconds 500
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue   # our own temporary folder
}
