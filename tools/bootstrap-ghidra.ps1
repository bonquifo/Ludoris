# Downloads and verifies Ghidra and the Java Development Kit (third_party\ghidra\ghidra.lock.json) and unpacks what
# Ludoris ships into:
#   external\ghidra   Ghidra without the parts listed in third_party\ghidra\exclude.txt
#   external\jdk      the JDK without the parts listed there
# Files are only left out, never changed. third_party\ghidra\files.txt holds the hash of every file kept; -WriteList
# rewrites it (only needed when a version or the exclude list changes). Nothing is installed and nothing is run.
# -SourcesTo <folder> instead fetches, verifies and copies the source archives that the GPL parts (the JDK, and the
# JavaHelp library Ghidra needs) oblige whoever publishes the package to offer beside it.
[CmdletBinding()]
param([switch]$WriteList, [string]$SourcesTo)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$pins = Join-Path $root 'third_party\ghidra'
$lockPath = Join-Path $pins 'ghidra.lock.json'
$lock = Get-Content $lockPath -Raw | ConvertFrom-Json
$external = Join-Path $root 'external'
$downloads = Join-Path $external 'ghidra-download'
New-Item -ItemType Directory -Force $downloads | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Get-Verified($url, $file, $expected) {
    if (-not (Test-Path $file)) {
        Write-Host "downloading $url"
        & "$env:SystemRoot\System32\curl.exe" --fail --location --silent --show-error --output "$file.part" $url
        if ($LASTEXITCODE -ne 0) { throw "download failed: $url" }
        Move-Item "$file.part" $file
    }
    if ((Get-FileHash $file -Algorithm SHA256).Hash.ToLowerInvariant() -cne $expected) {
        Remove-Item $file
        throw "$([IO.Path]::GetFileName($file)): SHA-256 does not match the lock file"
    }
}

if ($SourcesTo) {
    foreach ($source in $lock.jdk.source, $lock.ghidra.helpSource) {
        $file = Join-Path $downloads $source.asset
        Get-Verified $source.url $file $source.sha256
        Copy-Item $file $SourcesTo
    }
    return
}

# "<part> <regular expression>" lines; a file is left out when its path inside the part matches.
$excluded = @{ ghidra = @(); jdk = @() }
foreach ($line in Get-Content (Join-Path $pins 'exclude.txt')) {
    if (-not $line -or $line.StartsWith('#')) { continue }
    $part, $pattern = $line -split ' ', 2
    $excluded[$part] += $pattern
}

$sha = [Security.Cryptography.SHA256]::Create()
$list = [Collections.Generic.List[string]]::new()
foreach ($part in 'ghidra', 'jdk') {
    $entry = $lock.$part
    $zip = Join-Path $downloads $entry.asset
    Get-Verified $entry.url $zip $entry.sha256
    $target = Join-Path $external $part
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    New-Item -ItemType Directory -Force $target | Out-Null
    $pattern = if ($excluded[$part].Count) { [regex](($excluded[$part] | ForEach-Object { "(?:$_)" }) -join '|') } else { $null }
    $archive = [IO.Compression.ZipFile]::OpenRead($zip)
    $count = 0
    try {
        foreach ($e in $archive.Entries) {
            if ($e.FullName.EndsWith('/')) { continue }
            if (-not $e.FullName.StartsWith($entry.top, [StringComparison]::Ordinal)) { throw "unexpected entry $($e.FullName)" }
            $relative = $e.FullName.Substring($entry.top.Length)
            if ($relative -match '(^|/)\.\.(/|$)') { throw "unsafe entry $($e.FullName)" }
            if ($pattern -and $pattern.IsMatch($relative)) { continue }
            $to = Join-Path $target $relative.Replace('/', '\')
            $folder = [IO.Path]::GetDirectoryName($to)
            if (-not [IO.Directory]::Exists($folder)) { [void][IO.Directory]::CreateDirectory($folder) }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $to, $true)
            $stream = [IO.File]::OpenRead($to)
            try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '').ToLowerInvariant() } finally { $stream.Dispose() }
            $list.Add("$hash  $part/$relative")
            $count++
        }
    } finally { $archive.Dispose() }
    Write-Host "external\$part ready ($count files)"
}

$listPath = Join-Path $pins 'files.txt'
$sorted = [string[]]$list
[Array]::Sort($sorted, [Collections.Generic.Comparer[string]]::Create({ param($a, $b) [string]::CompareOrdinal($a.Substring(66), $b.Substring(66)) }))
if ($WriteList) {
    $header = '# Every file of Ghidra and the JDK that Ludoris ships, with its SHA-256. Written by tools\bootstrap-ghidra.ps1 -WriteList.'
    [IO.File]::WriteAllText($listPath, (@($header) + $sorted -join "`n") + "`n")
    Write-Host "wrote third_party\ghidra\files.txt ($($sorted.Count) files)"
} elseif (Test-Path $listPath) {
    $expected = @(Get-Content $listPath | Where-Object { $_ -and -not $_.StartsWith('#') })
    if (Compare-Object $expected $sorted -CaseSensitive) { throw 'the unpacked files differ from third_party\ghidra\files.txt' }
    Write-Host 'matches files.txt'
}
Copy-Item $lockPath (Join-Path $external 'ghidra')
Copy-Item $lockPath (Join-Path $external 'jdk')
