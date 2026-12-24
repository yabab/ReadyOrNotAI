# A suspect using a grenade they carry, in one mission. The grenade is given by the test:
# only the Tower mission's MLO suspects carry any.
#   - one who loses sight of the player in the open throws it at where the player was, and it
#     goes off near there;
#   - none throws with a friend beside that spot (practised), with Throwables=0, or with
#     nothing to throw.
# Exit 1 on any failure. About six minutes.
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
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5
}

$script:pool = [System.Collections.Generic.Queue[int]]::new()
function Get-Suspect([int]$Skill = -1) {
    while ($script:pool.Count) {
        $id = $script:pool.Dequeue()
        $state = Fields "state who=$id"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        if ($Skill -ge 0 -and [int](Fields "mind who=$id").skill -lt $Skill) { continue }
        return $id
    }
    return $null
}

# The suspect sees the player across open ground, who then goes out of sight. A friend,
# when given, waits beside where the player was seen. Returns that spot, or nothing.
function Show-AndGo($Who, [switch]$NoGrenade, $Friend) {
    [void](Stage 'release')
    [void](Stage "park keep=$((@($Who) + $(if ($Friend) { $Friend })) -join ',')")
    $placed = Stage "place shooter=$Who target=player dist=1000 covermin=0 covermax=0.05 seed=$($Who % 97)" 120
    if (-not $placed.Ok) { return $null }
    $to = Point (ConvertFrom-StageText $placed.Message).to
    if (-not $NoGrenade) { [void](Stage "give who=$Who item=Grenade_Flashbang_V2") }
    if ($Friend) {
        [void](Stage "teleport who=$Friend pos=$(Join-Point @(($to[0] + 150), $to[1], ($to[2] + 92)))")
        [void](Stage "hold who=$Friend")
        [void](Stage "face who=$Friend at=player")
    }
    $seen = $false
    foreach ($i in 1..10) {
        Start-Sleep -Milliseconds 200
        $b = Fields "beliefs who=$Who about=player"
        if ([double]$b.sightAge -ge 0 -and [double]$b.sightAge -lt 0.4) { $seen = $true; break }
    }
    if (-not $seen) { return $null }
    $hidden = Stage "hide who=player from=$Who min=600 max=2500"
    if (-not $hidden.Ok) { return $null }
    return $to
}
# What the log says went off since line $From: how far from $Spot, or -1.
function Get-Bang([int]$From, $Spot) {
    $line = @((Get-SessionLog) | Select-Object -Skip $From |
        Where-Object { $_ -match 'Grenade type \d+ went off at' }) | Select-Object -First 1
    if ($line -and $line -match 'went off at (-?\d+) (-?\d+)') {
        return [math]::Sqrt([math]::Pow([double]$Matches[1] - $Spot[0], 2) + [math]::Pow([double]$Matches[2] - $Spot[1], 2))
    }
    return -1
}
function Get-Throws { @((Get-SessionLog) | Where-Object { $_ -match 'TACTICS .*: throws at' }).Count }

$out = Join-Path $repo ('out\tests\throwables-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Throwables' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Search' = 0; 'Features/Placement' = 0 }
    Open-Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
        ForEach-Object { $script:pool.Enqueue([int]$_.id) }

    $threw = 0; $landed = @(); $tried = 0
    while ($tried -lt 6 -and $threw -lt 2) {
        $who = Get-Suspect
        if ($null -eq $who) { break }
        $from = (Get-SessionLog).Count
        $before = Get-Throws
        $spot = Show-AndGo $who
        if (-not $spot) { continue }
        $tried++
        Start-Sleep -Seconds 9
        if ((Get-Throws) -gt $before) {
            $threw++
            $miss = Get-Bang $from $spot
            $landed += $miss
            Write-Host ("  suspect {0} threw; it went off {1:0} cm from where the player had been" -f $who, $miss)
        }
        else { Write-Host "  suspect $who did not throw: $((Fields "tactics who=$who").throwWhy)" }
    }
    Assert-That ($threw -ge 1) "a suspect throws at where the player was ($threw of $tried)"
    Assert-That (@($landed | Where-Object { $_ -ge 0 -and $_ -lt 350 }).Count -ge 1) 'and it goes off near there'

    $friendly = 0; $tried = 0
    while ($tried -lt 3) {
        $who = Get-Suspect -Skill 2
        $friend = Get-Suspect
        if ($null -eq $who -or $null -eq $friend) { break }
        $before = Get-Throws
        if (-not (Show-AndGo $who -Friend $friend)) { continue }
        $tried++
        Start-Sleep -Seconds 9
        $friendly += (Get-Throws) - $before
    }
    if ($tried) { Assert-That ($friendly -eq 0) "a practised suspect does not throw with a friend beside the spot" }
    else { Write-Host 'skipped: no practised suspect' }

    foreach ($case in @(@('with nothing to throw', $true, 1), @('with Throwables=0', $false, 0))) {
        Set-Setting 'Features' 'Throwables' $case[2]
        $count = 0; $tried = 0
        while ($tried -lt 3) {
            $who = Get-Suspect
            if ($null -eq $who) { break }
            $before = Get-Throws
            if (-not (Show-AndGo $who -NoGrenade:$case[1])) { continue }
            $tried++
            Start-Sleep -Seconds 8
            $count += (Get-Throws) - $before
        }
        Assert-That ($count -eq 0) "$($case[0]) nothing is thrown ($tried tried)"
    }

    $log = Get-SessionLog
    $log | Where-Object { $_ -match 'TACTICS' } | Select-Object -Last 12 | ForEach-Object { Write-Host "  $_" }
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
