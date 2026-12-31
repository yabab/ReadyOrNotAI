# Suspects who come for a VIP under escort (docs/design-vip.md), on a map that has a VIP.
#   -Part order  everybody else dealt with first: a group is sent in, and Bring Order to Chaos
#                stays ticked; they look the level over; with nobody beside the VIP one of them
#                kills them; the mission then stays open, with an objective that says how it ends.
#   -Part some   with everybody still up nothing happens; with one left they come, and that one joins.
# God mode is on for you throughout. A case that cannot be staged fails. Exit 1 on any failure.
# About a minute and a half a part, plus the game's own loading.
param([ValidateSet('order', 'some')][string]$Part = 'order', [string]$Map = 'RoN_WetMarket_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Wait-For([double]$Seconds, [scriptblock]$Test) {
    $until = (Get-Date).AddSeconds($Seconds)
    do { if (& $Test) { return $true }; Start-Sleep -Milliseconds 200 } while ((Get-Date) -lt $until)
    return $false
}
function Get-Suspects { @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id }) }
function Get-Vip { Fields 'vip mode=status' }
function Get-Objectives { (Stage 'vip mode=objectives').Message }
# You beside them, taking them along. Whether the game went along with it.
function Start-Escort($Who) {
    $at = Point (Fields "status who=$Who").pos
    foreach ($side in @(90, 0), @(-90, 0), @(0, 90), @(0, -90)) {
        $to = @(($at[0] + $side[0]), ($at[1] + $side[1]), $at[2])
        if ((Stage "teleport who=player pos=$(Join-Point $to) nav=1").Ok) { break }
    }
    [void](Stage "face who=player at=$Who")
    [void](Stage "vip mode=escort who=$Who")
    return Wait-For 5 { (Get-Vip).escorted -eq '1' }
}

$out = Join-Path $repo ("out\tests\vip-$Part-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Tactics' = 1; 'Features/Movement' = 1 }
    Open-Mission $Map
    [void](Stage 'god on=1')
    $vip = @((Stage 'vip mode=status').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } | Where-Object { $_.stock -eq '1' })
    Assert-That ($vip.Count -ge 1) "the level has a VIP of the game's own ($($vip.Count))"
    if (-not $vip.Count) { throw 'nobody to escort on this map' }
    $who = [int]$vip[0].id
    $level = @(Get-Suspects | Where-Object { $_ -ne $who })
    # In cuffs, as they are before the game lets anybody take them along.
    [void](Stage "cuff who=$who")

    if ($Part -eq 'some') {
        Assert-That (Start-Escort $who) 'the VIP is taken along'
        Start-Sleep -Seconds 3
        Assert-That ((Get-Vip).active -eq '0') "nobody comes with $($level.Count) suspects still up"
        [void](Stage 'vip mode=leave')
        [void](Wait-For 5 { (Get-Vip).escorted -eq '0' })
        foreach ($id in $level | Select-Object -Skip 1) { [void](Stage "down who=$id") }
    }
    else {
        foreach ($id in $level) { [void](Stage "down who=$id") }
        $ticked = Wait-For 20 { (Get-Objectives) -match 'Order\w*:1' }
        Assert-That $ticked 'Bring Order to Chaos is ticked before the escort'
        Write-Host "     $(Get-Objectives)"
    }

    $from = Get-LogMark
    Assert-That (Start-Escort $who) 'the VIP is taken along'
    Assert-That (Wait-For 3 { (Get-Vip).active -eq '1' }) 'they are sent for'
    $sent = Wait-For 30 { $v = Get-Vip; $v.waiting -eq '0' -and [int]$v.came -gt 0 }
    $v = Get-Vip
    Write-Host "     $((Stage 'vip mode=status').Message)"
    Assert-That $sent "all of them come in ($($v.came), $($v.waiting) still to come)"
    # Between the shares the ini gives, rounded.
    Assert-That ([int]$v.came -ge [math]::Floor(0.5 * [int]$v.tabled) -and [int]$v.came -le [math]::Ceiling(0.8 * [int]$v.tabled)) `
        "as many as the settings say ($($v.came) for $($v.tabled) tabled)"
    if ($Part -eq 'some') { Assert-That ([int]$v.joined -eq 1) "the one left joins them ($($v.joined))" }
    $you = Point (Fields 'status who=player').pos
    $ways = @(Get-Lines $from 'hunt: one of .* comes in at')
    $ways | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
    $near = @($ways | Where-Object { $_ -match 'comes in at (-?\d+) (-?\d+) (-?\d+)' -and (Gap @([double]$Matches[1], [double]$Matches[2]) $you) -lt 1500 }).Count
    Assert-That ($near -eq 0) "none came in close to you ($near of $($ways.Count))"
    $places = @($ways | ForEach-Object { if ($_ -match 'comes in at (-?\d+ -?\d+ -?\d+)') { $Matches[1] } } | Sort-Object -Unique).Count
    Assert-That ($ways.Count -eq [int]$v.came -and $places -gt [int]$v.came / 2) "each by a way of their own, all over the level ($places places for $($v.came))"
    if ($Part -eq 'order') { Assert-That ((Get-Objectives) -match 'Order\w*:1') 'Bring Order to Chaos is still ticked' }

    # They look the level over.
    $new = @(Get-Suspects | Where-Object { $_ -ne $who -and $_ -notin $level })
    $was = @{}; foreach ($id in $new) { $was[$id] = Point (Fields "status who=$id").pos }
    Start-Sleep -Seconds 12
    $moved = @($new | Where-Object { (Gap $was[$_] (Point (Fields "status who=$_").pos)) -gt 300 }).Count
    Assert-That ($new.Count -gt 0 -and $moved -gt 0) "they walk the level ($moved of $($new.Count) moved)"

    if ($Part -eq 'order') {
        # The VIP left alone, you out of the way, and one of them brought to where they can see them.
        [void](Stage 'vip mode=leave')
        [void](Wait-For 5 { (Get-Vip).escorted -eq '0' })
        [void](Stage "hide who=player from=$who min=2500 max=9000" 60)
        $placed = $false
        foreach ($id in $new) {
            if ((Stage "place shooter=$id target=$who dist=700 covermin=0.9 seed=7" 60).Ok) { $placed = $true; break }
        }
        [void](Stage 'release')
        Assert-That $placed 'one of them has the VIP in view'
        Assert-That (Wait-For 45 { (Get-Vip).lost -eq '1' }) 'they kill the VIP nobody is with'
        Get-Lines $from 'finds the VIP|vip: |mission: ' | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
        Start-Sleep -Seconds 8
        Assert-That (@(Get-Lines $from 'mission: the VIP is lost, it stays open').Count -eq 1) 'the mission stays open'
        $objectives = Get-Objectives
        Write-Host "     $objectives"
        Assert-That ($objectives -match 'VIP_Escort\w*:2') 'bringing them out has failed'
        Assert-That ($objectives -match '(^| )Objective:0') 'an objective says to leave'
        Assert-That ([bool](Fields 'status who=player').pos) 'you are still on the level'
    }
    Assert-That (@(Get-Lines 0 'FAULT').Count -eq 0) 'no fault'
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
