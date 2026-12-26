# Who gets through a locked door ([Breach]), in one mission:
#   - a civilian of a listed kind, shut in with every way out locked, who would run from a shot
#     outside, kicks a door and it gives;
#   - a suspect pushing at a locked door shoots the lock (with a shotgun) or kicks it, and it
#     gives;
#   - with Kick=none and Shotgun=none the same suspects stay their side of it.
# Postures go by each suspect's nerve, so several get the chance. A case that could not be
# staged fails. Exit 1 on any failure. About four minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-DoorState([int]$Id) {
    foreach ($item in (Stage 'doors range=100000').Items) {
        $d = ConvertFrom-StageText $item
        if ([int]$d.id -eq $Id) { return $d }
    }
}
# The ways out of the room someone stands in.
function Get-Ways([int]$Who) { @((Stage "rooms who=$Who").Items | ForEach-Object { ConvertFrom-StageText $_ }) }
function Lock-Door([int]$Id) {
    [void](Stage "door id=$Id action=close")
    [void](Stage "door id=$Id action=lock")
}

# A civilian whose every way out is a door that can still be shut and locked: gunfire just
# outside one of them. The ways are locked for them alone.
function Test-Civilian($People) {
    $tried = 0
    foreach ($c in $People) {
        $ways = Get-Ways $c.id
        if (-not $ways -or @($ways | Where-Object { [int]$_.door -lt 0 }).Count) { continue }
        foreach ($way in $ways) { Lock-Door $way.door }
        $barred = @($ways | Where-Object { $s = Get-DoorState $_.door; $s.open -eq '0' -and $s.broken -eq '0' -and $s.locked -eq '1' })
        if ($barred.Count -ne $ways.Count) { continue }
        $tried++
        Set-Setting 'Breach' 'Civilians' $c.archetype
        [void](Stage "civ who=$($c.id) temper=runner reset=1")
        [void](Stage "teleport who=player pos=$(Join-Point (Point $ways[0].beyond))")
        Start-Sleep -Milliseconds 500
        [void](Stage 'trigger secs=0.05' 30)
        $went = $false; $gave = $null
        $until = (Get-Date).AddSeconds(16)
        while ((Get-Date) -lt $until) {
            $s = Fields "civ who=$($c.id)"
            if ([int]$s.exit -ge 0) { $went = $true }
            foreach ($way in $ways) {
                $d = Get-DoorState $way.door
                if ($d.open -eq '1' -or $d.broken -eq '1') { $gave = $way.door }
            }
            if ($gave) { break }
            Start-Sleep -Milliseconds 500
        }
        Write-Host ("  civilian {0} ({1}): {2} ways out, all locked; went for one {3}; gave {4}; last {5}" -f `
            $c.id, $c.archetype, $ways.Count, $went, $gave, (Stage "civ who=$($c.id)").Message)
        if ($went) {
            return [pscustomobject]@{ went = $true; gave = [bool]$gave }
        }
        if ($tried -ge 3) { break }
    }
    return [pscustomobject]@{ went = $false; gave = $false }
}

# A suspect on one side of a locked door, hearing the player fire on the other.
function Hear-Locked($At, [double]$Seconds = 14) {
    [void](Stage 'release')
    Lock-Door $At.door
    [void](Stage "teleport who=$($At.who) pos=$(Join-Point $At.mine)")
    [void](Stage "teleport who=player pos=$(Join-Point $At.beyond)")
    [void](Stage "set who=$($At.who) health=1 stress=-1")
    [void](Stage "face who=$($At.who) at=player")
    Start-Sleep -Milliseconds 500
    [void](Stage "noise who=player pos=$(Join-Point $At.beyond) tag=Gunshot loud=2.5")
    $entries = [System.Collections.Generic.List[string]]::new()
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $t = Fields "tactics who=$($At.who)"
        if ($t.task -eq 'door' -and $t.entry) { $entries.Add($t.entry) }
        $d = Get-DoorState $At.door
        if ($d.open -eq '1' -or $d.broken -eq '1') { break }
        Start-Sleep -Milliseconds 500
    }
    $d = Get-DoorState $At.door
    return [pscustomobject]@{ entries = @($entries | Select-Object -Unique)
        forced = @($entries | Where-Object { $_ -eq 'kick' -or $_ -eq 'shoot-lock' }).Count -gt 0
        gave = $d.open -eq '1' -or $d.broken -eq '1' }
}

$out = Join-Path $repo ('out\tests\breach-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Tactics' = 1; 'Features/Civilians' = 1
        'Features/Throwables' = 0; 'Features/Search' = 0; 'Features/Ambush' = 0; 'Features/SurpriseSurrender' = 0 }
    Open-Mission 'RoN_Dealer_BarricadedSuspects_Core'
    [void](Stage 'god on=1')

    $people = @(Get-Characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' })
    Write-Host "civilians: $(($people | ForEach-Object { "$($_.id):$($_.archetype)" }) -join ' ')"
    $civilian = Test-Civilian $people
    Assert-That $civilian.went 'a civilian shut in goes for a locked door'
    Assert-That $civilian.gave '... and kicks it open'

    $count = Initialize-Cast
    Assert-That ($count -ge 1) "there are suspects to stage with ($count)"
    $doors = Find-Doors
    Assert-That ($doors -ge 1) "there are doors to stage at ($doors)"

    $pushed = [System.Collections.Generic.List[object]]::new()
    $gave = 0
    for ($i = 0; $i -lt 8 -and $pushed.Count -lt 2; $i++) {
        $at = Get-AtDoor -Again
        if (-not $at) { break }
        if ((Get-DoorState $at.door).broken -eq '1') { continue }
        $r = Hear-Locked $at
        Write-Host ("  suspect {0} at door {1}: entry {2}; gave {3}" -f $at.who, $at.door, ($r.entries -join ','), $r.gave)
        if ($r.forced) {
            $pushed.Add($at)
            if ($r.gave) { $gave++ }
        }
    }
    Assert-That ($pushed.Count -ge 1) "a suspect forces a locked door ($($pushed.Count))"
    Assert-That ($pushed.Count -ge 1 -and $gave -ge 1) "... and it gives ($gave of $($pushed.Count))"

    Set-Setting 'Breach' 'Kick' 'none'
    Set-Setting 'Breach' 'Shotgun' 'none'
    $forced = 0; $given = 0; $held = 0
    foreach ($at in $pushed) {
        $door = Get-Door
        if (-not $door) { break }
        if ((Get-DoorState $door.id).broken -eq '1') { continue }
        $again = [pscustomobject]@{ who = $at.who; door = $door.id; mine = $door.mine; beyond = $door.beyond }
        $r = Hear-Locked $again
        Write-Host ("  unlisted, suspect {0} at door {1}: entry {2}; gave {3}" -f $again.who, $again.door, ($r.entries -join ','), $r.gave)
        $held++
        if ($r.forced) { $forced++ }
        if ($r.gave) { $given++ }
    }
    Assert-That ($held -ge 1 -and $forced -eq 0 -and $given -eq 0) "nobody listed, nobody forces one ($held tried, $forced forced, $given gave)"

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
