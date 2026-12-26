# Suspects lying in wait for a fight they have heard ([Features] Ambush), with the game's own
# gunfire: the player empties a few rounds where one suspect stood.
#   - nobody has set out before a noise;
#   - others, out of earshot of nothing else, go and hold a place off a doorway or passageway,
#     with the gun up on it, out of most of the sight of whoever comes through;
#   - coming through that way, the player is fired on;
#   - with Ambush=0 nobody goes.
# The chance to go is set to 1 and the wait to a second or two, so that one launch says
# something; the chance itself is unit tested. Exit 1 on any failure. About four minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-Ambush([int]$Id) { Fields "ambush who=$Id" }
function Fire-Shots { foreach ($n in 1..3) { [void](Stage 'trigger secs=0.2' 30); Start-Sleep -Milliseconds 700 } }

$out = Join-Path $repo ('out\tests\ambush-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Ambush' = 1; 'Features/Tactics' = 1
        'Features/SurpriseSurrender' = 0; 'ambush/join_chance' = '1,1,1,1,1'; 'ambush/delay_max_seconds' = 2
        'ambush/quiet_seconds' = 8 }
    Open-Mission 'RoN_Dealer_BarricadedSuspects_Core'
    [void](Stage 'god on=1')
    $count = Initialize-Cast
    Assert-That ($count -ge 3) "there are suspects to stage with ($count)"
    $ids = @($script:castInPlay)

    $early = @($ids | Where-Object { (Get-Ambush $_).phase -ne '0' }).Count
    Assert-That ($early -eq 0) "nobody is setting up before anything is heard ($early)"

    # The one whose place the shots come from is taken out of it: the others only hear.
    $first = $ids[0]
    $from = Point (Fields "state who=$first").pos
    Remove-Suspect $first
    $ids = @($ids | Where-Object { $_ -ne $first })
    [void](Stage "teleport who=player pos=$(Join-Point $from)")
    $mark = Get-LogMark
    Fire-Shots

    # Somewhere a suspect has settled, or nobody is going to.
    $holding = @{}
    $seen = @{}
    $until = (Get-Date).AddSeconds(45)
    while ((Get-Date) -lt $until) {
        foreach ($id in $ids) {
            $a = Get-Ambush $id
            if ($a.phase -ne '0') { $seen[$id] = [int]$a.phase }
            if ($a.phase -eq '4') { $holding[$id] = $a }
        }
        $going = @($ids | Where-Object { (Get-Ambush $_).phase -match '^[123]$' }).Count
        if ($holding.Count -and -not $going) { break }
        Start-Sleep -Seconds 2
    }
    Start-Sleep -Seconds 3   # the gun comes up
    foreach ($line in @(Get-Lines $mark '\] ambush')) { Write-Host "  $($line -replace '^.*?\] ', '')" }
    Assert-That ($seen.Count -ge 1) "some who heard it set out ($($seen.Count) of $($ids.Count))"
    Assert-That ($holding.Count -ge 1) "one of them takes up a place ($($holding.Count))"

    $spring = $null
    foreach ($id in @($holding.Keys)) {
        $a = Get-Ambush $id
        if ($a.phase -ne '4') { continue }   # moved on since
        $state = Fields "state who=$id"
        $mind = Fields "mind who=$id"
        $gap = Gap (Point $state.pos) (Point $a.watch)
        Write-Host ("  suspect {0}: {1:0} cm from the way it watches, muzzle {2} deg off, shows {3}, aiming {4}" -f `
            $id, $gap, $a.off, $a.shown, $mind.aiming)
        Assert-That ($mind.aiming -eq '1') "suspect $id has the gun up"
        Assert-That ([double]$a.off -ge 0 -and [double]$a.off -le 25) "suspect $id has it on the way in ($($a.off) deg off)"
        Assert-That ($gap -ge 150 -and $gap -le 1300) "suspect $id stands back from it ($([int]$gap) cm)"
        Assert-That ([double]$a.shown -le 0.75) "suspect $id is not stood in the open to it (shows $($a.shown))"
        if (-not $spring) { $spring = @{ id = $id; watch = Point $a.watch; at = Point $state.pos } }
    }

    if ($spring) {
        # Through their doorway, from the far side of it.
        $dx = $spring.watch[0] - $spring.at[0]; $dy = $spring.watch[1] - $spring.at[1]
        $long = [math]::Max(1.0, [math]::Sqrt($dx * $dx + $dy * $dy))
        $beyond = @(($spring.watch[0] + $dx / $long * 60), ($spring.watch[1] + $dy / $long * 60), $spring.watch[2])
        $firedBefore = [int](Fields "state who=$($spring.id)").fired
        [void](Stage "teleport who=player pos=$(Join-Point $beyond)")
        $sprung = $false; $fired = $false
        $until = (Get-Date).AddSeconds(8)
        while ((Get-Date) -lt $until -and -not ($sprung -and $fired)) {
            if ((Get-Ambush $spring.id).phase -eq '5') { $sprung = $true }
            if ([int](Fields "state who=$($spring.id)").fired -gt $firedBefore) { $fired = $true }
            Start-Sleep -Milliseconds 400
        }
        Assert-That ($sprung -or $fired) "suspect $($spring.id) takes the player coming through (sprung $sprung, fired $fired)"
    }
    else {
        Assert-That $false 'nobody held a place long enough to be walked in on'
    }

    Set-Setting 'Features' 'Ambush' 0
    Start-Sleep -Seconds 10   # quiet long enough for a new episode
    [void](Stage "teleport who=player pos=$(Join-Point $from)")
    Fire-Shots
    Start-Sleep -Seconds 8
    $off = @($ids | Where-Object { (Get-Ambush $_).phase -ne '0' }).Count
    Assert-That ($off -eq 0) "with Ambush=0 nobody sets up ($off)"

    $faults = @(Get-Lines 0 'FAULT in ').Count
    Assert-That ($faults -eq 0) "no fault logged ($faults)"
}
catch {
    Assert-That $false "the run stopped: $($_.Exception.Message)"
    Write-Host $_.ScriptStackTrace
}
finally {
    try { Write-Host "log: $(Save-SessionLog $out)" }
    catch { Write-Host "log not saved: $($_.Exception.Message)" }
    Stop-GameTest
}

if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
