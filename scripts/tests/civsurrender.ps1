# Civilians give up only to an officer they have turned to look at (docs/design-surrender.md,
# section 9). One civilian after another, you 4 m behind their back with nothing in between:
#   nerve  you out of their sight, and the game's own morale at nothing, which has the game kneel
#          them wherever they are: they do not;
#   back   a gun on their back and not a word: not while their back is turned;
#   yell   you yell: they come round to you first, and not one gives up at once; compliers all, so
#          that most do in the end.
# Whether they were facing you is measured from where their body points, not from what NeoAI thinks.
# A case that cannot be staged says why. Exit 1 on any failure. Two minutes once the game is up (an
# estimate).
param([string]$Map = 'RoN_Valley_BarricadedSuspects_Core', [int]$Civilians = 5)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')   # Stage, Fields, Point, Get-Lines and the like
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Test-GivenUp($Who) {
    $state = Fields "state who=$Who"
    return $state.surrendered -ne '0' -or $state.compliant -ne '0'
}
# Degrees between where their body points and you.
function Get-Turned($Who) {
    $them = Fields "status who=$Who"
    $a = Point $them.pos; $b = Point (Fields 'status who=player').pos
    $to = [math]::Atan2($b[1] - $a[1], $b[0] - $a[0]) * 180 / [math]::PI
    $off = [math]::Abs(($to - [double]$them.yaw) % 360)
    if ($off -gt 180) { 360 - $off } else { $off }
}
# Behind them, your gun on their back. $false when there is no room for it.
function Set-Behind($Who, [int]$Seed) {
    [void](Stage 'release')
    if (-not (Stage "place shooter=player target=$Who dist=400 covermin=0.95 seed=$Seed" 60).Ok) { return $false }
    [void](Stage 'release')
    [void](Stage "face who=$Who at=player turn=180")
    [void](Stage "civ who=$Who temper=complier reset=1")
    [void](Stage "face who=player at=$Who")
    return (Get-Turned $Who) -gt 120
}

$out = Join-Path $repo ('out\tests\civsurrender-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Civilians' = 1; 'Features/Movement' = 1; 'Features/Defiance' = 1; 'Debug/Trace' = 1 }
    Open-Mission $Map
    [void](Stage 'god on=1')
    $people = @(Get-Characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($people.Count -ge 2) "civilians to use ($($people.Count))"
    # Only them and you: an officer or a suspect who walks in is another case.
    [void](Stage "park keep=$($people -join ',')")
    [void](Stage 'navsample count=400 radius=6000' 120)

    # ---- nerve
    $who = $people[$people.Count - 1]
    if ((Stage "hide who=player from=$who min=300 max=1500" 60).Ok) {
        [void](Stage "civ who=$who reset=1")
        $from = Get-LogMark
        [void](Stage "set who=$who nerve=0")
        Start-Sleep -Seconds 3
        $asked = @(Get-Lines $from 'civilian .*the game would have had them give up').Count
        Assert-That ($asked -ge 1) "nerve: the game wants them on their knees ($asked in the log)"
        Assert-That (-not (Test-GivenUp $who)) 'nerve: with nobody there they do not give up'
        [void](Stage "set who=$who nerve=-1")
    }
    else { Assert-That $false 'nerve: you could not be put out of their sight' }

    # ---- back and yell
    $staged = 0; $gave = 0; $k = 0
    foreach ($who in $people | Select-Object -First $Civilians) {
        $k++
        if (Test-GivenUp $who) { continue }
        if (-not (Set-Behind $who (70 + $k))) { Write-Host "skip civilian ${who}: no room behind them"; continue }
        $staged++
        $unseen = $false; $noticed = $false
        $until = (Get-Date).AddSeconds(3)
        while ((Get-Date) -lt $until) {
            if ((Get-Turned $who) -lt 90) { $noticed = $true; break }
            if (Test-GivenUp $who) { $unseen = $true; break }
        }
        Assert-That (-not $unseen) "back: civilian $who does not give up to a gun they have not seen$(if ($noticed) { ' (they turned round)' })"
        if ($unseen) { continue }

        $from = Get-LogMark
        $least = Get-Turned $who; $began = $least; $done = $false
        foreach ($yell in 1..3) {
            [void](Stage 'yell who=player')
            $until = (Get-Date).AddSeconds(4.5)
            while ((Get-Date) -lt $until) {
                # Whether first, then where they face: the other way round it could be old news.
                $done = Test-GivenUp $who
                $least = [math]::Min($least, (Get-Turned $who))
                if ($done) { break }
            }
            if ($done) { break }
        }
        $draws = @(Get-Lines $from 'DRAW civilian')
        $draws | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
        Assert-That ($least -le 60) ('yell: civilian {0} comes round to you (from {1:0} to {2:0} degrees off)' -f $who, $began, $least)
        Assert-That ($draws.Count -ge 1) "yell: civilian $who makes up their mind ($($draws.Count) times)"
        $soon = @($draws | Where-Object { $_ -match 'yelled at ([\d.]+) s ago' -and [double]$Matches[1] -lt 0.8 }).Count
        Assert-That ($soon -eq 0) "yell: civilian $who takes a moment over it"
        if ($done) { $gave++ }
    }
    Assert-That ($staged -ge 2) "civilians staged ($staged)"
    Assert-That ($gave * 2 -ge $staged) "yell: most compliers give up within three yells ($gave of $staged)"
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
