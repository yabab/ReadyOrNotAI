# Removes exactly what install.ps1 recorded.
. "$PSScriptRoot\common.ps1"
Assert-GameClosed

$bin = Get-GameBinDir
$record = Join-Path $bin 'NeoAI\installed.txt'
if (-not (Test-Path $record)) { 'NeoAI is not installed.'; return }

$allowed = 'version.dll', 'dwmapi.dll', 'ue4ss', 'NeoAI'
foreach ($name in (Get-Content $record | Where-Object { $allowed -contains $_ })) {
    $target = Join-Path $bin $name
    if (Test-Path $target) {
        Remove-Item $target -Recurse -Force -Confirm:$false
        "removed $name"
    }
}
