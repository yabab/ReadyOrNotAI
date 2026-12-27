# A suspect using a grenade they carry, in one mission. The grenade is given by the test:
# only the Tower mission's MLO suspects carry any.
#   - one who loses sight of the player in the open throws it at where the player was, and it
#     goes off near there;
#   - one going after the player through a door flashes the room beyond first;
#   - none throws with a friend beside that spot (practised), with nothing to throw, or with
#     Throwables=0.
# Throws and their reasons are read from the log (Debug Trace) and the stage. A case that could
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

# The suspect sees the player across open ground (at least 95% of them in view), who then goes
# out of sight. A friend, when given, waits beside where the player was seen. Returns that
# spot, or nothing when it could not be staged.
$script:seed = 0
function Show-AndGo($Who, [switch]$NoGrenade, $Friend) {
    [void](Stage 'release')
    $script:seed++
    $placed = Stage "place shooter=$Who target=player dist=1000 covermin=0.95 seed=$script:seed" 120
    if (-not $placed.Ok) { Write-Host "  suspect ${Who}: no open spot ($($placed.Message))"; return $null }
    $to = Point (ConvertFrom-StageText $placed.Message).to
    if (-not $NoGrenade) { [void](Stage "give who=$Who item=Grenade_Flashbang_V2") }
    if ($Friend) {
        $clear = $false      # one the suspect cannot see protects nobody
        foreach ($off in @(@(150, 0), @(-150, 0), @(0, 150), @(0, -150))) {
            $near = @(($to[0] + $off[0]), ($to[1] + $off[1]), ($to[2] + 92))
            [void](Stage "teleport who=$Friend pos=$(Join-Point $near)")
            if ((Fields "cover who=$Who at=$Friend").solids -eq '0') { $clear = $true; break }
        }
        if (-not $clear) { Write-Host "  suspect ${Who}: no room beside the spot for a friend"; return $null }
        [void](Stage "hold who=$Friend")
        [void](Stage "face who=$Friend at=player")
    }
    $seen = $false
    foreach ($i in 1..20) {
        [void](Stage "face who=$Who at=player")   # the game turns them away otherwise
        Start-Sleep -Milliseconds 200
        $b = Fields "beliefs who=$Who about=player"
        if ($b.sightAge -and [double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.4) { $seen = $true; break }
    }
    if (-not $seen) {
        $doing = Fields "doing who=$Who"
        Write-Host "  suspect ${Who} never saw the player (activity $($doing.activity), pos $($doing.pos))"
        return $null
    }
    if ($Friend) { Start-Sleep -Seconds 1.5 }     # time to see who stands there
    $hidden = Stage "hide who=player from=$Who min=600 max=2500"
    if (-not $hidden.Ok) { Write-Host "  suspect ${Who}: nowhere to hide ($($hidden.Message))"; return $null }
    return $to
}
# What the log says went off since mark $From: how far from $Spot, or -1.
function Get-Bang([int]$From, $Spot) {
    $line = @(Get-Lines $From 'Grenade type \d+ went off at') | Select-Object -First 1
    if ($line -and $line -match 'went off at (-?\d+) (-?\d+)') {
        return Gap @([double]$Matches[1], [double]$Matches[2]) $Spot
    }
    return -1
}

$out = Join-Path $repo ('out\tests\throwables-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Throwables' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0; 'Features/Placement' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $cast = Initialize-Cast
    Assert-That ($cast -ge 8) "characters to stage with ($cast armed suspects)"
    $doors = Find-Doors    # before anyone is moved

    # Set aside for the friend case, before the first case uses them up.
    $practised = @()
    foreach ($i in 1..2) { $id = Get-Suspect -Skill 2; if ($null -ne $id) { $practised += $id } }

    # ---- at where the player was ---------------------------------------------------------
    $threw = 0; $landed = @(); $tried = 0
    foreach ($attempt in 1..5) {
        if ($threw -ge 2) { break }
        $who = Get-Suspect
        if ($null -eq $who) { break }
        $name = Get-Name $who
        $from = Get-LogMark
        $spot = Show-AndGo $who
        if (-not $spot) { Remove-Suspect $who; continue }
        $tried++
        Start-Sleep -Seconds 9
        if ((Get-Throws $name $from) -gt 0) {
            $threw++
            $miss = Get-Bang $from $spot
            $landed += $miss
            Write-Host ("  suspect {0} threw; it went off {1:0} cm from where the player had been" -f $who, $miss)
        }
        else { Write-Host "  suspect $who did not throw: $((Fields "tactics who=$who").throwWhy)" }
        Remove-Suspect $who
    }
    Assert-That ($tried -ge 1) "could be staged: a suspect who saw the player and lost them ($tried)"
    Assert-That ($threw -ge 1) "a suspect throws at where the player was ($threw of $tried)"
    Assert-That (@($landed | Where-Object { $_ -ge 0 -and $_ -lt 350 }).Count -ge 1) 'and it goes off near there'

    # ---- a friend beside the spot --------------------------------------------------------
    Assert-That ($practised.Count -ge 1) "could be staged: practised suspects on this mission ($($practised.Count))"
    $friendly = 0; $weighed = 0
    foreach ($who in $practised) {
        $friend = Get-Suspect -Again
        if ($null -eq $friend) { break }
        $name = Get-Name $who
        foreach ($try in 1..3) {      # not every spot has room for two
            $from = Get-LogMark
            if (-not (Show-AndGo $who -Friend $friend)) { continue }
            $why = @{}
            foreach ($i in 1..16) {
                Start-Sleep -Milliseconds 500
                $why[[string](Fields "tactics who=$who").throwWhy] = $true
            }
            $throws = Get-Throws $name $from
            Write-Host "  suspect $who with $friend beside the spot: $throws throws; reasons $($why.Keys -join ',')"
            if ($throws -gt 0 -or $why['a_friend_near_it']) { $weighed++; $friendly += $throws; break }
        }
        Remove-Suspect $who
    }
    if ($weighed) { Assert-That ($friendly -eq 0) "a practised suspect does not throw with a friend beside the spot ($weighed weighed)" }
    else { Assert-That $false 'could be staged: a practised suspect weighing a throw with a friend beside the spot' }

    # ---- nothing to throw, and switched off ----------------------------------------------
    foreach ($case in @(@{ what = 'with nothing to throw'; bare = $true; on = 1 },
            @{ what = 'with Throwables=0'; bare = $false; on = 0 })) {
        Set-Setting 'Features' 'Throwables' $case.on
        $count = 0; $tried = 0; $back = @()
        foreach ($attempt in 1..3) {
            if ($tried -ge 2) { break }
            $who = Get-Suspect
            if ($null -eq $who) { break }
            $name = Get-Name $who
            $from = Get-LogMark
            if (-not (Show-AndGo $who -NoGrenade:$case.bare)) { Remove-Suspect $who; continue }
            $tried++
            Start-Sleep -Seconds 8
            $count += Get-Throws $name $from
            # Given nothing, they can serve the next case.
            if ($case.bare) { $back += $who } else { Remove-Suspect $who }
        }
        foreach ($id in $back) { Restore-Suspect $id }
        if ($tried) { Assert-That ($count -eq 0) "$($case.what) nothing is thrown ($tried tried)" }
        else { Assert-That $false "could be staged: $($case.what)" }
    }

    # ---- through a door ------------------------------------------------------------------
    # The suspect sees the player through an open doorway, which then shuts. Not every one
    # goes after them, and a flash that is weighed is not always used.
    Set-Setting 'Features' 'Throwables' 1
    Set-Setting 'Features' 'Tactics' 1
    # Only a few get as far as the door with something to weigh: the odds are not what is asked.
    Set-Setting 'tactics' 'throw_chance' '1, 1, 1, 1, 1'
    $flashed = 0; $weighed = 0; $bangs = 0; $tried = 0; $missed = @{}
    foreach ($attempt in 1..16) {
        if ($flashed -ge 1 -or $doors -lt 1) { break }
        $at = Get-AtDoor -Skill 2
        if (-not $at) { $at = Get-AtDoor }
        if (-not $at) { break }
        $who = $at.who
        $name = Get-Name $who
        [void](Stage 'release')
        [void](Stage "give who=$who item=Grenade_Flashbang_V2")
        [void](Stage "door id=$($at.door) action=open")
        [void](Stage "teleport who=$who pos=$(Join-Point $at.mine)")
        [void](Stage "teleport who=player pos=$(Join-Point $at.beyond)")
        [void](Stage "set who=$who health=1 stress=0")
        $seen = $false
        foreach ($i in 1..12) {
            [void](Stage "face who=$who at=player")
            Start-Sleep -Milliseconds 200
            $b = Fields "beliefs who=$who about=player"
            if ($b.sightAge -and [double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.5) { $seen = $true; break }
        }
        if (-not $seen) {
            # A door that gave no line to the player, mostly: one more go at another.
            Write-Host "  suspect $who at door $($at.door) never saw the player"
            if ($missed[$who]) { Remove-Suspect $who } else { $missed[$who] = $true; Restore-Suspect $who }
            continue
        }
        $tried++
        $from = Get-LogMark
        [void](Stage "door id=$($at.door) action=close")
        Start-Sleep -Seconds 10
        $asked = @(Get-Lines $from "tactics: flash at a door ${name}:")
        $entries = @(Get-Lines $from "TACTICS ${name}: at a door:")
        if ($asked.Count) { $weighed++ }
        if ($entries -match 'at a door: flash') {
            $flashed++
            # The walk to the door comes out of the wait: the throw and the fuse may still be to come.
            foreach ($i in 1..20) {
                if (@(Get-Lines $from 'Grenade type \d+ went off at').Count) { $bangs++; break }
                Start-Sleep -Milliseconds 500
            }
        }
        Write-Host "  suspect $who at door $($at.door): $(($entries + $asked | ForEach-Object { $_ -replace '^.*?(at a door|flash at a door \S+):', '$1:' }) -join '; ')"
        Remove-Suspect $who
    }
    Assert-That ($weighed -ge 1) "could be staged: a suspect with a flashbang at a door they mean to go through ($weighed of $tried)"
    Assert-That ($flashed -ge 1) "one flashes the room before going in ($flashed)"
    Assert-That ($bangs -ge 1) 'and the flashbang goes off'

    $log = Get-SessionLog
    $log | Where-Object { $_ -match 'TACTICS' } | Select-Object -Last 12 | ForEach-Object { Write-Host "  $_" }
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
