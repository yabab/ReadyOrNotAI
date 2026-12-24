# Push, hold or give ground, taking doors and staying together, in one mission:
#   - a suspect who hears the player through a shut door decides something, and names why;
#   - one that advances takes the door (opens, peeks, kicks or flashes it);
#   - after contact the player moves without a sound: where the suspect is going stays put;
#   - a badly hurt one does not advance;
#   - two practised suspects side by side with nothing known: one stays with the other;
#   - with Tactics=0 none of it happens.
# Postures go by each suspect's nerve, so several get the chance. Exit 1 on any failure.
# About six minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Gap($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5
}

$script:pool = [System.Collections.Generic.Queue[int]]::new()
function Get-Suspect([int]$Skill = -1) {
    $passed = [System.Collections.Generic.List[int]]::new()
    $found = $null
    while ($script:pool.Count -and $null -eq $found) {
        $id = $script:pool.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        if ($Skill -ge 0 -and [int](Fields "mind who=$id").skill -lt $Skill) { $passed.Add($id); continue }
        $found = $id
    }
    foreach ($id in $passed) { $script:pool.Enqueue($id) }
    return $found
}
function Get-AtDoor {
    while ($true) {
        $who = Get-Suspect
        if ($null -eq $who) { return $null }
        foreach ($item in (Stage "rooms who=$who").Items) {
            $way = ConvertFrom-StageText $item
            if ([int]$way.door -ge 0 -and $way.open -eq '0') {
                return [pscustomobject]@{ who = $who; door = [int]$way.door; mine = Point $way.mine
                    beyond = Point $way.beyond }
            }
        }
    }
}
# The player makes a noise on the far side of the door; what the suspect does about it.
function Hear-Beyond($At, [double]$Seconds = 12, [double]$Health = 1) {
    [void](Stage 'release')
    [void](Stage "park keep=$($At.who)")
    [void](Stage "door id=$($At.door) who=$($At.who) action=close")
    [void](Stage "teleport who=$($At.who) pos=$(Join-Point $At.mine)")
    [void](Stage "teleport who=player pos=$(Join-Point $At.beyond)")
    [void](Stage "set who=$($At.who) health=$Health")
    [void](Stage "face who=$($At.who) at=player")
    Start-Sleep -Milliseconds 500
    [void](Stage "noise who=player pos=$(Join-Point $At.beyond) tag=Gunshot loud=2.5")
    $result = [pscustomobject]@{ postures = [System.Collections.Generic.List[string]]::new()
        entries = [System.Collections.Generic.List[string]]::new(); goals = [System.Collections.Generic.List[string]]::new()
        opened = $false; moved = 0 }
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $t = Fields "tactics who=$($At.who)"
        if ($t.posture) { $result.postures.Add($t.posture) }
        if ($t.task -eq 'door') { $result.entries.Add($t.entry) }
        if ($t.walking -eq '1') { $result.goals.Add($t.goal) }
        Start-Sleep -Milliseconds 500
    }
    foreach ($item in (Stage 'doors range=100000').Items) {
        $d = ConvertFrom-StageText $item
        if ([int]$d.id -eq $At.door) { $result.opened = $d.open -eq '1' }
    }
    $result.moved = Gap (Point (Fields "state who=$($At.who)").pos) $At.mine
    return $result
}
function Say-Result($Who, $R) {
    Write-Host ("  suspect {0}: {1}; entry {2}; door open {3}; {4:0} cm from the start" -f $Who,
        (($R.postures | Select-Object -Unique) -join ','), (($R.entries | Select-Object -Unique) -join ','),
        $R.opened, $R.moved)
}

$out = Join-Path $repo ('out\tests\maneuver-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Tactics' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
        ForEach-Object { $script:pool.Enqueue([int]$_.id) }

    $decided = 0; $advanced = 0; $took = 0; $advancer = $null; $advanceAt = $null; $tried = 0
    while ($tried -lt 6 -and ($took -lt 1 -or $decided -lt 2)) {
        $at = Get-AtDoor
        if (-not $at) { break }
        $tried++
        $r = Hear-Beyond $at
        Say-Result $at.who $r
        if (@($r.postures | Where-Object { $_ -ne 'stock' }).Count) { $decided++ }
        if (@($r.postures | Where-Object { $_ -eq 'advance' -or $_ -eq 'flank' }).Count) {
            $advanced++; $advancer = $at.who; $advanceAt = $at
            if ($r.opened -or $r.entries.Count) { $took++ }
        }
    }
    Assert-That ($decided -ge 1) "suspects who hear someone decide what to do ($decided of $tried)"
    Assert-That ($advanced -eq 0 -or $took -ge 1) "one that advances takes the door ($took of $advanced)"

    if ($advancer) {
        # The same again; then the player walks off without a sound.
        [void](Hear-Beyond $advanceAt 3)
        $before = (Fields "tactics who=$advancer").believed
        $off = @(($advanceAt.beyond[0] + 600), ($advanceAt.beyond[1] + 600), $advanceAt.beyond[2])
        [void](Stage "teleport who=player pos=$(Join-Point $off)")
        Start-Sleep -Seconds 1.5
        $after = (Fields "tactics who=$advancer").believed
        Assert-That ((Gap (Point $before) (Point $after)) -lt 250) `
            "a player who leaves without a sound does not move where they are thought to be ($before -> $after)"
    }

    $hurtAdvances = 0; $hurt = 0
    while ($hurt -lt 2) {
        $at = Get-AtDoor
        if (-not $at) { break }
        $hurt++
        $r = Hear-Beyond $at 6 0.15
        Say-Result $at.who $r
        if (@($r.postures | Where-Object { $_ -eq 'advance' -or $_ -eq 'flank' }).Count) { $hurtAdvances++ }
    }
    if ($hurt) { Assert-That ($hurtAdvances -eq 0) "badly hurt ones do not advance ($hurtAdvances of $hurt)" }

    # Two practised ones side by side, nothing known.
    $first = Get-Suspect -Skill 2; $second = Get-Suspect -Skill 2
    if ($first -and $second) {
        [void](Stage 'release')
        [void](Stage "park keep=$first,$second")
        $at = Point (Fields "state who=$first").pos
        [void](Stage "teleport who=$second pos=$(Join-Point @(($at[0] + 250), $at[1], $at[2]))")
        [void](Stage "face who=$first at=$second"); [void](Stage "face who=$second at=$first")
        $followers = @()
        foreach ($i in 1..16) {
            Start-Sleep -Milliseconds 500
            $followers = @(foreach ($id in $first, $second) {
                    if ((Fields "tactics who=$id").posture -eq 'follow') { $id }
                })
            if ($followers.Count) { break }
        }
        Assert-That ($followers.Count -eq 1) "of two practised suspects one stays with the other ($($followers -join ','))"
    }
    else { Write-Host 'skipped: fewer than two practised suspects' }

    Set-Setting 'Features' 'Tactics' 0
    $at = Get-AtDoor
    if ($at) {
        $r = Hear-Beyond $at 6
        Assert-That (@($r.postures | Where-Object { $_ -ne 'stock' }).Count -eq 0) 'with Tactics=0 none of it happens'
    }

    $log = Get-SessionLog
    $log | Where-Object { $_ -match 'TACTICS|\] Rooms:|\] tactics:' } | Select-Object -Last 16 |
        ForEach-Object { Write-Host "  $_" }
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    Write-Host "log: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}

if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
