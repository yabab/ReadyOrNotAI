# Firing through cover from what a suspect sensed, in one mission:
#   - a suspect who has just seen the player through a doorway, with the door then shut in
#     their face, sends rounds through it at where the player was;
#   - none does with CoverFire=0;
#   - the practised hold their fire with a friend on the line.
# Cover, chance and reason are read from the log (Debug Trace). Exit 1 on any failure.
# About five minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5
}

$script:pool = [System.Collections.Generic.Queue[int]]::new()
function Get-Suspect {
    while ($script:pool.Count) {
        $id = $script:pool.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -eq '0' -and $state.surrendered -eq '0') { return $id }
    }
    return $null
}
# A suspect with a shut door near: theirs to stand at (mine), and the far side (beyond).
function Get-AtDoor {
    while ($true) {
        $who = Get-Suspect
        if ($null -eq $who) { return $null }
        foreach ($item in (Stage "rooms who=$who").Items) {
            $way = ConvertFrom-StageText $item
            if ([int]$way.door -ge 0 -and $way.open -eq '0') {
                return [pscustomobject]@{ who = $who; door = [int]$way.door; mine = Point $way.mine
                    beyond = Point $way.beyond }
            }
        }
    }
}
# The suspect sees the player through the open door, which then shuts between them.
function Show-ThenShut($At, [int[]]$Also = @()) {
    [void](Stage 'release')
    [void](Stage "park keep=$((@($At.who) + $Also) -join ',')")
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    [void](Stage "teleport who=$($At.who) pos=$(Join-Point $At.mine)")
    [void](Stage "teleport who=player pos=$(Join-Point $At.beyond)")
    [void](Stage "set who=$($At.who) stress=0.8")     # the untrained only spray in a fright
    [void](Stage "refill who=$($At.who)")
    [void](Stage "hold who=$($At.who)")
    [void](Stage "face who=$($At.who) at=player")
    [void](Stage "door id=$($At.door) who=$($At.who) action=open")
    $seen = $false
    foreach ($i in 1..15) {
        Start-Sleep -Milliseconds 200
        $b = Fields "beliefs who=$($At.who) about=player"
        if ([double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.4) { $seen = $true; break }
    }
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    return $seen
}
function Get-Fired($Who) { [int](Fields "state who=$Who").fired }

$out = Join-Path $repo ('out\tests\coverfire-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/CoverFire' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0; 'Features/Placement' = 0; 'Features/Lean' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
        ForEach-Object { $script:pool.Enqueue([int]$_.id) }

    $tried = 0; $through = 0; $shooter = $null; $last = $null
    while ($tried -lt 5 -and $through -lt 2) {
        $at = Get-AtDoor
        if (-not $at) { break }
        $before = Get-Fired $at.who
        if (-not (Show-ThenShut $at)) { Write-Host "  suspect $($at.who) never saw the player"; continue }
        $tried++
        Start-Sleep -Seconds 4
        $rounds = (Get-Fired $at.who) - $before
        Write-Host "  suspect $($at.who): $rounds rounds with the door shut"
        if ($rounds -gt 0) { $through++; $shooter = $at.who; $last = $at }
    }
    Assert-That ($through -ge 1) "a suspect fires through a shut door at where the player was ($through of $tried)"

    if ($last) {
        Set-Setting 'Features' 'CoverFire' 0
        $before = Get-Fired $shooter
        [void](Show-ThenShut $last)
        Start-Sleep -Seconds 4
        Assert-That ((Get-Fired $shooter) -eq $before) 'with CoverFire=0 they do not'
        Set-Setting 'Features' 'CoverFire' 1
    }

    # A friend on their own side of the door, right on the line: the practised hold fire.
    $held = $false; $checked = 0
    while ($checked -lt 3) {
        $at = Get-AtDoor
        if (-not $at) { break }
        if ([int](Fields "mind who=$($at.who)").skill -lt 2) { continue }
        $friend = Get-Suspect
        if ($null -eq $friend) { break }
        $checked++
        $half = @((($at.mine[0] + $at.beyond[0]) / 2), (($at.mine[1] + $at.beyond[1]) / 2), $at.mine[2])
        $near = @((($at.mine[0] + $half[0]) / 2), (($at.mine[1] + $half[1]) / 2), $at.mine[2])
        [void](Stage "teleport who=$friend pos=$(Join-Point $near)")
        [void](Stage "hold who=$friend")
        $before = Get-Fired $at.who
        if (-not (Show-ThenShut $at @($friend))) { continue }
        Start-Sleep -Seconds 4
        $rounds = (Get-Fired $at.who) - $before
        Write-Host "  suspect $($at.who) with $friend on the line: $rounds rounds"
        if ($rounds -eq 0) { $held = $true }
    }
    if ($checked) { Assert-That $held 'a practised suspect holds fire with a friend on the line' }
    else { Write-Host 'skipped: no practised suspect by a shut door' }

    $log = Get-SessionLog
    $log | Where-Object { $_ -match '\] through cover ' } | Select-Object -Last 12 | ForEach-Object { Write-Host "  $_" }
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    Write-Host "log: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}

if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
