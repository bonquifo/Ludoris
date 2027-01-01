# Regenerates data/processors.csv from Wikipedia's processor lists and prints what changed.
# Development-time tool only: Ludoris never downloads anything at runtime. Review the changes before committing.
#   powershell -File tools\hardware-table\update.ps1 [-Refresh]
# Downloaded pages are cached for a day outside the repository; -Refresh fetches them again.
param(
    [switch]$Refresh,
    [string]$CacheDir = (Join-Path ([IO.Path]::GetTempPath()) 'hardware-table-cache')
)
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$script = Join-Path $PSScriptRoot 'build_table.py'
$target = Join-Path $root 'data\processors.csv'
$new = Join-Path $CacheDir 'processors.new.csv'
New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
if (Test-Path -LiteralPath $new) { Remove-Item -LiteralPath $new -Force }

$arguments = @('-I', $script, '--cache', $CacheDir, '--out', $new, '--date', (Get-Date -Format 'yyyy-MM-dd'))
if ($Refresh) { $arguments += '--refresh' }
& python @arguments
if ($LASTEXITCODE -ne 0) { throw "build_table.py failed (exit $LASTEXITCODE); $target is unchanged." }

function Read-Table([string]$Path) {
    $rows = @{}
    if (Test-Path -LiteralPath $Path) {
        $lines = Get-Content -LiteralPath $Path -Encoding UTF8 | Where-Object { -not $_.StartsWith('#') }
        foreach ($row in ($lines | ConvertFrom-Csv)) { $rows[$row.model] = $row }
    }
    return $rows
}

$before = Read-Table $target
$after = Read-Table $new
$added = @($after.Keys | Where-Object { -not $before.ContainsKey($_) } | Sort-Object)
$removed = @($before.Keys | Where-Object { -not $after.ContainsKey($_) } | Sort-Object)
$changed = @()
$revisionOnly = 0
foreach ($model in ($after.Keys | Where-Object { $before.ContainsKey($_) } | Sort-Object)) {
    $differences = @()
    foreach ($field in $after[$model].PSObject.Properties.Name) {
        $old = $before[$model].$field
        $value = $after[$model].$field
        if ($old -cne $value) { $differences += "$field '$old' -> '$value'" }
    }
    if ($differences.Count -eq 1 -and $differences[0].StartsWith('source_revision')) { $revisionOnly++ }
    elseif ($differences.Count -gt 0) { $changed += "${model}: $($differences -join '; ')" }
}

Write-Host ''
Write-Host "Compared with the existing table: $($added.Count) added, $($removed.Count) removed, $($changed.Count) changed, $revisionOnly with only a new page revision."
foreach ($model in $added) { Write-Host "  + $model" }
foreach ($model in $removed) { Write-Host "  - $model" }
foreach ($line in $changed) { Write-Host "  ~ $line" }

New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
Move-Item -LiteralPath $new -Destination $target -Force
Write-Host "Wrote $target"
