# The in-game questions P1-P8 of docs/design-tactics.md, answered in one go. Launches the
# game, stages each question, and puts everything back. Do not use the computer while it
# runs, and close the game first. Answers: out\probes\<time>\answers.txt, with the log.
# Anything that could not be staged is listed as NOT STAGED, and the exit code is then 1.
# Should the player die, which ends the mission, the next question opens it again.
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
function Test-Player {
    $r = Stage 'state who=player'
    return $r.Ok -and (ConvertFrom-StageText $r.Message).down -eq '0'
}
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

function Invoke-Probe([string]$Name, [scriptblock]$Body) {
    if ($Only -notcontains $Name) { return }
    $script:probe = $Name
    Say "`n== $Name"
    try {
        if (-not (Test-GameAlive)) { throw 'the game is gone' }
        if (-not (Test-Player)) { Say '  (the player is gone: opening the mission again)'; Open-Stage }
        [void](Stage 'release')
        & $Body
        if (-not (Test-Player)) { throw 'the player died or fell: do not trust the answers above from that point on' }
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
        foreach ($case in 1..3) {
            $at = Need-AtDoor
            [void](Stage 'release')
            $who = $at.who
            $ux = $at.beyond[0] - $at.mine[0]; $uy = $at.beyond[1] - $at.mine[1]
            $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1); $ux /= $n; $uy /= $n
            # Counted round both shots: a stage command apiece is too slow to do it twice.
            $others = @($script:castInPlay | Where-Object { $_ -ne $who })
            $noise = Get-Fired $others
            foreach ($shot in @(@('through the door', 0), @('through the wall beside it', 160))) {
                $mine = @(($at.mine[0] - $uy * $shot[1]), ($at.mine[1] + $ux * $shot[1]), $at.mine[2])
                $beyond = @(($at.beyond[0] - $uy * $shot[1]), ($at.beyond[1] + $ux * $shot[1]), $at.beyond[2])
                if (-not ((Move-To $who $mine) -and (Move-To 'player' $beyond))) {
                    Skip-Case "$($shot[0]): no floor to stand on there"; continue
                }
                [void](Stage "face who=$who at=player"); [void](Stage "hold who=$who"); [void](Stage "refill who=$who")
                Start-Sleep -Seconds 1
                $cover = Stage "cover who=$who at=player"
                Say "  $($shot[0]): $($cover.Message)"
                foreach ($item in $cover.Items) { Say "      $item" }
                [void](Stage 'god on=0')
                $before = [double](Fields 'state who=player').health
                $fired = [int](Fields "state who=$who").fired
                [void](Stage "firethrough who=$who at=player rounds=1")
                Start-Sleep -Seconds 3
                $after = [double](Fields 'state who=player').health
                [void](Stage 'god on=1')
                Say ("      rounds fired {0}, player health {1:0.00} -> {2:0.00}" -f `
                    ([int](Fields "state who=$who").fired - $fired), $before, $after)
                # Healed for the next; `set` holds the figure it wrote until released.
                [void](Stage 'set who=player health=1'); [void](Stage 'release')
            }
            if ((Get-Fired $others) -ne $noise) { Say '      (others fired too: the health figures above may not be these rounds)' }
        }
        Say '  Compare health lost (of 1.00) with capped/uncapped damage above; armour takes some.'
        Say '  The staged rounds are aimed dead on: none lost where factor > 0 means the game stopped it.'
    }

    # ---- P3: do alerted AI open closed doors on a move order? -------------------------
    Invoke-Probe 'P3' {
        foreach ($case in 1..3) {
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
        foreach ($montage in 1, 0) {
            Set-Setting 'Suspects' 'ThrowMontage' $montage
            foreach ($distance in 500, 1000, 1500) {
                $who = Need-Suspect
                [void](Stage 'release')
                $placed = Stage "place shooter=$who target=player dist=$distance covermin=0.95 seed=$distance" 120
                if (-not $placed.Ok) { Skip-Case "$distance cm, montage=${montage}: no open spot ($($placed.Message))"; continue }
                $aim = Point (ConvertFrom-StageText $placed.Message).at
                [void](Stage "give who=$who item=Grenade_Flashbang_V2")
                $from = Get-LogMark
                $r = Stage "throwat who=$who at=player"
                if (-not $r.Ok) { Skip-Case "$distance cm, montage=${montage}: no throw ($($r.Message))"; continue }
                $seen = Watch $who 6 $null
                $bang = @(Get-Lines $from 'Grenade type \d+ went off at')
                $landed = 'no bang'
                if ($bang.Count -and $bang[-1] -match 'went off at (-?\d+) (-?\d+)') {
                    $landed = 'went off {0:0} cm from the aim' -f (Gap @([double]$Matches[1], [double]$Matches[2]) $aim)
                }
                Say "  montage=$montage, $distance cm: $($r.Message); $landed"
                foreach ($line in $seen) { Say "      $line" }
                Say-Lines $from 'TACTICS'
            }
        }
        Set-Setting 'Suspects' 'ThrowMontage' 1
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
        if (-not (Move-To $friend @(($middle[0] - ($b[1] - $a[1])), ($middle[1] + ($b[0] - $a[0])), ($a[2] + 92)))) {
            Skip-Case 'no floor beside them for the friend'; return
        }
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
            $at = Need-AtDoor
            [void](Stage 'release')
            $ux = $at.beyond[0] - $at.mine[0]; $uy = $at.beyond[1] - $at.mine[1]
            $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1); $ux /= $n; $uy /= $n
            $back = @(($at.mid[0] - $ux * $distance), ($at.mid[1] - $uy * $distance), $at.mine[2])
            if (-not ((Move-To $at.who $back) -and (Move-To 'player' $at.beyond))) {
                Skip-Case "$distance cm behind the door: no floor there"; continue
            }
            [void](Stage "face who=$($at.who) at=player"); [void](Stage "hold who=$($at.who)")
            [void](Stage "refill who=$($at.who)")
            Start-Sleep -Seconds 1
            $cover = (Stage "cover who=$($at.who) at=player").Message
            $fired = [int](Fields "state who=$($at.who)").fired
            $r = Stage "firethrough who=$($at.who) at=player rounds=3"
            $seen = Watch $at.who 5 $null
            $rounds = [int](Fields "state who=$($at.who)").fired - $fired
            Say "  $distance cm behind the door: $($r.Message); $rounds of 3 rounds fired"
            Say "      $cover"
            foreach ($line in $seen) { Say "      $line" }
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
