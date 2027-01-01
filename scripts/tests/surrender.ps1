# How hard suspects are to talk down, and what company does for them.
#   -Part company: one suspect in contact with you, alone and then with two of their own:
#     stress and morale, NeoAI's and the game's. Not with [Features] Company=0.
#   -Part difficulty: the game's three difficulties are read; some stand firm on HARD, and more
#     give up on CASUAL than on HARD or as many.
#   -Part ambush: sneaking up and shouting still works on HARD.
#   -Part stand: a suspect made to stand firm does not give up, backs away, or turns on you;
#     wounding them ends it; with the chance at nothing they give up again.
#   -Part unseen: yelled at with nobody's gun on them, none give up.
#   -Part fake: one who fakes it with a gun in hand keeps the gun, and then uses it.
#   -Part hide: into a hiding spot, and out of it again: after a while, in the quiet, and found.
# The shouts are your own yell (the game's own key does the same). Exit 1 on any failure.
# Each part is 3 to 6 minutes; -Part takes several with commas. The difficulty is chosen
# without writing it to your save.
# Stalling, backing away and company go by the space around the suspect, so -Map (a level
# name) is worth changing: corridors, big rooms and several floors behave differently.
# Results are also added to out\tests\surrender.txt as they come.
param([string]$Part = 'all', [string]$Map = 'RoN_Hospital_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
$parts = @($Part -split ',')
$unknown = @($parts | Where-Object { $_ -notin 'all', 'company', 'difficulty', 'ambush', 'stand', 'unseen', 'fake', 'hide' })
if ($unknown.Count) { throw "no such part: $unknown" }
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$record = Join-Path $repo 'out\tests\surrender.txt'
New-Item -ItemType Directory -Force (Split-Path $record) | Out-Null
function Note([string]$Line) {
    Write-Host $Line
    Add-Content -LiteralPath $record -Value $Line -Encoding utf8
}
$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Note ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
$script:seed = 60
$casual = 'Difficulty.Standard.Casual'; $standard = 'Difficulty.Standard'; $hard = 'Difficulty.Standard.Hard'

# A fresh level on a difficulty, with its armed suspects kept and everyone else gone.
function Open-On([string]$Tag) {
    [void](Send-Stage "difficulty set=$Tag")
    # Asked for by name: some levels (Hospital) otherwise open as free play, with nobody there.
    Open-Mission "${Map}?game=coop"
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $count = Initialize-Cast
    Assert-That ($count -ge 6) "armed suspects on $Tag ($count)"
    Assert-That ((Fields 'difficulty').tag -eq $Tag) "the game has $Tag"
}

# The next suspect, put facing the player $Dist cm off and free to move.
function Get-Facing([double]$Dist = 500) {
    for ($try = 0; $try -lt 6; $try++) {
        $id = Get-Suspect
        if ($null -eq $id) { return $null }
        $r = Stage "place shooter=$id target=player dist=$Dist covermin=0.95 seed=$(++$script:seed)" 120
        if (-not $r.Ok) { continue }
        [void](Stage "hold who=$id on=0")
        [void](Stage "face who=player at=$id")   # nobody gives up without a gun on them
        return $id
    }
    return $null
}
# As a player sneaks up: they watch the other way while you are out of sight, long enough to
# lose track of where you were, and then you are behind them.
function Get-Unaware {
    for ($try = 0; $try -lt 4; $try++) {
        $id = Get-Suspect
        if ($null -eq $id) { return $null }
        $seed = ++$script:seed
        $r = Stage "place shooter=$id target=player dist=$(300 + 25 * ($seed % 5)) covermin=0.95 seed=$seed apart=1" 120
        if (-not $r.Ok) { continue }
        $at = (ConvertFrom-StageText $r.Message).at
        [void](Stage "face who=$id pos=$at turn=180")
        Start-Sleep -Seconds 12
        if (Test-GivenUp (Fields "state who=$id")) { continue }
        [void](Stage "teleport who=player pos=$at")
        [void](Stage "face who=player at=$id")
        return $id
    }
    return $null
}
function Test-GivenUp($State) { $State.surrendered -ne '0' -or $State.compliant -ne '0' }
# Shouts at $Id until they give up or $Most shouts have gone. Returns the last state and how
# many shouts it took (0: they did not give up).
function Send-Shouts([int]$Id, [int]$Most) {
    foreach ($n in 1..$Most) {
        [void](Stage 'yell who=player')
        foreach ($i in 1..5) {
            Start-Sleep -Milliseconds 500
            $state = Fields "state who=$Id"
            if (Test-GivenUp $state) { return [pscustomobject]@{ shouts = $n; state = $state } }
            if ($state.down -ne '0') { return [pscustomobject]@{ shouts = 0; state = $state } }
        }
    }
    return [pscustomobject]@{ shouts = 0; state = $state }
}
# Faces suspects one after another and shouts: how many gave up (surprise alone, or told),
# how many stood firm at some point, and what they did.
function Measure-Level([string]$Tag, [int]$Suspects = 5, [int]$Shouts = 2) {
    Open-On $Tag
    $from = Get-LogMark
    $tried = 0; $gave = 0; $unasked = 0
    foreach ($n in 1..$Suspects) {
        $id = Get-Facing
        if ($null -eq $id) { break }
        $tried++
        Start-Sleep -Milliseconds 1500
        if (Test-GivenUp (Fields "state who=$id")) { $unasked++; $gave++ }
        elseif ((Send-Shouts $id $Shouts).shouts -gt 0) { $gave++ }
        Remove-Suspect $id
    }
    $draws = @(Get-Lines $from '\] DRAW ')
    $defies = @($draws | Where-Object { $_ -match '-> (stall|retreat|fight|fake) on ' })
    $kinds = @($defies | ForEach-Object { if ($_ -match '-> (stall|retreat|fight|fake) on ') { $Matches[1] } })
    $who = @($defies | ForEach-Object { if ($_ -match 'DRAW (\S+) ') { $Matches[1] } } | Sort-Object -Unique)
    $draws | ForEach-Object { Note "     $($_ -replace '^.*?\] ', '')" }
    $out = [pscustomobject]@{ tried = $tried; gave = $gave; unasked = $unasked; stood = $who.Count
        stall = @($kinds -eq 'stall').Count; retreat = @($kinds -eq 'retreat').Count; fight = @($kinds -eq 'fight').Count; fake = @($kinds -eq 'fake').Count }
    Note "     ${Tag}: $tried faced, $gave gave up within $Shouts shouts ($unasked before a word), $($out.stood) stood firm (stall $($out.stall), back away $($out.retreat), turn on you $($out.fight), fake it $($out.fake))"
    return $out
}

$out = Join-Path $repo ('out\tests\surrender-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
Note "== $Part on $Map, $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Hiding' = 1; 'Features/Company' = 1
        'Features/Defiance' = 1 }
    [void](Wait-Log -Pattern '\] stage ready' -Seconds 240 -FromStart)

    if ($parts -contains 'all' -or $parts -contains 'difficulty') {
        $list = Send-Stage 'difficulty'
        $tags = @($list.Items | ForEach-Object { (ConvertFrom-StageText $_).tag })
        Note "     the game lists: $($list.Items -join ' | ')"
        Assert-That (-not (@($casual, $standard, $hard) | Where-Object { $_ -notin $tags })) 'the game has its three difficulties'

        $c = Measure-Level $casual
        Assert-That ($c.tried -ge 4) "suspects to shout at on CASUAL ($($c.tried))"

        Assert-That (@(Get-Lines 0 "suspects stand up to you as on casual").Count -ge 1) 'CASUAL is read from the game'
        $s = Measure-Level $standard
        Assert-That (@(Get-Lines 0 "suspects stand up to you as on standard").Count -ge 1) 'STANDARD is read from the game'
        $h = Measure-Level $hard
        Assert-That (@(Get-Lines 0 "suspects stand up to you as on hard").Count -ge 1) 'HARD is read from the game'
        # Which of them do is chance, and so is what the game's own would have done: that some do
        # is what can be asked of so few. The odds themselves are unit tested.
        Assert-That ($s.stood + $h.stood -ge 2) "some stand firm above CASUAL ($($s.stood) on STANDARD, $($h.stood) on HARD)"
        Assert-That ($c.gave -ge $h.gave) "no fewer give up on CASUAL than on HARD ($($c.gave), $($h.gave))"
        Assert-That ($h.stood -ge 1) "  on HARD too ($($h.stood) of $($h.tried))"
    }

    if ($parts -contains 'all' -or $parts -contains 'ambush') {
        # Sneaking up and shouting still works on HARD.
        Open-On $hard
        $from = Get-LogMark
        $tried = 0; $gave = 0
        foreach ($n in 1..8) {
            $id = Get-Unaware
            if ($null -eq $id) { break }
            $tried++
            Start-Sleep -Milliseconds 300
            $first = Send-Shouts $id 1
            $mind = Fields "mind who=$id"
            Note "     behind them: surprise $($mind.surprise), give-up odds $($mind.odds)"
            if ($first.shouts -gt 0 -or (Send-Shouts $id 1).shouts -gt 0) { $gave++ }
            Remove-Suspect $id
        }
        Assert-That ($tried -ge 4 -and $gave -ge 1) "caught from behind on HARD, some still give up ($gave of $tried)"
        @(Get-Lines $from '\] (SURRENDER|DRAW) ') | ForEach-Object { Note "     $($_ -replace '^.*?\] ', '')" }
    }

    if ($parts -contains 'all' -or $parts -contains 'stand') {
        Open-On $hard
        # One way at a time, and nothing talks anyone out of it: every stand certain and long.
        foreach ($pair in @(@('firm', '1, 1, 1'), @('fight', '1, 1, 1'), @('told_again', '0, 0, 0'), @('least_chance', 0),
                @('behind', 0), @('side', 0), @('stress', 0), @('lost_morale', 0), @('unarmed', 0), @('gun_seconds', 600),
                @('fake', '0, 0, 0'), @('hold_seconds', '8, 8, 8'))) {
            Set-Setting 'resolve' $pair[0] $pair[1]
        }
        # Everybody one of a faction of the test's own making: how firm is staged, what they do
        # is that faction's setting.
        function Set-Firm([double]$Share) {
            foreach ($one in @($script:castInPlay)) {
                [void](Stage "character who=$one faction=unlisted drugged=0 firm=$Share")
            }
        }
        Set-Firm 1

        # With nothing in their hands the game has them give up the moment they face you: the
        # plainest case of being talked down, and of not being.
        Set-Setting 'factions' 'unlisted_refusing' '100, 0, 0'
        $held = $false
        foreach ($try in 1..4) {
            $id = Get-Suspect
            if ($null -eq $id) { break }
            [void](Stage "disarm who=$id")
            $from = Get-LogMark   # facing you is enough for them: they may make up their mind at once
            if (-not (Stage "place shooter=$id target=player dist=350 covermin=0.95 seed=$(++$script:seed)" 120).Ok) { continue }
            [void](Stage "hold who=$id on=0")
            [void](Stage "face who=player at=$id")
            [void](Stage 'yell who=player')
            Start-Sleep -Seconds 4
            $state = Fields "state who=$id"
            $said = @(Get-Lines $from 'DRAW .* -> stall on ').Count
            Note "     disarmed, told to give up: stood firm $said, given up $($state.surrendered)/$($state.compliant)"
            if ($said -and -not (Test-GivenUp $state)) { $held = $true }
            Remove-Suspect $id
            if ($held) { break }
        }
        Assert-That $held 'one standing firm does not give up, unarmed and told to'

        Set-Firm 0
        Set-Setting 'resolve' 'each_friend' 0
        Set-Setting 'resolve' 'most_chance' 1
        $from = Get-LogMark
        $gave = 0; $tried = 0
        foreach ($try in 1..3) {
            $id = Get-Suspect
            if ($null -eq $id) { break }
            [void](Stage "disarm who=$id")
            if (-not (Stage "place shooter=$id target=player dist=350 covermin=0.95 seed=$(++$script:seed)" 120).Ok) { continue }
            [void](Stage "hold who=$id on=0")
            [void](Stage "face who=player at=$id")
            $tried++
            if ((Send-Shouts $id 3).shouts -gt 0) { $gave++ }
            Remove-Suspect $id
        }
        Assert-That (@(Get-Lines $from '\] DRAW .* -> (stall|retreat|fight|fake) on ').Count -eq 0) 'with no chance of standing firm nobody does'
        Assert-That ($tried -ge 1 -and $gave -ge 1) "and they give up ($gave of $tried)"

        Set-Firm 1
        Set-Setting 'factions' 'unlisted_refusing' '0, 100, 0'
        $backed = $false
        foreach ($try in 1..5) {
            $from = Get-LogMark   # facing you, they may make up their mind before a word
            $id = Get-Facing 350
            if ($null -eq $id) { break }
            $before = Point (Fields "state who=$id").pos
            $you = Point (Fields 'state who=player').pos
            [void](Stage 'yell who=player')
            Start-Sleep -Seconds 1
            if (-not @(Get-Lines $from 'DRAW .* -> retreat on ').Count) { Remove-Suspect $id; continue }   # nowhere to go
            $far = 0.0; $given = $false
            foreach ($i in 1..14) {
                Start-Sleep -Milliseconds 500
                $state = Fields "state who=$id"
                if (Test-GivenUp $state) { $given = $true; break }
                $far = [math]::Max($far, (Gap $you (Point $state.pos)) - (Gap $you $before))
            }
            Note ('     told to give up, backed off {0:0} cm (given up: {1})' -f $far, $given)
            Remove-Suspect $id
            if ($far -ge 150) { $backed = $true; break }
        }
        Assert-That $backed 'one told to give up backs away from you'

        Set-Setting 'factions' 'unlisted_refusing' '0, 0, 100'
        $turned = $false
        foreach ($try in 1..5) {
            $from = Get-LogMark
            $id = Get-Facing 400
            if ($null -eq $id) { break }
            [void](Stage "face who=$id at=player turn=90")   # side on: turning to you is theirs
            $fired = [int](Fields "state who=$id").fired
            [void](Stage 'yell who=player')
            Start-Sleep -Seconds 1
            if (-not @(Get-Lines $from 'DRAW .* -> fight on ').Count) { Remove-Suspect $id; continue }
            Start-Sleep -Seconds 3
            $state = Fields "state who=$id"
            $mind = Fields "mind who=$id"
            $shot = [int]$state.fired - $fired
            Note "     turned on you: aiming=$($mind.aiming) rounds=$shot given up=$($state.surrendered)/$($state.compliant) stand=$($mind.stand)"
            Assert-That (-not (Test-GivenUp $state)) 'one who turns on you does not give up meanwhile'
            Assert-That ($mind.aiming -eq '1' -or $shot -gt 0) '  and brings the weapon to bear'
            # Hurt, the stand is over and a shout can work again.
            $from = Get-LogMark
            [void](Stage "set who=$id health=0.5")
            Start-Sleep -Seconds 1
            Assert-That (@(Get-Lines $from 'stand over, .*: hurt').Count -ge 1) 'wounding them ends the stand'
            Remove-Suspect $id
            $turned = $true
            break
        }
        Assert-That $turned 'one told to give up turns on you'
    }

    if ($parts -contains 'all' -or $parts -contains 'unseen') {
        # The scared ones hide or get away. On CASUAL, where most would have given up.
        Open-On $casual
        $from = Get-LogMark
        $tried = 0; $gave = 0
        foreach ($n in 1..8) {
            $id = Get-Facing 700
            if ($null -eq $id) { break }
            Start-Sleep -Seconds 1
            if (-not (Stage "hide who=player from=$id min=600 max=1500").Ok) { Remove-Suspect $id; continue }
            Start-Sleep -Milliseconds 700
            $tried++
            [void](Stage 'yell who=player')
            Start-Sleep -Seconds 4
            if (Test-GivenUp (Fields "state who=$id")) { $gave++ }
            Remove-Suspect $id
        }
        $lines = @(Get-Lines $from '\] (UNSEEN|GOES TO HIDE|HIDES|COMES OUT|SURRENDER) |gets out of sight|nowhere to go')
        $lines | ForEach-Object { Note "     $($_ -replace '^.*?\] ', '')" }
        Assert-That ($tried -ge 4) "suspects to yell at from out of sight ($tried)"
        Assert-That (@($lines -match '\] UNSEEN ').Count -ge 1) 'some hear it'
        Assert-That ($gave -eq 0) "and none give up ($gave of $tried)"
    }

    if ($parts -contains 'all' -or $parts -contains 'fake') {
        Open-On $hard
        Set-Setting 'resolve' 'gun_seconds' 600
        # With the gun they are laying down, and with a sidearm once it is gone.
        foreach ($ruse in 'gun', 'sidearm') {
            $done = $false
            foreach ($try in 1..8) {
                $id = Get-Facing 500
                if ($null -eq $id) { break }
                $fired = [int](Fields "state who=$id").fired
                if (-not (Stage "stand who=$id as=fake ruse=$ruse").Ok) { Remove-Suspect $id; continue }
                Start-Sleep -Milliseconds 500
                $odds = Fields "odds who=$id"
                $state = Fields "state who=$id"
                Assert-That ($odds.sham -eq '1' -and (Test-GivenUp $state)) "${ruse}: one who fakes it has given up, for all anybody can tell ($($odds.act))"
                if ($ruse -eq 'gun') { Assert-That ($odds.laid -eq '1') '  lays the gun down, and does not toss it' }
                Assert-That ([int]$state.fired -eq $fired) '  and does not fire meanwhile'
                # A long gun takes 10 s to lay down and kneel after, and then they wait for their moment.
                $up = $false
                foreach ($wait in 1..80) {
                    Start-Sleep -Milliseconds 500
                    $state = Fields "state who=$id"
                    $mind = Fields "mind who=$id"
                    $up = -not (Test-GivenUp $state) -and ($mind.aiming -eq '1' -or [int]$state.fired -gt $fired)
                    if ($up -or (Fields "odds who=$id").sham -eq '0') { break }
                }
                if (-not $up -and $ruse -eq 'sidearm') { Remove-Suspect $id; continue }  # thought better of it
                Assert-That $up "  then a gun comes up (aiming $($mind.aiming), rounds $([int]$state.fired - $fired))"
                Remove-Suspect $id
                $done = $true
                break
            }
            Assert-That $done "somebody to fake it with a $ruse"
        }

        # One who means it, both ways.
        foreach ($how in 'toss', 'lay') {
            $id = Get-Facing 500
            if ($null -eq $id) { break }
            [void](Stage "stand who=$id as=yield how=$how")
            Start-Sleep -Seconds 1
            $odds = Fields "odds who=$id"
            Assert-That ($odds.laid -eq $(if ($how -eq 'lay') { '1' } else { '0' })) "told to ${how}: $($odds.act)"
            Start-Sleep -Seconds 14
            Assert-That (Test-GivenUp (Fields "state who=$id")) '  and has given up for good'
            Remove-Suspect $id
        }
    }

    if ($parts -contains 'all' -or $parts -contains 'hide') {
        Open-On $standard
        Set-Setting 'resolve' 'gun_seconds' 600
        function Test-Hide([string]$Why, [string]$Stay, [string]$Quiet, [scriptblock]$Meanwhile) {
            Set-Setting 'hiding' 'stay_seconds' $Stay
            Set-Setting 'hiding' 'quiet_seconds' $Quiet
            foreach ($try in 1..6) {
                $id = Get-Suspect
                if ($null -eq $id) { break }
                $name = Get-Name $id
                [void](Stage "hold who=$id on=0")
                $from = Get-LogMark
                if (-not (Stage "hidespot who=$id").Ok) { Remove-Suspect $id; continue }
                $in = $false
                foreach ($i in 1..50) { Start-Sleep -Milliseconds 500; if (@(Get-Lines $from "\] HIDES $name ").Count) { $in = $true; break } }
                if (-not $in) { Remove-Suspect $id; continue }
                & $Meanwhile $id
                foreach ($i in 1..40) { Start-Sleep -Milliseconds 500; if (@(Get-Lines $from "COMES OUT $name .*$Why").Count) { break } }
                Get-Lines $from "\] (GOES TO HIDE|HIDES|COMES OUT) $name " | ForEach-Object { Note "     $($_ -replace '^.*?\] ', '')" }
                $out = @(Get-Lines $from "COMES OUT $name .*$Why").Count -ge 1
                Start-Sleep -Seconds 6
                $odds = Fields "odds who=$id"
                Remove-Suspect $id
                return [pscustomobject]@{ out = $out; clear = $odds.hidden -eq '0' }
            }
            return $null
        }
        $quiet = Test-Hide 'hears nobody about' '600, 600' '5, 5' { }
        if ($null -eq $quiet) { Note '     no hiding spot anybody gets to on this map' }
        else {
            Assert-That ($quiet.out -and $quiet.clear) 'with nobody to be heard they come out'
            $long = Test-Hide 'had enough' '6, 6' '600, 600' { }
            Assert-That ($long -and $long.out -and $long.clear) 'after a while they come out'
            $found = Test-Hide 'found' '600, 600' '600, 600' {
                param($who)
                $at = (Fields "state who=$who").pos
                [void](Stage "teleport who=player pos=$at nav=1")
                [void](Stage "face who=player at=$who pitch=-20")
            }
            Note "     looked for where they are: out $($found.out)"
        }
    }

    if ($parts -contains 'all' -or $parts -contains 'company') {
        Open-On $standard
        Set-Setting 'Features' 'Defiance' 0
        # Contact lasts though you step out of sight, so that nobody is shooting: gunfire beside
        # them frightens them far more than company calms.
        Set-Setting 'company' 'contact_seconds' 120
        $lead = Get-Suspect; $a = Get-Suspect; $b = Get-Suspect
        Assert-That ($null -ne $b) 'three suspects to gather'
        $placed = $false
        foreach ($dist in 700, 550, 450, 350) {
            if ((Stage "place shooter=$lead target=player dist=$dist covermin=0.95 seed=7" 120).Ok) { $placed = $true; break }
        }
        Assert-That $placed 'the first of them put where they see you'
        Remove-Suspect @($script:castInPlay | Where-Object { $_ -ne $lead -and $_ -ne $a -and $_ -ne $b })
        Start-Sleep -Seconds 2
        Assert-That (Stage "hide who=player from=$lead min=600 max=2500").Ok 'you get out of their sight'
        # Stress set high and morale low, then let go: what is left some seconds on says how
        # fast they came back.
        function Measure-Calm {
            [void](Stage "set who=$lead stress=0.9 morale=0.4")
            Start-Sleep -Milliseconds 600
            [void](Stage "set who=$lead stress=-1 morale=-1")
            Start-Sleep -Seconds 8
            return Fields "mind who=$lead"
        }
        $alone = Measure-Calm
        Assert-That ($alone.company -eq '0' -and [double]$alone.contact -ge 0) "in contact and alone (company $($alone.company), contact $($alone.contact) s ago)"
        $at = Point (Fields "state who=$lead").pos
        $you = Point (Fields 'state who=player').pos
        $dx = $you[0] - $at[0]; $dy = $you[1] - $at[1]; $len = [math]::Sqrt($dx * $dx + $dy * $dy)
        $from = Get-LogMark
        $before = Fields "mind who=$lead"
        # Beside them, or wherever near there is floor in sight of them: try round them until
        # the one watched counts one more.
        $toYou = [math]::Atan2($dy / $len, $dx / $len)
        $count = 0
        foreach ($friend in $a, $b) {
            [void](Stage "hold who=$friend")
            $found = $false
            foreach ($reach in 160, 120, 240) {
                foreach ($turn in 90, -90, 180, 135, -135, 45, -45, 0) {
                    $angle = $toYou + $turn * [math]::PI / 180
                    $p = @(($at[0] + [math]::Cos($angle) * $reach), ($at[1] + [math]::Sin($angle) * $reach), $at[2])
                    if (-not (Stage "teleport who=$friend pos=$(Join-Point $p) nav=1").Ok) { continue }
                    [void](Stage "face who=$friend at=$lead")
                    Start-Sleep -Milliseconds 400
                    if ([int](Fields "mind who=$lead").company -gt $count) { $found = $true; break }
                }
                if ($found) { break }
            }
            if ($found) { $count++ }
        }
        Start-Sleep -Seconds 1
        $after = Fields "mind who=$lead"
        $joins = @(Get-Lines $from "company: $((Fields "state who=$lead").name) joined by ")
        $joins | ForEach-Object { Note "     $($_ -replace '^.*?\] ', '')" }
        Note "     as they arrive: stress $($before.stress) -> $($after.stress), game morale $($before.gamemorale) -> $($after.gamemorale), company $($after.company)"
        Assert-That ([int]$after.company -ge 1) "company is counted ($($after.company))"
        Assert-That ($joins.Count -ge 1) 'and said to have joined'
        Assert-That ([double]$after.gamemorale - [double]$before.gamemorale -ge 0.07 -or [double]$before.gamemorale -ge 0.9) `
            "the game's morale goes up as they arrive ($($before.gamemorale) -> $($after.gamemorale))"
        $together = Measure-Calm
        Note "     8 s after stress 0.9, morale 0.4. Alone: $($alone.stress), $($alone.morale). With company $($together.company): $($together.stress), $($together.morale)"
        Assert-That ([double]$together.stress -lt [double]$alone.stress - 0.08) "stress wears off faster with company ($($together.stress) against $($alone.stress))"
        Assert-That ([double]$together.morale -gt [double]$alone.morale + 0.08) "morale comes back faster with company ($($together.morale) against $($alone.morale))"
        Set-Setting 'Features' 'Company' 0
        $off = Measure-Calm
        Note "     Company=0, the same two beside them: $($off.stress), $($off.morale)"
        Assert-That ($off.company -eq '0' -and [double]$off.stress -gt [double]$together.stress + 0.08 -and
            [double]$off.morale -lt [double]$together.morale - 0.08) 'with Company=0, as before this, they are no help'
    }

    $unread = @((Get-SessionLog) | Where-Object { $_ -match '\] NeoAI\.ini \[' })
    Assert-That ($unread.Count -eq 0) "the settings file is understood ($($unread | Select-Object -First 3))"
    $faults = @((Get-SessionLog) | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
}
finally {
    try { Note "log: $(Save-SessionLog $out)" } catch { Note "log not saved: $_" }
    Stop-GameTest
}

if ($failures.Count) { Note "FAIL: $($failures.Count) of the surrender checks"; exit 1 }
Note 'PASS'
