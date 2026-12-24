# How AI move (docs/design-movement-civilians.md):
#   1 a suspect walking with no target never tops your sprint, and with the gun up on
#     someone never tops your walk;
#   2 a calm civilian ordered to walk stays at a stroll, and the master switch gives the
#     game's speeds back;
#   3 an AI under fire is down within half a second and no faster than a crouch, and up
#     again once it is quiet;
#   4 an officer left standing in a doorway steps out of it;
#   5 you walking at an officer: they are out of your way before you reach them;
#   6 an officer ordered across your line of fire does not step into it;
#   7 someone who has given up is never moved, crouched or slowed;
#   8 no AI shot is taken while running (from the shot log).
# Checks 4 to 6 are staged on open floor and at a door of the mission; where one cannot be
# set up it is reported as skipped, not as passed. Exit 1 on any failure. About five minutes.
param([string]$Mission = 'RoN_Valley_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
$skipped = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Skip-Check([string]$What) { Write-Host "skip $What"; $skipped.Add($What) }
function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Get-Pace($Who) { Fields "pace who=$Who" }
function Get-Status($Who) { Fields "status who=$Who" }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Gap($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }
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
# The top speed once they have had a second to get going or to slow down.
function Top-Speed($Samples) {
    if (-not $Samples) { return $null }
    $from = $Samples[0].t.AddSeconds(1)
    return ($Samples | Where-Object { $_.t -ge $from } | Measure-Object -Property speed -Maximum).Maximum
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

    $probe = Get-Pace $suspects[0]
    Assert-That ([double]$probe.base -gt 0) "speeds can be read (base $($probe.base), gait $($probe.gait) cm/s)"

    # The subjects of checks 1, 2, 3 and 7 alone: nobody to shoot at them or be shot.
    $civ = if ($here.civilians.Count) { $here.civilians[0] } else { $null }
    Set-Alone (@($suspects[0], $suspects[1], $suspects[2]) + @($civ | Where-Object { $_ }))

    # ---- 1: a suspect walking ----------------------------------------------------------
    $who = $suspects[0]
    $samples = Watch-Walk $who 6
    if (-not $samples) { Skip-Check '1: no walk was taken' }
    else {
        $top = Top-Speed $samples
        Assert-That ($top -le 431) "1: no target, never above your sprint (top $top cm/s)"
    }
    [void](Stage "aim who=$who seconds=20")
    $samples = Watch-Walk $who 6
    if (-not $samples) { Skip-Check '1: no walk was taken with the gun up' }
    else {
        $top = Top-Speed $samples
        $held = @($samples | Where-Object { $_.cap -gt 0 -and $_.cap -le 241 }).Count
        Assert-That ($held -gt 0 -and $top -le 255) "1: gun up, never above your walk (top $top cm/s, $held samples held to 240)"
    }

    # ---- 2: a calm civilian ------------------------------------------------------------
    if (-not $civ) { Skip-Check '2: no civilian in this mission' }
    else {
        $samples = Watch-Walk $civ 6 800 2000
        if (-not $samples) { Skip-Check '2: no walk was taken' }
        else {
            $top = Top-Speed $samples
            Assert-That ($top -le 185) "2: a calm civilian strolls (top $top cm/s)"
        }
        [void](Stage 'master on=0')
        Start-Sleep -Seconds 1
        $p = Get-Pace $civ
        Assert-That ([math]::Abs([double]$p.mult - [double]$p.base) -lt 0.002 -and [double]$p.cap -eq 0) `
            "2: master off gives the game's speed back (multiplier $($p.mult), the game's $($p.base))"
        [void](Stage 'master on=1')
    }

    # ---- 3: under fire -----------------------------------------------------------------
    $who = $suspects[1]
    [void](Stage "set who=$who suppression=0.8")
    Start-Sleep -Milliseconds 500
    $state = Get-Status $who
    Assert-That ($state.crouch -eq '1') "3: down within half a second of coming under fire"
    $samples = Watch-Walk $who 5
    if ($samples) {
        $top = Top-Speed $samples
        Assert-That ($top -le 230) "3: no faster than a crouch while down (top $top cm/s)"
    }
    else { Skip-Check '3: no walk was taken while down' }
    [void](Stage "set who=$who suppression=0")
    Start-Sleep -Seconds 4
    $p = Get-Pace $who
    Assert-That ($p.down -eq '0') "3: up again once it is quiet"
    [void](Stage 'release')

    # ---- 7: given up -------------------------------------------------------------------
    $who = $suspects[2]
    [void](Stage "surrender who=$who")
    Start-Sleep -Seconds 2
    $before = Get-Status $who
    [void](Stage "set who=$who suppression=0.9")
    Start-Sleep -Seconds 2
    $p = Get-Pace $who
    $after = Get-Status $who
    Assert-That ($p.down -eq '0' -and [double]$p.cap -eq 0 -and (Gap (Point $before.pos) (Point $after.pos)) -lt 40) `
        "7: someone who gave up is left alone (crouched by NeoAI $($p.down), cap $($p.cap))"
    [void](Stage 'release')

    # ---- the mission again: a fight, then your officers --------------------------------
    Open-Mission $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $here = Get-Cast

    # ---- 8: running and shooting (before anyone is parked) -------------------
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
    $rounds = @(Get-SessionLog | Where-Object { $_ -match 'shot-record \{' } | ForEach-Object {
            if ($_ -match '"shrole":"(\w+)".*"speed":([\d.]+)') {
                if ($Matches[1] -ne 'player') { [double]$Matches[2] }
            }
        })
    if ($rounds.Count -lt 5) { Skip-Check "8: only $($rounds.Count) AI rounds were fired" }
    else {
        $top = ($rounds | Measure-Object -Maximum).Maximum
        Assert-That ($top -le 265) "8: nobody shot while running ($($rounds.Count) rounds, fastest shooter $top cm/s)"
    }

    $officers = (Get-Cast).officers
    if (-not $officers.Count) { throw 'no SWAT left after the fight' }
    Set-Alone $officers

    # ---- 4: a doorway ------------------------------------------------------------------
    $officer = $officers[0]
    $door = $null
    foreach ($item in (Stage "rooms who=$officer").Items) {
        $way = ConvertFrom-StageText $item
        if ([int]$way.door -ge 0) {
            $door = [pscustomobject]@{ id = [int]$way.door; mid = Point $way.mid; mine = Point $way.mine }
            break
        }
    }
    if (-not $door) { Skip-Check '4: no door near the officer' }
    else {
        [void](Stage "door id=$($door.id) who=$officer action=open")
        Start-Sleep -Seconds 1
        # You, far off, so that nothing calls them.
        $spot = @($door.mid[0], $door.mid[1], $door.mine[2])
        Move-To $officer $spot
        $noted = $false
        $until = (Get-Date).AddSeconds(5)
        while ((Get-Date) -lt $until) {
            $p = Get-Pace $officer
            if ($p.note -eq 'out_of_a_doorway') { $noted = $true }
            Start-Sleep -Milliseconds 250
        }
        $after = Point (Get-Status $officer).pos
        $moved = Gap $spot $after
        Assert-That ($moved -ge 60) ("4: out of the doorway within 5 s ({0:0} cm from the middle, note seen {1})" -f $moved, $noted)
    }

    # ---- 5 and 6: you, on open floor ---------------------------------------------------
    $arena = Stage 'arena radius=350' 120
    if (-not $arena.Ok) { Skip-Check "5 and 6: $($arena.Message)" }
    else {
        $floor = Point (ConvertFrom-StageText $arena.Message).pos
        $z = $floor[2] + 92
        $middle = @($floor[0], $floor[1], $z)
        $west = @(($floor[0] - 300), $floor[1], $z)

        $officer = $officers[0]
        Move-To $officer $middle
        Move-To 'player' $west
        [void](Stage "face who=player at=$officer")
        Start-Sleep -Milliseconds 500
        [void](Stage "motion who=player mode=walk to=$(Join-Point @(($floor[0] + 300), $floor[1], $z)) speed=200")
        $near = 1e9
        $until = (Get-Date).AddSeconds(3)
        while ((Get-Date) -lt $until) {
            $mine = Point (Get-Status 'player').pos
            $theirs = Point (Get-Status $officer).pos
            $near = [math]::Min($near, (Gap $mine $theirs))
            Start-Sleep -Milliseconds 50
        }
        [void](Stage 'motion who=player mode=stop')
        Assert-That ($near -ge 75) ("5: out of your way before you got there (nearest {0:0} cm)" -f $near)
        [void](Stage 'release')

        $south = @($floor[0], ($floor[1] - 250), $z)
        $north = @($floor[0], ($floor[1] + 250), $z)
        Move-To $officer $south
        Move-To 'player' $west
        [void](Stage "face who=player pos=$(Join-Point @(($floor[0] + 300), $floor[1], $z))")
        [void](Stage 'set who=player aim=1')
        Start-Sleep -Milliseconds 500
        $walk = Stage "walk who=$officer to=$(Join-Point $north)"
        if (-not $walk.Ok) { Skip-Check "6: the officer would not walk ($($walk.Message))" }
        else {
            $clear = 1e9; $waited = $false
            $until = (Get-Date).AddSeconds(5)
            while ((Get-Date) -lt $until) {
                $at = Point (Get-Status $officer).pos
                # Your line: from you, due east.
                if ($at[0] -ge $west[0] + 30) { $clear = [math]::Min($clear, [math]::Abs($at[1] - $floor[1])) }
                if ((Get-Pace $officer).note -eq 'waiting_for_a_line_of_fire') { $waited = $true }
                Start-Sleep -Milliseconds 50
            }
            Assert-That ($clear -ge 40) ("6: never stepped into your line of fire (nearest {0:0} cm, waited {1})" -f $clear, $waited)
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
if ($skipped.Count) { Write-Host "skipped:"; $skipped | ForEach-Object { Write-Host "  $_" } }
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
