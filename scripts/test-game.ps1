# Launches the game for automated testing without leaving marks on the user's profile.
#   test-game.ps1 -Start [-GameArgs '-nosound']   back up saves and settings, launch, print the PID
#   test-game.ps1 -Stop                           close that process and put the files back
#   test-game.ps1 -Check                          say whether a launch would be allowed; launches nothing
# A launch is refused while backups\game-testing-paused exists. The pause is written by itself
# after a GPU or game crash, and only a person should delete it. Runs use low graphics at 60
# frames a second, and are kept at least two minutes apart.
param(
    [switch]$Start,
    [switch]$Stop,
    [switch]$Check,
    [string[]]$GameArgs = @(),
    # -Check only, for scripts\test-guards.ps1: look here instead of at the real files.
    [string]$GuardDir,
    [string]$CrashDir
)

. "$PSScriptRoot\common.ps1"

$saved = "$env:LOCALAPPDATA\ReadyOrNot\Saved"
$folders = 'SaveGames', 'Config'
$backups = Join-Path $RepoRoot 'backups'
$stateFile = Join-Path $backups 'test-session.json'
$cooldownSeconds = 120

$guard = if ($Check -and $GuardDir) { $GuardDir } else { $backups }
$pause = if ($Check -and $GuardDir) { Join-Path $guard 'game-testing-paused' } else { $PauseFile }
$runFile = Join-Path $guard 'last-run.json'
$crashes = if ($Check -and $CrashDir) { $CrashDir } else { "$GameSaved\Crashes" }

function Read-LastRun {
    if (Test-Path -LiteralPath $runFile) { return Get-Content -LiteralPath $runFile -Raw | ConvertFrom-Json }
    [pscustomobject]@{ checkedUntil = $null; stopped = $null }
}

# Pauses all further launches if anything went wrong since the last look.
function Update-Pause {
    param([switch]$Stopped)
    $last = Read-LastRun
    $since = if ($last.checkedUntil) { [datetime]$last.checkedUntil } else {
        (Get-CimInstance Win32_OperatingSystem).LastBootUpTime }
    $now = Get-Date
    $trouble = @(Get-GpuTrouble -Since $since -CrashDir $crashes)
    if ($trouble) {
        New-Item -ItemType Directory -Force $guard | Out-Null
        Set-Content -LiteralPath $pause -Encoding ascii -Value "Paused $($now.ToString('yyyy-MM-dd HH:mm')): $($trouble -join '; ')."
    }
    $last.checkedUntil = $now.ToString('o')
    if ($Stopped) { $last.stopped = $now.ToString('o') }
    New-Item -ItemType Directory -Force $guard | Out-Null
    $last | ConvertTo-Json | Set-Content -LiteralPath $runFile -Encoding ascii
}

function Assert-LaunchAllowed {
    Update-Pause
    if (Test-Path -LiteralPath $pause) {
        throw "Game testing is paused: $((Get-Content -LiteralPath $pause -Raw).Trim()) Only a person should delete $pause."
    }
}

if ($Check) {
    Assert-LaunchAllowed
    'a launch would be allowed'
}
elseif ($Start) {
    Assert-LaunchAllowed
    Assert-GameClosed
    if (Test-Path $stateFile) { throw 'A test session is already open. Run test-game.ps1 -Stop first.' }
    $last = Read-LastRun
    if ($last.stopped) {
        $wait = $cooldownSeconds - ((Get-Date) - [datetime]$last.stopped).TotalSeconds
        if ($wait -gt 0) { "letting the machine rest $([int]$wait) s"; Start-Sleep -Seconds ([int][math]::Ceiling($wait)) }
    }
    $backup = Join-Path $backups (Get-Date -Format 'yyyyMMdd-HHmmss')
    foreach ($folder in $folders) {
        Copy-Item "$saved\$folder" "$backup\$folder" -Recurse -Force
    }
    # The backup above holds the real settings; -Stop puts them back.
    $settings = "$saved\Config\Windows\GameUserSettings.ini"
    if (Test-Path -LiteralPath $settings) { Set-LowGraphics $settings }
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
    Update-Pause -Stopped
    if (Test-Path -LiteralPath $pause) { Get-Content -LiteralPath $pause }
}
else {
    'Use -Start, -Stop or -Check.'
}
