# What those do who will not give up (docs/design-surrender.md, sections 4, 9 and 10), each made to
# do it so that chance is left out; the odds are unit tested.
#   -Part civilians: hesitating puts their hands half up; one who backs away gets further off with
#     their face to you; one who bolts runs; an argument is over by itself. Each can be talked down
#     after, and has nothing left on them of what they were at.
#   -Part suspects: a grab for a hostage gets there; one who backs off out of sight lies in wait.
#   -Part hidden: a yell that brings a civilian out of a hiding spot is the one they answer; no
#     second one is needed.
#   -Part disguised: a suspect with a pistol out of sight counts as armed, draws it, and fires.
#     Only on levels that have them: Hospital unless -Map says otherwise.
# A case that cannot be staged says why, and is no failure unless nothing could be. Exit 1 on any
# failure. About two minutes a part.
param([string]$Part = 'civilians', [string]$Map = '')
$ErrorActionPreference = 'Stop'
$parts = @($Part -split ',')
$unknown = @($parts | Where-Object { $_ -notin 'civilians', 'suspects', 'hidden', 'disguised' })
if ($unknown.Count) { throw "no such part: $unknown" }
if (-not $Map) { $Map = if ($parts -contains 'disguised') { 'RoN_Hospital_BarricadedSuspects_Core' } else { 'RoN_Valley_BarricadedSuspects_Core' } }
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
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
function Get-At($Who) { Point (Fields "status who=$Who").pos }
function Get-Turned($Who) {
    $them = Fields "status who=$Who"
    $a = Point $them.pos; $b = Get-At 'player'
    $to = [math]::Atan2($b[1] - $a[1], $b[0] - $a[0]) * 180 / [math]::PI
    $off = [math]::Abs(($to - [double]$them.yaw) % 360)
    if ($off -gt 180) { 360 - $off } else { $off }
}
# Waits for $Test, at most $Seconds. Whether it came true.
function Wait-For([double]$Seconds, [scriptblock]$Test) {
    $until = (Get-Date).AddSeconds($Seconds)
    do { if (& $Test) { return $true }; Start-Sleep -Milliseconds 100 } while ((Get-Date) -lt $until)
    return $false
}
$script:seed = 300
$script:most = 0.0; $script:worst = 0.0; $script:far = 0.0
# You in front of them, $Dist cm off, and their eyes on you: yelled at, until they attend.
function Set-Before($Who, [int]$Dist = 400) {
    foreach ($try in 1..3) {
        [void](Stage 'release')
        [void](Stage "civ who=$Who temper=freezer reset=1")
        if (-not (Stage "place shooter=player target=$Who dist=$Dist covermin=0.95 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage 'release')
        [void](Stage "face who=player at=$Who")
        [void](Stage 'yell who=player')
        if (Wait-For 3 { (Fields "civ who=$Who").state -eq 'addressed' }) { return $true }
    }
    return $false
}

function Test-Civilians {
    $people = @(Get-Characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    [void](Stage "park keep=$($people -join ',')")
    [void](Stage 'navsample count=400 radius=6000' 120)
    # Nobody makes up their mind by themselves meanwhile: these are staged.
    Set-Setting 'surrender' 'told_seconds' '60, 60'
    Set-Setting 'surrender' 'gun_seconds' '60, 60'
    $staged = @{ hesitate = 0; argue = 0; back = 0; bolt = 0 }
    $queue = [System.Collections.Generic.Queue[int]]::new([int[]]$people)
    foreach ($as in 'hesitate', 'argue', 'back', 'bolt', 'back', 'bolt') {
        $done = $false
        while (-not $done -and $queue.Count) {
            $who = $queue.Dequeue()
            if (Test-GivenUp $who) { continue }
            if (-not (Set-Before $who)) { Write-Host "skip civilian ${who}: no officer could get their attention"; continue }
            $from = Get-At $who
            $before = Gap $from (Get-At 'player')
            $forced = Stage "civ who=$who as=$as"
            if (-not $forced.Ok) { Write-Host "skip civilian ${who}, ${as}: $($forced.Message)"; continue }
            $done = $true
            $staged[$as]++
            if ($as -eq 'hesitate') {
                Assert-That (Wait-For 1.5 { (Fields "civ who=$who").halfup -eq '1' }) "hesitate: civilian $who has their hands half up"
                Assert-That ((Gap $from (Get-At $who)) -lt 100) '  and stays where they are'
            }
            elseif ($as -eq 'argue') {
                $now = Fields "civ who=$who"
                Assert-That ($now.refusal -eq 'argue' -and $now.halfup -eq '0') "argue: civilian $who does, hands down"
            }
            elseif ($as -eq 'back') {
                $most = 0.0; $worst = 0.0
                [void](Wait-For 6 {
                    $gap = Gap (Get-At $who) (Get-At 'player')
                    $script:most = [math]::Max($script:most, $gap - $before)
                    if ($gap - $before -gt 40) { $script:worst = [math]::Max($script:worst, (Get-Turned $who)) }
                    (Fields "civ who=$who").refusal -ne 'back'
                })
                $most = $script:most; $worst = $script:worst; $script:most = 0.0; $script:worst = 0.0
                Assert-That ($most -gt 60) ('back: civilian {0} gets further off ({1:0} cm)' -f $who, $most)
                Assert-That ($worst -lt 75) ('  with their face to you (at worst {0:0} degrees off)' -f $worst)
            }
            else {
                $ran = Wait-For 2 { (Fields "civ who=$who").state -eq 'flee' }
                $far = 0.0
                [void](Wait-For 8 { $script:far = [math]::Max($script:far, (Gap $from (Get-At $who))); (Fields "civ who=$who").refusal -ne 'bolt' })
                $far = $script:far; $script:far = 0.0
                $now = Fields "civ who=$who"
                Assert-That $ran "bolt: civilian $who takes to their heels"
                if ($now.refuge -eq 'nowhere') { Write-Host '     but has nowhere to go here'; $staged[$as]-- ; $done = $false }
                else { Assert-That ($far -gt 250) ('  and gets away ({0:0} cm, refuge {1})' -f $far, $now.refuge) }
            }
            # Then on their knees like anybody else, with nothing left on them.
            [void](Wait-For 6 { (Fields "civ who=$who").refusal -eq '-' })
            [void](Stage "surrender who=$who")
            Assert-That (Wait-For 5 { Test-GivenUp $who }) '  and after it they can give up'
            Assert-That (Wait-For 2 { (Fields "civ who=$who").halfup -eq '0' }) '  with nothing of it left on them'
        }
    }
    foreach ($as in 'hesitate', 'argue', 'back', 'bolt') { Assert-That ($staged[$as] -ge 1) "${as}: somebody to stage it with ($($staged[$as]))" }
}

function Test-Suspects {
    # ---- a hostage
    $all = @(Get-Characters | Where-Object { $_.down -eq '0' })
    $civilians = @($all | Where-Object { $_.role -eq 'civilian' } | ForEach-Object { [int]$_.id })
    # Those with a sidearm out first: it takes one, or a blade, to hold anybody.
    $armed = @($all | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' } |
        Sort-Object { $_.weapon -notlike 'Secondary_*' } | ForEach-Object { [int]$_.id })
    [void](Stage "park keep=$(($civilians + $armed) -join ',')")
    [void](Stage 'navsample count=600 radius=7000' 120)
    $took = 0; $went = 0
    foreach ($who in $armed) {
        if ($went -ge 3 -or -not $civilians.Count) { break }
        $civilian = $civilians[0]
        # The suspect 4 m from the civilian, you with a view of the suspect from further off.
        if (-not (Stage "place shooter=$who target=$civilian dist=400 covermin=0.95 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage 'release')
        if (-not (Stage "place shooter=player target=$who dist=900 tol=0.3 covermin=0.8 stay=1 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage 'release')
        [void](Stage "face who=player at=$who")
        Start-Sleep -Milliseconds 400
        $odds = Fields "odds who=$who"
        if ($odds.cangrab -ne '1') { Write-Host "skip suspect ${who}: the civilian is not theirs to take (officers $($odds.officers))"; continue }
        $forced = Stage "stand who=$who as=grab"
        if (-not $forced.Ok) { Write-Host "skip suspect ${who}: $($forced.Message)"; continue }
        $went++
        $has = Wait-For 14 { (Fields "odds who=$who").holding -eq '1' }
        if ($has) { $took++; $civilians = @($civilians | Where-Object { $_ -ne $civilian }) }
        $now = Fields "odds who=$who"
        Write-Host "     suspect ${who}: holding $($now.holding), on their way $($now.grabbing), stand $($now.stand)"
        $armed = @($armed | Where-Object { $_ -ne $who })
        [void](Stage "park keep=$(($civilians + $armed) -join ',')")
    }
    Assert-That ($went -ge 1) "grab: somebody to stage it with ($went)"
    if ($went) { Assert-That ($took -ge 1) "grab: they get hold of the civilian ($took of $went)" }

    # ---- lying in wait
    $went = 0; $lay = 0
    foreach ($who in $armed) {
        if ($went -ge 4 -or $lay -ge 1) { break }
        if (-not (Stage "place shooter=$who target=player dist=600 covermin=0.95 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage 'release')
        [void](Stage "face who=player at=$who")
        if (-not (Stage "stand who=$who as=retreat lurk=1").Ok) { continue }
        Start-Sleep -Milliseconds 500
        if (-not (Stage "hide who=player from=$who min=600 max=2500" 60).Ok) { continue }
        $went++
        if (Wait-For 14 { [int](Fields "ambush who=$who").phase -ge 1 }) { $lay++ }
        Write-Host "     suspect ${who}: ambush phase $((Fields "ambush who=$who").phase)"
    }
    Assert-That ($went -ge 1) "lie in wait: somebody to stage it with ($went)"
    if ($went) { Assert-That ($lay -ge 1) "lie in wait: one who backed off sets it up ($lay of $went)" }
}

function Test-Hidden {
    $people = @(Get-Characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    [void](Stage "park keep=$($people -join ',')")
    [void](Stage 'navsample count=600 radius=7000' 120)
    $came = 0
    foreach ($who in $people) {
        if ($came -ge 2) { break }
        if (Test-GivenUp $who) { continue }
        [void](Stage 'release')
        [void](Stage "civ who=$who temper=complier reset=1")
        if (-not (Stage "hidespot who=$who").Ok) { continue }
        if (-not (Wait-For 12 { (Fields "odds who=$who").hiding -eq '1' })) { continue }
        Start-Sleep -Seconds 3   # on their way in, or in
        if (-not (Stage "place shooter=player target=$who dist=400 tol=0.5 covermin=0.1 stay=1 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage 'release')
        [void](Stage "face who=player at=$who")
        if ((Fields "odds who=$who").hiding -ne '1') { continue }
        $name = Get-Name $who
        $from = Get-LogMark
        [void](Stage 'yell who=player')
        if (-not (Wait-For 5 { (Fields "odds who=$who").hiding -eq '0' })) { Write-Host "     civilian ${who}: stays where they are hidden"; continue }
        $came++
        $drew = Wait-For 8 { @(Get-Lines $from ('DRAW civilian ' + [regex]::Escape($name) + ' .*yelled at')).Count -gt 0 }
        Assert-That $drew "hidden: civilian $who comes out for a yell, and makes up their mind with no second one"
    }
    Assert-That ($came -ge 1) "hidden: somebody who came out for a yell ($came)"
}

function Test-Disguised {
    $all = @(Get-Characters | Where-Object { $_.down -eq '0' -and $_.role -eq 'suspect' } | ForEach-Object { [int]$_.id })
    $hidden = @($all | Where-Object { (Fields "odds who=$_").concealed -eq '1' })
    Assert-That ($hidden.Count -ge 1) "suspects with a gun out of sight ($($hidden.Count) of $($all.Count))"
    if (-not $hidden.Count) { return }
    [void](Stage "park keep=$($hidden -join ',')")
    [void](Stage 'navsample count=600 radius=7000' 120)
    $went = 0; $drew = 0; $shot = 0
    foreach ($who in $hidden | Select-Object -First 4) {
        if (-not (Stage "place shooter=$who target=player dist=500 covermin=0.95 seed=$(++$script:seed)" 60).Ok) { continue }
        [void](Stage "hold who=$who on=0")
        [void](Stage "face who=player at=$who")
        $odds = Fields "odds who=$who"
        if ($odds.concealed -ne '1') { Write-Host "skip suspect ${who}: the gun is out already"; continue }
        $fired = [int](Fields "state who=$who").fired
        if (-not (Stage "stand who=$who as=fight").Ok) { continue }
        $went++
        $began = [double](Fields 'clock').time
        if (Wait-For 5 { (Fields "odds who=$who").armed -eq '1' }) {
            $drew++
            Write-Host ('     suspect {0}: gun out in {1:0.0} s' -f $who, ([double](Fields 'clock').time - $began))
        }
        if (Wait-For 5 { [int](Fields "state who=$who").fired -gt $fired }) {
            $shot++
            $after = [double](Fields 'clock').time - $began
            Assert-That ($after -gt 0.6) ('  first shot {0:0.0} s after going for it: time to see it coming' -f $after)
        }
        $hidden = @($hidden | Where-Object { $_ -ne $who })
        [void](Stage "park keep=$(($hidden + -1) -join ',')")
    }
    Assert-That ($went -ge 1) "disguised: somebody to stage it with ($went)"
    if (-not $went) { return }
    Assert-That ($drew -eq $went) "disguised: they draw ($drew of $went)"
    Assert-That ($shot -ge 1) "disguised: and fire ($shot of $went)"
}

$out = Join-Path $repo ('out\tests\refusals-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Civilians' = 1; 'Features/Movement' = 1; 'Features/Defiance' = 1; 'Debug/Trace' = 1 }
    [void](Wait-Log -Pattern '\] stage ready' -Seconds 240 -FromStart)
    foreach ($one in $parts) {
        Open-Mission "${Map}?game=coop"
        [void](Stage 'god on=1')
        & "Test-$one"
    }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Write-Host "log in $out"
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
