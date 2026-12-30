# Who NeoAI takes everybody for, and what being drugged does.
#   - every suspect of the level comes from a roster entry NeoAI knows, and is of a level and
#     will that faction can have;
#   - every SWAT officer is Trained, Professional or Elite;
#   - drugged, a suspect is not stopped by one beanbag, but is by a second straight after it;
#     and one who is not drugged is stopped by the first;
#   - drugged, one charges the player on meeting them.
# -Map: a level name (docs\design-factions.md says who is in which). Two to three minutes.
# Exit 1 on any failure.
param([string]$Map = 'RoN_Meth_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

$out = Join-Path $repo ('out\tests\factions-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    # Every hit shrugged off that may be, and every meeting a charge: the odds are unit tested.
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'drugged/shrug' = 1
        'drugged/rush' = 1 }
    Open-Mission "${Map}?game=coop"
    [void](Send-Stage 'god on=1')
    Start-Sleep -Seconds 5

    $everyone = @(Get-Characters)
    $suspects = @($everyone | Where-Object { $_.role -eq 'suspect' })
    Assert-That ($suspects.Count -ge 4) "suspects on $Map ($($suspects.Count))"
    foreach ($s in $suspects) {
        $is = Fields "character who=$($s.id)"
        Assert-That ($is.settled -eq '1' -and $is.faction -ne 'unlisted') "$($is.row): $($is.faction), level $($is.skill), drugged $($is.drugged), will $($is.will)"
    }
    $officers = @($everyone | Where-Object { $_.role -eq 'swat' })
    foreach ($o in $officers) {
        $is = Fields "character who=$($o.id)"
        Assert-That ([int]$is.skill -ge 2) "officer $($o.id) is of level $($is.skill)"
    }

    [void](Stage 'navsample count=600 radius=7000' 120)
    [void](Initialize-Cast)

    # ---- less than lethal --------------------------------------------------------------
    $id = Get-Suspect
    [void](Stage "character who=$id drugged=1")
    $first = Fields "stun who=$id type=beanbag seconds=3"
    Start-Sleep -Seconds 1
    $second = Fields "stun who=$id type=beanbag seconds=3"
    Assert-That ($first.stunned -eq '0') 'drugged, one beanbag does not stop them'
    Assert-That ($second.stunned -eq '1') '  a second straight after it does'
    Remove-Suspect $id
    $id = Get-Suspect
    [void](Stage "character who=$id drugged=0")
    Assert-That ((Fields "stun who=$id type=beanbag seconds=3").stunned -eq '1') 'not drugged, the first stops them'
    Remove-Suspect $id

    # ---- charging ----------------------------------------------------------------------
    $charged = $false
    foreach ($try in 1..4) {
        $id = Get-Suspect
        if ($null -eq $id) { break }
        [void](Stage "character who=$id drugged=1")
        $from = Get-LogMark
        if (-not (Stage "place shooter=$id target=player dist=900 covermin=0.95 seed=$try" 120).Ok) { continue }
        $before = Gap (Point (Fields "state who=$id").pos) (Point (Fields 'state who=player').pos)
        [void](Stage "hold who=$id on=0")
        $least = $before
        foreach ($i in 1..10) {
            Start-Sleep -Milliseconds 500
            $least = [math]::Min($least, (Gap (Point (Fields "state who=$id").pos) (Point (Fields 'state who=player').pos)))
        }
        $said = @(Get-Lines $from 'TACTICS .*: drugged, charges ').Count
        Write-Host ('     met at {0:0} cm: charged {1}, came to {2:0} cm' -f $before, $said, $least)
        Remove-Suspect $id
        if ($said -and $least -lt $before - 250) { $charged = $true; break }
    }
    Assert-That $charged 'drugged, one runs at the player on meeting them'

    $faults = @(Get-Lines 0 '(?i)fault|does not match its signature|Could not detour')
    $faults | ForEach-Object { Write-Host "     $_" }
    Assert-That ($faults.Count -eq 0) 'nothing of NeoAI has faulted or could not be put in'
} finally {
    Write-Host "log: $(Save-SessionLog $out)"
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed: $($failures -join '; ')" } else { 'all passed' })
exit [int]($failures.Count -gt 0)
