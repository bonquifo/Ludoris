# Builds the self-made Unity test game (tests\fixtures\unity) with Mono and with IL2CPP into out\fixtures\unity\.
# The games are never started: tests only read their files. Needs a Unity editor with both Windows backends.
[CmdletBinding()]
param([string]$Unity)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$source = Join-Path $root 'tests\fixtures\unity'
$out = Join-Path $root 'out\fixtures\unity'
if (-not $Unity) {
    $version = ((Get-Content (Join-Path $source 'ProjectSettings\ProjectVersion.txt'))[0] -split ':')[1].Trim()
    $Unity = Join-Path $env:ProgramFiles "Unity\Hub\Editor\$version\Editor\Unity.exe"
}
if (-not (Test-Path $Unity)) { throw "Unity editor not found: $Unity (pass -Unity <path to Unity.exe>)" }

$project = Join-Path $out 'proj'
New-Item -ItemType Directory -Force $project | Out-Null
Copy-Item -Recurse -Force (Join-Path $source '*') $project
$log = Join-Path $out 'build.log'
$run = Start-Process -FilePath $Unity -ArgumentList '-batchmode', '-quit', '-projectPath', "`"$project`"", '-executeMethod', 'FixtureBuild.All',
                     '-logFile', "`"$log`"" -Wait -PassThru -NoNewWindow
if ($run.ExitCode -ne 0) { Get-Content $log -Tail 30; throw "Unity build failed ($($run.ExitCode)); see $log" }
foreach ($built in 'Mono2x\LudorisUnityFixture_Data\Managed\Assembly-CSharp.dll', 'IL2CPP\GameAssembly.dll') {
    if (-not (Test-Path (Join-Path $out $built))) { throw "missing after the build: $built" }
}
Write-Host "fixture built: out\fixtures\unity"
