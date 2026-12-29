# GAME_INSIGHT_PLAN WP5, the part that needs no rights: which of the providers the detailed trace could use are
# registered on this PC, and which events their manifests declare. It only reads Windows' provider list; it starts no
# trace session and changes nothing. The elevated part (opening sessions, event rates) is tools\elevated-probes.ps1.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\probe-trace-providers.ps1 [-Out <file>]
[CmdletBinding()]
param([string]$Out)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$providers = @(
    'Microsoft-Windows-DxgKrnl',
    'Microsoft-Windows-Kernel-Process',
    'Microsoft-Windows-Kernel-File',
    'Microsoft-Windows-Kernel-Memory',
    'Microsoft-Windows-Direct3D11',
    'Microsoft-Windows-Direct3D12',
    'Microsoft-Windows-DXGI'
)
# Events whose names suggest what WP5 wants to know.
$interesting = 'Image|Pag|Evict|Residency|Memory|Shader|Pipeline|State|Create|Thread|Name'

$lines = New-Object System.Collections.Generic.List[string]
function Add-Line([string]$text) { $lines.Add($text); Write-Host $text }

Add-Line '## Providers registered on this PC (no trace session was started)'
foreach ($name in $providers) {
    Add-Line ''
    Add-Line "### $name"
    $provider = $null
    try { $provider = Get-WinEvent -ListProvider $name -ErrorAction Stop } catch { Add-Line "- not registered or not readable: $($_.Exception.Message)"; continue }
    Add-Line "- GUID: $($provider.Id)"
    $keywords = @($provider.Keywords | Where-Object { $_.Name })
    if ($keywords.Count -gt 0) {
        Add-Line ('- keywords: ' + (($keywords | ForEach-Object { '{0} (0x{1:X})' -f $_.Name, $_.Value }) -join ', '))
    }
    $events = @()
    try { $events = @($provider.Events) } catch { Add-Line "- the manifest's events could not be read: $($_.Exception.Message)" }
    Add-Line "- events declared: $($events.Count)"
    $matching = @($events | Where-Object { $_.Template -and (("$($_.Opcode.DisplayName) $($_.Task.DisplayName)") -match $interesting) } | Select-Object -First 40)
    foreach ($e in $matching) {
        $fields = @([regex]::Matches($e.Template, '<data name="([^"]+)"') | ForEach-Object { $_.Groups[1].Value })
        Add-Line ('  - {0} v{1} {2} {3}: {4}' -f $e.Id, $e.Version, $e.Task.DisplayName, $e.Opcode.DisplayName, ($fields -join ', '))
    }
}
if ($Out) {
    Set-Content -Path $Out -Value ($lines -join "`n") -Encoding UTF8
    Write-Host "Wrote $Out"
}
