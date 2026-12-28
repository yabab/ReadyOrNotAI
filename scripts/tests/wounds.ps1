# Wounds ([Features] Wounds, BattleRifleLimbs, IncapArrest), with the player's own rounds fired
# at suspects and civilians two metres away. With them off, the game's own damage, and an
# artery now and then that kills some seconds later whatever the health. With them on: the
# third armour-piercing round to hit somebody kills them; one or two in a limb are likelier to
# put them down than kill (a tally of single rounds says how often); hollow points kill sooner;
# battle rifles hurt limbs as much as the torso; and somebody incapacitated and zipcuffed
# counts as arrested on the score sheet and in the mission's counts, until killed after all.
# Then the master switch.
# -Map: the level to play it on; the harness's own when not given. A map that comes up with no
# suspects wants "<level>?game=coop".
param([string]$Map = '')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

$script:spot = $null
$script:bearing = 0
# The player in the open and whoever is to be shot two metres off, each on a new side of them,
# clear of whoever already lies there.
function Set-Range([int]$Id) {
    $z = $script:spot[2] + 92
    $turn = $script:bearing * [math]::PI / 180
    $script:bearing += 40
    [void](Stage ('teleport who=player pos={0},{1},{2}' -f $script:spot[0], $script:spot[1], $z))
    [void](Stage ('teleport who={3} pos={0:0},{1:0},{2}' -f ($script:spot[0] + 200 * [math]::Cos($turn)),
            ($script:spot[1] + 200 * [math]::Sin($turn)), $z, $Id))
    [void](Stage "hold who=$Id")
    Start-Sleep -Milliseconds 800
}
# Back where they were found: a place with a floor. Set down anywhere else, those still on their
# feet could drop out of the level and be gone when their sheet is wanted.
$script:found = @{}
function Remove-Target([int]$Id) {
    [void](Stage "teleport who=$Id pos=$($script:found[$Id])")
}

$script:row = ''
function Set-Weapon([string]$Name, [string]$Row) {
    [void](Send-Stage "arm who=player weapon=$Name")
    Start-Sleep -Seconds 3
    $script:row = $Row
    [void](Stage "ammo who=player row=$Row")
    [void](Send-Stage 'set who=player aim=1')
    Start-Sleep -Seconds 1
}

# Hands up, their arms are clear of the body from the front.
function Set-HandsUp([int]$Id) {
    [void](Stage "surrender who=$Id")
    Start-Sleep -Seconds 5
}

# One pull of the trigger at a bone, and the rounds the game says struck: what part, what the
# round would have done, what it did, and the victim's health and status after.
function Invoke-Shot([int]$Id, [string]$Bone, [switch]$FromBehind, [int]$Drop = 0) {
    [void](Stage "face who=$Id at=player turn=$(if ($FromBehind) { 180 } else { 0 })")
    Start-Sleep -Milliseconds 400
    [void](Stage "aimat who=$Id bone=$Bone dz=$(-$Drop)")
    Start-Sleep -Milliseconds 400
    [void](Stage "aimat who=$Id bone=$Bone dz=$(-$Drop)")
    [void](Stage 'refill who=player')
    # Chosen again each time: the game went back to the first kind after a shot.
    [void](Stage "ammo who=player row=$($script:row)")
    $from = Get-LogMark
    [void](Stage 'trigger secs=0.02')
    Start-Sleep -Milliseconds 400
    foreach ($line in @(Get-Lines $from "\] wound: victim=$Id ")) {
        ConvertFrom-Wound $line
    }
}
function ConvertFrom-Wound([string]$Line) {
    if ($Line -match 'row=(\S+) bone=(\S+) area=(\S+) games=(\S+) damage=(\S+) applied=(\S+) health=(\S+)->(\S+) of=(\S+) status=(\d+)->(\d+) ap=(\d+) limb=(\d+) roll=(\S+)') {
        [pscustomobject]@{ row = $Matches[1]; bone = $Matches[2]; area = $Matches[3]; games = [double]$Matches[4]
            damage = [double]$Matches[5]; applied = [double]$Matches[6]; before = [double]$Matches[7]
            after = [double]$Matches[8]; full = [double]$Matches[9]; status = [int]$Matches[11]
            ap = [int]$Matches[12]; limb = [int]$Matches[13]; roll = [double]$Matches[14] }
    }
}

# The trigger held down at a bone: what every round of the burst did, and how many left.
function Invoke-Burst([int]$Id, [string]$Bone, [double]$Secs) {
    [void](Stage "face who=$Id at=player turn=0")
    Start-Sleep -Milliseconds 400
    [void](Stage "aimat who=$Id bone=$Bone")
    Start-Sleep -Milliseconds 400
    [void](Stage "aimat who=$Id bone=$Bone")
    [void](Stage 'refill who=player')
    [void](Stage "ammo who=player row=$($script:row)")
    [void](Stage 'set who=player selector=auto')
    $from = Get-LogMark
    $reply = (Stage "trigger secs=$Secs").Message
    Start-Sleep -Milliseconds 600
    [void](Stage 'set who=player selector=single')
    $script:left = if ($reply -match 'rounds=(\d+)') { [int]$Matches[1] } else { 0 }
    @(Get-Lines $from "\] wound: victim=$Id " | ForEach-Object { ConvertFrom-Wound $_ })
}

# Fires at the bones in turn until a round lands on one of the areas; all that shot did.
function Get-Shot([int]$Id, [string[]]$Bones, [string]$Area, [switch]$FromBehind) {
    foreach ($try in 1..3) {
        foreach ($bone in $Bones) {
            $hits = @(Invoke-Shot $Id $bone -FromBehind:$FromBehind)
            if ($hits | Where-Object { $_.area -match "^($Area)$" }) { return $hits }
        }
    }
    return @()
}
# Rounds at the artery of one thigh and the other (the game's table puts it 20 cm below the
# hip), until one is opened or `Tries` have gone: what was said of each.
function Invoke-Arteries([int]$Id, [int]$Tries) {
    $from = Get-LogMark
    foreach ($n in 1..$Tries) {
        [void](Invoke-Shot $Id $(if ($n % 2) { 'thigh_RI' } else { 'thigh_LE' }) -Drop 20)
        $lines = @(Get-Lines $from "\] wound: artery victim=$Id ")
        if ($lines -match 'bleeding=1') { break }
    }
    return $lines
}
function Show($Hits) {
    if (-not $Hits) { return 'no hit' }
    (@($Hits) | ForEach-Object {
            '{0} {1}: {2:0} of {3:0}, {4:0}->{5:0}, status {6}{7}' -f $_.row, $_.area, $_.applied, $_.damage,
            $_.before, $_.after, $_.status, $(if ($_.ap) { ", AP round $($_.ap)" } else { '' })
        }) -join '; '
}

# The numbers of [Wounds] the rounds are tried with.
function Set-Chances([int]$Kill, [double]$First, [double]$Second, [double]$Survives, [double]$Artery) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Wounds' -Key 'ApRoundsToKill' -Value $Kill
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Wounds' -Key 'ApFirstLimbDown' -Value $First
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Wounds' -Key 'ApSecondLimbDown' -Value $Second
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Wounds' -Key 'ApLimbSurvives' -Value $Survives
    Set-Setting 'Wounds' 'ApArteryShare' $Artery
}
function Set-Defaults { Set-Chances 3 0.3 0.75 0.75 0.2 }

# The first pull at these bones that strikes anywhere.
function Get-Struck([int]$Id, [string[]]$Bones) {
    foreach ($try in 1..3) {
        foreach ($bone in $Bones) {
            $hits = @(Invoke-Shot $Id $bone)
            if ($hits) { return $hits }
        }
    }
    return @()
}

# A burst at somebody, and single rounds after it for what it left, until they are dead.
function Invoke-Kill([int]$Id, [string[]]$Bones, [switch]$Singly) {
    if ($Singly) { $hits = @(Invoke-Shot $Id $Bones[0]) }
    else {
        $hits = @(Invoke-Burst $Id $Bones[0] 0.25)
        Write-Host "note burst at $($Bones[0]): $script:left rounds left the gun"
    }
    foreach ($n in 1..8) {
        if ((Get-Sheet $Id).status -eq '4') { break }
        $hits += @(Invoke-Shot $Id $Bones[$n % $Bones.Count])
    }
    return $hits
}

# That the round that made it three is the one that killed, and that the game's own damage
# would have left them alive.
function Test-Killed($Hits, [string]$What) {
    $fatal = @($Hits) | Where-Object { $_.status -eq 4 } | Select-Object -First 1
    Assert-That ($fatal -and $fatal.ap -eq 3 -and $fatal.before - $fatal.damage -gt 0) "$What ($(Show $Hits))"
}

function Get-Sheet([int]$Id) {
    $r = Stage "sheet who=$Id"
    $sheet = ConvertFrom-StageText $r.Message
    $sheet.arrest = @($r.Items | Where-Object { $_ -match '^bonus=Arrest ' } | ForEach-Object {
            (ConvertFrom-StageText $_).given }) | Select-Object -First 1
    $sheet.tickets = @{}
    foreach ($item in @($r.Items | Where-Object { $_ -match '^limb=' })) {
        $limb = ConvertFrom-StageText $item
        $sheet.tickets[$limb.limb] = [int]$limb.tickets
    }
    return $sheet
}
function Get-Totals { ConvertFrom-StageText (Stage 'totals').Message }

# The player's own zipcuffs on somebody lying there: take them out and start them on the body,
# as the use button does when it finds one. (Holding use from the harness did not find the body.)
function Invoke-Cuffs([int]$Id) {
    [void](Stage 'zipcuffs')
    Start-Sleep -Seconds 2
    [void](Stage "restrain who=$Id")
    foreach ($wait in 1..10) {
        Start-Sleep -Seconds 1
        $sheet = Get-Sheet $Id
        if ($sheet.complete -eq '1') { break }
    }
    return $sheet
}

# Armed suspects in turn, each used once: those in armour for what is aimed at their legs, so
# that the unarmoured are left for the torso.
$script:bare = [System.Collections.Generic.Queue[int]]::new()
$script:clad = [System.Collections.Generic.Queue[int]]::new()
# The level's armed suspects shoot on while the player stands among them, and a stray of theirs
# spoils whoever it strikes: nobody already shot is used.
function Test-Untouched([int]$Id) { -not @(Get-Lines 0 "\] wound: victim=$Id ") }
function Get-Fresh([int]$Health = 0, [switch]$AnyArmour) {
    do {
        $id = if (($AnyArmour -and $script:clad.Count) -or -not $script:bare.Count) { $script:clad.Dequeue() }
            else { $script:bare.Dequeue() }
    } until (Test-Untouched $id)
    Set-Range $id
    if ($Health) { [void](Stage "set who=$id max=$Health") }
    return $id
}

$leg = 'thigh_RI', 'thigh_LE'
$limb = 'foot_RI', 'lowerarm_RI', 'lowerarm_LE', 'foot_LE'   # aimed at, these miss the torso
$chest = 'spine_2', 'spine_3', 'spine_1'

$out = Join-Path $repo ('out\tests\wounds-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Wounds' = 0; 'Features/BattleRifleLimbs' = 0; 'Features/IncapArrest' = 0 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    foreach ($hook in 'TakeDamage', 'DecreaseHealth', 'OpenArtery', 'GetSuspectCount', 'GetCivilianCount') {
        Assert-That (@(@(Get-SessionLog) -match "Detoured $hook").Count -ge 1) "$hook is hooked"
    }
    $all = @(Get-Characters)
    foreach ($one in $all) { $script:found[[int]$one.id] = $one.pos }
    $suspects = @($all | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    $civilians = @($all | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    # How many a level spawns varies; one that runs short stops at the shot that needed them.
    Assert-That ($suspects.Count -ge 14 -and $civilians.Count -ge 1) "enough people: $($suspects.Count) suspects, $($civilians.Count) civilians"
    # Everyone to be shot later stays on the floor plan; the rest are sent out of the way.
    [void](Send-Stage "park keep=$(($suspects + $civilians) -join ',')")
    foreach ($id in $suspects + $civilians) { [void](Stage "hold who=$id") }
    foreach ($id in $suspects) {
        if ((Get-Sheet $id).armour -eq '-') { $script:bare.Enqueue($id) } else { $script:clad.Enqueue($id) }
    }
    # Some maps start with civilians already tied up.
    $free = @($civilians | Where-Object { (Get-Sheet $_).complete -eq '0' })
    $tied = @($civilians | Where-Object { (Get-Sheet $_).complete -eq '1' })
    Assert-That ($free.Count -ge 1) "a civilian who is not tied up yet ($($free.Count) free, $($tied.Count) tied)"
    Write-Host "suspects: $($script:bare.Count) without armour, $($script:clad.Count) with"
    # The points it looks among are picked at random: now and then none is quite that open.
    foreach ($radius in 350, 300, 250) {
        $arena = Send-Stage "arena radius=$radius" -AllowFail
        if ($arena.Ok) { break }
    }
    if (-not $arena.Ok) { throw 'no open spot' }
    $script:spot = Point (ConvertFrom-StageText $arena.Message).pos

    Write-Host '--- the game as it is, with a health too large to matter'
    $a = Get-Fresh 100000 -AnyArmour
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $hits = @(Get-Shot $a $leg 'leg')
    $stock = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($stock -and [math]::Abs($stock.applied - $stock.damage) -lt 0.1 -and $stock.games -lt 0.5) "off: a battle rifle AP round in the leg is the game's ($(Show $hits))"
    $lines = @(Invoke-Arteries $a 16)
    # How long the game gives an opened artery, from its own table.
    $deaths = @(@(Get-SessionLog) -match '\] wound: artery table ' | ForEach-Object { [double]($_ -replace '^.*death=', '') })
    Assert-That ($deaths.Count -ge 1) "the game's arteries are read ($($deaths.Count))"
    @(Get-SessionLog) -match '\] wound: artery table ' | ForEach-Object { Write-Host "note $($_ -replace '^.*?\] wound: ', '')" }
    $bleed = [int][math]::Ceiling(($deaths | Measure-Object -Maximum).Maximum) + 4
    Start-Sleep -Seconds $bleed
    $sheet = Get-Sheet $a
    Assert-That ([bool]($lines -match 'bleeding=1') -and [double]$sheet.health -le 0) "off: an AP round can open an artery, which kills whatever the health (health $($sheet.health) after $($lines.Count) rounds; $($lines[-1] -replace '^.*?\] wound: ', ''))"
    Remove-Target $a

    Write-Host '--- battle rifle limbs'
    Set-Setting 'Features' 'BattleRifleLimbs' 1
    Set-Setting 'Features' 'Wounds' 1
    # Nothing of the AP rules in this one: no killing round, nobody put down, no artery.
    Set-Chances 0 0 0 0 0
    $b = Get-Fresh 100000 -AnyArmour
    $hits = @(Get-Shot $b $leg 'leg')
    $more = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($more -and [math]::Abs($more.applied / $more.damage - 1.0 / $more.games) -lt 0.05) "on: the leg takes the whole round, as the torso does ($(Show $hits))"
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $hits = @(Get-Shot $b $leg 'leg')
    $other = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($other -and [math]::Abs($other.applied - $other.damage) -lt 0.1) "an assault rifle's limbs are left alone ($(Show $hits))"
    Remove-Target $b

    Write-Host '--- bursts of armour-piercing rounds, from full health'
    # Nobody put down and no artery: what kills here is the count, and they stay standing.
    Set-Chances 3 0 0 0.75 0
    # Another try when something in the room stood between, and nothing struck them.
    foreach ($try in 1..3) {
        $c = Get-Fresh
        $hits = @(Invoke-Kill $c @('spine_1', 'spine_2'))
        Remove-Target $c
        if ($hits) { break }
        Write-Host 'note the burst at the torso struck nothing'
    }
    Test-Killed $hits 'a burst in the torso kills, at the third round'

    foreach ($part in @{ what = 'legs'; bones = 'calf_RI', 'calf_LE' }, @{ what = 'arms'; bones = 'lowerarm_LE', 'lowerarm_RI' }) {
        # Another try when one of the three went into the body first. The arms one round at a
        # time: a burst climbs from raised arms into the head.
        foreach ($try in 1..3) {
            $c = Get-Fresh -AnyArmour
            if ($part.what -eq 'arms') { Set-HandsUp $c }
            $hits = @(Invoke-Kill $c $part.bones -Singly:($part.what -eq 'arms'))
            Remove-Target $c
            $fatal = $hits | Where-Object { $_.status -eq 4 } | Select-Object -First 1
            if ($fatal.limb -eq 3) { break }
            Write-Host "note not the $($part.what) alone: $(Show $hits)"
        }
        Test-Killed $hits "rounds in the $($part.what) alone kill, at the third"
        Assert-That ($fatal.limb -eq 3) "all three struck the $($part.what) first"
    }

    Write-Host '--- the torso is the game''s until the third'
    Set-Weapon 'Primary_M14' '762x51FMJ'
    # Another try when an arm was in the way (that round counts twice over), or when the second
    # struck something else: somebody wounded hunches over, and the neck comes down to where the
    # chest was.
    foreach ($try in 1..3) {
        $e = Get-Fresh
        $one = @(Get-Shot $e $chest 'torso' -FromBehind)
        $two = @()
        if ($one -and -not (@($one) | Where-Object { $_.area -ne 'torso' })) {
            Start-Sleep -Seconds 2
            $two = @(Get-Shot $e $chest 'torso' -FromBehind)
            if ($two -and -not (@($two) | Where-Object { $_.area -ne 'torso' })) { break }
        }
        Write-Host "note not the torso alone: $(Show $one) / $(Show $two)"
        if ($try -lt 3) { Remove-Target $e }
    }
    Assert-That ($one -and $one[-1].status -eq 1 -and -not (@($one) | Where-Object { [math]::Abs($_.applied - $_.damage) -gt 0.1 })) "a first battle rifle round in the torso wounds, as the game has it ($(Show $one))"
    Assert-That ($two -and $two[-1].status -eq 3 -and -not (@($two) | Where-Object { [math]::Abs($_.applied - $_.damage) -gt 0.1 })) "a second incapacitates, as the game has it ($(Show $two))"
    $three = @(Get-Struck $e $chest)
    Assert-That ($three -and $three[-1].status -eq 4 -and $three[0].ap -eq 3) "and the third kills them where they lie ($(Show $three))"
    Remove-Target $e

    Write-Host '--- limbs with no tickets left'
    # Another try when an arm hanging in front of the leg took the killing round.
    foreach ($try in 1..3) {
        Set-Chances 0 0 0 0 0
        $t2 = Get-Fresh 100000 -AnyArmour
        # Some pulls miss the leg, or go to the other one: until one of the two is spent.
        foreach ($n in 1..12) {
            [void](Get-Shot $t2 'calf_RI' 'leg')
            $spent = (Get-Sheet $t2).tickets
            if ($spent.rleg -eq 0 -or $spent.lleg -eq 0) { break }
        }
        Set-Setting 'Wounds' 'ApRoundsToKill' 3
        $hits = @(Get-Shot $t2 'calf_RI' 'leg|arm')
        if ($hits -and $hits[0].area -eq 'leg') { break }
        Write-Host "note not the leg: $(Show $hits)"
        if ($try -lt 3) { Remove-Target $t2 }
    }
    Assert-That (($spent.rleg -eq 0 -or $spent.lleg -eq 0) -and $hits -and $hits[-1].status -eq 4) "a round past the third kills through a leg with none left, whatever the health (tickets $($spent.rleg)/$($spent.lleg); $(Show $hits))"
    Remove-Target $t2

    Write-Host '--- incapacitated, zipcuffed by the player'
    # Put down by the first round for certain, and nothing left to the dice.
    Set-Chances 3 1 1 1 0
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    # A large pool, so that only the count can kill whatever the third round strikes.
    # Another try when a round meant for a limb went into the body: it counts all the same, and
    # would make the next one the third.
    foreach ($try in 1..3) {
        $d = Get-Fresh 1000
        $first = @(Get-Shot $d $limb 'arm|leg|hand|foot')
        $second = @(Get-Shot $d $limb 'arm|leg|hand|foot')
        if ($second -and $second[-1].ap -eq 2) { break }
        Write-Host "note not two rounds in the limbs: $(Show $first) / $(Show $second)"
        if ($try -lt 3) { Remove-Target $d }
    }
    Assert-That ($first -and $first[-1].status -eq 3) "a round in a limb puts them down ($(Show $first))"
    Assert-That ($second -and $second[-1].status -eq 3 -and $second[-1].ap -eq 2) "a second leaves them alive ($(Show $second))"
    $before = Get-Totals
    $sheet = Invoke-Cuffs $d
    Assert-That ($sheet.complete -eq '1' -and $sheet.status -eq '3' -and $sheet.ragdoll -eq '1') "the zipcuffs go on while they are incapacitated (complete $($sheet.complete), status $($sheet.status), lifted $($sheet.ragdoll))"
    $totals = Get-Totals
    Assert-That ($sheet.arrest -eq '0' -and $totals.arrested -eq $before.arrested -and $totals.killed -eq $before.killed) "IncapArrest off: no arrest on the sheet, still counted as killed ($($totals.arrested) arrested, $($totals.killed) killed)"
    Set-Setting 'Features' 'IncapArrest' 1
    $sheet = Get-Sheet $d
    $counted = Get-Totals
    Assert-That ($sheet.arrest -eq '1') 'on: the arrest is on the score sheet'
    Assert-That ([int]$counted.score -gt [int]$totals.score) "and in the score ($($totals.score) -> $($counted.score))"
    Assert-That ([int]$counted.arrested -eq [int]$totals.arrested + 1 -and [int]$counted.killed -eq [int]$totals.killed - 1) "counted as arrested, not killed ($($counted.arrested) arrested, $($counted.killed) killed)"
    Assert-That ($counted.penalties -eq $totals.penalties) "no penalty comes with it ($($counted.penalties))"
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $third = @(Get-Struck $d @('calf_RI', 'spine_2', 'calf_LE'))
    $sheet = Get-Sheet $d
    $totals = Get-Totals
    Test-Killed $third 'a third kills them in the zipcuffs'
    Assert-That ($sheet.status -eq '4' -and $sheet.arrest -eq '0' -and [int]$totals.arrested -eq [int]$counted.arrested - 1 -and
        [int]$totals.score -lt [int]$counted.score) "killed after all: the arrest is gone (status $($sheet.status), on the sheet $($sheet.arrest), $($totals.arrested) arrested, score $($totals.score))"
    Remove-Target $d
    Set-Defaults

    Write-Host '--- hollow points'
    Set-Weapon 'Primary_M14' '762x51JHP'
    # Another try when an arm was in the way: that leaves too little for the next to spare.
    foreach ($try in 1..3) {
        $g = Get-Fresh
        $hits = @(Get-Shot $g $chest 'torso' -FromBehind)
        if ($hits -and $hits[-1].status -ne 4) { $hits += @(Get-Shot $g $chest 'torso' -FromBehind) }
        if ($hits -and -not ($hits | Where-Object { $_.area -ne 'torso' })) { break }
        Write-Host "note not the torso alone: $(Show $hits)"
        if ($try -lt 3) { Remove-Target $g }
    }
    $fatal = $hits | Where-Object { $_.area -eq 'torso' -and $_.status -eq 4 } | Select-Object -First 1
    Assert-That ($fatal -and $fatal.before - $fatal.damage -gt 0) "a JHP round in the torso that leaves little kills, where the game would leave them alive ($(Show $hits))"
    Remove-Target $g
    $j = Get-Fresh 100000   # a pool only the count can empty
    Set-Weapon 'Primary_M4A1' '556x45JHP'
    # At the calves: the thigh bone begins at the hip, and a round there can take the pelvis.
    $burst = @(foreach ($n in 1..3) { Get-Shot $j @('calf_RI', 'calf_LE') 'leg' })
    Assert-That ($burst -and $burst[-1].status -eq 4) "a third JHP round kills in the legs, as AP's does ($(Show $burst))"
    Remove-Target $j

    if ($script:clad.Count) {
        Write-Host '--- armour, as the game has it'
        $k = Get-Fresh 100000 -AnyArmour
        $vest = (Get-Sheet $k).armour
        Set-Weapon 'Primary_M4A1' '556x45JHP'
        $soft = @(Get-Shot $k $chest 'torso')
        Set-Weapon 'Primary_M4A1' '556x45FMJ'
        $hard = @(Get-Shot $k $chest 'torso')
        Write-Host "note $vest, JHP: $(Show $soft)"
        Write-Host "note $vest, AP:  $(Show $hard)"
        Remove-Target $k
    }

    Write-Host '--- a civilian'
    Set-Chances 3 1 1 1 0
    $h = $free | Where-Object { Test-Untouched $_ } | Select-Object -First 1
    Assert-That ([bool]$h) 'a civilian nobody has shot yet'
    Set-Range $h
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $hits = @(Get-Struck $h @('calf_RI', 'calf_LE'))
    Assert-That ($hits -and $hits[-1].status -eq 3) "a civilian shot once at the leg with AP is incapacitated ($(Show $hits))"
    $before = Get-Totals
    $sheet = Invoke-Cuffs $h
    $totals = Get-Totals
    Assert-That ($sheet.complete -eq '1' -and $sheet.arrest -eq '1' -and
        [int]$totals.civarrested -eq [int]$before.civarrested + 1 -and
        [int]$totals.civkilled -eq [int]$before.civkilled - 1) "and, zipcuffed, counts as arrested, not killed ($($totals.civarrested) arrested, $($totals.civkilled) killed)"
    Remove-Target $h

    if ($tied.Count) {
        Write-Host '--- a civilian tied up before they were hurt'
        $t = $tied[0]
        Set-Range $t
        # The game counts their arrest from the start.
        $was = (Get-Sheet $t).arrest
        $from = Get-LogMark
        $hits = @(Get-Struck $t @('calf_RI', 'calf_LE'))
        Start-Sleep -Seconds 2
        $sheet = Get-Sheet $t
        $credits = @(Get-Lines $from "\] wounds: civilian $t, .*counts as arrested")
        Assert-That ($sheet.status -eq '3' -and $sheet.arrest -eq $was -and $credits.Count -eq 0) "gets nothing more from NeoAI when shot (status $($sheet.status), arrest $was -> $($sheet.arrest)) ($(Show $hits))"
        Remove-Target $t
    }

    Write-Host '--- one and two rounds in a limb, one at a time (the defaults)'
    Set-Defaults
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $trials = [System.Collections.Generic.List[object]]::new()
    $asDiced = $true
    $tallyFrom = Get-LogMark
    # Every suspect not used yet, two kept back for the master switch, and the other civilians.
    $rest = @(while ($script:bare.Count + $script:clad.Count -gt 2) {
            if ($script:clad.Count) { $script:clad.Dequeue() } else { $script:bare.Dequeue() } })
    $rest += @($free | Where-Object { $_ -ne $h })
    $rest = @($rest | Where-Object { Test-Untouched $_ })
    foreach ($n in $rest) {
        Set-Range $n
        $bones = if ($trials.Count % 2) { 'calf_RI', 'calf_LE' } else { 'lowerarm_LE', 'lowerarm_RI' }
        if ($bones[0] -match 'arm') { Set-HandsUp $n }
        $trial = [pscustomobject]@{ id = $n; where = $bones[0] -replace '_(RI|LE)$', ''; one = $null; two = $null
            stray = $false }
        $bled = $false
        foreach ($round in 1, 2) {
            $from = Get-LogMark
            $hits = @()
            foreach ($try in 1..3) {
                $hits = @(Invoke-Shot $n $bones[($try - 1) % 2])
                if ($hits) { break }
            }
            if (-not $hits) { break }
            # Into the head or body instead: what it did there is not what is being tallied.
            if ($hits[0].limb -ne $round) { $trial.stray = $true; break }
            $hit = $hits[0]
            # On their feet and left so by the game: put down exactly when the dice say.
            if ($hit.before - $hit.damage -gt $hit.full / 2) {
                if (($hit.applied -gt $hit.damage + 0.1) -ne ($hit.roll -lt $(if ($round -eq 1) { 0.3 } else { 0.75 }))) { $asDiced = $false }
            }
            $bled = $bled -or [bool](@(Get-Lines $from "\] wound: artery victim=$n ") -match 'bleeding=1')
            $state = if ($bled -or $hits[-1].status -eq 4) { 'dead' } elseif ($hits[-1].status -eq 3) { 'down' } else { 'up' }
            if ($round -eq 1) { $trial.one = $state } else { $trial.two = $state }
            if ($hits[-1].status -eq 4) { break }
        }
        $trials.Add($trial)
        Remove-Target $n
    }
    Start-Sleep -Seconds $bleed
    # Whoever a suspect's stray also struck says nothing of the player's rounds.
    $strays = @(Get-Lines $tallyFrom '\] wound: victim=\d+ weapon=(?!Primary_M4A1)')
    $spoilt = @($trials | Where-Object { $id = $_.id; $strays -match "victim=$id " })
    if ($spoilt) {
        Write-Host "note left out, shot by someone else too: $($spoilt.id -join ', ')"
        $trials = @($trials | Where-Object { $spoilt.id -notcontains $_.id })
    }
    # An artery takes the health and leaves the status until the next round.
    $wrong = @($trials | Where-Object { $_.one -and -not $_.stray } | Where-Object {
            $last = if ($_.two) { $_.two } else { $_.one }
            $sheet = Get-Sheet $_.id
            ($sheet.status -eq '4' -or [double]$sheet.health -le 0) -ne ($last -eq 'dead') })
    foreach ($rounds in 'one', 'two') {
        $seen = @($trials | Where-Object { $_.$rounds })
        Write-Host ('note tally, {0} round{1} in a limb, {2} people: {3} incapacitated, {4} still up, {5} dead' -f $rounds,
            $(if ($rounds -eq 'two') { 's' } else { '' }), $seen.Count, @($seen | Where-Object { $_.$rounds -eq 'down' }).Count,
            @($seen | Where-Object { $_.$rounds -eq 'up' }).Count, @($seen | Where-Object { $_.$rounds -eq 'dead' }).Count)
    }
    $trials | ForEach-Object { Write-Host "note   $($_.id) $($_.where): $($_.one), $($_.two)" }
    $calls = @(Get-Lines $tallyFrom '\] wound: artery victim=')
    Write-Host "note arteries, AP rounds: $(@($calls -match 'spared=1').Count) of $($calls.Count) kept from opening one"
    Assert-That (@($trials | Where-Object { $_.two }).Count -ge 4) 'enough people took two rounds to tally'
    Assert-That $asDiced 'a round in a limb puts them down when the dice say, and not otherwise'
    foreach ($w in $wrong) {
        $sheet = Get-Sheet $w.id
        Write-Host "note said $($w.one), $($w.two) of $($w.id), now status=$($sheet.status) health=$($sheet.health)"
    }
    Assert-That ($wrong.Count -eq 0) "who was dead later is who was said to be ($($wrong.Count) otherwise)"

    Write-Host '--- the master switch'
    # Surrendered first: with NeoAI off nothing holds them, and they would shoot back.
    $i = Get-Fresh 150
    [void](Stage "surrender who=$i")
    $j = Get-Fresh 100000 -AnyArmour
    [void](Stage "surrender who=$j")
    Start-Sleep -Seconds 5
    [void](Send-Stage 'master on=0')
    Start-Sleep -Seconds 1
    Set-Weapon 'Primary_M14' '762x51FMJ'
    Set-Range $i
    $hits = @(Get-Shot $i $chest 'torso' -FromBehind)  # raised arms hang in front
    Assert-That ($hits -and $hits[-1].status -eq 4) "off: the torso round that would kill does ($(Show $hits))"
    Set-Range $j
    $hits = @(Get-Shot $j $leg 'leg')
    $last = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($last -and [math]::Abs($last.applied - $last.damage) -lt 0.1 -and $last.games -lt 0.5) "off: and a battle rifle leg round is the game's again ($(Show $hits))"
    $hits = @(Get-Shot $j $leg 'leg') + @(Get-Shot $j $leg 'leg')
    Assert-That ($hits -and -not ($hits | Where-Object { $_.ap -or $_.status -eq 4 })) "off: a third round counts for nothing ($(Show $hits))"
    [void](Send-Stage 'master on=1')

    $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception|does not match its signature')
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
