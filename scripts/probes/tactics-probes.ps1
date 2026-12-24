# The in-game questions P1-P8 of docs/design-tactics.md, answered in one go. Launches the
# game, stages each question, and puts everything back. Do not use the computer while it
# runs, and close the game first. Answers: out\probes\<time>\answers.txt, with the log.
# Anything that could not be staged is listed as NOT STAGED, and the exit code is then 1.
# Should the player die, the mission ends and the game takes every AI out of play (they then
# refuse activities and do not fire): that is checked for, and the mission opened again.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\probes\tactics-probes.ps1
#   ... -Only P3,P4                  some of them
#   ... -Tower <map> -Maps <a>,<b>   mission names to use (P1 looks at all of them)
#
# Needs the DLL built from this branch installed (scripts\install.ps1). About 20 minutes.
# Each answer only switches a part of the tactics on or off; see docs/TESTING.md.
param(
    [string[]]$Only = @('P1', 'P2', 'P3', 'P4', 'P5', 'P6', 'P7', 'P8'),
    [string]$Mission = 'RoN_Valley_BarricadedSuspects_Core',
    [string]$Tower = 'RoN_Tower_BarricadedSuspects_Core',
    [string[]]$Maps = @()
)
$ErrorActionPreference = 'Stop'
# `powershell -File ... -Only P3,P4` hands over one string.
$Only = @($Only -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Maps = @($Maps -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
Import-Module (Join-Path $PSScriptRoot '..\tests\lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot '..\tests\lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\probes\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $out | Out-Null
$answers = Join-Path $out 'answers.txt'

function Say([string]$Text) {
    Write-Host $Text
    Add-Content -LiteralPath $answers -Value $Text -Encoding utf8
}
$script:missed = [System.Collections.Generic.List[string]]::new()
$script:probe = 'setup'
function Skip-Case([string]$Why) {
    Say "  NOT STAGED: $Why"
    $script:missed.Add("$($script:probe): $Why")
}
function Doing($Who) { Fields "doing who=$Who" }
# The cast is used again and again: these probes need a body, not a fresh mind.
function Need-Suspect {
    $who = Get-Suspect -Again
    if ($null -eq $who) { throw 'no suspect left standing' }
    return $who
}
function Need-AtDoor {
    $at = Get-AtDoor -Again
    if (-not $at) { throw 'no suspect or shut door left' }
    return $at
}
# Onto floor an AI can walk, or not at all: whoever is put past the edge of the map falls, and
# when the player does the mission ends and every answer after it is worthless.
function Move-To($Who, $P) { (Stage "teleport who=$Who pos=$(Join-Point $P) nav=1").Ok }
# The player on their feet and the mission still running: nothing seen otherwise counts.
function Test-Player {
    $r = Stage 'state who=player'
    if (-not ($r.Ok -and (ConvertFrom-StageText $r.Message).down -eq '0')) { return $false }
    $m = Stage 'mission'
    return $m.Ok -and (ConvertFrom-StageText $m.Message).over -eq '0'
}
function Assert-Live { if (-not (Test-Player)) { throw 'the player died or the mission ended: not answered from here on' } }
function Get-Fit($Who) {
    $s = Fields "state who=$Who"
    "down=$($s.down) surrendered=$($s.surrendered)"
}
function Open-Stage {
    Open-Mission -Map $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $count = Initialize-Cast
    $shut = Find-Doors
    Say "`nCast: $count armed suspects, $shut shut doors on $Mission"
    $script:launcherman = Get-Suspect   # P8's: never handed a grenade
}
function Get-DoorOpen($Door) { if (Test-Shut $Door) { 0 } else { 1 } }
function Get-Fired($Ids) {
    $sum = 0
    foreach ($id in $Ids) { $sum += [int](Fields "state who=$id").fired }
    return $sum
}
function Watch($Who, [double]$Seconds, $Door) {
    $seen = [System.Collections.Generic.List[string]]::new()
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $d = Doing $Who
        $line = "activity=$($d.activity) montage=$($d.montage) held=$($d.held) aware=$($d.aware) fired=$($d.fired)"
        if ($Door) { $line += " door=$(Get-DoorOpen $Door)" }
        if ($seen.Count -eq 0 -or $seen[$seen.Count - 1] -ne $line) { $seen.Add($line) }
        Start-Sleep -Milliseconds 400
    }
    return $seen
}
# What the log said since mark $From about $Pattern, without its time stamps.
function Say-Lines([int]$From, [string]$Pattern) {
    foreach ($line in @(Get-Lines $From $Pattern)) { Say "      $($line -replace '^.*?\] ', '')" }
}

# $P moved $Cm sideways of the line from $At.mine to $At.beyond.
function Get-Aside($At, $P, [double]$Cm) {
    $ux = $At.beyond[0] - $At.mine[0]; $uy = $At.beyond[1] - $At.mine[1]
    $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1)
    , @(($P[0] - $uy / $n * $Cm), ($P[1] + $ux / $n * $Cm), $P[2])
}
# The player's legs: no armour there to take the round and hide what the cover did.
function Get-Legs { $p = Point (Fields 'state who=player').pos; , @($p[0], $p[1], ($p[2] - 50)) }
# Puts the shooter at $From and the player at $To; the cover between the gun and the player's
# legs, or nothing when either has no floor there.
function Set-Sides($Who, $From, $To) {
    [void](Stage 'release')
    if (-not ((Move-To $Who $From) -and (Move-To 'player' $To))) { return $null }
    [void](Stage "face who=$Who at=player"); [void](Stage "hold who=$Who"); [void](Stage "refill who=$Who")
    Start-Sleep -Seconds 1
    $aim = Get-Legs
    $cover = Stage "cover who=$Who at=$(Join-Point $aim)"
    if (-not $cover.Ok) { return $null }
    return [pscustomobject]@{ aim = $aim; cover = $cover; facts = ConvertFrom-StageText $cover.Message }
}
# One round at the player's legs, and what it did.
function Invoke-Shot([string]$Label, $Who, $Sides) {
    Say "  ${Label}: $($Sides.cover.Message)"
    foreach ($item in $Sides.cover.Items) { Say "      $item" }
    $shooter = (Fields "state who=$Who").name
    $from = Get-LogMark
    [void](Stage 'god on=0')
    $before = [double](Fields 'state who=player').health
    $fired = [int](Fields "state who=$Who").fired
    [void](Stage "firethrough who=$Who at=$(Join-Point $Sides.aim) rounds=1")
    Start-Sleep -Milliseconds 1500
    $after = [double](Fields 'state who=player').health
    [void](Stage 'god on=1')
    Say ("      rounds fired {0}, player health {1:0.00} -> {2:0.00}" -f `
        ([int](Fields "state who=$Who").fired - $fired), $before, $after)
    $reached = @(Get-Lines $from "round reached .* from ${shooter}:")
    foreach ($line in $reached) { Say "      $($line -replace '^.*?\] ', '')" }
    if (-not $reached.Count) { Say "      (the game's damage step never saw this round: stopped before anything it hurts)" }
    Assert-Live
    # Healed for the next; `set` holds the figure it wrote until released.
    [void](Stage 'set who=player health=1'); [void](Stage 'release')
}

function Invoke-Probe([string]$Name, [scriptblock]$Body) {
    if ($Only -notcontains $Name) { return }
    $script:probe = $Name
    Say "`n== $Name"
    try {
        if (-not (Test-GameAlive)) { throw 'the game is gone' }
        if (-not (Test-Player)) { Say '  (the mission is over: opening it again)'; Open-Stage }
        [void](Stage 'release')
        & $Body
        if (-not (Test-Player)) { throw 'the player died or the mission ended: do not trust the answers above' }
    }
    catch { Skip-Case $_.Exception.Message }
}

$settings = @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Tactics' = 0
    'Features/CoverFire' = 0; 'Features/Throwables' = 0; 'Features/Search' = 0; 'Features/Placement' = 0 }
try {
    Start-GameTest -Settings $settings

    # ---- P1: which maps have squads that breach? --------------------------------------
    if ($Only -contains 'P1') {
        $script:probe = 'P1'
        Say '== P1'
        foreach ($map in @($Tower, $Mission) + $Maps | Select-Object -Unique) {
            try {
                Open-Mission -Map $map
                [void](Stage 'god on=1')
                $last = ''
                foreach ($half in 1..6) {
                    $squads = Stage 'squads'
                    $text = ($squads.Items -join "`n    ")
                    if ($text -ne $last) { Say "  $map after $($half * 30 - 30) s:`n    $text"; $last = $text }
                    Start-Sleep -Seconds 30
                }
            }
            catch { Skip-Case "$map could not be looked at: $($_.Exception.Message)" }
        }
    }

    if (@($Only | Where-Object { $_ -ne 'P1' }).Count) {
        $script:probe = 'setup'
        Open-Stage
    }

    # ---- P2: does our cover model match what a real round does? -----------------------
    Invoke-Probe 'P2' {
        if (-not @(Get-Lines 0 'Detoured the damage of a round').Count) {
            Say '  (the damage step is not watched: health alone tells what arrived)'
        }
        foreach ($case in 1..3) {
            $at = Need-AtDoor
            $who = $at.who
            # Counted round the shots: a stage command apiece is too slow to do it each time.
            $others = @($script:castInPlay | Where-Object { $_ -ne $who })
            $noise = Get-Fired $others

            $sides = Set-Sides $who $at.mine $at.beyond
            if (-not $sides -or [int]$sides.facts.solids -eq 0) {
                Skip-Case "door $($at.door): no floor either side, or nothing between them"
            }
            else {
                Invoke-Shot 'through the door' $who $sides
                # The same shot with nothing in the way: what the health lost is measured against.
                [void](Stage "door id=$($at.door) action=open who=$who")
                Start-Sleep -Seconds 2
                $open = Set-Sides $who $at.mine $at.beyond
                if ($open) { Invoke-Shot 'the same, door open' $who $open }
                [void](Stage "door id=$($at.door) action=close who=$who")
                Start-Sleep -Seconds 2
            }

            $wall = $null
            foreach ($aside in 160, -160, 120, -120, 220, -220) {
                $try = Set-Sides $who (Get-Aside $at $at.mine $aside) (Get-Aside $at $at.beyond $aside)
                if ($try -and [int]$try.facts.solids -gt 0 -and $try.facts.stopped -eq '0') { $wall = $try; break }
            }
            if ($wall) { Invoke-Shot 'through the wall beside it' $who $wall }
            else { Skip-Case "door $($at.door): no spot beside it with floor both sides and cover a round passes" }

            if ((Get-Fired $others) -ne $noise) { Say '      (others fired too: go by the "round reached" lines)' }
        }
        Say '  factor is the share of the damage our model lets through: compare each shot with the open-door one.'
        Say '  "round reached" with no health lost: armour or the cover cap. No such line: the game stopped it.'
    }

    # ---- P3: do alerted AI open closed doors on a move order? -------------------------
    Invoke-Probe 'P3' {
        foreach ($case in 1..3) {
            Assert-Live
            $at = Need-AtDoor
            [void](Stage 'release')
            if (-not ((Move-To $at.who $at.mine) -and (Move-To 'player' $at.beyond))) {
                Skip-Case "door $($at.door): no floor either side"; continue
            }
            [void](Stage "noise who=player pos=$(Join-Point $at.mine) tag=Gunshot")
            Start-Sleep -Seconds 2
            # Out of the way, on floor out of the suspect's sight.
            $hidden = Stage "hide who=player from=$($at.who) min=600 max=2500"
            if (-not $hidden.Ok) { Say "  (the player stays beyond the door: $($hidden.Message))" }
            $fit = Get-Fit $at.who
            $r = Stage "activity who=$($at.who) kind=move pos=$(Join-Point $at.beyond)"
            $seen = Watch $at.who 8 $at.door
            $where = Point (Doing $at.who).pos
            Say ("  suspect $($at.who) ($fit), door $($at.door): $($r.Message); ended {0:0} cm from the far side, door open={1}" -f `
                (Gap $where $at.beyond), (Get-DoorOpen $at.door))
            foreach ($line in $seen) { Say "      $line" }
        }
    }

    # ---- P4: can any suspect run the kick-door activity, and still shoot? ------------
    Invoke-Probe 'P4' {
        foreach ($case in 1..3) {
            Assert-Live
            $at = Need-AtDoor
            [void](Stage 'release')
            if (-not ((Move-To $at.who $at.mine) -and (Move-To 'player' $at.beyond))) {
                Skip-Case "kick, door $($at.door): no floor either side"; continue
            }
            [void](Stage "face who=$($at.who) at=player")
            $fit = Get-Fit $at.who
            $r = Stage "activity who=$($at.who) kind=kick id=$($at.door)"
            $seen = Watch $at.who 9 $at.door
            Say "  suspect $($at.who) ($fit), door $($at.door): $($r.Message); door open=$(Get-DoorOpen $at.door)"
            foreach ($line in $seen) { Say "      $line" }
        }
        foreach ($case in 1..2) {
            Assert-Live
            $at = Need-AtDoor
            [void](Stage 'release')
            if (-not (Move-To $at.who $at.mine)) { Skip-Case "flash, door $($at.door): no floor"; continue }
            [void](Stage "give who=$($at.who) item=Grenade_Flashbang_V2")
            $fit = Get-Fit $at.who
            $r = Stage "activity who=$($at.who) kind=flash id=$($at.door)"
            $seen = Watch $at.who 10 $at.door
            Say "  suspect $($at.who) ($fit), throw-through-door activity: $($r.Message)"
            foreach ($line in $seen) { Say "      $line" }
        }
    }

    # ---- P5: does the throw work, and where does it land? ----------------------------
    Invoke-Probe 'P5' {
        foreach ($distance in 500, 1000, 1500) {
            Assert-Live
            $who = Need-Suspect
            [void](Stage 'release')
            $placed = Stage "place shooter=$who target=player dist=$distance covermin=0.95 seed=$distance" 120
            if (-not $placed.Ok) { Skip-Case "$distance cm: no open spot ($($placed.Message))"; continue }
            $aim = Point (ConvertFrom-StageText $placed.Message).at
            [void](Stage "give who=$who item=Grenade_Flashbang_V2")
            $from = Get-LogMark
            $r = Stage "throwat who=$who at=player"
            if (-not $r.Ok) { Skip-Case "$distance cm: no throw ($($r.Message))"; continue }
            $seen = Watch $who 6 $null
            $bang = @(Get-Lines $from 'Grenade type \d+ went off at')
            $landed = 'no bang'
            if ($bang.Count -and $bang[-1] -match 'went off at (-?\d+) (-?\d+)') {
                $landed = 'went off {0:0} cm from the aim' -f (Gap @([double]$Matches[1], [double]$Matches[2]) $aim)
            }
            Say "  $distance cm: $($r.Message); $landed"
            foreach ($line in $seen) { Say "      $line" }
            Say-Lines $from 'TACTICS'
        }
    }

    # ---- P6: whom does a suspect's flashbang stun? ------------------------------------
    Invoke-Probe 'P6' {
        $who = Need-Suspect; $friend = Need-Suspect
        if ($friend -eq $who) { throw 'only one suspect left standing' }
        $placed = Stage "place shooter=$who target=player dist=300 covermin=0.95" 120
        if (-not $placed.Ok) { Skip-Case "no open spot ($($placed.Message))"; return }
        $p = ConvertFrom-StageText $placed.Message
        $a = Point $p.from; $b = Point $p.to
        $middle = @((($a[0] + $b[0]) / 2), (($a[1] + $b[1]) / 2), $a[2])
        # Beside the middle of the line, by parts of its length: the first with floor.
        $there = $false
        foreach ($part in 1.0, -1.0, 0.66, -0.66, 0.4, -0.4) {
            $spot = @(($middle[0] - ($b[1] - $a[1]) * $part), ($middle[1] + ($b[0] - $a[0]) * $part), ($a[2] + 92))
            if (Move-To $friend $spot) { $there = $true; break }
        }
        if (-not $there) { Skip-Case 'no floor beside them for the friend'; return }
        [void](Stage "give who=$who item=Grenade_Flashbang_V2")
        [void](Stage "face who=$who at=player"); [void](Stage "face who=$friend at=$who")
        Start-Sleep -Seconds 1
        $r = Stage "bang who=$who pos=$(Join-Point @($middle[0], $middle[1], ($middle[2] + 20)))"
        if (-not $r.Ok) { Skip-Case "no bang ($($r.Message))"; return }
        Start-Sleep -Milliseconds 600
        foreach ($pair in @(@('thrower', $who), @('friend', $friend), @('player', 'player'))) {
            $d = Doing $pair[1]
            Say "  $($pair[0]): stunned=$($d.stunned) flashStun=$($d.flashStun) blinded=$($d.blinded)  ($($r.Message))"
        }
    }

    # ---- P7: does scripted fire through cover send rounds? ----------------------------
    Invoke-Probe 'P7' {
        foreach ($distance in 50, 300, 1000) {
            Assert-Live
            # Behind something a round goes through: a door and a sideways step that give it,
            # trying a few doors. A frame or a lock plate stops it, and then nothing is tested.
            $found = $null
            foreach ($door in 1..4) {
                $at = Need-AtDoor
                $ux = $at.beyond[0] - $at.mine[0]; $uy = $at.beyond[1] - $at.mine[1]
                $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1); $ux /= $n; $uy /= $n
                $back = @(($at.mid[0] - $ux * $distance), ($at.mid[1] - $uy * $distance), $at.mine[2])
                foreach ($aside in 0, 30, -30, 60, -60) {
                    $try = Set-Sides $at.who (Get-Aside $at $back $aside) (Get-Aside $at $at.beyond $aside)
                    if ($try -and [int]$try.facts.solids -gt 0 -and $try.facts.stopped -eq '0' -and
                        [double]$try.facts.factor -gt 0) {
                        $found = $try; break
                    }
                }
                if ($found) { break }
            }
            if (-not $found) { Skip-Case "$distance cm behind a door: no spot with cover a round passes"; continue }
            $fired = [int](Fields "state who=$($at.who)").fired
            $from = Get-LogMark
            $r = Stage "firethrough who=$($at.who) at=$(Join-Point $found.aim) rounds=3"
            $seen = Watch $at.who 5 $null
            $rounds = [int](Fields "state who=$($at.who)").fired - $fired
            Say "  $distance cm behind the door: $($r.Message); $rounds of 3 rounds fired"
            Say "      $($found.cover.Message)"
            foreach ($line in $seen) { Say "      $line" }
            Say-Lines $from 'through cover|round reached'
        }
    }

    # ---- P8: can AI fire a launcher? --------------------------------------------------
    Invoke-Probe 'P8' {
        $who = $script:launcherman
        if ($null -eq $who) { throw 'no suspect set aside for the launcher' }
        $armed = Stage "arm who=$who folder=revised weapon=Launcher_M320_Bang"
        if (-not $armed.Ok) { Skip-Case "could not give a launcher: $($armed.Message)"; return }
        $placed = $null
        foreach ($distance in 1500, 1000, 800) {
            $placed = Stage "place shooter=$who target=player dist=$distance covermin=0.95" 120
            if ($placed.Ok) { break }
        }
        if (-not $placed.Ok) { Skip-Case "no open spot ($($placed.Message))"; return }
        $from = Get-LogMark
        $r = Stage "throwat who=$who at=player"
        $seen = Watch $who 8 $null
        Say "  from $distance cm: $($r.Message)"
        foreach ($line in $seen) { Say "      $line" }
        Say-Lines $from 'went off|through cover|TACTICS'
    }
}
catch {
    Skip-Case "the run stopped: $($_.Exception.Message)"
    Write-Host $_.ScriptStackTrace
}
finally {
    try { Say "`nLog: $(Save-SessionLog $out)" }
    catch { Say "`nlog not saved: $($_.Exception.Message)" }
    Stop-GameTest
}
if ($script:missed.Count) {
    Say "`nNOT STAGED ($($script:missed.Count)):"
    foreach ($line in $script:missed) { Say "  $line" }
}
Write-Host "`nAnswers: $answers"
if ($script:missed.Count) { exit 1 }
