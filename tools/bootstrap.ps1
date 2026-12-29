# Fetches build-time dependencies: a pinned vcpkg checkout, the pinned PresentMon console release, and the pinned REA
# package with its Node.js (tools\bootstrap-rea.ps1), Ghidra and the JDK (tools\bootstrap-ghidra.ps1).
# Nothing here is needed at runtime. Re-running is safe (idempotent).
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'dev-env.ps1') -Quiet

function Invoke-Native([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe $($Arguments -join ' ') failed with exit code $LASTEXITCODE" }
}

# ---------------- vcpkg ----------------
$vcpkgDir = Join-Path $root 'external\vcpkg'
$pinFile  = Join-Path $root 'vcpkg-pin.txt'
if (-not (Test-Path (Join-Path $vcpkgDir '.git'))) {
    New-Item -ItemType Directory -Force (Split-Path $vcpkgDir) | Out-Null
    Write-Host 'Cloning vcpkg (full history is required for builtin-baseline)...'
    Invoke-Native git @('clone', 'https://github.com/microsoft/vcpkg.git', $vcpkgDir)
}
if (Test-Path $pinFile) {
    $pin = (Get-Content $pinFile -Raw).Trim()
    Push-Location $vcpkgDir
    try {
        $head = (& git rev-parse HEAD).Trim()
        if ($head -ne $pin) {
            Write-Host "Checking out pinned vcpkg commit $pin"
            Invoke-Native git @('checkout', '--quiet', $pin)
        }
    } finally { Pop-Location }
} else {
    Push-Location $vcpkgDir
    try { $pin = (& git rev-parse HEAD).Trim() } finally { Pop-Location }
    Set-Content -Path $pinFile -Value $pin -Encoding ascii -NoNewline
    Write-Host "Recorded vcpkg pin $pin in vcpkg-pin.txt"
}
if (-not (Test-Path (Join-Path $vcpkgDir 'vcpkg.exe'))) {
    Invoke-Native (Join-Path $vcpkgDir 'bootstrap-vcpkg.bat') @('-disableMetrics')
}
Write-Host ("vcpkg   : " + ((& (Join-Path $vcpkgDir 'vcpkg.exe') version) | Select-Object -First 1))

# ---------------- PresentMon ----------------
$lockPath = Join-Path $root 'third_party\presentmon\presentmon.lock.json'
$lock = Get-Content $lockPath -Raw | ConvertFrom-Json
$pmDir = Join-Path $root 'third_party\presentmon'
$pmExe = Join-Path $pmDir $lock.asset
$needDownload = $true
if (Test-Path $pmExe) {
    $h = (Get-FileHash $pmExe -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($h -eq $lock.sha256) { $needDownload = $false } else { Write-Host 'PresentMon hash mismatch; re-downloading.'; Remove-Item $pmExe -Force }
}
if ($needDownload) {
    Write-Host "Downloading $($lock.asset)..."
    Invoke-WebRequest -Uri $lock.url -OutFile $pmExe -UseBasicParsing
    $h = (Get-FileHash $pmExe -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($h -ne $lock.sha256) { Remove-Item $pmExe -Force; throw "PresentMon SHA-256 mismatch: expected $($lock.sha256), got $h" }
}
foreach ($f in $lock.licenseFiles) {
    $dest = Join-Path $pmDir $f
    if (-not (Test-Path $dest)) {
        Invoke-WebRequest -Uri ($lock.licenseBaseUrl + $f) -OutFile $dest -UseBasicParsing
    }
}
Write-Host "PresentMon $($lock.version): SHA-256 verified ($($lock.sha256))"
# ---------------- NVAPI headers ----------------
# MIT-licensed NVIDIA headers, used at build time only for the read-only driver profile (no library is linked or shipped).
$nvapiLock = Get-Content (Join-Path $root 'third_party\nvapi\nvapi.lock.json') -Raw | ConvertFrom-Json
$nvapiDir = Join-Path $root 'external\nvapi'
New-Item -ItemType Directory -Force $nvapiDir | Out-Null
foreach ($file in $nvapiLock.files) {
    $dest = Join-Path $nvapiDir $file.path
    if ((Test-Path $dest) -and (Get-FileHash $dest -Algorithm SHA256).Hash.ToLowerInvariant() -eq $file.sha256) { continue }
    Write-Host "Downloading NVAPI $($file.path)..."
    Invoke-WebRequest -Uri ($nvapiLock.baseUrl + $file.path) -OutFile $dest -UseBasicParsing
    $h = (Get-FileHash $dest -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($h -ne $file.sha256) { Remove-Item $dest -Force; throw "NVAPI $($file.path) SHA-256 mismatch: expected $($file.sha256), got $h" }
}
Write-Host "NVAPI headers: SHA-256 verified ($($nvapiLock.commit.Substring(0, 12)))"
# ---------------- REA and Node.js ----------------
& (Join-Path $PSScriptRoot 'bootstrap-rea.ps1')
# ---------------- Ghidra and the JDK ----------------
& (Join-Path $PSScriptRoot 'bootstrap-ghidra.ps1')
Write-Host 'bootstrap OK'
