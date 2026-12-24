# Does the player's own gun kick as [WeaponRecoil.*] says?
#
# The player is given each AK whose recoil NeoAI replaces and fires single rounds with nobody touching the mouse, once
# with the mod's changes off (F7) and once with them on. The climb of the view is measured
# in the game; what matters is the ratio between the two.
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force

$pulls = 6
$failed = 0
function Assert-That([bool]$Condition, [string]$What) {
    if ($Condition) { Write-Host "ok    $What" }
    else { Write-Host "FAIL  $What"; $script:failed++ }
}

# The mean of the pulls without the highest and the lowest: a jolt from outside (something
# hitting the player) moves the view far more than any one round.
function Measure-Climb {
    $climbs = @()
    for ($i = 0; $i -lt $pulls; $i++) {
        $r = ConvertFrom-StageText (Send-Stage 'trigger secs=0.05').Message
        if ([int]$r.rounds -lt 1) { throw "The player's gun did not fire ($($r.weapon))." }
        $climbs += [double]$r.climb / [int]$r.rounds
        Start-Sleep -Milliseconds 700   # the view settles and the game forgets the string
    }
    return ($climbs | Sort-Object | Select-Object -Skip 1 -First ($pulls - 2) | Measure-Object -Average).Average
}

# expected: the mean pattern pitch with its "every round" factor, ours over the game's
$suspects = 1.0 * 0.3   # the suspects' AKs in the game's data
$guns = @(
    @{ name = 'Primary_AKM'; folder = 'suspect'; expected = 2.633 / $suspects },
    @{ name = 'Primary_AKS74U'; folder = 'suspect'; expected = 1.75 / $suspects },
    @{ name = 'Primary_AK104'; folder = 'suspect'; expected = 1.55 / $suspects },
    @{ name = 'Primary_S_AK103'; folder = 'suspect'; expected = 1.35 / $suspects },
    @{ name = 'Primary_AK103'; folder = 'revised'; expected = 2.0 / (2.0 * 0.4) },
    @{ name = 'Primary_AK102'; folder = 'revised'; expected = 1.5 / 2.525 }
)

$out = Join-Path $repo ('out\tests\recoil-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Placement' = 0; 'Features/Search' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    foreach ($gun in $guns) {
        [void](Send-Stage 'master on=0')
        [void](Send-Stage "arm who=player weapon=$($gun.name) folder=$($gun.folder)")
        Start-Sleep -Seconds 3          # drawn, and the game's values back
        $before = Measure-Climb
        [void](Send-Stage 'master on=1')
        Start-Sleep -Seconds 2
        $after = Measure-Climb
        $ratio = if ($before -gt 0) { $after / $before } else { 0 }
        Assert-That ([Math]::Abs($ratio / $gun.expected - 1) -le 0.2) (
            '{0}: a round climbs {1:N2} deg with the game''s recoil, {2:N2} with ours: x{3:N2}, expected x{4:N2}' -f
            $gun.name, $before, $after, $ratio, $gun.expected)
        [void](Send-Stage 'master on=0')
        Start-Sleep -Seconds 2
        $again = Measure-Climb
        Assert-That ($before -gt 0 -and [Math]::Abs($again / $before - 1) -le 0.2) (
            '{0}: switched off again, {1:N2} deg, as before' -f $gun.name, $again)
        [void](Send-Stage 'master on=1')
    }
}
finally {
    try { Write-Host "log in $(Save-SessionLog $out)" } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
exit [int]($failed -gt 0)
