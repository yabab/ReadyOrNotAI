# Firing through cover from what a suspect sensed, in one mission:
#   - a suspect who has just seen the player through a doorway, with the door then shut in
#     their face, sends rounds through it at where the player was;
#   - none does with CoverFire=0;
#   - the practised hold their fire with a friend on the line;
#   - an officer who has just had a suspect's gun on them does it too, and not with [Officers]
#     CoverFire=0.
# Rounds through cover and the reasons are read from the log (Debug Trace). A case that could
# not be staged fails. Exit 1 on any failure. About six minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The suspect sees the player through the open door, which then shuts between them. A friend,
# when given, stands on the suspect's side close to the line.
function Show-ThenShut($At, $Friend) {
    [void](Stage 'release')
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    [void](Stage "teleport who=$($At.who) pos=$(Join-Point $At.mine)")
    [void](Stage "teleport who=player pos=$(Join-Point $At.beyond)")
    [void](Stage "set who=$($At.who) stress=0.8")     # the untrained only spray in a fright
    [void](Stage "refill who=$($At.who)")
    [void](Stage "hold who=$($At.who)")
    if ($Friend) {
        # A quarter of the way to the player and 60 cm to one side, not to block the sight:
        # whichever side the suspect has a clear line to.
        $dx = $At.beyond[0] - $At.mine[0]; $dy = $At.beyond[1] - $At.mine[1]
        $length = [math]::Max((Gap $At.mine $At.beyond), 1)
        $clear = $false
        foreach ($side in 60, -60) {
            $near = @(($At.mine[0] + $dx * 0.25 - $dy / $length * $side),
                ($At.mine[1] + $dy * 0.25 + $dx / $length * $side), $At.mine[2])
            [void](Stage "teleport who=$Friend pos=$(Join-Point $near)")
            if ((Fields "cover who=$($At.who) at=$Friend").solids -eq '0') { $clear = $true; break }
        }
        if (-not $clear) { Write-Host "  no room beside door $($At.door) for a friend"; return $false }
        [void](Stage "hold who=$Friend")
        [void](Stage "face who=$Friend at=player")
    }
    [void](Stage "face who=$($At.who) at=player")
    if ($Friend) { Start-Sleep -Seconds 1.5 }   # time to see who stands by them
    [void](Stage "door id=$($At.door) who=$($At.who) action=open")
    $seen = $false
    foreach ($i in 1..15) {
        Start-Sleep -Milliseconds 200
        $b = Fields "beliefs who=$($At.who) about=player"
        if ($b.sightAge -and [double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.4) { $seen = $true; break }
        [void](Stage "face who=$($At.who) at=player")
    }
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    return $seen
}

$out = Join-Path $repo ('out\tests\coverfire-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/CoverFire' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0; 'Features/Placement' = 0; 'Features/Lean' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    $cast = Initialize-Cast
    $doors = Find-Doors
    Assert-That ($cast -ge 6 -and $doors -ge 1) "characters and doors to stage with ($cast armed suspects, $doors shut doors)"

    # Set aside for the friend case, before the first case uses them up.
    $practised = @()
    foreach ($i in 1..3) { $id = Get-Suspect -Skill 2; if ($null -ne $id) { $practised += $id } }

    # ---- through the door ----------------------------------------------------------------
    $tried = 0; $through = 0; $shooter = $null; $shooterName = $null
    foreach ($attempt in 1..7) {
        if ($tried -ge 5 -or $through -ge 2) { break }
        $at = Get-AtDoor
        if (-not $at) { break }
        $name = Get-Name $at.who
        $from = Get-LogMark
        if (-not (Show-ThenShut $at)) {
            Write-Host "  suspect $($at.who) never saw the player through door $($at.door)"
            Remove-Suspect $at.who
            continue
        }
        $tried++
        Start-Sleep -Seconds 4
        $rounds = Get-Through $name $from
        Write-Host "  suspect $($at.who): $rounds rounds through the shut door"
        if ($rounds -gt 0) {
            $through++
            if (-not $shooter) { $shooter = $at; $shooterName = $name; continue }
        }
        Remove-Suspect $at.who
    }
    Assert-That ($tried -ge 1) "could be staged: a suspect who saw the player through a door ($tried)"
    Assert-That ($through -ge 1) "a suspect fires through a shut door at where the player was ($through of $tried)"

    # ---- switched off --------------------------------------------------------------------
    if ($shooter) {
        Set-Setting 'Features' 'CoverFire' 0
        $from = Get-LogMark
        $shown = $false
        foreach ($try in 1..4) { if (Show-ThenShut $shooter) { $shown = $true; break } }
        if ($shown) {
            Start-Sleep -Seconds 4
            $lines = @(Get-Lines $from "through cover ${shooterName}:").Count
            Assert-That ($lines -eq 0) 'with CoverFire=0 they do not'
        }
        else { Assert-That $false 'could be staged: the same suspect seeing the player again (CoverFire=0)' }
        Set-Setting 'Features' 'CoverFire' 1
        Remove-Suspect $shooter.who
    }
    else { Assert-That $false 'could be staged: CoverFire=0 (nobody fired through a door)' }

    # ---- a friend on the line ------------------------------------------------------------
    Assert-That ($practised.Count -ge 1) "could be staged: practised suspects on this mission ($($practised.Count))"
    $weighed = 0; $fired = 0
    foreach ($who in $practised) {
        if ($weighed -ge 2) { break }
        $name = Get-Name $who
        foreach ($try in 1..3) {      # not every door has room for two
            $door = Get-Door
            $friend = Get-Suspect -Again
            if (-not $door -or $null -eq $friend) { break }
            $at = [pscustomobject]@{ who = $who; door = $door.id; mine = $door.mine; beyond = $door.beyond }
            $from = Get-LogMark
            if (-not (Show-ThenShut $at $friend)) {
                Write-Host "  suspect $who not set up at door $($door.id) with $friend"
                continue
            }
            Start-Sleep -Seconds 4
            $rounds = Get-Through $name $from
            $held = @(Get-Lines $from "through cover ${name}: none \(a friend near the line\)").Count
            Write-Host "  suspect $who with $friend on the line: $rounds rounds, held for a friend $held times"
            if ($rounds -gt 0 -or $held -gt 0) { $weighed++; $fired += $rounds; break }
        }
        Remove-Suspect $who
    }
    if ($weighed) { Assert-That ($fired -eq 0) "a practised suspect holds fire with a friend on the line ($weighed tried)" }
    else { Assert-That $false 'could be staged: a practised suspect weighing a shot with a friend on the line' }

    # ---- an officer ----------------------------------------------------------------------
    # The suspect points a gun at them through the doorway, held there, and is hard to put down;
    # the player stands behind the officer.
    $officer = @(Get-Characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } |
            Where-Object { [int](Fields "mind who=$($_.id)").skill -ge 2 } | ForEach-Object { [int]$_.id })[0]
    Assert-That ($null -ne $officer) 'could be staged: a practised officer'
    if ($null -ne $officer) {
        $castInPlay.Add($officer); Update-Parked
        $name = Get-Name $officer
        $results = @{}
        foreach ($on in 1, 0) {
            Set-Setting 'Officers' 'CoverFire' $on
            $tried = 0; $rounds = 0; $lines = 0
            foreach ($attempt in 1..6) {
                if ($tried -ge 3 -or $rounds -gt 0) { break }
                $door = Get-Door
                $suspect = Get-Suspect -Again
                if (-not $door -or $null -eq $suspect) { break }
                [void](Stage 'release')
                $length = [math]::Max((Gap $door.mine $door.beyond), 1)
                $behind = @(0, 1 | ForEach-Object { $door.mine[$_] + ($door.mine[$_] - $door.beyond[$_]) / $length * 250 }) + $door.mine[2]
                [void](Stage "teleport who=$officer pos=$(Join-Point $door.mine)")
                [void](Stage "teleport who=$suspect pos=$(Join-Point $door.beyond)")
                [void](Stage "teleport who=player pos=$(Join-Point $behind)")
                foreach ($who in $officer, $suspect) { [void](Stage "refill who=$who"); [void](Stage "hold who=$who") }
                [void](Stage "set who=$suspect max=5000")
                $from = Get-LogMark
                [void](Stage "door id=$($door.id) who=$officer action=open")
                $seen = $false
                foreach ($i in 1..12) {
                    [void](Stage "face who=$suspect at=$officer"); [void](Stage "face who=$officer at=$suspect")
                    Start-Sleep -Milliseconds 200
                    $b = Fields "beliefs who=$officer about=$suspect"
                    if ($i -ge 6 -and $b.sightAge -and [double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.4) { $seen = $true; break }
                }
                [void](Stage "door id=$($door.id) who=$officer action=close")
                if (-not $seen) { Write-Host "  officer $officer never saw suspect $suspect through door $($door.id)"; continue }
                $tried++
                Start-Sleep -Seconds 4
                $rounds += Get-Through $name $from
                $lines += @(Get-Lines $from "through cover ${name}:").Count
                Write-Host "  CoverFire=$on, officer $officer at door $($door.id): $rounds rounds through it, weighed $lines times"
            }
            $results[$on] = [pscustomobject]@{ Tried = $tried; Rounds = $rounds; Lines = $lines }
        }
        Set-Setting 'Officers' 'CoverFire' 1
        Assert-That ($results[1].Tried -ge 1 -and $results[0].Tried -ge 1) `
            "could be staged: an officer who saw a suspect through a door ($($results[1].Tried) and $($results[0].Tried))"
        Assert-That ($results[1].Rounds -ge 1) "an officer fires through the shut door at them ($($results[1].Rounds) rounds)"
        Assert-That ($results[0].Lines -eq 0) 'with [Officers] CoverFire=0 they do not'
    }

    $log = Get-SessionLog
    $log | Where-Object { $_ -match '\] through cover ' } | Select-Object -Last 12 | ForEach-Object { Write-Host "  $_" }
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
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
