# Hiding and fleeing find somewhere to go (docs/design-movement-civilians.md), on any mission:
#   civrefuge.ps1 -Map RoN_Tower_BarricadedSuspects_Core?game=coop
# (Some missions, Hospital among them, have nobody in them unless opened for co-op.)
# One civilian after another, hider and runner by turns: you near them but out of their sight,
# a shot 12 m off, heard. Each one it moves to hide or flee must set off for a refuge and
# walk. "Nowhere to go" passes only where the game, asked for 150 spots round them, has next
# to none that will do (a dead end beside the shot). On the Valley also from the upper floor
# room where they found nowhere (the only way out of it starts towards the shot).
# A case that cannot be staged says why; fewer than four staged fails. Exit 1 on any failure.
# About four minutes (an estimate).
param([string]$Map = 'RoN_Valley_BarricadedSuspects_Core', [int]$Civilians = 8)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')   # Stage, Fields, Point, Get-Lines and the like
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The gunman who makes the shots, somewhere the civilian cannot see him.
function Hide-Gunman($From) {
    foreach ($id in $script:gunmen) {
        $state = Fields "state who=$id"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        foreach ($range in @(@(1500, 3000), @(800, 1500))) {
            if ((Stage "hide who=$id from=$From min=$($range[0]) max=$($range[1])" 120).Ok) {
                [void](Stage "hold who=$id on=1")
                # The others too: one wandering up to the civilian freezes them where they are.
                foreach ($other in $script:gunmen | Where-Object { $_ -ne $id }) {
                    [void](Stage "hide who=$other from=$From min=1500 max=3500" 120)
                    [void](Stage "hold who=$other on=1")
                }
                return $id
            }
        }
    }
    return $null
}

# The civilian hears a shot at $Bang and must find somewhere. $true when the case could be
# staged; its verdict is asserted here.
function Test-Refuge([int]$Who, [string]$Temper, $Bang, [string]$What) {
    [void](Stage 'release')
    [void](Stage "civ who=$Who temper=$Temper reset=1")
    [void](Stage "set who=$Who stress=0.1")
    # The game wakes those near the player: nearer if the first place out of sight does not.
    $awake = $false
    foreach ($range in @(@(600, 1500), @(300, 900), @(200, 600))) {
        if (-not (Stage "hide who=player from=$Who min=$($range[0]) max=$($range[1])" 120).Ok) { continue }
        Start-Sleep -Seconds 1
        $awake = (Fields "status who=$Who").relevant -eq '1'
        if ($awake) { break }
    }
    if (-not $awake) { Write-Host "skip ${What}: you could not get near out of their sight, or they sleep on"; return $false }
    $gunman = Hide-Gunman $Who
    if ($null -eq $gunman) { Write-Host "skip ${What}: the gunman could not be hidden"; return $false }
    [void](Stage "civ who=$Who reset=1")
    [void](Stage "set who=$Who stress=0.1")
    $start = Point (Fields "status who=$Who").pos
    if (-not (Stage "shot who=$gunman pos=$(Join-Point $Bang)").Ok) { Write-Host "skip ${What}: no shot"; return $false }
    $civ = $null
    $until = (Get-Date).AddSeconds(4)
    do {
        Start-Sleep -Milliseconds 300
        $civ = Fields "civ who=$Who"
    } while ($civ.state -notin 'hide', 'flee' -and (Get-Date) -lt $until)
    if ($civ.state -notin 'hide', 'flee') { Write-Host "skip ${What}: it has them $($civ.state), not hiding or fleeing"; return $false }
    $state = $civ.state
    $danger = $civ.danger
    $last = $start
    $walked = 0.0
    $nowhere = $false
    $there = $false
    $until = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $until) {
        $now = Point (Fields "status who=$Who").pos
        $walked += Gap $last $now
        $last = $now
        $civ = Fields "civ who=$Who"
        if ($civ.refuge -eq 'nowhere') { $nowhere = $true; break }
        if ($civ.refuge -eq 'there') { $there = $true; break }
        if ($walked -gt 300) { break }
        Start-Sleep -Milliseconds 300
    }
    if ($nowhere) {
        # Is there really nothing? Ask the game for many more spots than the search weighs.
        $survey = Stage "refuge who=$Who state=$state danger=$danger samples=150" 120
        $allowed = if ($survey.Message -match 'allowed (\d+) of (\d+)') { [int]$Matches[1] } else { -1 }
        Assert-That ($allowed -ge 0 -and $allowed -le 7) `
            "${What}: nowhere to $state to, and the game has next to nothing either ($($survey.Message))"
    }
    else {
        Assert-That ($there -or $walked -gt 300) ("{0}: they {1} ({2:0} cm walked, {3})" -f $What, $state, $walked, $civ.refuge)
    }
    return $true
}

$out = Join-Path $repo ('out\tests\civrefuge-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Civilians' = 1; 'Features/Movement' = 1; 'Features/SurpriseSurrender' = 0
        'Debug/Trace' = 1 }
    Open-Mission $Map
    Write-Host "map $Map"
    [void](Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    $people = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    $officers = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($people.Count -ge 4 -and $suspects.Count -ge 1) `
        "characters to use ($($people.Count) civilians, $($suspects.Count) armed suspects)"
    $script:gunmen = @($suspects | Select-Object -First 3)
    [void](Stage "park keep=$((@($people) + $script:gunmen + @($officers)) -join ',')")
    [void](Stage 'navsample count=600 radius=7000' 120)

    if ($Map -like '*_Valley_*') {
        # The room on the upper floor: shots that come from beyond its only way out.
        $k = 0
        foreach ($temper in 'runner', 'hider') {
            foreach ($bang in '482,-549,733', '286,-1875,779') {
                $who = $people[$k % $people.Count]; $k++
                [void](Stage 'release')
                if (-not (Stage "teleport who=$who nav=1 pos=-816,-456,733").Ok) { Assert-That $false "upper floor: put there"; continue }
                Start-Sleep -Seconds 1
                $done = Test-Refuge $who $temper (Point $bang) "upper floor, $temper, shot at $bang"
                Assert-That $done "upper floor, $temper, shot at ${bang}: staged"
            }
        }
    }

    $staged = 0
    $turn = 0
    foreach ($who in $people) {
        if ($staged -ge $Civilians) { break }
        $state = Fields "state who=$who"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        $temper = @('runner', 'hider')[$turn % 2]
        $at = Point (Fields "status who=$who").pos
        $angle = $turn * [math]::PI / 2
        $bang = @(($at[0] + 1200 * [math]::Cos($angle)), ($at[1] + 1200 * [math]::Sin($angle)), $at[2])
        $turn++
        if (Test-Refuge $who $temper $bang "civilian $who ($temper)") { $staged++ }
    }
    Assert-That ($staged -ge 4) "at least four civilians staged where they stand ($staged)"
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
