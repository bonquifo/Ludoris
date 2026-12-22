# Fails if production code (src\) contains placeholder, mock or unfinished-work markers.
# Fakes belong in tests\ behind interfaces. Exit code 1 on any hit.
[CmdletBinding()]
param()
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$srcDir = Join-Path $root 'src'
$pattern = '(?i)\b(TODO|FIXME|XXX|HACK|stub(bed)?|mock(ed|s)?|fake[sd]?|placeholder|NotImplemented|not[ _]implemented|dummy|lorem ipsum)\b'
$hits = @()
if (Test-Path $srcDir) {
    Get-ChildItem $srcDir -Recurse -File -Include *.cpp, *.h, *.hpp, *.in, *.txt, *.json, *.sql, *.qss, *.ui |
        ForEach-Object {
            $file = $_
            $i = 0
            Get-Content $file.FullName | ForEach-Object {
                $i++
                if ($_ -match $pattern) { $hits += ('{0}:{1}: {2}' -f $file.FullName.Substring($root.Length + 1), $i, $_.Trim()) }
            }
        }
}
if ($hits.Count -gt 0) {
    Write-Host 'Placeholder markers found in production code:' -ForegroundColor Red
    $hits | ForEach-Object { Write-Host "  $_" }
    exit 1
}
Write-Host 'check-placeholders: OK (no placeholder markers in src\)'
exit 0
