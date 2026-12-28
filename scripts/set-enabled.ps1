# Turns the whole mod off, or on again, without uninstalling it. Off, the game loads none of
# NeoAI: its loader (version.dll) is parked inside NeoAI\, where the game does not look.
# Settings, logs and key bindings stay. Running install.ps1 also turns it on again.
# enable-neoai.cmd and disable-neoai.cmd run this on a double-click.
param([Parameter(Mandatory)][ValidateSet('On', 'Off')][string]$State)

. "$PSScriptRoot\common.ps1"
Assert-GameClosed

$bin = Get-GameBinDir
$mod = Join-Path $bin 'NeoAI'
$record = Join-Path $mod 'installed.txt'
if (-not (Test-Path $record)) { throw 'NeoAI is not installed. Run scripts\install.ps1 first.' }

# Another mod may have put its own version.dll there since: leave that one alone.
$loader = Join-Path $bin 'version.dll'
if ((Test-Path $loader) -and
    -not [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($loader)).Contains('NeoAI')) {
    throw "$loader is not NeoAI's. Nothing was changed."
}

# dwmapi.dll loads the UE4SS developer tools, there only after install.ps1 -Ue4ss.
foreach ($name in (Get-Content $record | Where-Object { 'version.dll', 'dwmapi.dll' -contains $_ })) {
    $live = Join-Path $bin $name
    $parked = Join-Path $mod "$name.off"
    if ($State -eq 'Off') {
        if (Test-Path $live) { Move-Item $live $parked -Force }
    } elseif (Test-Path $parked) {
        # Installed again while off: the copy in place is the newer one.
        if (Test-Path $live) { Remove-Item $parked -Force } else { Move-Item $parked $live }
    }
}

if ($State -eq 'Off') {
    'NeoAI is OFF. The game starts as the stock game.'
} else {
    if (-not (Test-Path $loader)) { throw 'version.dll is missing. Run scripts\install.ps1.' }
    'NeoAI is ON.'
    if (Select-String -Path "$mod\NeoAI.ini" -Pattern '^\s*Enabled\s*=\s*0' -Quiet) {
        'But NeoAI.ini says Enabled=0, so it will still change nothing. Set Enabled=1.'
    }
}
