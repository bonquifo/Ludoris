# R1: builds the portable ZIP (out\package\Ludoris-<version>-win64.zip) and checks what is inside it.
[CmdletBinding()]
param([switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'dev-env.ps1') -Quiet

$preset = 'x64-release-desktop'
if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Preset $preset
    if ($LASTEXITCODE -ne 0) { throw "build failed" }
}
$build = Join-Path $root "out\build\$preset"
$out = Join-Path $root 'out\package'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
& cpack -G ZIP --config (Join-Path $build 'CPackConfig.cmake') -B $out
if ($LASTEXITCODE -ne 0) { throw "cpack failed" }
$zip = Get-ChildItem $out -Filter 'Ludoris-*-win64.zip' | Select-Object -First 1
if (-not $zip) { throw 'cpack produced no ZIP' }

$check = Join-Path $out 'check'
Expand-Archive -Path $zip.FullName -DestinationPath $check
$package = (Get-ChildItem $check -Directory | Select-Object -First 1).FullName
$files = Get-ChildItem $package -Recurse -File
$problems = @()

foreach ($required in 'ludoris.exe', 'ludoris-cli.exe', 'platforms\qwindows.dll', 'imageformats\qjpeg.dll', 'vcruntime140.dll',
                      'collectors\PresentMon\presentmon.lock.json', 'docs\user-guide.md', 'docs\THIRD_PARTY_NOTICES.txt', 'README.txt') {
    if (-not (Test-Path (Join-Path $package $required))) { $problems += "missing $required" }
}
foreach ($f in $files | Where-Object { $_.Extension -eq '.pdb' -or $_.Name -match '^(gtest|gmock)' -or $_.Name -match 'test-renderer|_tests\.exe$' }) {
    $problems += "developer file in the package: $($f.Name)"
}

# Every imported DLL must be in the package or part of Windows. The Visual C++ runtime does not count as part of Windows.
$shipped = @{}
foreach ($f in $files | Where-Object Extension -in '.dll', '.exe') { $shipped[$f.Name.ToLowerInvariant()] = $true }
foreach ($f in $files | Where-Object { $_.Extension -in '.dll', '.exe' -and $_.FullName -notmatch '\\collectors\\' }) {
    $imports = & dumpbin /nologo /dependents $f.FullName | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^\S+\.dll$' }
    foreach ($dll in $imports) {
        $name = $dll.ToLowerInvariant()
        if ($shipped.ContainsKey($name) -or $name -match '^(api-ms-|ext-ms-)') { continue }
        if ($name -notmatch '^(vcruntime|msvcp|concrt)' -and (Test-Path (Join-Path $env:SystemRoot "System32\$name"))) { continue }
        $problems += "$($f.Name) needs $dll, which is not in the package"
    }
}

# Nothing in the package may name the account or profile folder it was built under.
$needles = @($env:USERNAME, $env:USERPROFILE) | Where-Object { $_ -and $_.Length -ge 4 }
$latin = [Text.Encoding]::GetEncoding(28591)
foreach ($f in $files) {
    $text = $latin.GetString([IO.File]::ReadAllBytes($f.FullName))
    $wide = $text.Replace("`0", '')
    foreach ($needle in $needles) {
        # The unmodified upstream collector is checked by its hash, not by content.
        if ($f.FullName -match '\\collectors\\') { continue }
        if ($text.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
            $wide.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
            $problems += "$($f.Name) contains a personal name or path"
            break
        }
    }
}

Remove-Item -Recurse -Force $check
if ($problems.Count) { $problems | ForEach-Object { Write-Host "  $_" }; throw "package check failed ($($problems.Count) problems)" }
$hash = (Get-FileHash $zip.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$($zip.FullName).sha256", "$hash  $($zip.Name)`n")
Write-Host ("package OK: out\package\{0} ({1:N1} MB, {2} files)" -f $zip.Name, ($zip.Length / 1MB), $files.Count)
Write-Host "sha256 $hash"
