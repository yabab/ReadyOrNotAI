# How AI move (docs/design-movement-civilians.md):
#   1 a suspect walking with no target never tops your sprint, and with the gun up on
#     someone never tops your walk; and the speed multiplier NeoAI writes does slow them
#     (the game's own gaits are mostly under the limits, which then prove nothing alone);
#   2 a calm civilian ordered to walk stays at a stroll, and the master switch gives the
#     game's speeds back;
#   3 an AI under fire is down within half a second and no faster than a crouch, and up
#     again once it is quiet;
#   4 an officer left standing in a doorway steps out of it;
#   5 you walking at an officer: they are out of your way before you reach them;
#   6 an officer ordered across your line of fire does not step into it;
#   7 someone who has given up is never moved, crouched or slowed;
#   8 no AI shot is taken while running (from the shot log).
# Checks 4 to 6 are staged on open floor and at a door of the mission. A case that cannot be
# staged fails, and says what was missing: nobody who would not walk passes a limit on speed.
# Exit 1 on any failure. About seven minutes (an estimate).
param([string]$Mission = 'RoN_Valley_BarricadedSuspects_Core')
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
# For what is timed: a failure while the game crawls is not one of the mod's.
function Assert-Timed([bool]$Condition, [string]$What) {
    $slow = if ($Condition) { $null } else { Get-Slow }
    if ($slow) { Assert-That $false "$What (could not be measured: $slow)" }
    else { Assert-That $Condition $What }
}
function Get-Pace($Who) { Fields "pace who=$Who" }
function Get-Status($Who) { Fields "status who=$Who" }
function Move-To($Who, $P) { [void](Stage "teleport who=$Who pos=$(Join-Point $P)") }
function Set-Alone([int[]]$Keep) { [void](Stage "park keep=$($Keep -join ',')") }
function Get-Cast {
    $all = @(Get-Characters)
    [pscustomobject]@{
        officers  = @($all | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
        suspects  = @($all | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
                ForEach-Object { [int]$_.id })
        civilians = @($all | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    }
}

# Samples a walking character's pace for so long. Each sample: speed, cap, mult, base.
function Watch-Walk($Who, [double]$Seconds, [double]$Min = 1200, [double]$Max = 2500) {
    $walk = Stage "walk who=$Who min=$Min max=$Max"
    if (-not $walk.Ok) { return $null }
    $samples = [System.Collections.Generic.List[object]]::new()
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $p = Get-Pace $Who
        $samples.Add([pscustomobject]@{ speed = [double]$p.speed; cap = [double]$p.cap; mult = [double]$p.mult
                base = [double]$p.base; t = (Get-Date) })
        Start-Sleep -Milliseconds 100
    }
    return $samples
}
# The speed a walk comes to. The game eases a character to a new speed once a second, over
# several seconds, so the last 2.5 s are waited for to agree; nothing when they never do.
function Get-Settled($Who, [double]$Seconds = 14) {
    $walk = Stage "walk who=$Who min=1500 max=3000"
    if (-not $walk.Ok) { return $null }
    $samples = [System.Collections.Generic.List[object]]::new()
    $began = Get-Date
    while (((Get-Date) - $began).TotalSeconds -lt $Seconds) {
        $samples.Add([pscustomobject]@{ speed = [double](Get-Pace $Who).speed; t = (Get-Date) })
        $last = $samples[$samples.Count - 1].t
        if (($last - $began).TotalSeconds -ge 4) {
            $range = $samples | Where-Object { $_.t -ge $last.AddSeconds(-2.5) } |
                Measure-Object -Property speed -Minimum -Maximum
            if ($range.Minimum -gt 10 -and $range.Maximum - $range.Minimum -le [math]::Max(4, 0.04 * $range.Maximum)) {
                return [math]::Round(($range.Maximum + $range.Minimum) / 2)
            }
        }
        Start-Sleep -Milliseconds 200
    }
    return $null
}
# The top speed once they have had two seconds to get going or to slow down.
function Top-Speed($Samples) {
    if (-not $Samples) { return $null }
    $from = $Samples[0].t.AddSeconds(2)
    return ($Samples | Where-Object { $_.t -ge $from } | Measure-Object -Property speed -Maximum).Maximum
}
# Walks the first of $Ids who gets going at all, two tries each: somebody standing still
# keeps to any limit on speed, so that proves nothing. Nothing when none of them moves.
function Watch-Walker([int[]]$Ids, [double]$Seconds, [double]$Min = 1200, [double]$Max = 2500) {
    foreach ($id in $Ids) {
        foreach ($try in 1..2) {
            $samples = Watch-Walk $id $Seconds $Min $Max
            $top = Top-Speed $samples
            if ($top -gt 50) { return [pscustomobject]@{ who = $id; samples = $samples; top = $top } }
        }
    }
    return $null
}

$out = Join-Path $repo ('out\tests\movement-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Movement' = 1; 'Features/Yield' = 1; 'Features/CrouchUnderFire' = 1
        'Features/SurpriseSurrender' = 0; 'Debug/Trace' = 1; 'Debug/ShotLog' = 1 }
    Open-Mission $Mission
    [void](Stage 'god on=1')
    $here = Get-Cast
    $suspects = $here.suspects
    Assert-That ($suspects.Count -ge 6 -and $here.officers.Count -ge 1) `
        "characters to use ($($suspects.Count) armed suspects, $($here.officers.Count) SWAT, $($here.civilians.Count) civilians)"
    [void](Stage 'navsample count=600 radius=7000' 120)
    $clock = Measure-Clock
    Write-Host ('info the game runs at {0:0} frames a second, {1:0.00} times real time' -f $clock.fps, $clock.rate)

    $probe = Get-Pace $suspects[0]
    Assert-That ([double]$probe.base -gt 0) "speeds can be read (base $($probe.base), gait $($probe.gait) cm/s)"

    # The subjects of checks 1, 2, 3 and 7 alone: nobody to shoot at them or be shot. Spares
    # for each, as not everybody will walk when told.
    $walkers = @($suspects | Select-Object -First 6)
    $calm = @($here.civilians | Select-Object -First 3)
    Set-Alone ($walkers + $calm)

    # ---- 1: a suspect walking ----------------------------------------------------------
    $walk = Watch-Walker $walkers[0..1] 6
    if (-not $walk) { Fail-Unstaged '1: a suspect walking with no target: nobody walked' }
    else {
        Assert-Timed ($walk.top -le 431) "1: no target, never above your sprint (top $($walk.top) cm/s)"
        # What every limit rests on, shown directly: two walks from the same spot.
        $from = Point (Get-Status $walk.who).pos
        $speeds = foreach ($mult in -1, 0.5) {
            $steady = $null
            foreach ($try in 1..4) {   # a way with many corners never settles: another one
                Move-To $walk.who $from
                Start-Sleep -Milliseconds 500
                [void](Stage "pace who=$($walk.who) mult=$mult")
                $steady = Get-Settled $walk.who
                if ($steady) { break }
            }
            if ($steady) { $steady } else { 0 }
        }
        [void](Stage "pace who=$($walk.who) mult=-1")
        if ($speeds[0] -le 50 -or $speeds[1] -le 10) {
            $slow = Get-Slow
            Fail-Unstaged "1: the multiplier slows them: no steady speed to compare ($($speeds -join ', ') cm/s$(if ($slow) { "; $slow" }))"
        }
        else {
            Assert-Timed ($speeds[1] -le 0.65 * $speeds[0]) "1: NeoAI's multiplier slows them (at 0.5: $($speeds[1]) of $($speeds[0]) cm/s)"
        }
        [void](Stage "aim who=$($walk.who) seconds=20")
        $up = Watch-Walker @($walk.who) 6
        if (-not $up) { Fail-Unstaged '1: walking with the gun up: they did not walk again' }
        else {
            $held = @($up.samples | Where-Object { $_.cap -gt 0 -and $_.cap -le 241 }).Count
            Assert-Timed ($held -gt 0 -and $up.top -le 255) "1: gun up, never above your walk (top $($up.top) cm/s, $held samples held to 240)"
        }
    }

    # ---- 2: a calm civilian ------------------------------------------------------------
    $walk = if ($calm.Count) { Watch-Walker $calm 6 800 2000 } else { $null }
    if (-not $walk) { Fail-Unstaged "2: a calm civilian strolls: nobody of $($calm.Count) civilians walked" }
    else {
        Assert-Timed ($walk.top -le 185) "2: a calm civilian strolls (top $($walk.top) cm/s)"
        [void](Stage 'master on=0')
        Start-Sleep -Seconds 1
        $p = Get-Pace $walk.who
        Assert-That ([math]::Abs([double]$p.mult - [double]$p.base) -lt 0.002 -and [double]$p.cap -eq 0) `
            "2: master off gives the game's speed back (multiplier $($p.mult), the game's $($p.base))"
        [void](Stage 'master on=1')
    }

    # ---- 3: under fire -----------------------------------------------------------------
    # Only what can be seen: a suspect's animations have no crouch, so none is marked down.
    # (Your officers, who crouch, are asked further on.)
    $who = $walkers[2]
    [void](Stage "set who=$who suppression=0.8")
    Start-Sleep -Milliseconds 800
    $p = Get-Pace $who
    Assert-That ($p.down -eq '0') "3: a suspect under fire is not marked as down, having no crouch to show (down $($p.down))"
    [void](Stage "set who=$who suppression=0")

    # A civilian cowers, as the game's own do.
    $who = if ($calm.Count) { $calm[0] } else { $null }
    if ($null -eq $who) { Fail-Unstaged '3: a civilian under fire cowers: there are none' }
    else {
        [void](Stage "hold who=$who on=1")   # the montage is for someone standing still
        Start-Sleep -Seconds 1
        $standing = [double](Get-Status $who).tall
        [void](Stage "set who=$who suppression=0.8")
        Start-Sleep -Milliseconds 1500
        $state = Get-Status $who
        $p = Get-Pace $who
        $got = $p.down -eq '1' -and $state.cower -eq '1'
        Assert-Timed $got `
            "3: a civilian under fire cowers (down $($p.down), montage $($state.cower), height $($state.tall) from $standing cm)"
        [void](Stage "set who=$who suppression=0")
        Start-Sleep -Seconds 4
        if (-not $got) { Fail-Unstaged '3: and is up again once it is quiet: they never got down' }
        else { Assert-Timed ((Get-Pace $who).down -eq '0' -and (Get-Status $who).cower -eq '0') '3: and is up again once it is quiet' }
    }
    [void](Stage 'release')

    # ---- 7: given up -------------------------------------------------------------------
    $who = $walkers[5]
    [void](Stage "surrender who=$who")
    Start-Sleep -Seconds 2
    if ((Fields "state who=$who").surrendered -ne '1') { Fail-Unstaged '7: someone who gave up is left alone: they did not give up' }
    else {
        # The game walks some of them on after they give up: waited out, then watched.
        $until = (Get-Date).AddSeconds(8)
        while ((Get-Date) -lt $until -and [double](Get-Status $who).speed -ge 5) { Start-Sleep -Milliseconds 500 }
        $name = Get-Name $who
        $before = Get-Status $who
        $from = Get-LogMark
        [void](Stage "set who=$who suppression=0.9")
        Start-Sleep -Seconds 2
        $p = Get-Pace $who
        $drift = Gap (Point $before.pos) (Point (Get-Status $who).pos)
        $orders = @(Get-Lines $from "(movement: |TACTICS |civilian )$name\b").Count
        Assert-That ($p.down -eq '0' -and [double]$p.cap -eq 0 -and $orders -eq 0) `
            ("7: someone who gave up is left alone (down by NeoAI {0}, cap {1}, {2} NeoAI orders; the game moved them {3:0} cm)" -f $p.down, $p.cap, $orders, $drift)
    }
    [void](Stage 'release')

    # ---- the mission again: a fight, then your officers --------------------------------
    Open-Mission $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $here = Get-Cast

    $base = Point (Get-Status 'player').pos
    # Doors for check 4, found before anyone is moved or parked.
    $doors = [System.Collections.Generic.List[object]]::new()
    $seen = @{}
    foreach ($id in @($here.officers) + @($here.suspects)) {
        foreach ($item in (Stage "rooms who=$id").Items) {
            $way = ConvertFrom-StageText $item
            if ([int]$way.door -lt 0 -or $seen[$way.door]) { continue }
            $seen[$way.door] = $true
            $doors.Add([pscustomobject]@{ id = [int]$way.door; mid = Point $way.mid; mine = Point $way.mine })
        }
        if ($doors.Count -ge 5) { break }
    }

    # ---- 8: running and shooting (before anyone is parked) -------------------
    $mark = Get-LogMark
    foreach ($id in @($here.suspects | Select-Object -First 3)) {
        # Face to face, a moment to shoot it out, then moving while they do.
        $placed = Stage "place shooter=$id target=player dist=700 covermin=0.8 seed=$id" 120
        if (-not $placed.Ok) { continue }
        Start-Sleep -Seconds 4
        foreach ($again in 1..3) {
            [void](Stage "walk who=$id min=300 max=1200")
            Start-Sleep -Seconds 4
        }
    }
    [void](Stage 'release')
    $rounds = @(Get-Lines $mark 'shot-record \{' | ForEach-Object {
            if ($_ -match '"shrole":"(\w+)".*"speed":([\d.]+)') {
                if ($Matches[1] -ne 'player') { [double]$Matches[2] }
            }
        })
    if ($rounds.Count -lt 5) { Fail-Unstaged "8: nobody shoots running: only $($rounds.Count) AI rounds were fired" }
    else {
        $top = ($rounds | Measure-Object -Maximum).Maximum
        Assert-That ($top -le 265) "8: nobody shot while running ($($rounds.Count) rounds, fastest shooter $top cm/s)"
    }

    $officers = (Get-Cast).officers
    if (-not $officers.Count) { throw 'no SWAT left after the fight' }
    Set-Alone $officers

    # ---- 3 again: your officers under fire crouch --------------------------------------
    $officer = $officers[0]
    Move-To 'player' $base
    [void](Stage "hold who=$officer on=1")
    Start-Sleep -Seconds 1
    $standing = [double](Get-Status $officer).tall
    [void](Stage "set who=$officer suppression=0.8")
    Start-Sleep -Milliseconds 700
    $state = Get-Status $officer
    $got = $state.crouch -eq '1' -and $standing - [double]$state.tall -ge 25
    Assert-Timed $got "3: your officer is seen to get down under fire (height $($state.tall) from $standing cm)"
    [void](Stage "hold who=$officer on=0")
    $samples = Watch-Walk $officer 5
    $top = Top-Speed $samples
    if ($top -gt 20) {
        Assert-Timed ($top -le 230) "3: no faster than a crouch while down (top $top cm/s)"
    }
    else { Fail-Unstaged '3: no faster than a crouch: the officer under fire did not walk' }
    [void](Stage "set who=$officer suppression=0")
    Start-Sleep -Seconds 4
    $state = Get-Status $officer
    if (-not $got) { Fail-Unstaged '3: up again once it is quiet: the officer never got down' }
    else { Assert-Timed ($state.crouch -eq '0') "3: up again once it is quiet (height $($state.tall) cm)" }
    [void](Stage 'release')

    # ---- 4: a doorway ------------------------------------------------------------------
    $name = Get-Name $officer
    Move-To 'player' $base   # you far off, so that nothing calls them
    $staged = $false
    foreach ($door in $doors) {
        [void](Stage "door id=$($door.id) who=$officer action=open")
        Start-Sleep -Seconds 1
        $spot = @($door.mid[0], $door.mid[1], $door.mine[2])
        $from = Get-LogMark
        Move-To $officer $spot
        # In the doorway to begin with, or there is nothing to step out of.
        if ((Gap $spot (Point (Get-Status $officer).pos)) -gt 50) { continue }
        $staged = $true
        Start-Sleep -Seconds 5
        $moved = Gap $spot (Point (Get-Status $officer).pos)
        # Their own wandering would move them too: the mod has to have sent them.
        $sent = @(Get-Lines $from "movement: $name steps to .*\(out of a doorway\)").Count
        Assert-Timed ($moved -ge 60 -and $sent -gt 0) ("4: out of the doorway within 5 s ({0:0} cm from the middle, sent by NeoAI {1} times)" -f $moved, $sent)
        break
    }
    if (-not $staged) { Fail-Unstaged "4: out of the doorway: the officer could not be stood in any of $($doors.Count) doors" }

    # ---- 5 and 6: you, on open floor ---------------------------------------------------
    # The open spots are few, and a sample of the floor may miss them all: others, then.
    foreach ($radius in 350, 350, 300) {
        $arena = Stage "arena radius=$radius" 120
        if ($arena.Ok) { break }
        [void](Stage 'navsample count=600 radius=7000' 120)
    }
    if (-not $arena.Ok) { Fail-Unstaged "5 and 6: no open floor: $($arena.Message)" }
    else {
        $floor = Point (ConvertFrom-StageText $arena.Message).pos
        $z = $floor[2] + 92
        $middle = @($floor[0], $floor[1], $z)
        $west = @(($floor[0] - 300), $floor[1], $z)

        $officer = $officers[0]
        foreach ($other in $officers | Where-Object { $_ -ne $officer }) { Move-To $other $base }
        Move-To $officer $middle
        Move-To 'player' $west
        [void](Stage "face who=player at=$officer")
        Start-Sleep -Milliseconds 500
        [void](Stage "motion who=player mode=walk to=$(Join-Point @(($floor[0] + 300), $floor[1], $z)) speed=200")
        $near = 1e9; $reached = -1e9
        $until = (Get-Date).AddSeconds(3)
        while ((Get-Date) -lt $until) {
            $mine = Point (Get-Status 'player').pos
            $theirs = Point (Get-Status $officer).pos
            $near = [math]::Min($near, (Gap $mine $theirs))
            $reached = [math]::Max($reached, $mine[0])
            Start-Sleep -Milliseconds 50
        }
        [void](Stage 'motion who=player mode=stop')
        if ($reached -lt $floor[0] - 50) {
            Fail-Unstaged ("5: out of your way: you did not get to where they stood ({0:0} cm short)" -f ($floor[0] - $reached))
        }
        else { Assert-Timed ($near -ge 75) ("5: out of your way before you got there (nearest {0:0} cm)" -f $near) }
        [void](Stage 'release')

        $south = @($floor[0], ($floor[1] - 250), $z)
        $north = @($floor[0], ($floor[1] + 250), $z)
        Move-To 'player' $west
        [void](Stage "face who=player pos=$(Join-Point @(($floor[0] + 300), $floor[1], $z))")
        [void](Stage 'set who=player aim=1')
        # One falling in on their leader takes no other move: whichever officer will.
        $walk = $null
        foreach ($candidate in $officers) {
            if ($walk) { Move-To $officer $base }   # the one who would not, out of the way
            $officer = $candidate
            Move-To $officer $south
            Start-Sleep -Milliseconds 500
            $walk = Stage "walk who=$officer to=$(Join-Point $north)"
            if ($walk.Ok) { break }
        }
        # All of them busy with something: the move an order gives them takes its place.
        if (-not $walk.Ok) { $walk = Stage "activity who=$officer kind=move pos=$(Join-Point $north)" }
        if (-not $walk.Ok) { Fail-Unstaged "6: your line of fire: the officer would not walk ($($walk.Message))" }
        else {
            $clear = 1e9; $waited = $false; $came = -1e9
            $until = (Get-Date).AddSeconds(5)
            while ((Get-Date) -lt $until) {
                $at = Point (Get-Status $officer).pos
                # Your line: from you, due east.
                if ($at[0] -ge $west[0] + 30) { $clear = [math]::Min($clear, [math]::Abs($at[1] - $floor[1])) }
                $came = [math]::Max($came, $at[1] - $south[1])
                if ((Get-Pace $officer).note -eq 'waiting_for_a_line_of_fire') { $waited = $true }
                Start-Sleep -Milliseconds 50
            }
            # Somebody who never set off has not been near the line either.
            if ($came -lt 80 -and -not $waited) { Fail-Unstaged ("6: your line of fire: the officer got only {0:0} cm towards it" -f $came) }
            else { Assert-Timed ($clear -ge 40) ("6: never stepped into your line of fire (nearest {0:0} cm, waited {1})" -f $clear, $waited) }
        }
        [void](Stage 'set who=player aim=0')
        [void](Stage 'release')
    }

}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
