# How close to a wall the player's weapons are lowered ([Features] LowReadyByLength): by how
# far the gun sticks out as fitted, not by the margins set by hand in the game's data.
#
#   lowready.ps1
param([string]$Map = 'RoN_Tower_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# What the game has for the weapon in hand, once the mod has had time to look at it.
function Get-LowReady {
    Start-Sleep -Milliseconds 1500
    $answer = Send-Stage 'lowready' -AllowFail
    if (-not $answer.Ok) { Write-Host "     lowready: $($answer.Message)"; return $null }
    $at = [pscustomobject](ConvertFrom-StageText $answer.Message)
    Write-Host "     $($at.weapon): lowered within $($at.range) cm (wall $($at.wall), down $($at.down)/$($at.up))"
    $at
}
function Get-Range([string]$Weapon, [string]$Part = '', [string]$Folder = 'revised') {
    [void](Send-Stage "arm who=player weapon=$Weapon folder=$Folder")
    if ($Part) { [void](Send-Stage "fit who=player part=$Part" -AllowFail) }
    $at = Get-LowReady
    if ($at) { [double]$at.range } else { 0 }
}

try {
    Start-GameTest
    Open-Mission $Map
    [void](Send-Stage 'god on=1')

    # Muzzle bone from the grip, and the 5 cm the game itself adds past it.
    $g3 = Get-Range 'Primary_G3A3'
    Assert-That ($g3 -ge 62 -and $g3 -le 76) "the G3A3 is lowered by its own length, not 2.7 m ($g3)"
    $m4 = Get-Range 'Primary_M4A1'
    Assert-That ($m4 -ge 46 -and $m4 -le 57) "the M4A1 ($m4)"
    $quiet = Get-Range 'Primary_M4A1' 'Suppressor'
    Assert-That ($quiet -ge $m4 + 8 -and $quiet -le $m4 + 30) "a suppressor adds what it sticks out ($quiet, was $m4)"
    $long = Get-Range 'Primary_M14'
    $short = Get-Range 'Primary_M14' 'ShortBarrel'
    Assert-That ($short -gt 30 -and $short -lt $long - 5) "a short barrel takes some off ($short, was $long)"
    $pistol = Get-Range 'Secondary_G19_V2'
    Assert-That ($pistol -ge 26 -and $pistol -le 36) "a pistol, its length and an arm ($pistol)"
    # The sawn-off is one of the suspects' own, so it is kept with theirs.
    foreach ($boneless in 'Primary_Superbnova', 'Primary_SawnOff') {
        $range = Get-Range $boneless '' $(if ($boneless -eq 'Primary_SawnOff') { 'suspect' } else { 'revised' })
        Assert-That ($range -ge 30 -and $range -le 80) "$boneless, which has no muzzle bone ($range)"
    }

    # At a wall: down within the distance, up beyond it.
    $g3 = Get-Range 'Primary_G3A3'
    $faced = Send-Stage "facewall dist=$([int]($g3 - 10))" -AllowFail
    Assert-That $faced.Ok "a wall to face ($($faced.Message))"
    $near = Get-LowReady
    Assert-That ($near -and ($near.down -eq '1' -or $near.up -eq '1')) "lowered $([int]($g3 - 10)) cm from it"
    [void](Send-Stage "facewall dist=$([int]($g3 + 60))" -AllowFail)
    $far = Get-LowReady
    Assert-That ($far -and $far.down -eq '0' -and $far.up -eq '0') "and up $([int]($g3 + 60)) cm from it"

    [void](Send-Stage 'master on=0')
    Start-Sleep -Seconds 1
    $stock = Get-LowReady
    Assert-That ($stock -and [double]$stock.range -gt 250) "with the mod off the game's own distance is back ($($stock.range))"
    [void](Send-Stage 'master on=1')
    $again = Get-LowReady
    Assert-That ($again -and [double]$again.range -le 76) "and the length again when it is on ($($again.range))"
}
finally {
    $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception')
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
    @(@(Get-SessionLog) -match '\] low ready: ') | Select-Object -First 30 |
        ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
    $out = Join-Path $repo ('out\tests\lowready-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
