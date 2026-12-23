# Downloads, verifies and unpacks REA and Node.js (third_party\rea\rea.lock.json) into:
#   external\rea-full\package   the whole npm package (only used to make and check the trimmed copy)
#   external\rea                what Ludoris ships: node.exe, its licence, the lock file, and package\ with exactly the
#                               files listed in third_party\rea\files.txt (made by tools\trim-rea.ps1)
# Nothing is installed and no package script is run.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$lockPath = Join-Path $root 'third_party\rea\rea.lock.json'
$lock = Get-Content $lockPath -Raw | ConvertFrom-Json
$external = Join-Path $root 'external'
$downloads = Join-Path $external 'rea-download'
$full = Join-Path $external 'rea-full'
$ship = Join-Path $external 'rea'
New-Item -ItemType Directory -Force $downloads | Out-Null

function Get-Verified($url, $file, $algorithm, $expected, [switch]$Base64) {
    if (-not (Test-Path $file)) {
        Write-Host "downloading $url"
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        Invoke-WebRequest -Uri $url -OutFile "$file.part" -UseBasicParsing
        Move-Item "$file.part" $file
    }
    $hex = (Get-FileHash $file -Algorithm $algorithm).Hash.ToLowerInvariant()
    if ($Base64) {
        $bytes = [byte[]]::new($hex.Length / 2)
        for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = [Convert]::ToByte($hex.Substring(2 * $i, 2), 16) }
        $actual = [Convert]::ToBase64String($bytes)
    } else { $actual = $hex }
    if ($actual -cne $expected) { Remove-Item $file; throw "$([IO.Path]::GetFileName($file)): $algorithm does not match the lock file" }
}

$tgz = Join-Path $downloads $lock.rea.asset
$zip = Join-Path $downloads $lock.node.asset
Get-Verified $lock.rea.url $tgz 'SHA512' $lock.rea.sha512 -Base64
Get-Verified $lock.node.url $zip 'SHA256' $lock.node.sha256

if (Test-Path $full) { Remove-Item -Recurse -Force $full }
New-Item -ItemType Directory -Force $full | Out-Null
& "$env:SystemRoot\System32\tar.exe" -xzf $tgz -C $full
if ($LASTEXITCODE -ne 0) { throw "unpacking $($lock.rea.asset) failed" }

if (Test-Path $ship) { Remove-Item -Recurse -Force $ship }
New-Item -ItemType Directory -Force $ship | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    $top = [IO.Path]::GetFileNameWithoutExtension($lock.node.asset)
    foreach ($pair in @(@('node.exe', 'node.exe'), @('LICENSE', 'NODE_LICENSE.txt'))) {
        $entry = $archive.GetEntry("$top/$($pair[0])")
        if (-not $entry) { throw "$($pair[0]) is not in the Node.js archive" }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $ship $pair[1]), $true)
    }
} finally { $archive.Dispose() }
if ((Get-FileHash (Join-Path $ship 'node.exe') -Algorithm SHA256).Hash.ToLowerInvariant() -cne $lock.node.exeSha256) {
    throw 'node.exe does not match the lock file'
}
Copy-Item $lockPath $ship

$list = Join-Path $root 'third_party\rea\files.txt'
if (-not (Test-Path $list)) { Write-Host 'no file list yet: run tools\trim-rea.ps1'; return }
$count = 0
foreach ($line in Get-Content $list) {
    if (-not $line -or $line.StartsWith('#')) { continue }
    $hash, $relative = $line -split '  ', 2
    $from = Join-Path (Join-Path $full 'package') $relative
    $to = Join-Path (Join-Path $ship 'package') $relative
    if ((Get-FileHash -LiteralPath $from -Algorithm SHA256).Hash.ToLowerInvariant() -cne $hash) { throw "$relative does not match files.txt" }
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Copy-Item -LiteralPath $from -Destination $to
    $count++
}
Copy-Item $list $ship
Write-Host "external\rea ready ($count REA files, Node.js $($lock.node.version))"
