# The posture, stress and injury penalties on the player's own rounds ([Features]
# PlayerPenalties). Off, which is how it ships, no round is touched. On, a stressed and hurt
# player's rounds leave off what they aimed at; calm and unhurt, standing, they do not.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# Fires single rounds and returns what the log says was done to them.
function Get-Penalties([int]$Rounds, [string]$State) {
    $from = @(Get-SessionLog).Count
    for ($i = 0; $i -lt $Rounds; $i++) {
        if ($State) { [void](Send-Stage "set who=player $State") }
        [void](Send-Stage 'refill who=player')
        [void](Send-Stage 'trigger secs=0.05')
    }
    Start-Sleep -Seconds 1
    @(Get-SessionLog) | Select-Object -Skip $from |
        Where-Object { $_ -match "penalty: ([\d.]+) deg of error on the player's round, which left ([\d.]+) deg off" } |
        ForEach-Object {
            [void]($_ -match 'penalty: ([\d.]+) deg of error .*left ([\d.]+) deg')
            [pscustomobject]@{ error = [double]$Matches[1]; off = [double]$Matches[2] }
        }
}

$out = Join-Path $repo ('out\tests\penalties-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest
    Open-Mission
    [void](Send-Stage 'god on=1')
    [void](Send-Stage 'arm who=player weapon=Secondary_G19_V2')
    Start-Sleep -Seconds 3

    Assert-That (@(@(Get-SessionLog) -match 'Detoured the spawning of a round').Count -ge 1) 'the round hook is in'

    $off = @(Get-Penalties 6 'stress=1 health=0.3')
    Assert-That ($off.Count -eq 0) "as shipped (0), no round of a stressed, hurt player is touched ($($off.Count))"

    Set-Setting 'Features' 'PlayerPenalties' 1
    $calm = @(Get-Penalties 6 'stress=0 health=1 crouch=0')
    Assert-That ($calm.Count -eq 0) "on, calm, unhurt and standing: nothing changes ($($calm.Count))"

    $hurt = @(Get-Penalties 30 'stress=1 health=0.3 crouch=0')
    Assert-That ($hurt.Count -ge 25) "on, stressed and hurt: rounds are thrown off ($($hurt.Count) of 30)"
    if ($hurt.Count) {
        $error = ($hurt | Measure-Object error -Average).Average
        $mean = ($hurt | Measure-Object off -Average).Average
        $most = ($hurt | Measure-Object off -Maximum).Maximum
        Write-Host ('info penalty {0:0.00} deg; rounds left {1:0.00} deg off on average, {2:0.00} at most' -f
            $error, $mean, $most)
        Assert-That ($error -gt 0.3 -and $error -lt 5) 'the penalty is of a believable size'
        Assert-That ($mean -gt 0.5 * $error -and $mean -lt 2.5 * $error) 'and the rounds leave by about that'
        Assert-That ($most -lt 6 * $error) 'none wildly'
    }

    Set-Setting 'Features' 'PlayerPenalties' 0
    $again = @(Get-Penalties 4 'stress=1 health=0.3')
    Assert-That ($again.Count -eq 0) "off again: untouched ($($again.Count))"

    $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception')
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
