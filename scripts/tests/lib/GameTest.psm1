# Shared parts of the in-game checks: put test settings in NeoAI.ini, launch the game
# through scripts\test-game.ps1, talk to the stage ([Debug] Stage, mod\src\stage.cpp), read
# neoai.log, and put everything back.
#
#   Import-Module "$PSScriptRoot\lib\GameTest.psm1" -Force
#   try {
#       Start-GameTest -Settings @{ 'Debug/ShotLog' = 1 }
#       Open-Mission
#       $r = Send-Stage 'list'
#   } finally {
#       Stop-GameTest          # saves, game settings and NeoAI.ini as they were
#   }
$ErrorActionPreference = 'Stop'

$script:Repo = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
. "$script:Repo\scripts\common.ps1"

$script:Session = $null

# Valley of the Dolls unless NEOAI_TEST_MAP names another. It does not have every kind of level
# design (no one-way doors, few double doors), so a change that depends on the layout is also run
# on maps that do.
# Another map is opened as co-op: some (Hospital) otherwise load as free play with no AI.
$script:DefaultMission = if (-not $env:NEOAI_TEST_MAP) { 'RoN_Valley_BarricadedSuspects_Core' }
    elseif ($env:NEOAI_TEST_MAP -match '\?') { $env:NEOAI_TEST_MAP } else { "$($env:NEOAI_TEST_MAP)?game=coop" }

$script:InputIni = Join-Path $env:LOCALAPPDATA 'ReadyOrNot\Saved\Config\Windows\Input.ini'
# The name an interrupted run is restored from.
$script:SavedInput = Join-Path $script:Repo 'backups\Input.ini.before-ui-test'

function Get-TestPaths {
    $mod = Join-Path (Get-GameBinDir) 'NeoAI'
    [pscustomobject]@{
        Repo    = $script:Repo
        Mod     = $mod
        Ini     = Join-Path $mod 'NeoAI.ini'
        Log     = Join-Path $mod 'neoai.log'
        Command = Join-Path $mod 'stage.cmd'
        State   = Join-Path $script:Repo 'backups\test-session.json'
    }
}

# True when a game is already running: the user is playing, so nothing may be launched.
function Test-GameRunning {
    [bool](Get-Process -Name 'ReadyOrNot*' -ErrorAction SilentlyContinue)
}

# The game reads the file every second; a write that collides with that read is tried again.
# PowerShell 5 reports the collision as an IOException or as "Stream was not readable".
function Write-IniLines([string]$Path, $Lines) {
    for ($try = 1; ; $try++) {
        try { Set-Content -LiteralPath $Path -Value $Lines -Encoding ascii -ErrorAction Stop; return }
        catch { if ($try -ge 20) { throw } ; Start-Sleep -Milliseconds 100 }
    }
}

function Set-IniValue {
    param([string]$Path, [string]$Section, [string]$Key, [string]$Value)
    $lines = [System.Collections.Generic.List[string]](Get-Content -LiteralPath $Path)
    $current = ''
    $insertAt = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match '^\s*\[(.+)\]') {
            $current = $Matches[1]
            if ($current -eq $Section) { $insertAt = $i + 1 }
        }
        elseif ($current -eq $Section -and $lines[$i] -match "^\s*$([regex]::Escape($Key))\s*=") {
            $lines[$i] = "$Key=$Value"
            Write-IniLines $Path $lines
            return
        }
    }
    if ($insertAt -lt 0) {
        $lines.Add("[$Section]")
        $lines.Add("$Key=$Value")
    }
    else {
        $lines.Insert($insertAt, "$Key=$Value")
    }
    Write-IniLines $Path $lines
}

# Installs test settings (the repo's NeoAI.ini plus -Settings, 'Section/Key' = value) and
# launches the game. Call Stop-GameTest in a finally block.
function Start-GameTest {
    param([hashtable]$Settings = @{}, [string]$IniBase)
    if (Test-GameRunning) { throw 'Ready or Not is already running (the user is playing). Not launching.' }
    $paths = Get-TestPaths
    if (Test-Path -LiteralPath $paths.State) {
        throw 'A test session is already open. Run scripts\test-game.ps1 -Stop first.'
    }
    if (-not (Test-Path -LiteralPath (Join-Path $paths.Mod 'NeoAI.dll'))) {
        throw 'NeoAI is not installed. Run scripts\install.ps1 first.'
    }
    if (-not $IniBase) { $IniBase = Join-Path $script:Repo 'mod\NeoAI.ini' }

    $backups = Join-Path $script:Repo 'backups'
    New-Item -ItemType Directory -Force $backups | Out-Null
    $iniBackup = Join-Path $backups ((Get-Date -Format 'yyyyMMdd-HHmmss') + '.NeoAI.ini')
    Copy-Item -LiteralPath $paths.Ini $iniBackup -Force

    $script:Session = [pscustomobject]@{
        Paths     = $paths
        IniBackup = $iniBackup
        Launched  = $false
        Sequence  = 0
        Offset    = 0L
        Partial   = ''
        Lines     = [System.Collections.Generic.List[string]]::new()
        Pid       = 0
    }
    try {
        Copy-Item -LiteralPath $IniBase $paths.Ini -Force
        # The suspect tactics move suspects and fire and throw on their own, and the movement
        # and civilian modules change who moves where, how fast and how; company changes their
        # stress and morale, and defiance whether and when they give up: checks of other
        # things run without them unless they ask.
        $all = @{ 'Debug/Stage' = 1; 'Debug/Log' = 1; 'Features/PlayerPenalties' = 0
            'Features/CoverFire' = 0; 'Features/Tactics' = 0; 'Features/Throwables' = 0
            'Features/Movement' = 0; 'Features/Yield' = 0; 'Features/CrouchUnderFire' = 0; 'Features/Civilians' = 0
            'Features/Company' = 0; 'Features/Defiance' = 0 }
        foreach ($name in $Settings.Keys) { $all[$name] = $Settings[$name] }
        foreach ($name in $all.Keys) {
            $section, $key = $name -split '/', 2
            Set-IniValue -Path $paths.Ini -Section $section -Key $key -Value $all[$name]
        }
        Remove-Item -LiteralPath $paths.Command -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $paths.Log -Force -ErrorAction SilentlyContinue
        & "$script:Repo\scripts\test-game.ps1" -Start | Out-Host
        $script:Session.Launched = $true
        $state = Get-Content -LiteralPath $paths.State -Raw | ConvertFrom-Json
        $script:Session.Pid = [int]$state.pid
    }
    catch {
        Stop-GameTest
        throw
    }
}

# Closes the game this session launched and restores saves, game settings and NeoAI.ini.
function Stop-GameTest {
    if (-not $script:Session) { return }
    $paths = $script:Session.Paths
    try {
        if (Test-Path -LiteralPath $paths.State) {
            & "$script:Repo\scripts\test-game.ps1" -Stop | Out-Host
        }
    }
    finally {
        Copy-Item -LiteralPath $script:Session.IniBackup $paths.Ini -Force
        Remove-Item -LiteralPath $script:Session.IniBackup -Force
        Remove-Item -LiteralPath $paths.Command -Force -ErrorAction SilentlyContinue
        Write-Host 'NeoAI.ini restored'
        $script:Session = $null
    }
}

# The player may have bound the member menus to other keys than NeoAI.ini's. A check that
# means those takes the NeoAI_Menu* mappings out of Input.ini for its run, and the mod then
# binds NeoAI.ini's. The file is saved first. Call before launching, and Restore-InputIni in
# a finally block.
function Hide-MemberKeys {
    if (Test-GameRunning) { throw 'Ready or Not is already running (the user is playing). Not launching.' }
    if (Test-Path -LiteralPath $script:SavedInput) {
        throw "$script:SavedInput is left from an earlier run: check Input.ini first."
    }
    New-Item -ItemType Directory -Force (Split-Path $script:SavedInput) | Out-Null
    Copy-Item -LiteralPath $script:InputIni $script:SavedInput
    Write-IniLines $script:InputIni @(Get-Content -LiteralPath $script:InputIni |
            Where-Object { $_ -notmatch 'ActionName="NeoAI_Menu' })
}

# The player's Input.ini as it was. Only with the game closed: it writes the file on exit.
function Restore-InputIni {
    if (-not (Test-Path -LiteralPath $script:SavedInput)) { return }
    Copy-Item -LiteralPath $script:SavedInput $script:InputIni -Force
    Remove-Item -LiteralPath $script:SavedInput -Force
    Write-Host 'Input.ini put back'
}

# The log lines written since the last call. The game keeps the file open for writing.
function Read-NewLog {
    $log = $script:Session.Paths.Log
    if (-not (Test-Path -LiteralPath $log)) { return @() }
    $stream = [System.IO.File]::Open($log, 'Open', 'Read', 'ReadWrite, Delete')
    try {
        if ($stream.Length -lt $script:Session.Offset) { $script:Session.Offset = 0L }
        if ($stream.Length -eq $script:Session.Offset) { return @() }
        [void]$stream.Seek($script:Session.Offset, 'Begin')
        $buffer = New-Object byte[] ($stream.Length - $script:Session.Offset)
        $read = 0
        while ($read -lt $buffer.Length) {
            $n = $stream.Read($buffer, $read, $buffer.Length - $read)
            if ($n -le 0) { break }
            $read += $n
        }
        $script:Session.Offset += $read
    }
    finally { $stream.Dispose() }
    $text = $script:Session.Partial + [System.Text.Encoding]::UTF8.GetString($buffer, 0, $read)
    $parts = $text -split "`n"
    $script:Session.Partial = $parts[-1]
    $new = @($parts | Select-Object -SkipLast 1 | ForEach-Object { $_.TrimEnd("`r") })
    foreach ($line in $new) { $script:Session.Lines.Add($line) }
    return $new
}

# Every line read so far in this session.
# Every line of the game's log so far, one by one: handed over whole, a list is a single
# object to @() and the pipeline, and a search of it finds nothing (no faults, ever).
function Get-SessionLog {
    [void](Read-NewLog)
    return $script:Session.Lines
}

function Test-GameAlive {
    [bool](Get-Process -Id $script:Session.Pid -ErrorAction SilentlyContinue)
}

# Waits for a line matching -Pattern among those not yet read, and returns it.
function Wait-Log {
    param([string]$Pattern, [double]$Seconds = 60, [switch]$FromStart)
    if ($FromStart) {
        $old = $script:Session.Lines | Where-Object { $_ -match $Pattern } | Select-Object -First 1
        if ($old) { return $old }
    }
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        $found = Read-NewLog | Where-Object { $_ -match $Pattern } | Select-Object -First 1
        if ($found) { return $found }
        if (-not (Test-GameAlive)) { throw "The game exited while waiting for '$Pattern'." }
        Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $until)
    throw "Timed out after $Seconds s waiting for '$Pattern' in neoai.log."
}

# Sends one command to the stage and waits for its answer. Returns Ok, Message and Items
# (the 'item' lines that came before the answer).
function Send-Stage {
    param([string]$Command, [double]$Seconds = 60, [switch]$AllowFail)
    $paths = $script:Session.Paths
    $until = (Get-Date).AddSeconds($Seconds)
    while (Test-Path -LiteralPath $paths.Command) {
        if ((Get-Date) -gt $until) { throw 'The stage is not taking commands.' }
        Start-Sleep -Milliseconds 100
    }
    $script:Session.Sequence++
    $sequence = $script:Session.Sequence
    [void](Read-NewLog)
    $start = $script:Session.Lines.Count
    $temporary = "$($paths.Command).tmp"
    Set-Content -LiteralPath $temporary -Value "$sequence $Command" -Encoding ascii
    Move-Item -LiteralPath $temporary $paths.Command -Force

    $answer = "\] stage $sequence (ok|fail) (.*)$"
    do {
        [void](Read-NewLog)
        for ($i = $start; $i -lt $script:Session.Lines.Count; $i++) {
            if ($script:Session.Lines[$i] -match $answer) {
                $ok = $Matches[1] -eq 'ok'
                $message = $Matches[2]
                $items = @($script:Session.Lines | Select-Object -Skip $start |
                    Where-Object { $_ -match "\] stage $sequence item (.*)$" } |
                    ForEach-Object { $_ -replace "^.*\] stage $sequence item ", '' })
                if (-not $ok -and -not $AllowFail) { throw "stage '$Command' failed: $message" }
                return [pscustomobject]@{ Ok = $ok; Message = $message; Items = $items }
            }
        }
        if (-not (Test-GameAlive)) { throw "The game exited during '$Command'." }
        Start-Sleep -Milliseconds 100
    } while ((Get-Date) -lt $until)
    throw "Timed out after $Seconds s waiting for the answer to '$Command'."
}

# 'key=value key=value' as a hashtable.
function ConvertFrom-StageText {
    param([string]$Text)
    $out = @{}
    foreach ($pair in ($Text -split ' ')) {
        $key, $value = $pair -split '=', 2
        if ($null -ne $value) { $out[$key] = $value }
    }
    return $out
}

# From the main menu into a mission, waiting until its characters are there.
function Open-Mission {
    param([string]$Map = $script:DefaultMission, [double]$MenuSeconds = 240, [double]$LoadSeconds = 240)
    [void](Wait-Log -Pattern '\] stage ready' -Seconds $MenuSeconds -FromStart)
    Write-Host "menu up; opening $Map"
    [void](Send-Stage "open map=$Map")
    [void](Wait-Log -Pattern '\] Level .*: \d+ characters' -Seconds $LoadSeconds)
    Start-Sleep -Seconds 8  # let spawning and streaming finish
}

function Get-Characters {
    (Send-Stage 'list').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) }
}

# Keeps a copy of this run's log beside the results.
function Save-SessionLog {
    param([string]$Directory)
    New-Item -ItemType Directory -Force $Directory | Out-Null
    [void](Read-NewLog)
    $to = Join-Path $Directory 'neoai.log'
    Set-Content -LiteralPath $to -Value $script:Session.Lines -Encoding utf8
    return $to
}

Export-ModuleMember -Function Get-TestPaths, Test-GameRunning, Set-IniValue, Start-GameTest, Stop-GameTest,
    Hide-MemberKeys, Restore-InputIni,
    Read-NewLog, Get-SessionLog, Test-GameAlive, Wait-Log, Send-Stage, ConvertFrom-StageText, Open-Mission,
    Get-Characters, Save-SessionLog
