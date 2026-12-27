# Your orders to a civilian who has given up, with NeoAI's civilians, movement and placement
# all on (docs/design-movement-civilians.md), on any mission:
#   civorders.ps1 -Map RoN_Tower_BarricadedSuspects_Core?game=coop
# (Some missions, Hospital among them, have nobody in them unless opened for co-op.)
# Each order as in play: your shout until their hands are up, the command menu on them, the
# line pressed.
#   1 Move To Exit, and you walking straight at them, then following: they go on to the exit,
#     and nothing of NeoAI's steps them out of your way, moves them or takes them up again;
#   2 the same for one who gave up in a doorway;
#   3 Move To (where you stand), then Stop;
#   4 Turn Around.
# The officers are parked (they would restrain whoever gives up). The game itself ignores an
# order given while the hands are still going up, so each is given after. The game also puts
# those far from you to sleep, ordered or not, so you stay with them while they walk. A case
# that cannot be staged fails, and says what was missing. Exit 1 on any failure. About four
# minutes (an estimate).
param([string]$Map = 'RoN_Valley_BarricadedSuspects_Core')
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

$script:turns = [System.Collections.Generic.Queue[int]]::new()
function Get-Civilian {
    while ($script:turns.Count) {
        $id = $script:turns.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -eq '0' -and $state.surrendered -eq '0' -and $state.arrested -eq '0') { return $id }
    }
    return $null
}

# Whether the game has a whole way for them to the exit from where they are.
function Test-WayOut($Who) {
    @((Stage "exitpath who=$Who" 60).Items) -match '^filter=exit points=\d+ partial=0 '
}

# A civilian made to give up by your shout from 2.5 m, down and settled, with a whole way to
# the exit from where they are: its id, or nothing and why. -At: a doorway they give up in.
# (`place` moves both of you, so for a doorway only you are moved, to one side of it.)
function Get-Surrendered([string]$At) {
    $why = 'no civilian left'
    $sides = @(@(250, 0), @(-250, 0), @(0, 250), @(0, -250))   # of a doorway
    foreach ($try in 1..6) {
        $who = Get-Civilian
        if ($null -eq $who) { break }
        [void](Stage 'release')
        [void](Stage "civ who=$who temper=complier reset=1")
        foreach ($k in 0..$(if ($At) { 3 } else { 0 })) {
            if ($At) {
                $door = Point $At
                $beside = Join-Point @(($door[0] + $sides[$k][0]), ($door[1] + $sides[$k][1]), $door[2])
                if (-not (Stage "teleport who=$who nav=1 pos=$At").Ok) { $why = "could not be put at $At"; break }
                if (-not (Stage "teleport who=player nav=1 pos=$beside").Ok) { $why = "no floor beside $At"; continue }
            }
            else {
                $placed = Stage "place shooter=player target=$who dist=250 covermin=0.95 seed=$try" 120
                if (-not $placed.Ok) { $why = $placed.Message; continue }
                [void](Stage 'release')
            }
            [void](Stage "face who=$who at=player")
            foreach ($shout in 1..8) {
                [void](Stage "face who=player at=$who")
                [void](Stage 'yell who=player')
                Start-Sleep -Seconds 2
                if ((Fields "state who=$who").surrendered -eq '1') { break }
            }
            if ((Fields "state who=$who").surrendered -eq '1') { break }
            $why = 'no shout of yours made one give up'
        }
        foreach ($poll in 1..30) {
            $doing = Fields "doing who=$who"
            if ($doing.surr -ne '1') { break }
            if ($doing.complete -eq '1') {
                $pos = Point (Fields "status who=$who").pos
                if ($At -and (Gap $pos (Point $At)) -gt 150) { $why = "they gave up away from the doorway $At" }
                elseif (-not (Test-WayOut $who)) { $why = 'the game has no way to the exit from there' }
                else { return [pscustomobject]@{ who = $who; why = '' } }
                break
            }
            Start-Sleep -Milliseconds 500
        }
    }
    return [pscustomobject]@{ who = $null; why = $why }
}

# The command menu opened on them and the line of this type pressed.
function Invoke-Order($Who, [int]$Type) {
    # The shallow ones too: somebody kneeling 8 m off is passed over by the rest.
    foreach ($pitch in -22, -12, -32, -4, -8, -6, -2) {
        [void](Stage 'menu do=close')
        [void](Stage "face who=player at=$Who pitch=$pitch")
        Start-Sleep -Milliseconds 300
        [void](Stage 'menu do=open')
        Start-Sleep -Milliseconds 900
        $line = $null
        foreach ($item in (Stage 'menu do=show').Items) {
            if ($item -match "^line=([\d.]+) type=$Type subs=0 ") { $line = $Matches[1]; break }
        }
        if (-not $line) { continue }
        foreach ($part in ($line -split '\.')) {
            [void](Stage "menu do=line line=$part")
            Start-Sleep -Milliseconds 600
        }
        [void](Stage 'menu do=close')
        return $true
    }
    [void](Stage 'menu do=close')
    return $false
}

# What they do over so many seconds: how far they walk, how fast, and what the game has them
# at. -Follow: you walk straight at them as soon as the order is given (they are still getting
# up, in your way), then behind them.
function Watch-Order($Who, [double]$Seconds, [switch]$Follow) {
    $first = Get-Date
    $last = Point (Fields "status who=$Who").pos
    $walked = 0.0
    $peak = 0.0
    $walks = [System.Collections.Generic.List[string]]::new()
    $asleep = 0
    $before = Get-Date
    $until = $first.AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $status = Fields "status who=$Who"
        $doing = Fields "doing who=$Who"
        if ($status.relevant -eq '0') { $asleep++ }
        $now = Point $status.pos
        $step = Gap $last $now
        $walked += $step
        $seconds = ((Get-Date) - $before).TotalSeconds
        if ($seconds -gt 0.2) { $peak = [math]::Max($peak, $step / $seconds) }
        $before = Get-Date
        $last = $now
        if ($walked -gt 100) { $walks.Add($doing.activity) }
        if ($Follow) {
            $gap = Gap (Point (Fields 'status who=player').pos) $now
            $early = ((Get-Date) - $first).TotalSeconds -lt 3
            if (($early -and $gap -gt 70) -or $gap -gt 250) {
                [void](Stage "motion who=player mode=walk at=$Who speed=$(if ($early) { 150 } else { 320 })")
            }
            else { [void](Stage 'motion who=player mode=stop') }
        }
        Start-Sleep -Milliseconds 300
    }
    if ($Follow) { [void](Stage 'motion who=player mode=stop') }
    return [pscustomobject]@{ walked = $walked; at = $last; peak = $peak; asleep = $asleep
        activities = @($walks | Select-Object -Unique) }
}

# What NeoAI did with them since $From: stepped them aside, placed them, took them up again.
function Get-Meddling($Who, [int]$From) {
    $name = (Fields "state who=$Who").name
    @(Get-Lines $From "movement: $name steps to|PEEK ${name}:|civilian ${name}( \(\w+\))?: (?!the game weighs|refuge|nowhere|told).* -> (?!stock)|SURRENDER civilian $name")
}

# 1 and 2: told to leave, they leave.
function Test-Exit([string]$What, [string]$At) {
    $made = Get-Surrendered $At
    if ($null -eq $made.who) { Fail-Unstaged "${What}: $($made.why)"; return }
    $who = $made.who
    $goal = $null
    if ((Stage "exitpath who=$who" 60).Message -match 'goal=(\S+)') { $goal = Point $Matches[1] }
    $mark = Get-LogMark
    if (-not (Invoke-Order $who 94)) { Fail-Unstaged "${What}: no Move To Exit in the menu on them"; return }
    $seen = Watch-Order $who 22 -Follow
    $left = if ($goal) { Gap $seen.at $goal } else { [double]::MaxValue }
    $meddled = @(Get-Meddling $who $mark)
    Assert-That ($seen.walked -gt 900 -or $left -lt 300) `
        ("${What}: they walk off to the exit ({0:0} cm walked, up to {1:0} cm/s, {2:0} cm still to go, speed multiplier {3}, asleep in {4} looks, {5})" -f `
            $seen.walked, $seen.peak, $left, (Fields "pace who=$who").mult, $seen.asleep, ($seen.activities -join ','))
    Assert-That ($meddled.Count -eq 0) "${What}: NeoAI leaves them to it ($($meddled.Count) log lines$(if ($meddled.Count) { ": $($meddled[0])" }))"
}

# The middle of an open door out of the room one of them is in.
function Find-Doorway($Civilians) {
    if ($Map -like '*_Valley_*') { return '183,366,766' }   # on its upper floor
    foreach ($id in $Civilians) {
        foreach ($item in (Stage "rooms who=$id" 60).Items) {
            if ($item -match '^way=\d+ door=\d+ open=1 .* mid=(\S+)') { return $Matches[1] }
        }
    }
    return $null
}

$out = Join-Path $repo ('out\tests\civorders-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Civilians' = 1; 'Features/Movement' = 1; 'Features/Yield' = 1
        'Features/CrouchUnderFire' = 1; 'Features/SurpriseSurrender' = 0; 'Debug/Trace' = 1 }
    Open-Mission $Map
    Write-Host "map $Map"
    [void](Stage 'god on=1')
    $characters = @(Get-Characters)
    $civilians = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($civilians.Count -ge 4) "civilians to use ($($civilians.Count))"
    [void](Stage "park keep=$($civilians -join ',')")
    foreach ($id in $civilians) { $script:turns.Enqueue($id) }

    Test-Exit '1: Move To Exit, you in the way and then following' ''
    $door = Find-Doorway $civilians
    if (-not $door) { Fail-Unstaged '2: Move To Exit from a doorway: no open door found' }
    else { Test-Exit '2: Move To Exit from a doorway' $door }

    # ---- 3: Move To, then Stop --------------------------------------------------------
    $made = Get-Surrendered ''
    if ($null -eq $made.who) { Fail-Unstaged "3: Move To: $($made.why)" }
    else {
        $who = $made.who
        # From well off, so that they are still on their way when told to stop.
        [void](Stage "place shooter=player target=$who dist=900 covermin=0.95 seed=3" 120)
        [void](Stage 'release')
        $mark = Get-LogMark
        $before = Gap (Point (Fields "status who=$who").pos) (Point (Fields 'status who=player').pos)
        if (-not (Invoke-Order $who 92)) { Fail-Unstaged '3: no Move To My Position in the menu on them' }
        else {
            $seen = Watch-Order $who 4
            Assert-That ($seen.walked -gt 60) ("3: Move To: they come ({0:0} cm, from {1:0} cm off)" -f $seen.walked, $before)
            if (-not (Invoke-Order $who 93)) { Fail-Unstaged '3: no Stop in the menu on them' }
            else {
                Start-Sleep -Seconds 2
                $seen = Watch-Order $who 3
                Assert-That ($seen.walked -lt 60) ("3: Stop: they stop ({0:0} cm after)" -f $seen.walked)
            }
            $meddled = @(Get-Meddling $who $mark)
            Assert-That ($meddled.Count -eq 0) "3: NeoAI leaves them to it ($($meddled.Count) log lines$(if ($meddled.Count) { ": $($meddled[0])" }))"
        }
    }

    # ---- 4: Turn Around ---------------------------------------------------------------
    $made = Get-Surrendered ''
    if ($null -eq $made.who) { Fail-Unstaged "4: Turn Around: $($made.why)" }
    else {
        $who = $made.who
        $before = [double](Fields "status who=$who").yaw
        if (-not (Invoke-Order $who 101)) { Fail-Unstaged '4: no Turn Around in the menu on them' }
        else {
            Start-Sleep -Seconds 4
            $turned = [math]::Abs((([double](Fields "status who=$who").yaw - $before + 540) % 360) - 180)
            Assert-That ($turned -gt 120) ("4: Turn Around: they turn ({0:0} degrees)" -f $turned)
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
