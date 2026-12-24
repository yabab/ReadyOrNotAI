# What civilians do (docs/design-movement-civilians.md), each from what it has seen and heard:
#   1 by temperament, to a shot 15 m off: the freezer stops and looks, the hider and the
#     runner make for somewhere away from it, the complier gets down, the defiant is the
#     game's own; nobody running passes within 3 m of where the shot was;
#   2 a shot 5 m off: the freezer stays where they are and gets down, the runner leaves;
#   3 a gunman 3 m in front aiming: no movement;
#   4 an armed suspect they have not seen or heard: nothing happens;
#   5 you shouting at them: the complier gives up, and nobody runs off meanwhile;
#   6 Civilians=0: the game's civilians.
# Where a check cannot be set up (too few civilians, no way to stage it) it is reported as
# skipped, not as passed. Exit 1 on any failure. About six minutes.
param([string[]]$Mission = @('RoN_Valley_BarricadedSuspects_Core', 'RoN_Dealer_BarricadedSuspects_Core',
        'RoN_Gas_BarricadedSuspects_Core'))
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
function Civ($Who) { Fields "civ who=$Who" }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Gap($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }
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
                crouch = $status.crouch; state = $civ.state; refuge = $civ.refuge })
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
    [void](Stage "civ who=$id temper=$Temper reset=1")
    return $id
}
# A shot heard `$Away` cm to one side of them, made by a suspect who is nowhere near.
function Send-Shot($Civ, $Suspect, [double]$Away) {
    $at = Get-Where $Civ
    $bang = @(($at[0] + $Away), $at[1], $at[2])
    [void](Stage "noise who=$Suspect pos=$(Join-Point $bang) tag=Gunshot")
    return $bang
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
    $player = [int]@($characters | Where-Object { $_.role -eq 'player' })[0].id
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    $civilians = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    Assert-That ($civilians.Count -ge 3 -and $suspects.Count -ge 1) `
        "characters to use ($($civilians.Count) civilians, $($suspects.Count) armed suspects)"
    foreach ($id in $civilians) { $script:turns.Enqueue($id) }
    $base = Get-Where 'player'
    $arrested = $false
    $gunman = $suspects[0]
    # The other suspects out of the way; officers stay where they are.
    $keep = @($civilians) + @($gunman) + @($characters | Where-Object { $_.role -eq 'swat' } | ForEach-Object { [int]$_.id })
    [void](Stage "park keep=$($keep -join ',')")

    # ---- 4 first, before any noise: what is not sensed does nothing --------------------
    [void](Stage 'navsample count=600 radius=7000' 120)
    $who = Get-Civilian
    $hidden = Stage "hide who=$gunman from=$who min=600 max=1500"
    if (-not $hidden.Ok) { Skip-Check "4: nowhere to hide the gunman ($($hidden.Message))" }
    else {
        [void](Stage "hold who=$gunman on=1")
        [void](Stage "civ who=$who reset=1")
        $start = Get-Where $who
        $samples = Watch-Civilian $who 3
        $states = @($samples | ForEach-Object { $_.state } | Select-Object -Unique)
        # Seeing an officer is allowed to make them watch; nothing else may.
        $other = @($states | Where-Object { $_ -notin 'stock', 'watch' })
        $moved = Gap $start $samples[$samples.Count - 1].at
        Assert-That ($other.Count -eq 0) ("4: an unseen, unheard gunman changes nothing ({0}, moved {1:0} cm)" -f ($states -join ','), $moved)
    }
    [void](Stage 'release')

    # ---- 3: a gunman in front of them --------------------------------------------------
    $who = New-Civilian 'runner'
    if ($null -eq $who) { Skip-Check '3: no civilian left' }
    else {
        $at = Get-Where $who
        $seen = $false
        foreach ($offset in @(@(300, 0), @(-300, 0), @(0, 300), @(0, -300))) {
            $spot = @(($at[0] + $offset[0]), ($at[1] + $offset[1]), $at[2])
            Move-To $gunman $spot
            [void](Stage "hold who=$gunman on=1")
            [void](Stage "face who=$who at=$gunman")
            [void](Stage "face who=$gunman at=$who")
            [void](Stage "aim who=$gunman seconds=20")
            Start-Sleep -Milliseconds 1600
            if ([double]((Civ $who).gunman -split '@')[0] -ge 0) { $seen = $true; break }
        }
        if (-not $seen) { Skip-Check '3: the civilian never saw the gunman' }
        else {
            $start = Get-Where $who
            $samples = Watch-Civilian $who 3
            $moved = Gap $start $samples[$samples.Count - 1].at
            $state = $samples[$samples.Count - 1].state
            Assert-That ($state -eq 'freeze' -and $moved -lt 60) ("3: a gun on them, they freeze ({0}, moved {1:0} cm)" -f $state, $moved)
        }
    }
    [void](Stage 'release')
    # Out of the way for good: from here on only the source of the shots.
    [void](Stage "park keep=$(@($keep | Where-Object { $_ -ne $gunman }) -join ',')")

    # ---- 1: a shot far off, by temperament ---------------------------------------------
    # Hearing places a shot only roughly: believed within 10 m it counts as close.
    $far = @{ complier = 'cower'; freezer = 'alert'; hider = 'hide'; runner = 'flee'; defiant = 'stock' }
    $close = @{ complier = 'cower'; freezer = 'cower'; hider = 'hide'; runner = 'flee'; defiant = 'stock' }
    foreach ($temper in 'complier', 'freezer', 'hider', 'runner', 'defiant') {
        $who = New-Civilian $temper
        if ($null -eq $who) { Skip-Check "1: no civilian left for the $temper"; continue }
        [void](Stage "set who=$who stress=0.1")
        $start = Get-Where $who
        $bang = Send-Shot $who $gunman 1500
        Start-Sleep -Milliseconds 600
        $civ = Civ $who
        $heard = @($civ.gunfire -split '@')
        if ([double]$heard[0] -lt 0) {
            Skip-Check "1: the $temper did not hear it"
            [void](Stage "civ who=$who reset=1")
            continue
        }
        $expect = if ([double]$heard[1] -lt 1000) { $close } else { $far }
        Assert-That ($civ.state -eq $expect[$temper]) "1: $temper, a shot 15 m off (believed $($heard[1]) cm): $($civ.state) (expected $($expect[$temper]))"
        if ($temper -in 'runner', 'hider' -and $civ.state -eq $expect[$temper]) {
            $samples = Watch-Civilian $who 8
            $nearest = ($samples | ForEach-Object { Gap $_.at $bang } | Measure-Object -Minimum).Minimum
            $end = $samples[$samples.Count - 1]
            $went = Gap $start $end.at
            if ($end.refuge -eq 'nowhere') { Skip-Check "1: the $temper found no refuge there" }
            else {
                Assert-That ($went -gt 50) ("1: the {0} goes somewhere ({1:0} cm, {2})" -f $temper, $went, $end.refuge)
                Assert-That ($nearest -ge 300) ("1: the {0} never passes within 3 m of the shot (nearest {1:0} cm)" -f $temper, $nearest)
            }
        }
        [void](Stage 'release')
        [void](Stage "civ who=$who reset=1")
    }

    # ---- 2: a shot close by ------------------------------------------------------------
    foreach ($temper in 'freezer', 'runner') {
        $who = New-Civilian $temper
        if ($null -eq $who) { Skip-Check "2: no civilian left for the $temper"; continue }
        [void](Stage "set who=$who stress=0.1")
        Start-Sleep -Milliseconds 500
        $start = Get-Where $who
        [void](Send-Shot $who $gunman 500)
        $samples = Watch-Civilian $who 4
        if ([double]((Civ $who).gunfire -split '@')[0] -lt 0) {
            Skip-Check "2: the $temper did not hear it"
            [void](Stage "civ who=$who reset=1")
            continue
        }
        $moved = Gap $start $samples[$samples.Count - 1].at
        if ($temper -eq 'freezer') {
            $down = @($samples | Where-Object { $_.crouch -eq '1' }).Count
            Assert-That ($moved -lt 60 -and $down -gt 0) ("2: the freezer stays and gets down (moved {0:0} cm, down in {1} samples)" -f $moved, $down)
        }
        else {
            $ran = @($samples | Where-Object { $_.speed -gt 50 }).Count
            if ($samples[$samples.Count - 1].refuge -eq 'nowhere') { Skip-Check '2: the runner found nowhere to run to' }
            else { Assert-That ($ran -gt 0) "2: the runner moves (speeds over 50 in $ran samples)" }
        }
        [void](Stage 'release')
        [void](Stage "civ who=$who reset=1")
    }

    # ---- 5: you shout at them ----------------------------------------------------------
    foreach ($temper in 'complier', 'freezer', 'hider', 'runner') {
        $who = New-Civilian $temper
        if ($null -eq $who) { Skip-Check "5: no civilian left for the $temper"; continue }
        $at = Get-Where $who
        Move-To 'player' @(($at[0] + 250), $at[1], $at[2])
        [void](Stage "face who=player at=$who")
        [void](Stage "face who=$who at=player")
        $gave = $false
        foreach ($shout in 1..8) {
            [void](Stage 'yell who=player')
            Start-Sleep -Seconds 2
            if ((Fields "state who=$who").surrendered -eq '1') { $gave = $true; break }
        }
        $fled = (Gap $at (Get-Where $who)) -gt 250
        if ($temper -eq 'complier') { Assert-That $gave "5: the complier gives up when shouted at" }
        else { Write-Host "info 5: $temper gave up: $gave" }
        Assert-That (-not $fled) "5: the $temper does not run off while you are on them"
        if ($gave -and -not $arrested) {
            [void](Stage "order kind=restrain target=$who")
            $until = (Get-Date).AddSeconds(40)
            while ((Get-Date) -lt $until -and (Fields "state who=$who").arrested -ne '1') { Start-Sleep -Seconds 1 }
            if ((Fields "state who=$who").arrested -eq '1') { $arrested = $true; Assert-That $true '5: and your officers restrain them as before' }
            else { Skip-Check '5: the officers did not restrain them in 40 s' }
        }
        Move-To 'player' $base
    }

    # ---- 6: switched off ---------------------------------------------------------------
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key 'Civilians' -Value 0
    Start-Sleep -Seconds 2.5
    $who = Get-Civilian
    if ($null -eq $who) { Skip-Check '6: no civilian left' }
    else {
        [void](Stage "civ who=$who temper=runner reset=1")
        $from = (Get-SessionLog).Count
        [void](Send-Shot $who $gunman 500)
        $samples = Watch-Civilian $who 3
        $lines = @(Get-SessionLog | Select-Object -Skip $from | Where-Object { $_ -match 'civilian .*(->|the game weighs|refuge)' })
        $states = @($samples | ForEach-Object { $_.state } | Select-Object -Unique)
        Assert-That ($states.Count -eq 1 -and $states[0] -eq 'stock' -and $lines.Count -eq 0) `
            "6: with Civilians=0 nothing is done to them ($($states -join ','), $($lines.Count) log lines)"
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
