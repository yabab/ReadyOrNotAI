# Who NeoAI takes everybody for, and what being drugged does.
#   - every suspect of the level comes from a roster entry NeoAI knows, and is of a level and
#     will that faction can have;
#   - every SWAT officer is Trained, Professional or Elite;
#   - drugged, a suspect is not stopped by one beanbag, but is by a second straight after it;
#     and one who is not drugged is stopped by the first;
#   - drugged, one charges the player on meeting them;
#   - officers have a suspect's health, and a flash, gas or a taser stops them as it does a
#     suspect, unless goggles or a gas mask stop it first;
#   - a suspect crouches in the game's own animation, with a long gun and with a pistol, their
#     gun still pointing where it did, and stands up again.
# -Map: a level name (docs\design-factions.md says who is in which). Three to four minutes.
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

    # ---- officers and suspects alike -------------------------------------------------
    # What it takes to put them down: whoever can be incapacitated has a pool that many times
    # as large, the rest of which only decides whether they die. Some suspects have a health of
    # their own in the game's data: the usual one is what counts.
    function Get-Stands($Who) {
        $sheet = Fields "sheet who=$($Who.id)"
        $share = if ($sheet.incapable -eq '1') { [double]$sheet.mult } else { 1 }
        [math]::Round([double](Fields "parity who=$($Who.id)").max / $share)
    }
    $usual = @($suspects | ForEach-Object { Get-Stands $_ } | Group-Object | Sort-Object Count -Descending)[0].Name
    foreach ($o in $officers) {
        $stands = Get-Stands $o
        Assert-That ("$stands" -eq $usual) "officer $($o.id) goes down after $stands damage, a suspect after $usual"
    }
    if ($officers.Count) {
        $id = $officers[0].id
        Assert-That ((Fields "parity who=$id").gas -eq '1') 'gas does something to an officer without a mask'
        foreach ($type in 'gas', 'taser') {
            Assert-That ((Fields "stun who=$id type=$type seconds=2").stunned -eq '1') "  a $type stops them"
            foreach ($i in 1..20) {
                Start-Sleep -Milliseconds 500
                if ((Fields "parity who=$id").stunned -eq '0') { break }
            }
            Assert-That ((Fields "parity who=$id").stunned -eq '0') '    and lets go of them again'
        }
        [void](Stage "give who=$id folder=facewear item=BP_Facewear_Gasmask")
        Assert-That ((Fields "parity who=$id").gas -eq '0') 'gas does nothing through a gas mask'
        [void](Stage "give who=$id folder=facewear item=BP_Facewear_Goggles")
        Assert-That ((Fields "stun who=$id type=flash seconds=2").stunned -eq '0') 'nor a flash through anti-flash goggles'
        Assert-That ((Fields "stun who=$id type=taser seconds=2").stunned -eq '1') '  which do not help against a taser'
        # Another officer, stripped: the loadout may well have goggles in it.
        $id = $officers[-1].id
        [void](Stage "disarm who=$id")
        Start-Sleep -Seconds 1
        Assert-That ((Fields "parity who=$id").flashproof -eq '0') 'an officer without goggles'
        Assert-That ((Fields "stun who=$id type=flash seconds=2").stunned -eq '1') '  is stopped by a flash'
    } else { Assert-That $false 'officers to check on this map' }

    [void](Stage 'navsample count=600 radius=7000' 120)
    [void](Initialize-Cast)

    # ---- crouching ---------------------------------------------------------------------
    $id = Get-Suspect
    [void](Stage "place shooter=$id target=player dist=900 covermin=0.95 seed=1" 120)
    foreach ($gun in @(@{ name = 'a rifle'; item = 'Primary_M4A1'; hold = '1' }, @{ name = 'a pistol'; item = 'Secondary_G19_V2'; hold = '2' })) {
        # That gun and no other, or they change over to the one they like better.
        [void](Stage "disarm who=$id")
        if (-not (Stage "arm who=$id weapon=$($gun.item) folder=revised").Ok) {
            Assert-That $false "arm a suspect with $($gun.name)"
            continue
        }
        [void](Stage "pose who=$id")
        [void](Stage "aim who=$id seconds=20")
        foreach ($i in 1..16) {  # until the gun is up
            Start-Sleep -Milliseconds 500
            $up = Fields "parity who=$id"
            if ($i -ge 4 -and [math]::Abs([double]$up.gunoff) -le 8) { break }
        }
        [void](Stage "kneel who=$id on=1")
        Start-Sleep -Milliseconds 1500
        $down = Fields "parity who=$id"
        [void](Stage "kneel who=$id on=0")
        Start-Sleep -Milliseconds 1500
        $again = Fields "parity who=$id"
        Assert-That ($down.animated -eq '1' -and $down.style -eq 'rifle_crouch_strafe' -and $down.hold -eq $gun.hold) "with $($gun.name) a suspect crouches in the game's animation ($($down.style))"
        Assert-That ([double]$down.hips -lt [double]$up.hips - 25) "  hips from $($up.hips) to $($down.hips) cm above the feet"
        $off = [math]::Abs([double]$down.gunoff - [double]$up.gunoff)
        Assert-That ($off -le 15) "  the gun points $off degrees from where it did ($($up.gunoff), then $($down.gunoff); playing $($down.montage))"
        Assert-That ($again.overriding -eq '0' -and [double]$again.hips -gt [double]$up.hips - 10) "  and is up again, in $($again.style)"
    }
    Remove-Suspect $id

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
    Set-Setting 'Features' 'Tactics' 1  # a charge is one of them, and they are off in tests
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

    $faults = @(Get-Lines 0 '(?i)\bfault|does not match its signature|Could not detour|cannot be stunned here|not to be had here')
    $faults | ForEach-Object { Write-Host "     $_" }
    Assert-That ($faults.Count -eq 0) 'nothing of NeoAI has faulted or could not be put in'
} finally {
    Write-Host "log: $(Save-SessionLog $out)"
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed: $($failures -join '; ')" } else { 'all passed' })
exit [int]($failures.Count -gt 0)
