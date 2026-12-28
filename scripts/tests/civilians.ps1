# What civilians do (docs/design-movement-civilians.md), each from what it has seen and heard:
#   1 by temperament, to a shot 15 m off: the freezer stops and looks, the hider and the
#     runner make for somewhere away from it, the complier gets down, the defiant is the
#     game's own; nobody running passes within 3 m of where the shot was;
#   2 a shot 5 m off: the freezer stays where they are and gets down, the runner leaves;
#   3 a gunman 3 m in front aiming: no movement;
#   4 an armed suspect they have not seen or heard: nothing happens;
#   5 you shouting at them: the complier gives up, and nobody runs off meanwhile;
#   6 Civilians=0: the game's civilians;
#   7 a round you really fire is heard.
# A case that cannot be staged fails, and says what was missing. Exit 1 on any failure. About
# eight minutes (an estimate).
param([string[]]$Mission = @('RoN_Valley_BarricadedSuspects_Core', 'RoN_Dealer_BarricadedSuspects_Core',
        'RoN_Gas_BarricadedSuspects_Core'))
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')   # Stage, Fields, Point, Get-Lines and the like
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Fail-Unstaged([string]$What) { Assert-That $false "$What (could not be staged)" }
function Civ($Who) { Fields "civ who=$Who" }
# The seconds in 'age@distance', negative for never.
function Get-Age([string]$Text) { [double](($Text -split '@')[0]) }
function Get-Where($Who) { Point (Fields "status who=$Who").pos }
function Move-To($Who, $P) { [void](Stage "teleport who=$Who pos=$(Join-Point $P)") }

# Positions and states of one civilian over so many seconds.
function Watch-Civilian($Who, [double]$Seconds) {
    $samples = [System.Collections.Generic.List[object]]::new()
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $status = Fields "status who=$Who"
        $civ = Civ $Who
        $samples.Add([pscustomobject]@{ at = Point $status.pos; speed = [double]$status.speed
                cower = $status.cower; tall = [double]$status.tall; state = $civ.state; refuge = $civ.refuge })
        Start-Sleep -Milliseconds 200
    }
    return $samples
}

# The civilians in turn, the longest rested first. reset=1 wipes what one has been through;
# only those who have gone down or given up are out for good.
$script:turns = [System.Collections.Generic.Queue[int]]::new()
function Get-Civilian {
    while ($script:turns.Count) {
        $id = $script:turns.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -eq '0' -and $state.surrendered -eq '0' -and $state.arrested -eq '0') {
            $script:turns.Enqueue($id)
            return $id
        }
    }
    return $null
}
# A civilian made this temperament, with nothing on their mind.
function New-Civilian([string]$Temper) {
    $id = Get-Civilian
    if ($null -eq $id) { return $null }
    [void](Stage 'release')
    [void](Stage "civ who=$id temper=$Temper reset=1")
    return $id
}

# The game puts characters far from you to sleep, and they neither walk nor cower: you go
# near, out of their sight. $false when that could not be done.
function Come-Near($Who) {
    if (-not (Stage "hide who=player from=$Who min=600 max=1500" 120).Ok) { return $false }
    Start-Sleep -Seconds 1
    return (Fields "status who=$Who").relevant -eq '1'
}

# The suspects kept to stage with. A parked character is gone for good, to the stage too, so
# whoever is to make a shot or hold a gun on someone is never parked.
$script:gunmen = @()
function Get-Gunman {
    foreach ($id in $script:gunmen) {
        $state = Fields "state who=$id"
        if ($state.down -eq '0' -and $state.surrendered -eq '0') { return $id }
    }
    return $null
}
# The gunman somewhere $From cannot see them, and held there.
function Hide-Gunman($From) {
    $gunman = Get-Gunman
    if ($null -eq $gunman) { return $false }
    foreach ($range in @(@(1500, 3000), @(800, 1500))) {
        if ((Stage "hide who=$gunman from=$From min=$($range[0]) max=$($range[1])" 120).Ok) { return $true }
    }
    return $false
}
# A shot heard `$Away` cm to one side of them, made by a suspect who is nowhere near: as a
# round of theirs is heard (check 7 fires a real one). Nothing when it could not be made.
function Send-Shot($Civ, [double]$Away) {
    $at = Get-Where $Civ
    $bang = @(($at[0] + $Away), $at[1], $at[2])
    $made = Stage "shot who=$(Get-Gunman) pos=$(Join-Point $bang)"
    if (-not $made.Ok) { return $null }
    return , $bang
}
# What they know once they have heard it, waited for rather than looked for once.
function Wait-Heard($Who) {
    $until = (Get-Date).AddSeconds(4)
    do {
        Start-Sleep -Milliseconds 200
        $civ = Civ $Who
    } while ((Get-Age $civ.gunfire) -lt 0 -and (Get-Date) -lt $until)
    if ((Get-Age $civ.gunfire) -ge 0) {
        Start-Sleep -Milliseconds 400  # and have made up their mind
        $civ = Civ $Who
    }
    return $civ
}

$out = Join-Path $repo ('out\tests\civilians-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Civilians' = 1; 'Features/Movement' = 1; 'Features/SurpriseSurrender' = 0
        'Debug/Trace' = 1 }
    # The mission with the most civilians of those listed.
    $best = $null; $most = 0
    foreach ($name in $Mission) {
        Open-Mission $name
        $count = @(Get-Characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' }).Count
        Write-Host "$name has $count civilians"
        if ($count -gt $most) { $most = $count; $best = $name }
        if ($count -ge 6) { break }
    }
    if (-not $best) { throw 'no civilians in any of the missions given (use -Mission)' }
    if ($best -ne $name) { Open-Mission $best }

    [void](Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    $civilians = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    $officers = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($civilians.Count -ge 3 -and $suspects.Count -ge 1) `
        "characters to use ($($civilians.Count) civilians, $($suspects.Count) armed suspects)"
    foreach ($id in $civilians) { $script:turns.Enqueue($id) }
    $base = Get-Where 'player'
    $arrested = $false
    $script:gunmen = @($suspects | Select-Object -First 3)
    # The other suspects out of the way; officers stay where they are.
    $keep = @($civilians) + $script:gunmen + @($officers)
    [void](Stage "park keep=$($keep -join ',')")
    [void](Stage 'navsample count=600 radius=7000' 120)

    # ---- 4 first, before any noise: what is not sensed does nothing --------------------
    $done = $false; $why = 'no civilian left'
    foreach ($try in 1..4) {
        $who = Get-Civilian
        if ($null -eq $who) { break }
        [void](Stage 'release')
        if (-not (Hide-Gunman $who)) { $why = 'the gunman could not be hidden from them'; continue }
        [void](Stage "civ who=$who reset=1")
        $start = Get-Where $who
        $samples = Watch-Civilian $who 3
        $civ = Civ $who
        # Seen or heard after all (they walked, or somebody fired): not this case.
        if ((Get-Age $civ.gunman) -ge 0 -or (Get-Age $civ.gunfire) -ge 0) { $why = 'they saw or heard something'; continue }
        $states = @($samples | ForEach-Object { $_.state } | Select-Object -Unique)
        # Seeing an officer is allowed to make them watch; nothing else may.
        $other = @($states | Where-Object { $_ -notin 'stock', 'watch' })
        $moved = Gap $start $samples[$samples.Count - 1].at
        Assert-That ($other.Count -eq 0) ("4: an unseen, unheard gunman changes nothing ({0}, moved {1:0} cm)" -f ($states -join ','), $moved)
        $done = $true
        break
    }
    if (-not $done) { Fail-Unstaged "4: an unseen, unheard gunman: $why" }
    [void](Stage 'release')

    # ---- 3: a gunman in front of them --------------------------------------------------
    $done = $false; $why = 'no civilian left'
    foreach ($try in 1..4) {
        $who = New-Civilian 'runner'
        if ($null -eq $who) { break }
        $gunman = Get-Gunman
        if ($null -eq $gunman) { $why = 'no suspect left standing'; break }
        # 3 m apart with nothing between them.
        $placed = Stage "place shooter=$gunman target=$who dist=300 covermin=0.95 seed=$try" 120
        if (-not $placed.Ok) { $why = $placed.Message; continue }
        [void](Stage 'release')   # the civilian free to do as they will,
        [void](Stage "hold who=$gunman on=1")   # the gunman not to wander off
        [void](Stage "civ who=$who reset=1")
        [void](Stage "face who=$gunman at=$who")
        [void](Stage "face who=$who at=$gunman")
        [void](Stage "aim who=$gunman seconds=20")
        $civ = $null
        foreach ($poll in 1..10) {
            Start-Sleep -Milliseconds 300
            $civ = Civ $who
            if ((Get-Age $civ.gunman) -ge 0) { break }
            [void](Stage "face who=$who at=$gunman")
        }
        if ((Get-Age $civ.gunman) -lt 0) { $why = 'the civilian never saw the gunman, face to face at 3 m'; continue }
        $start = Get-Where $who
        $samples = Watch-Civilian $who 3
        $moved = Gap $start $samples[$samples.Count - 1].at
        $state = $samples[$samples.Count - 1].state
        # A gunman who walks out of reach despite being held is a different case.
        $apart = Gap (Get-Where $gunman) (Get-Where $who)
        if ($apart -gt 380) { $why = 'the gunman walked off ({0:0} cm)' -f $apart; continue }
        Assert-That ($state -eq 'freeze' -and $moved -lt 60) ("3: a gun on them, they freeze ({0}, moved {1:0} cm)" -f $state, $moved)
        $done = $true
        break
    }
    if (-not $done) { Fail-Unstaged "3: a gun on them: $why" }
    [void](Stage 'release')

    # ---- 1: a shot far off, by temperament ---------------------------------------------
    # Hearing places a shot only roughly: believed within 10 m it counts as close.
    $far = @{ complier = 'cower'; freezer = 'alert'; hider = 'hide'; runner = 'flee'; defiant = 'stock' }
    $close = @{ complier = 'cower'; freezer = 'cower'; hider = 'hide'; runner = 'flee'; defiant = 'stock' }
    foreach ($temper in 'complier', 'freezer', 'hider', 'runner', 'defiant') {
        $done = $false; $why = 'no civilian left'
        foreach ($try in 1..3) {
            $who = New-Civilian $temper
            if ($null -eq $who) { break }
            if (-not (Come-Near $who)) { $why = 'you could not get near enough to wake them'; continue }
            if (-not (Hide-Gunman $who)) { $why = 'the gunman could not be hidden from them'; continue }
            [void](Stage "civ who=$who reset=1")
            [void](Stage "set who=$who stress=0.1")
            $start = Get-Where $who
            $bang = Send-Shot $who 1500
            if (-not $bang) { $why = 'the shot could not be made'; break }
            $civ = Wait-Heard $who
            if ((Get-Age $civ.gunfire) -lt 0) {
                $slow = Get-Slow   # a crawling game has not got there yet
                Assert-That $false "1: the $temper hears a shot 15 m off$(if ($slow) { " (could not be measured: $slow)" })"
                $done = $true
                break
            }
            if ((Get-Age $civ.gunman) -ge 0) { $why = 'they saw the gunman after all'; continue }
            $believed = [double](($civ.gunfire -split '@')[1])
            $expect = if ($believed -lt 1000) { $close[$temper] } else { $far[$temper] }
            $goes = $temper -in 'runner', 'hider' -and $civ.state -eq $expect
            if ($goes) {
                $samples = Watch-Civilian $who 8
                if ($samples[$samples.Count - 1].refuge -eq 'nowhere') { $why = 'no refuge to be found from there'; continue }
            }
            Assert-That ($civ.state -eq $expect) "1: $temper, a shot 15 m off (believed $believed cm): $($civ.state) (expected $expect)"
            if ($goes) {
                $nearest = ($samples | ForEach-Object { Gap $_.at $bang } | Measure-Object -Minimum).Minimum
                $end = $samples[$samples.Count - 1]
                $went = Gap $start $end.at
                Assert-That ($went -gt 50) ("1: the {0} goes somewhere ({1:0} cm, {2})" -f $temper, $went, $end.refuge)
                Assert-That ($nearest -ge 300) ("1: the {0} never passes within 3 m of the shot (nearest {1:0} cm)" -f $temper, $nearest)
            }
            $done = $true
            break
        }
        if (-not $done) { Fail-Unstaged "1: the ${temper}: $why" }
        [void](Stage 'release')
    }

    # ---- 2: a shot close by ------------------------------------------------------------
    foreach ($temper in 'freezer', 'runner') {
        $done = $false; $why = 'no civilian left'
        foreach ($try in 1..3) {
            $who = New-Civilian $temper
            if ($null -eq $who) { break }
            if (-not (Come-Near $who)) { $why = 'you could not get near enough to wake them'; continue }
            if (-not (Hide-Gunman $who)) { $why = 'the gunman could not be hidden from them'; continue }
            [void](Stage "civ who=$who reset=1")
            [void](Stage "set who=$who stress=0.1")
            Start-Sleep -Milliseconds 500
            $start = Get-Where $who
            if (-not (Send-Shot $who 500)) { $why = 'the shot could not be made'; break }
            $samples = Watch-Civilian $who 4
            $civ = Civ $who
            if ((Get-Age $civ.gunfire) -lt 0) {
                $slow = Get-Slow
                Assert-That $false "2: the $temper hears a shot 5 m off$(if ($slow) { " (could not be measured: $slow)" })"
                $done = $true
                break
            }
            $moved = Gap $start $samples[$samples.Count - 1].at
            if ($temper -eq 'freezer') {
                # Seen to be down: the game's cowering montage on them, not only a flag.
                $down = @($samples | Where-Object { $_.cower -eq '1' }).Count
                $lowest = ($samples | Measure-Object -Property tall -Minimum).Minimum
                Assert-That ($moved -lt 60 -and $down -gt 0) ("2: the freezer stays and cowers (moved {0:0} cm, cowering in {1} samples, height down to {2:0} from {3:0} cm)" -f $moved, $down, $lowest, $samples[0].tall)
            }
            else {
                if ($samples[$samples.Count - 1].refuge -eq 'nowhere') { $why = 'the runner found nowhere to run to'; continue }
                $ran = @($samples | Where-Object { $_.speed -gt 50 }).Count
                Assert-That ($ran -gt 0) "2: the runner moves (speeds over 50 in $ran samples)"
            }
            $done = $true
            break
        }
        if (-not $done) { Fail-Unstaged "2: the ${temper}: $why" }
        [void](Stage 'release')
    }

    # ---- 5: you shout at them ----------------------------------------------------------
    foreach ($temper in 'complier', 'freezer', 'hider', 'runner') {
        $taken = $false; $gave = $false; $why = 'no civilian left'; $at = $null
        foreach ($try in 1..4) {
            $who = New-Civilian $temper
            if ($null -eq $who) { break }
            # 2.5 m in front of them with nothing between: the game's shout only reaches
            # someone you can see.
            $placed = Stage "place shooter=player target=$who dist=250 covermin=0.95 seed=$(10 + $try)" 120
            if (-not $placed.Ok) { $why = $placed.Message; continue }
            [void](Stage 'release')
            [void](Stage "civ who=$who reset=1")
            [void](Stage "face who=$who at=player")
            $at = Get-Where $who
            foreach ($shout in 1..8) {
                [void](Stage "face who=player at=$who")
                [void](Stage 'yell who=player')
                Start-Sleep -Seconds 2
                if ((Get-Age (Civ $who).shout) -ge 0) { $taken = $true }
                if ((Fields "state who=$who").surrendered -eq '1') { $gave = $true; $taken = $true; break }
                if (-not $taken -and $shout -ge 3) { break }   # not reaching them from here
            }
            if ($taken) { break }
            $why = 'no shout of yours registered with them'
        }
        if (-not $taken) { Fail-Unstaged "5: shouting at the ${temper}: $why"; Move-To 'player' $base; continue }
        $fled = (Gap $at (Get-Where $who)) -gt 250
        if ($temper -eq 'complier') { Assert-That $gave "5: the complier gives up when shouted at" }
        else { Write-Host "info 5: $temper gave up: $gave" }
        Assert-That (-not $fled) "5: the $temper does not run off while you are on them"
        if ($gave -and -not $arrested) {
            if (-not $officers.Count) { Fail-Unstaged '5: your officers restrain them: there are none' }
            else {
                # The officers to where you stand, 2.5 m from the civilian: from the start
                # of the mission the way there can be longer than the wait.
                $mine = Get-Where 'player'
                $theirs = Get-Where $who
                $length = [math]::Max((Gap $mine $theirs), 1)
                $across = @((-($theirs[1] - $mine[1]) / $length), (($theirs[0] - $mine[0]) / $length))
                $k = 0
                foreach ($officer in $officers) {
                    $offset = 70 * ($k - ($officers.Count - 1) / 2.0)
                    Move-To $officer @(($mine[0] + $across[0] * $offset), ($mine[1] + $across[1] * $offset), $mine[2])
                    $k++
                }
                Move-To 'player' $base
                # Nobody armed in sight of this: the officers would see to them first.
                foreach ($gunman in $script:gunmen) {
                    if ((Fields "state who=$gunman").down -ne '0') { continue }
                    if (-not (Stage "hide who=$gunman from=$who min=2500 max=4000" 120).Ok) {
                        [void](Stage "hide who=$gunman from=$who min=1500 max=2500" 120)
                    }
                }
                Start-Sleep -Seconds 1
                [void](Stage "order kind=restrain target=$who")
                $until = (Get-Date).AddSeconds(60)
                while ((Get-Date) -lt $until -and (Fields "state who=$who").arrested -ne '1') { Start-Sleep -Seconds 2 }
                $done = (Fields "state who=$who").arrested -eq '1'
                if ($done) { $arrested = $true }
                Assert-That $done '5: and your officers restrain them as before (within 60 s, from 2.5 m)'
            }
        }
        Move-To 'player' $base
    }

    # ---- 7: a round really fired -------------------------------------------------------
    $done = $false; $why = 'no civilian left'
    foreach ($try in 1..3) {
        $who = New-Civilian 'complier'
        if ($null -eq $who) { break }
        # Near enough that there is no question of range.
        $placed = Stage "place shooter=player target=$who dist=600 covermin=0.5 seed=$(30 + $try)" 120
        if (-not $placed.Ok) { $why = $placed.Message; continue }
        [void](Stage 'release')
        [void](Stage "civ who=$who reset=1")
        # Into the air: the round is for hearing, not for them.
        $me = (Fields 'state who=player').pos
        [void](Stage "face who=player pos=$me pitch=80")
        Start-Sleep -Milliseconds 300
        $pulled = Stage 'trigger secs=0.05' 30
        if (-not $pulled.Ok -or $pulled.Message -notmatch 'rounds=[1-9]') { $why = "no round left your gun ($($pulled.Message))"; break }
        $civ = Wait-Heard $who
        Assert-That ((Get-Age $civ.gunfire) -ge 0) "7: a shot you really fire is heard (gunfire $($civ.gunfire))"
        $done = $true
        break
    }
    if (-not $done) { Fail-Unstaged "7: a shot you fire is heard: $why" }
    Move-To 'player' $base

    # ---- 6: switched off ---------------------------------------------------------------
    Set-Setting 'Features' 'Civilians' 0
    $who = Get-Civilian
    if ($null -eq $who) { Fail-Unstaged '6: Civilians=0: no civilian left' }
    else {
        [void](Stage 'release')
        [void](Come-Near $who)
        [void](Stage "civ who=$who temper=runner reset=1")
        $from = Get-LogMark
        if (-not (Send-Shot $who 500)) { Fail-Unstaged '6: Civilians=0: the shot could not be made' }
        else {
            $samples = Watch-Civilian $who 3
            $lines = @(Get-Lines $from 'civilian .*(->|the game weighs|refuge)')
            $states = @($samples | ForEach-Object { $_.state } | Select-Object -Unique)
            Assert-That ($states.Count -eq 1 -and $states[0] -eq 'stock' -and $lines.Count -eq 0) `
                "6: with Civilians=0 nothing is done to them ($($states -join ','), $($lines.Count) log lines)"
        }
    }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
