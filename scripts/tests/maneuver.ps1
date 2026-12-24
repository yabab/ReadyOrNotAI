# Push, hold or give ground, taking doors and staying together, in one mission:
#   - a suspect who hears the player through a shut door decides something, and names why;
#   - one that advances takes the door (opens, peeks, kicks or flashes it);
#   - after that the player moves without a sound: where they are thought to be stays put;
#   - a badly hurt one does not advance;
#   - with Tactics=0 none of it happens;
#   - two practised suspects side by side with nothing known: one stays with the other;
#   - a fault staged in the tactics switches off only them.
# Postures go by each suspect's nerve, so several get the chance. A case that could not be
# staged fails. Exit 1 on any failure. About six minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The player makes a noise on the far side of the door; what the suspect does about it.
function Hear-Beyond($At, [double]$Seconds = 12, [double]$Health = 1, [double]$Stress = -1) {
    [void](Stage 'release')
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    [void](Stage "teleport who=$($At.who) pos=$(Join-Point $At.mine)")
    [void](Stage "teleport who=player pos=$(Join-Point $At.beyond)")
    [void](Stage "set who=$($At.who) health=$Health stress=$Stress")
    [void](Stage "face who=$($At.who) at=player")
    Start-Sleep -Milliseconds 500
    # What they were set on before hearing anything: a choice made is kept for a while.
    $held = [string](Fields "tactics who=$($At.who)").posture
    [void](Stage "noise who=player pos=$(Join-Point $At.beyond) tag=Gunshot loud=2.5")
    $result = [pscustomobject]@{ postures = [System.Collections.Generic.List[string]]::new()
        entries = [System.Collections.Generic.List[string]]::new()
        heard = $false; opened = $false; moved = 0; held = $held }
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $t = Fields "tactics who=$($At.who)"
        if ($t.posture) { $result.postures.Add($t.posture) }
        if ($t.task -eq 'door') { $result.entries.Add($t.entry) }
        if ($t.contact -and [double]$t.contact -ge 0) { $result.heard = $true }
        Start-Sleep -Milliseconds 500
    }
    $result.opened = -not (Test-Shut $At.door)
    $result.moved = Gap (Point (Fields "state who=$($At.who)").pos) $At.mine
    return $result
}
function Say-Result($Who, $R) {
    Write-Host ("  suspect {0}: held {6}; heard {1}; {2}; entry {3}; door open {4}; {5:0} cm from the start" -f $Who, $R.heard,
        (($R.postures | Select-Object -Unique) -join ','), (($R.entries | Select-Object -Unique) -join ','),
        $R.opened, $R.moved, $R.held)
}
function Test-Pushes($R) { @($R.postures | Where-Object { $_ -eq 'advance' -or $_ -eq 'flank' }).Count -gt 0 }
# The same, but for a push already under way when the noise was made, which may run its course.
function Test-NewPush($R) {
    $rest = @($R.postures)
    if ($R.held -eq 'advance' -or $R.held -eq 'flank') {
        while ($rest.Count -and $rest[0] -eq $R.held) { $rest = @($rest | Select-Object -Skip 1) }
    }
    @($rest | Where-Object { $_ -eq 'advance' -or $_ -eq 'flank' }).Count -gt 0
}

$out = Join-Path $repo ('out\tests\maneuver-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Tactics' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $cast = Initialize-Cast
    $doors = Find-Doors
    Assert-That ($cast -ge 8 -and $doors -ge 1) "characters and doors to stage with ($cast armed suspects, $doors shut doors)"

    # Set aside for the last case, before the others use them up.
    $pair = @()
    foreach ($i in 1..2) { $id = Get-Suspect -Skill 2; if ($null -ne $id) { $pair += $id } }

    # ---- deciding, and taking the door ---------------------------------------------------
    $heard = 0; $decided = 0; $advanced = 0; $took = 0; $advancer = $null; $advanceAt = $null
    foreach ($attempt in 1..6) {
        if ($took -ge 1 -and $decided -ge 2) { break }
        $at = Get-AtDoor
        if (-not $at) { break }
        $r = Hear-Beyond $at
        Say-Result $at.who $r
        if (-not $r.heard) { Remove-Suspect $at.who; continue }
        $heard++
        if (@($r.postures | Where-Object { $_ -ne 'stock' }).Count) { $decided++ }
        if (Test-Pushes $r) {
            $advanced++
            if ($r.opened -or $r.entries.Count) { $took++ }
            if (-not $advancer) { $advancer = $at.who; $advanceAt = $at; continue }
        }
        Remove-Suspect $at.who
    }
    Assert-That ($heard -ge 1) "could be staged: a suspect who heard the player through a door ($heard)"
    Assert-That ($decided -ge 1) "suspects who hear someone decide what to do ($decided of $heard)"
    Assert-That ($advanced -ge 1) "could be staged: a suspect who advances ($advanced of $heard)"
    if ($advanced) { Assert-That ($took -ge 1) "one that advances takes the door ($took of $advanced)" }

    # ---- a silent player does not move the belief ----------------------------------------
    if ($advancer) {
        [void](Hear-Beyond $advanceAt 3)
        $before = Fields "tactics who=$advancer"
        $hidden = Stage "hide who=player from=$advancer min=600 max=2500"
        if ($hidden.Ok -and [double]$before.contact -ge 0) {
            Start-Sleep -Seconds 1.5
            $after = Fields "tactics who=$advancer"
            Assert-That ((Gap (Point $before.believed) (Point $after.believed)) -lt 250) `
                "a player who leaves without a sound does not move where they are thought to be ($($before.believed) -> $($after.believed))"
        }
        else { Assert-That $false "could be staged: the player leaving unheard ($($hidden.Message))" }
        Remove-Suspect $advancer
    }
    else { Assert-That $false 'could be staged: the silent move (nobody advanced)' }

    # ---- badly hurt ----------------------------------------------------------------------
    $hurtAdvances = 0; $hurt = 0
    foreach ($attempt in 1..3) {
        if ($hurt -ge 2) { break }
        $at = Get-AtDoor
        if (-not $at) { break }
        # Hurt and shaken: nerve cannot make up for both.
        $r = Hear-Beyond $at 6 0.25 0.6
        Say-Result $at.who $r
        $state = Fields "state who=$($at.who)"
        if ($r.heard -and $state.down -eq '0' -and [double]$state.health -lt 0.5) {
            $hurt++
            if (Test-NewPush $r) { $hurtAdvances++ }
        }
        else { Write-Host "  (not counted: health $($state.health), down $($state.down))" }
        Remove-Suspect $at.who
    }
    if ($hurt) { Assert-That ($hurtAdvances -eq 0) "badly hurt ones do not advance ($hurtAdvances of $hurt)" }
    else { Assert-That $false 'could be staged: a badly hurt suspect who heard the player' }

    # ---- switched off --------------------------------------------------------------------
    Set-Setting 'Features' 'Tactics' 0
    $off = 0; $acted = 0
    foreach ($attempt in 1..2) {
        if ($off -ge 1) { break }
        $at = Get-AtDoor
        if (-not $at) { break }
        $r = Hear-Beyond $at 6
        Say-Result $at.who $r
        if ($r.heard) {
            $off++
            if (@($r.postures | Where-Object { $_ -ne 'stock' }).Count) { $acted++ }
        }
        Remove-Suspect $at.who
    }
    if ($off) { Assert-That ($acted -eq 0) 'with Tactics=0 none of it happens' }
    else { Assert-That $false 'could be staged: Tactics=0 (nobody heard the player)' }
    Set-Setting 'Features' 'Tactics' 1

    # ---- together ------------------------------------------------------------------------
    # Last: everyone but the two goes, so neither has another to stay with.
    if ($pair.Count -eq 2) {
        $first = $pair[0]; $second = $pair[1]
        Remove-Suspect @($script:castInPlay | Where-Object { $pair -notcontains $_ })
        [void](Stage 'release')
        $placed = Stage "place shooter=$first target=$second dist=250 tol=0.3 covermin=0.95 seed=7" 120
        [void](Stage "hide who=player from=$first min=1500 max=6000")
        if ($placed.Ok) {
            $followers = @()
            foreach ($i in 1..35) {
                [void](Stage "face who=$first at=$second"); [void](Stage "face who=$second at=$first")
                Start-Sleep -Seconds 1
                if ($i -lt 15) { continue }   # what they heard and saw before has to grow old
                $followers = @(foreach ($id in $first, $second) {
                        if ((Fields "tactics who=$id").posture -eq 'follow') { $id }
                    })
                if ($followers.Count) { break }
            }
            Assert-That ($followers.Count -eq 1) "of two practised suspects one stays with the other ($($followers -join ','))"
        }
        else { Assert-That $false "could be staged: two suspects side by side ($($placed.Message))" }
    }
    else { Assert-That $false "could be staged: two practised suspects on this mission ($($pair.Count))" }

    $log = Get-SessionLog
    $log | Where-Object { $_ -match 'TACTICS|\] Rooms:|\] tactics:' } | Select-Object -Last 16 |
        ForEach-Object { Write-Host "  $_" }
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"

    # ---- a fault stays where it is -------------------------------------------------------
    # After the count above: this one is meant.
    [void](Stage 'part name=tactics fault=1')
    Start-Sleep -Seconds 2
    $part = Fields 'part name=tactics'
    $log = Get-SessionLog
    $contained = @($log | Where-Object { $_ -cmatch 'FAULT in tactics at step' }).Count
    $disabled = @($log | Where-Object { $_ -cmatch 'NeoAI disabled' }).Count
    Assert-That ($contained -eq 1 -and $disabled -eq 0 -and $part.on -eq '0') `
        "a fault in the tactics switches off only them ($contained logged, tactics on=$($part.on))"
    Assert-That ((Stage 'part name=rooms').Ok) 'the rest of NeoAI still answers'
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
