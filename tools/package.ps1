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
                      'collectors\PresentMon\presentmon.lock.json', 'collectors\REA\node.exe', 'collectors\REA\NODE_LICENSE.txt',
                      'collectors\REA\rea.lock.json', 'collectors\REA\package\scripts\rea.mjs', 'collectors\Ghidra\ghidra.lock.json',
                      'collectors\Ghidra\support\analyzeHeadless.bat', 'collectors\Ghidra\LICENSE', 'collectors\Java\ghidra.lock.json',
                      'collectors\Java\bin\java.exe', 'collectors\Java\bin\javac.exe', 'collectors\Java\NOTICE', 'data\processors.csv',
                      'docs\user-guide.md', 'docs\THIRD_PARTY_NOTICES.txt', 'README.txt') {
    if (-not (Test-Path (Join-Path $package $required))) { $problems += "missing $required" }
}
foreach ($f in $files | Where-Object { $_.Extension -eq '.pdb' -or $_.Name -match '^(gtest|gmock)' -or $_.Name -match 'test-renderer|_tests\.exe$' }) {
    $problems += "developer file in the package: $($f.Name)"
}

# REA and Node.js: node.exe as pinned, and exactly the listed REA files, unchanged.
$reaHome = Join-Path $package 'collectors\REA'
$reaLock = Get-Content (Join-Path $root 'third_party\rea\rea.lock.json') -Raw | ConvertFrom-Json
if ((Test-Path "$reaHome\node.exe") -and (Get-FileHash "$reaHome\node.exe" -Algorithm SHA256).Hash.ToLowerInvariant() -cne $reaLock.node.exeSha256) {
    $problems += 'node.exe does not match rea.lock.json'
}
$listed = @{}
foreach ($line in Get-Content (Join-Path $root 'third_party\rea\files.txt')) {
    if (-not $line -or $line.StartsWith('#')) { continue }
    $hash, $relative = $line -split '  ', 2
    $path = Join-Path "$reaHome\package" $relative.Replace('/', '\')
    $listed[$path.ToLowerInvariant()] = $true
    if (-not (Test-Path -LiteralPath $path)) { $problems += "missing REA file $relative" }
    elseif ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() -cne $hash) { $problems += "changed REA file $relative" }
}
foreach ($f in $files | Where-Object { $_.FullName.StartsWith("$reaHome\package\", [StringComparison]::OrdinalIgnoreCase) }) {
    if (-not $listed.ContainsKey($f.FullName.ToLowerInvariant())) { $problems += "unlisted file in REA: $($f.Name)" }
}

# Ghidra and the JDK: exactly the listed files, unchanged.
$listed = @{}
foreach ($line in Get-Content (Join-Path $root 'third_party\ghidra\files.txt')) {
    if (-not $line -or $line.StartsWith('#')) { continue }
    $hash, $relative = $line -split '  ', 2
    $part, $rest = $relative -split '/', 2
    $folder = if ($part -eq 'jdk') { 'Java' } else { 'Ghidra' }
    $path = Join-Path (Join-Path $package "collectors\$folder") $rest.Replace('/', '\')
    $listed[$path.ToLowerInvariant()] = $true
    if (-not (Test-Path -LiteralPath $path)) { $problems += "missing file $relative" }
    elseif ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() -cne $hash) { $problems += "changed file $relative" }
}
foreach ($f in $files | Where-Object { $_.FullName -match '\\collectors\\(Ghidra|Java)\\' -and $_.Name -ne 'ghidra.lock.json' }) {
    if (-not $listed.ContainsKey($f.FullName.ToLowerInvariant())) { $problems += "unlisted file: $($f.FullName.Substring($package.Length + 1))" }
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
        # The unmodified upstream collectors are checked by their hashes, not by content.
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
# Whoever publishes the ZIP has to offer these beside it (GPL parts of the JDK and Ghidra).
& (Join-Path $PSScriptRoot 'bootstrap-ghidra.ps1') -SourcesTo $out
$hash = (Get-FileHash $zip.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$($zip.FullName).sha256", "$hash  $($zip.Name)`n")
Write-Host ("package OK: out\package\{0} ({1:N1} MB, {2} files)" -f $zip.Name, ($zip.Length / 1MB), $files.Count)
Write-Host "sha256 $hash"
