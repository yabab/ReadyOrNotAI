# What a shooter believes about a shot, and whether stress makes them take poor ones, seen in
# the game. Suspects with a pistol watch the player from a distance.
#
#   - Untrained, at 25 m: how far what they believed was from the true chance.
#   - Trained, at 36 m: rounds fired calm and then badly stressed. The range matters: a calm
#     trained shooter wants 35%, a badly stressed one about 20%, so only a shot between the two
#     can tell them apart.
#
# The rules themselves are proved by the unit tests (perception, decisions); this shows they
# reach the game. Exit 1 on failure. About six minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5   # the mod re-reads the ini every couple of seconds
}

$script:seed = 40
# One spell: the shooter at a fresh spot with the given stress; returns the rounds they fired.
function Invoke-Spell([int]$Id, [double]$Stress, [int]$Range = 2500, [double]$Seconds = 9) {
    [void](Send-Stage "set who=$Id stress=$Stress")
    [void](Send-Stage "refill who=$Id" -AllowFail)
    $from = @(Get-SessionLog).Count
    $script:seed++
    $placed = Send-Stage "place shooter=$Id target=player dist=$Range tol=0.15 covermin=0.9 seed=$script:seed" -AllowFail -Seconds 120
    if (-not $placed.Ok) { return $null }
    Start-Sleep -Seconds $Seconds
    $log = @(Get-SessionLog)
    $rounds = @($log | Select-Object -Skip $from | ForEach-Object {
            if ($_ -match 'shot-record (\{.*\})\s*$') { $Matches[1] | ConvertFrom-Json } } |
        Where-Object { $_.sh -eq $Id })
    $now = ConvertFrom-StageText (Send-Stage "beliefs who=$Id about=player" -AllowFail).Message
    Write-Host ('     spell: shooter {0}, stress {1}, {2} m: {3} rounds; sees {4}, doing {5}' -f
        $Id, $Stress, ($Range / 100), $rounds.Count, $now.canSee, $now.activity)
    return , $rounds
}
function Get-Mean($Rounds, [string]$Name) {
    if (-not $Rounds.Count) { return 0 }
    ($Rounds | Measure-Object -Property $Name -Average).Average
}
# A belief is formed when a string is begun; the rounds that follow record -1.
function Get-Decided($Rounds) { return , @($Rounds | Where-Object { $_.perceived -ge 0 }) }

$out = Join-Path $repo ('out\tests\judgement-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/ShotLog' = 1; 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Placement' = 0; 'Features/Search' = 0; 'Features/FireDiscipline' = 1 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $suspects = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            Select-Object -First 8)
    if ($suspects.Count -lt 3) { throw 'Too few armed suspects in this mission.' }
    [void](Send-Stage "park keep=$(($suspects | ForEach-Object { $_.id }) -join ',')")
    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    foreach ($s in $suspects) { [void](Send-Stage "arm who=$($s.id) weapon=Secondary_G19_V2 folder=revised" -AllowFail) }
    $archetypes = @($suspects | ForEach-Object { $_.archetype } | Sort-Object -Unique)

    # ---- the green: what they believe ------------------------------------------
    foreach ($a in $archetypes) { Set-Setting 'Skills' $a 'Untrained' }
    $green = @()
    foreach ($s in $suspects) {
        $rounds = Invoke-Spell ([int]$s.id) 0.3
        if ($null -ne $rounds) { $green += $rounds }
    }
    $decided = Get-Decided $green
    $poor = @($decided | Where-Object { $_.pred -lt 0.35 })
    $sure = @($poor | Where-Object { $_.perceived -ge 0.7 })
    Write-Host ('info untrained: {0} rounds, {1} decisions to fire: mean true chance {2:P0}, mean believed {3:P0}; of {4} under 35% true, {5} believed 70% or better' -f
        $green.Count, $decided.Count, (Get-Mean $decided 'pred'), (Get-Mean $decided 'perceived'), $poor.Count, $sure.Count)
    foreach ($group in $decided | Group-Object sh) {
        Write-Host ('     shooter {0}: true {1:P0}, believed {2:P0} ({3} rounds)' -f $group.Name,
            (Get-Mean $group.Group 'pred'), (Get-Mean $group.Group 'perceived'), $group.Count) }
    Assert-That ($poor.Count -ge 10) "enough long shots were fired to judge by ($($poor.Count))"
    Assert-That ($sure.Count -gt 0) "some took a poor shot for a near certainty ($($sure.Count))"

    # ---- the trained: calm against stressed -------------------------------------
    foreach ($a in $archetypes) { Set-Setting 'Skills' $a 'Trained' }
    $calm = @(); $shaken = @(); $calmShooters = 0; $shakenShooters = 0
    $turn = 0
    foreach ($s in $suspects) {
        $turn++
        $order = if ($turn % 2) { 0.0, 0.95 } else { 0.95, 0.0 }
        foreach ($stress in $order) {
            $rounds = Invoke-Spell ([int]$s.id) $stress 3600
            if ($null -eq $rounds) { continue }
            if ($stress -eq 0) { $calm += $rounds; if ($rounds.Count) { $calmShooters++ } }
            else { $shaken += $rounds; if ($rounds.Count) { $shakenShooters++ } }
        }
    }
    Write-Host ('info trained, calm:     {0} rounds by {1} shooters, mean true chance {2:P0}, believed {3:P0}' -f
        $calm.Count, $calmShooters, (Get-Mean $calm 'pred'), (Get-Mean (Get-Decided $calm) 'perceived'))
    Write-Host ('info trained, stressed: {0} rounds by {1} shooters, mean true chance {2:P0}, believed {3:P0}' -f
        $shaken.Count, $shakenShooters, (Get-Mean $shaken 'pred'), (Get-Mean (Get-Decided $shaken) 'perceived'))
    Assert-That ($shaken.Count -gt $calm.Count) "stressed they fire more of these long shots ($($shaken.Count) against $($calm.Count))"
    Assert-That ($shaken.Count -eq 0 -or $calm.Count -eq 0 -or (Get-Mean $shaken 'pred') -lt (Get-Mean $calm 'pred')) 'and at poorer odds'

    $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception')
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
