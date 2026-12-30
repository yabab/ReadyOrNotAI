# Do officers load the type of ammunition they mean to ([Features] AmmoTypes, [Officers]
# FollowAmmo)? In one mission with everyone but the officers parked, on magazines the test gives
# types to:
#   1. an officer low on rounds reloads with the type in the gun, though the gun's first type is
#      carried too;
#   2. you change type: every officer who carries the like of it has it in the gun within half a
#      minute, with a full magazine to begin with, without gaining a round, and the gun's size is
#      as it was;
#   3. with FollowAmmo=0 they do not.
# Officers with a shotgun are only asked to want the type: a full one takes no shell.
# About a minute once the level is up. Exit 1 on any failure.
#
#   ammo-types.ps1 [-Map RoN_Coyote_BarricadedSuspects_Core]
param([string]$Map = '')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\ammo-types-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The gun $Who holds: its types, magazines and what is wanted of it.
function Get-Held([string]$Who, [string]$With = '') {
    foreach ($line in @((Send-Stage "loads who=$Who $With").Items)) {
        $g = ConvertFrom-StageText $line
        if ($g.held -ne '1') { continue }
        $rounds = 0
        foreach ($one in ($g.magazines -split ',')) { if ($one -match ':(\d+)$') { $rounds += [int]$Matches[1] } }
        return [pscustomobject]@{ Gun = $g.gun; Shotgun = $g.shotgun -eq '1'; Loaded = $g.loaded; Wanted = $g.wanted
            Asks = [int]$g.asks; Most = [double]$g.most; Types = @($g.types -split ','); Rounds = $rounds
            Magazines = @($g.magazines -split ',').Count; Line = $line }
    }
}
# Waits until every one of $Ids has the second type of their gun loaded; who has not.
function Wait-Second($Ids, [int]$Seconds) {
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Milliseconds 700
        $left = @($Ids | Where-Object { $g = Get-Held $_; $g.Loaded -ne $g.Types[1] })
    } while ($left.Count -and (Get-Date) -lt $until)
    return $left
}

try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/AmmoTypes' = 1; 'Features/OfficerAmmo' = 1; 'Officers/FollowAmmo' = 1 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $officers = @(Get-Characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { $_.id })
    [void](Send-Stage "park keep=$($officers -join ',')")
    Start-Sleep -Seconds 4

    $rifles = @(); $shotguns = @()
    foreach ($id in $officers) {
        $g = Get-Held $id
        Write-Host "     $id $($g.Line)"
        if ($g.Types.Count -lt 2 -or $g.Magazines -lt 2) { continue }
        if ($g.Shotgun) { $shotguns += $id } else { $rifles += $id }
    }
    Assert-That ($rifles.Count -ge 2) "officers with two types and magazines to give them to ($($rifles.Count))"

    Write-Host '---- 1. a reload keeps to the type in the gun'
    foreach ($id in $rifles) { [void](Get-Held $id 'mags=1,0,1,0 rounds=2') }
    Start-Sleep -Seconds 9
    foreach ($id in $rifles) {
        $g = Get-Held $id
        Assert-That ($g.Loaded -eq $g.Types[1] -and $g.Asks -eq 1) "$id reloads with $($g.Types[1]) (has $($g.Loaded), asks for $($g.Asks))"
    }

    Write-Host '---- 3. FollowAmmo=0: you change, they do not'
    $mine = Get-Held 'player' 'mags=0,1,0,1'
    Assert-That ($mine.Types.Count -ge 2) "you hold a gun with two types ($($mine.Types -join ', '))"
    $before = @{}
    foreach ($id in $rifles + $shotguns) { $before[$id] = Get-Held $id 'mags=0,1,0,1' }
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'FollowAmmo' -Value 0
    Start-Sleep -Seconds 3
    [void](Get-Held 'player' "switch=$($mine.Types[1])")
    Start-Sleep -Seconds 6
    foreach ($id in $rifles) {
        $g = Get-Held $id
        Assert-That ($g.Wanted -eq 'none' -and $g.Loaded -eq $g.Types[0]) "$id keeps $($g.Loaded)"
    }
    [void](Get-Held 'player' "switch=$($mine.Types[0])")
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'FollowAmmo' -Value 1
    Start-Sleep -Seconds 4

    Write-Host "---- 2. you change to $($mine.Types[1]), they follow"
    [void](Get-Held 'player' "switch=$($mine.Types[1])")
    $left = @(Wait-Second $rifles 30)
    foreach ($id in $rifles) {
        $g = Get-Held $id
        Assert-That ($left -notcontains $id) "$id has $($g.Types[1]) in the gun (has $($g.Loaded))"
        Assert-That ($g.Rounds -le $before[$id].Rounds) "and gained no rounds ($($before[$id].Rounds), now $($g.Rounds))"
        Assert-That ($g.Most -eq $before[$id].Most) "and a gun of the size it was ($($before[$id].Most), now $($g.Most))"
    }
    foreach ($id in $shotguns) {
        $g = Get-Held $id
        Assert-That ($g.Wanted -eq $g.Types[1]) "$id is to load $($g.Types[1]) next (wants $($g.Wanted))"
    }
}
finally {
    try { if (Test-GameAlive) { [void](Save-SessionLog $out) } } catch { Write-Host "log not kept: $_" }
    Stop-GameTest
}
if ($failures.Count) { Write-Host "$($failures.Count) failed; log in $out"; exit 1 }
Write-Host "all passed; log in $out"
