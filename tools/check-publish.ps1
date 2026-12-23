# Run before every push to the public repository. Scans tracked/staged text files for personal data:
# user names, user-profile paths, e-mail addresses (other than GitHub noreply), tokens.
[CmdletBinding()]
param()
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$user = $env:USERNAME
$patterns = @(
    @{ Name = 'user-profile path';   Regex = '(?i)[A-Z]:\\Users\\[^\\"\s]+' }
    @{ Name = 'e-mail address';      Regex = '(?i)\b[A-Z0-9._%+-]+@(?!users\.noreply\.github\.com)[A-Z0-9.-]+\.[A-Z]{2,}\b' }
    @{ Name = 'GitHub token';        Regex = '\b(gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,})\b' }
    @{ Name = 'private key';         Regex = '-----BEGIN (RSA |EC |OPENSSH )?PRIVATE KEY-----' }
)
if ($user) { $patterns += @{ Name = 'local user name'; Regex = "(?i)\b$([regex]::Escape($user))\b" } }

# Files that will be published: tracked + staged + untracked-but-not-ignored.
$files = & git ls-files --cached --others --exclude-standard
$skipExt = '\.(png|pdf|exe|dll|lib|pdb|zip|ico|bin)$'
$bigHtml = 'docs/handoff/docs/ludoris/ui/Ludoris\.html$'
$hits = @()
# Compiled or archived files are never published: they can carry local paths that a text scan cannot see.
foreach ($f in $files) {
    if ($f -match '\.(exe|dll|lib|pdb|obj|zip|7z|nupkg|msi)$') { $hits += "${f}: binary or archive file" }
}
foreach ($f in $files) {
    if ($f -match $skipExt) { continue }
    if (-not (Test-Path $f)) { continue }
    $isBig = $f -match $bigHtml
    $text = Get-Content -LiteralPath $f -Raw -ErrorAction SilentlyContinue
    if (-not $text) { continue }
    foreach ($p in $patterns) {
        if ($isBig -and $p.Name -eq 'user-profile path') { continue }   # embedded design catalogue; scanned for the user name only
        $m = [regex]::Matches($text, $p.Regex)
        foreach ($x in $m) {
            $value = $x.Value
            if ($value.Length -gt 60) { $value = $value.Substring(0, 60) + '...' }
            $hits += "{0}: {1}: {2}" -f $f, $p.Name, $value
        }
    }
}
if ($hits.Count -gt 0) {
    Write-Host 'Files or patterns that must not be published were found; fix before pushing:' -ForegroundColor Red
    $hits | Select-Object -First 50 | ForEach-Object { Write-Host "  $_" }
    exit 1
}
Write-Host "check-publish: OK ($($files.Count) files scanned)"
exit 0
