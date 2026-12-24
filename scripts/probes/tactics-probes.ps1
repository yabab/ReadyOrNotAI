# The in-game questions P1-P8 of docs/design-tactics.md, answered in one go. Launches the
# game, stages each question, and puts everything back. Do not use the computer while it
# runs, and close the game first. Answers: out\probes\<time>\answers.txt, with the log.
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
Import-Module (Join-Path $PSScriptRoot '..\tests\lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\probes\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $out | Out-Null
$answers = Join-Path $out 'answers.txt'

function Say([string]$Text) {
    Write-Host $Text
    Add-Content -LiteralPath $answers -Value $Text -Encoding utf8
}
function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Doing($Who) { Fields "doing who=$Who" }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Gap($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }

# Armed suspects still on their feet, each used once.
$script:pool = $null
function Get-Suspect {
    if ($null -eq $script:pool) {
        $script:pool = [System.Collections.Generic.Queue[int]]::new()
        Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            ForEach-Object { $script:pool.Enqueue([int]$_.id) }
    }
    while ($script:pool.Count) {
        $id = $script:pool.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -eq '0' -and $state.surrendered -eq '0') { return $id }
    }
    throw 'no suspect left to use'
}
function Set-Alone([int[]]$Keep) { [void](Stage "park keep=$($Keep -join ',')") }

# A shut door near a suspect, with a point each side of it: mine (theirs to stand) and beyond.
function Find-ShutDoor($Who) {
    $rooms = Stage "rooms who=$Who"
    foreach ($item in $rooms.Items) {
        $way = ConvertFrom-StageText $item
        if ([int]$way.door -ge 0 -and $way.open -eq '0') {
            return [pscustomobject]@{ id = [int]$way.door; mid = Point $way.mid; mine = Point $way.mine
                beyond = Point $way.beyond }
        }
    }
    return $null
}
# Looks round suspects until one has a shut door.
function Get-AtDoor {
    foreach ($attempt in 1..8) {
        $who = Get-Suspect
        $door = Find-ShutDoor $who
        if ($door) { return [pscustomobject]@{ who = $who; door = $door } }
    }
    throw 'no suspect near a shut door'
}
function Move-To($Who, $P) { [void](Stage "teleport who=$Who pos=$(Join-Point $P)") }
function Open-Door-State($Door) {
    foreach ($item in (Stage 'doors range=100000').Items) {
        $d = ConvertFrom-StageText $item
        if ([int]$d.id -eq $Door.id) { return [int]$d.open }
    }
    return -1
}
function Watch($Who, [double]$Seconds, $Door) {
    $seen = [System.Collections.Generic.List[string]]::new()
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $d = Doing $Who
        $line = "activity=$($d.activity) montage=$($d.montage) held=$($d.held) aware=$($d.aware) fired=$($d.fired)"
        if ($Door) { $line += " door=$(Open-Door-State $Door)" }
        if ($seen.Count -eq 0 -or $seen[$seen.Count - 1] -ne $line) { $seen.Add($line) }
        Start-Sleep -Milliseconds 400
    }
    return $seen
}

function Invoke-Probe([string]$Name, [scriptblock]$Body) {
    if ($Only -notcontains $Name) { return }
    Say "`n== $Name"
    try {
        [void](Stage 'release')
        & $Body
    }
    catch { Say "$Name could not be run: $($_.Exception.Message)" }
}

$settings = @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Tactics' = 0
    'Features/CoverFire' = 0; 'Features/Throwables' = 0; 'Features/Search' = 0; 'Features/Placement' = 0 }
try {
    Start-GameTest -Settings $settings

    # ---- P1: which maps have squads that breach? --------------------------------------
    if ($Only -contains 'P1') {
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
            catch { Say "  $map could not be looked at: $($_.Exception.Message)" }
        }
    }

    Open-Mission -Map $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)

    # ---- P2: does our cover model match what a real round does? -----------------------
    Invoke-Probe 'P2' {
        foreach ($case in 1..3) {
            $at = Get-AtDoor
            $who = $at.who; $door = $at.door
            Set-Alone @($who)
            $ux = $door.beyond[0] - $door.mine[0]; $uy = $door.beyond[1] - $door.mine[1]
            $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1); $ux /= $n; $uy /= $n
            foreach ($shot in @(@('through the door', 0), @('through the wall beside it', 160))) {
                $mine = @(($door.mine[0] - $uy * $shot[1]), ($door.mine[1] + $ux * $shot[1]), $door.mine[2])
                $beyond = @(($door.beyond[0] - $uy * $shot[1]), ($door.beyond[1] + $ux * $shot[1]), $door.beyond[2])
                Move-To $who $mine; Move-To 'player' $beyond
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
            }
        }
        Say '  Compare health lost (of 1.00) with capped/uncapped damage above; armour takes some.'
    }

    # ---- P3: do alerted AI open closed doors on a move order? -------------------------
    Invoke-Probe 'P3' {
        foreach ($case in 1..3) {
            $at = Get-AtDoor
            Set-Alone @($at.who)
            Move-To $at.who $at.door.mine; Move-To 'player' $at.door.beyond
            [void](Stage "noise who=player pos=$(Join-Point $at.door.mine) tag=Gunshot")
            Start-Sleep -Seconds 2
            $away = @(($at.door.beyond[0] + 3 * ($at.door.beyond[0] - $at.door.mine[0])), `
                ($at.door.beyond[1] + 3 * ($at.door.beyond[1] - $at.door.mine[1])), $at.door.beyond[2])
            Move-To 'player' $away
            $r = Stage "activity who=$($at.who) kind=move pos=$(Join-Point $at.door.beyond)"
            $seen = Watch $at.who 8 $at.door
            $where = Point (Doing $at.who).pos
            Say ("  suspect $($at.who): $($r.Message); ended {0:0} cm from the far side, door open={1}" -f `
                (Gap $where $at.door.beyond), (Open-Door-State $at.door))
            foreach ($line in $seen) { Say "      $line" }
        }
    }

    # ---- P4: can any suspect run the kick-door activity, and still shoot? ------------
    Invoke-Probe 'P4' {
        foreach ($case in 1..3) {
            $at = Get-AtDoor
            Set-Alone @($at.who)
            Move-To $at.who $at.door.mine; Move-To 'player' $at.door.beyond
            [void](Stage "face who=$($at.who) at=player")
            $r = Stage "activity who=$($at.who) kind=kick id=$($at.door.id)"
            $seen = Watch $at.who 9 $at.door
            Say "  suspect $($at.who): $($r.Message); door open=$(Open-Door-State $at.door)"
            foreach ($line in $seen) { Say "      $line" }
        }
        foreach ($case in 1..2) {
            $at = Get-AtDoor
            Set-Alone @($at.who)
            Move-To $at.who $at.door.mine
            [void](Stage "give who=$($at.who) item=Grenade_Flashbang_V2")
            $r = Stage "activity who=$($at.who) kind=flash id=$($at.door.id)"
            $seen = Watch $at.who 10 $at.door
            Say "  suspect $($at.who), throw-through-door activity: $($r.Message)"
            foreach ($line in $seen) { Say "      $line" }
        }
    }

    # ---- P5: does the throw work, and where does it land? ----------------------------
    Invoke-Probe 'P5' {
        foreach ($montage in 1, 0) {
            Set-IniValue -Path (Get-TestPaths).Ini -Section 'Suspects' -Key 'ThrowMontage' -Value $montage
            Start-Sleep -Seconds 3
            foreach ($distance in 500, 1000, 1500) {
                $who = Get-Suspect
                Set-Alone @($who)
                $placed = Stage "place shooter=$who target=player dist=$distance covermin=0 covermax=0.05 seed=$distance" 120
                if (-not $placed.Ok) { Say "  $distance cm: no open spot"; continue }
                $aim = Point (ConvertFrom-StageText $placed.Message).at
                [void](Stage "give who=$who item=Grenade_Flashbang_V2")
                [void](Get-SessionLog); $from = (Get-SessionLog).Count
                $r = Stage "throwat who=$who at=player"
                $seen = Watch $who 6 $null
                $bang = @((Get-SessionLog) | Select-Object -Skip $from | Where-Object { $_ -match 'Grenade type \d+ went off at (-?\d+) (-?\d+)' })
                $landed = 'no bang'
                if ($bang.Count -and $bang[-1] -match 'went off at (-?\d+) (-?\d+) (-?\d+)') {
                    $landed = 'went off {0:0} cm from the aim' -f (Gap @([double]$Matches[1], [double]$Matches[2]) $aim)
                }
                Say "  montage=$montage, $distance cm: $($r.Message); $landed"
                foreach ($line in $seen) { Say "      $line" }
            }
        }
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Suspects' -Key 'ThrowMontage' -Value 1
    }

    # ---- P6: whom does a suspect's flashbang stun? ------------------------------------
    Invoke-Probe 'P6' {
        $who = Get-Suspect; $friend = Get-Suspect
        Set-Alone @($who, $friend)
        $placed = Stage "place shooter=$who target=player dist=300 covermin=0 covermax=0.05" 120
        if (-not $placed.Ok) { Say '  no open spot'; return }
        $p = ConvertFrom-StageText $placed.Message
        $a = Point $p.from; $b = Point $p.to
        $middle = @((($a[0] + $b[0]) / 2), (($a[1] + $b[1]) / 2), $p.from.Split(',')[2])
        Move-To $friend @(($middle[0] - ($b[1] - $a[1])), ($middle[1] + ($b[0] - $a[0])), ($a[2] + 92))
        [void](Stage "give who=$who item=Grenade_Flashbang_V2")
        [void](Stage "face who=$who at=player"); [void](Stage "face who=$friend at=$who")
        Start-Sleep -Seconds 1
        $r = Stage "bang who=$who pos=$(Join-Point @($middle[0], $middle[1], ([double]$middle[2] + 20)))"
        Start-Sleep -Milliseconds 600
        foreach ($pair in @(@('thrower', $who), @('friend', $friend), @('player', 'player'))) {
            $d = Doing $pair[1]
            Say "  $($pair[0]): stunned=$($d.stunned) flashStun=$($d.flashStun) blinded=$($d.blinded)  ($($r.Message))"
        }
    }

    # ---- P7: does scripted fire through cover send rounds? ----------------------------
    Invoke-Probe 'P7' {
        foreach ($distance in 50, 300, 1000) {
            $at = Get-AtDoor
            Set-Alone @($at.who)
            $ux = $at.door.beyond[0] - $at.door.mine[0]; $uy = $at.door.beyond[1] - $at.door.mine[1]
            $n = [math]::Max([math]::Sqrt($ux * $ux + $uy * $uy), 1); $ux /= $n; $uy /= $n
            $back = @(($at.door.mid[0] - $ux * $distance), ($at.door.mid[1] - $uy * $distance), $at.door.mine[2])
            Move-To $at.who $back; Move-To 'player' $at.door.beyond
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
        $who = Get-Suspect
        Set-Alone @($who)
        $armed = Stage "arm who=$who folder=revised weapon=Launcher_M320_Bang"
        if (-not $armed.Ok) { Say "  could not give a launcher: $($armed.Message)"; return }
        $placed = Stage "place shooter=$who target=player dist=1500 covermin=0 covermax=0.05" 120
        if (-not $placed.Ok) { Say '  no open spot'; return }
        [void](Get-SessionLog); $from = (Get-SessionLog).Count
        $r = Stage "throwat who=$who at=player"
        $seen = Watch $who 8 $null
        $bangs = @((Get-SessionLog) | Select-Object -Skip $from | Where-Object { $_ -match 'went off|through cover|TACTICS' })
        Say "  $($r.Message)"
        foreach ($line in $seen) { Say "      $line" }
        foreach ($line in $bangs) { Say "      $($line -replace '^.*?\] ', '')" }
    }

    Say "`nLog: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}
Write-Host "`nAnswers: $answers"
