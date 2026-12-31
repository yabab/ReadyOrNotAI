# Civilians give up only to an officer they have turned to look at (docs/design-surrender.md,
# section 9). One civilian after another, you 4 m behind their back with nothing in between:
#   nerve  you out of their sight, and the game's own morale at nothing, which has the game kneel
#          them wherever they are: they do not;
#   back   a gun on their back and not a word, from somebody they have never seen: not while their
#          back is turned, and they do not know of you either;
#   yell   you yell: they come round to you first, within 3 s, and not one gives up at once;
#          compliers all, so that most do in the end.
# Whether they were facing you is measured from where their body points, not from what NeoAI thinks.
# A case that cannot be staged says why. Exit 1 on any failure. About three minutes.
param([string]$Map = 'RoN_Valley_BarricadedSuspects_Core', [int]$Civilians = 10)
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
function Get-Apart($Who) { Gap (Point (Fields "status who=$Who").pos) (Point (Fields 'status who=player').pos) }
# Behind them, your gun on their back. 'unseen'; 'seen' when they know you are there and keep coming
# round (they have just been turned away again, so that a yell can follow at once); or why not.
function Set-Behind($Who, [int]$Seed) {
    [void](Stage 'release')
    # Straight to behind somebody who has never seen you: put face to face first, the game's own
    # memory of you turns them back round, and that cannot be wiped.
    if (-not $script:met.Contains($Who)) {
        [void](Stage "civ who=$Who temper=complier reset=1")
        $them = Fields "status who=$Who"
        $at = Point $them.pos
        foreach ($off in 180, 160, 200, 140, 220) {
            $way = ([double]$them.yaw + $off) * [math]::PI / 180
            $to = @(($at[0] + 400 * [math]::Cos($way)), ($at[1] + 400 * [math]::Sin($way)), $at[2])
            if (-not (Stage "teleport who=player pos=$(Join-Point $to) nav=1").Ok) { continue }
            [void](Stage "face who=player at=$Who")
            Start-Sleep -Milliseconds 200
            # A wall between would prove nothing, and what they do then is their own business.
            $clear = Fields "civ who=$Who"
            $view = Fields "odds who=$Who"
            if ((Get-Turned $Who) -gt 100 -and (Get-Apart $Who) -lt 700 -and [int]$view.officers -ge 1) { return 'unseen' }
            if ($clear.state -ne 'stock') { break }
        }
    }
    $placed = Stage "place shooter=player target=$Who dist=400 covermin=0.95 seed=$Seed" 60
    if (-not $placed.Ok) { return "no room: $($placed.Message)" }
    [void](Stage 'release')
    # Your gun off them meanwhile, and what they know wiped until they stay turned.
    [void](Stage "face who=player at=$Who turn=180")
    $stayed = $false
    foreach ($try in 1..3) {
        # Turned first: wiped while still facing you, they would see you again before they are round.
        [void](Stage "face who=$Who at=player turn=180")
        [void](Stage "civ who=$Who temper=complier reset=1")
        Start-Sleep -Milliseconds 700
        if ((Get-Turned $Who) -gt 120) { $stayed = $true; break }
    }
    $apart = Get-Apart $Who
    if ($apart -gt 700) { return ('they walked off, {0:0} cm' -f $apart) }
    [void](Stage "face who=player at=$Who")
    if ($stayed) { return 'unseen' }
    [void](Stage "civ who=$Who temper=complier reset=1")
    [void](Stage "face who=$Who at=player turn=180")
    return 'seen'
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
    $script:met = [System.Collections.Generic.HashSet[int]]::new()   # who has seen you by now
    $staged = 0; $heard = 0; $gave = 0; $k = 0
    foreach ($who in $people | Select-Object -First $Civilians) {
        $k++
        if (Test-GivenUp $who) { continue }
        $how = Set-Behind $who (70 + $k)
        foreach ($one in $people) { if ((Fields "civ who=$one").state -in 'watch', 'addressed') { [void]$script:met.Add($one) } }
        if ($how -notin 'seen', 'unseen') { Write-Host "skip civilian ${who}: $how"; continue }
        if ($how -eq 'unseen') {
            $staged++; $psychic = $false
            Write-Host ('     civilian {0}: you {1:0} cm behind them' -f $who, (Get-Apart $who))
            $unseen = $false; $noticed = $false
            $until = (Get-Date).AddSeconds(3)
            while ((Get-Date) -lt $until) {
                if ((Get-Turned $who) -lt 100) { $noticed = $true; break }
                # Their back to you still, and never having seen you: nothing tells them.
                $knows = (Fields "civ who=$who").state
                if ($knows -in 'watch', 'addressed' -and (Get-Turned $who) -gt 100) { $psychic = $true }
                if (Test-GivenUp $who) { $unseen = $true; break }
            }
            Assert-That (-not $unseen) "back: civilian $who does not give up to a gun they have not seen$(if ($noticed) { ' (they turned round)' })"
            Assert-That (-not $psychic) "back: civilian $who does not know of you with their back to you"
            if ($unseen) { continue }
        }
        else { Write-Host "     civilian ${who}: they know you are there; turned away, and yelled at straight away" }

        $name = Get-Name $who
        $from = Get-LogMark
        $least = Get-Turned $who; $began = $least; $done = $false
        $round = -1.0   # seconds of the game's from the first yell until they were round
        $start = [double](Fields 'clock').time
        $carried = $false
        foreach ($yell in 1..3) {
            # One in a hiding spot comes out first: timed from the yell that finds them outside.
            if ($round -lt 0 -and (Fields "odds who=$who").hiding -eq '1') { $start = [double](Fields 'clock').time }
            [void](Stage 'yell who=player')
            $until = (Get-Date).AddSeconds(4.5)
            while ((Get-Date) -lt $until) {
                # Whether first, then where they face: the other way round it could be old news.
                $done = Test-GivenUp $who
                $least = [math]::Min($least, (Get-Turned $who))
                if ($round -lt 0 -and $least -le 45) { $round = [double](Fields 'clock').time - $start }
                if ($done) { break }
            }
            # The game takes a yell only to those it has a clear line to from the one yelling.
            $carried = @(Get-Lines $from ('OnOfficerShouted on ' + [regex]::Escape($name) + '$')).Count -gt 0
            if ($done -or -not $carried) { break }
        }
        if (-not $carried -and -not $done) { Write-Host "skip civilian ${who}: the game did not take the yell to them"; continue }
        $heard++
        # Theirs only: others near by hear the yell too.
        $draws = @(Get-Lines $from ('DRAW civilian ' + [regex]::Escape($name) + ' '))
        $draws | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
        Assert-That ($round -ge 0 -and $round -le 3) ('yell: civilian {0} comes round to you (from {1:0} to {2:0} degrees off, in {3:0.0} s)' -f $who, $began, $least, $round)
        if ($round -lt 0 -or $round -gt 3) { Write-Host "     $((Stage "civ who=$who").Message)" }
        Assert-That ($draws.Count -ge 1) "yell: civilian $who makes up their mind ($($draws.Count) times)"
        $soon = @($draws | Where-Object { $_ -match 'yelled at ([\d.]+) s ago' -and [double]$Matches[1] -lt 0.8 }).Count
        Assert-That ($soon -eq 0) "yell: civilian $who takes a moment over it"
        if ($done) { $gave++ }
    }
    Assert-That ($staged -ge 2) "back: civilians staged ($staged)"
    Assert-That ($heard -ge 4) "yell: civilians it reached ($heard)"
    Assert-That ($gave * 2 -ge $heard) "yell: most compliers give up within three yells ($gave of $heard)"
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
