# Launches the game for automated testing without leaving marks on the user's profile.
#   test-game.ps1 -Start [-GameArgs '-nosound']   back up saves and settings, launch, print the PID
#   test-game.ps1 -Stop                           close that process and put the files back
param(
    [switch]$Start,
    [switch]$Stop,
    [string[]]$GameArgs = @()
)

. "$PSScriptRoot\common.ps1"

$saved = "$env:LOCALAPPDATA\ReadyOrNot\Saved"
$folders = 'SaveGames', 'Config'
$backups = Join-Path $RepoRoot 'backups'
$stateFile = Join-Path $backups 'test-session.json'

if ($Start) {
    Assert-GameClosed
    if (Test-Path $stateFile) { throw 'A test session is already open. Run test-game.ps1 -Stop first.' }
    $backup = Join-Path $backups (Get-Date -Format 'yyyyMMdd-HHmmss')
    foreach ($folder in $folders) {
        Copy-Item "$saved\$folder" "$backup\$folder" -Recurse -Force
    }
    $bin = Get-GameBinDir
    $arguments = @('-windowed', '-ResX=1280', '-ResY=720') + $GameArgs
    $game = Start-Process "$bin\ReadyOrNotSteam-Win64-Shipping.exe" -WorkingDirectory $bin -ArgumentList $arguments -PassThru
    @{ pid = $game.Id; started = $game.StartTime.ToString('o'); backup = $backup } |
        ConvertTo-Json | Set-Content $stateFile -Encoding ascii
    "started pid $($game.Id); backup in $backup"
}
elseif ($Stop) {
    if (-not (Test-Path $stateFile)) { 'No test session is open.'; return }
    $state = Get-Content $stateFile -Raw | ConvertFrom-Json

    # Match on start time too, so a recycled PID is never stopped.
    $game = Get-Process -Id $state.pid -ErrorAction SilentlyContinue
    if ($game -and $game.StartTime.ToString('o') -eq $state.started) {
        Stop-Process -Id $game.Id -Force -Confirm:$false
        # A large game can stay in the process list for some seconds after it is killed, and
        # would then pass for another copy below.
        $deadline = (Get-Date).AddSeconds(90)
        while ((Get-Process -Id $state.pid -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) {
            Start-Sleep -Milliseconds 500
        }
        "stopped pid $($state.pid)"
    }

    # Another copy of the game means the user is playing: their files must not be overwritten.
    if (Get-Process -Name 'ReadyOrNot*' -ErrorAction SilentlyContinue) {
        throw "Another game process is running; nothing restored. The backup is in $($state.backup)."
    }
    foreach ($folder in $folders) {
        Copy-Item "$($state.backup)\$folder\*" "$saved\$folder" -Recurse -Force
    }
    Remove-Item $stateFile -Confirm:$false
    'saves and settings restored'
}
else {
    'Use -Start or -Stop.'
}
