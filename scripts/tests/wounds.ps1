# Wounds ([Features] Wounds, BattleRifleLimbs, IncapArrest), with the player's own rounds fired
# at suspects and a civilian two metres away. With them off, the game's own damage, and an
# artery now and then that kills some seconds later whatever the health. With them on:
# armour-piercing rounds open no artery and put down rather than kill, hollow points kill
# sooner, battle rifles hurt limbs as much as the torso, and somebody incapacitated and zipcuffed counts as arrested on the score
# sheet and in the mission's counts, until killed after all. Then the master switch.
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
function Remove-Target([int]$Id) {
    [void](Stage ('teleport who={3} pos={0},{1},{2}' -f ($script:spot[0] + 200), ($script:spot[1] + 3000),
            ($script:spot[2] + 92), $Id))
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
        if ($line -match 'row=(\S+) bone=(\S+) area=(\S+) games=(\S+) damage=(\S+) applied=(\S+) health=(\S+)->(\S+) of=(\S+) status=(\d+)->(\d+)') {
            [pscustomobject]@{ row = $Matches[1]; bone = $Matches[2]; area = $Matches[3]; games = [double]$Matches[4]
                damage = [double]$Matches[5]; applied = [double]$Matches[6]; before = [double]$Matches[7]
                after = [double]$Matches[8]; status = [int]$Matches[11] }
        }
    }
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
            '{0} {1}: {2:0} of {3:0}, {4:0}->{5:0}, status {6}' -f $_.row, $_.area, $_.applied, $_.damage,
            $_.before, $_.after, $_.status
        }) -join '; '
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
function Get-Fresh([int]$Health = 0, [switch]$AnyArmour) {
    $id = if (($AnyArmour -and $script:clad.Count) -or -not $script:bare.Count) { $script:clad.Dequeue() }
        else { $script:bare.Dequeue() }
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
    $suspects = @($all | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    $civilians = @($all | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($suspects.Count -ge 11 -and $civilians.Count -ge 1) "enough people: $($suspects.Count) suspects, $($civilians.Count) civilians"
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
    $arena = Send-Stage 'arena radius=350'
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
    # From here AP opens no artery, so that a target lives through a change of weapon.
    Set-Setting 'Features' 'Wounds' 1
    $b = Get-Fresh 100000 -AnyArmour
    $hits = @(Get-Shot $b $leg 'leg')
    $more = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($more -and [math]::Abs($more.applied / $more.damage - 1.0 / $more.games) -lt 0.05) "on: the leg takes the whole round, as the torso does ($(Show $hits))"
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $hits = @(Get-Shot $b $leg 'leg')
    $other = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($other -and [math]::Abs($other.applied - $other.damage) -lt 0.1) "an assault rifle's limbs are left alone ($(Show $hits))"
    Remove-Target $b

    Write-Host '--- armour-piercing rounds'
    Set-Setting 'Wounds' 'ApLimbHitsToDown' 0
    $c = Get-Fresh 100000 -AnyArmour
    Set-Weapon 'Primary_M14' '762x51FMJ'
    foreach ($n in 1..6) { [void](Get-Shot $c $leg 'leg') }
    $lines = @(Invoke-Arteries $c 8)
    Start-Sleep -Seconds $bleed
    $sheet = Get-Sheet $c
    Assert-That ($lines.Count -ge 4 -and -not ($lines -match 'spared=0|bleeding=1')) "on: AP rounds open no artery ($($lines.Count) rounds at them)"
    # Each round also takes one of the leg's "tickets"; a leg with none left does not kill.
    Assert-That ($sheet.status -ne '4' -and [double]$sheet.health -gt 0) "and somebody with both legs full of them is alive $bleed s later (status $($sheet.status), health $($sheet.health), tickets $($sheet.tickets.rleg)/$($sheet.tickets.lleg))"
    Remove-Target $c

    Set-Setting 'Wounds' 'ApLimbHitsToDown' 2
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $d = Get-Fresh
    $first = @(Get-Shot $d $limb 'arm|leg|hand|foot')
    Assert-That ($first -and $first[-1].status -ne 3 -and $first[-1].status -ne 4) "one assault rifle AP round in a limb leaves them up ($(Show $first))"
    $second = @(Get-Shot $d $limb 'arm|leg|hand|foot')
    Assert-That ($second -and $second[-1].status -eq 3) "a second puts them down, not dead ($(Show $second))"

    Write-Host '--- incapacitated, zipcuffed by the player'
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
    Set-Weapon 'Primary_M14' '762x51JHP'
    foreach ($n in 1..6) {
        if ((Get-Sheet $d).status -eq '4') { break }
        [void](Invoke-Shot $d $(if ($n % 2) { 'head' } else { 'spine_2' }))
    }
    $sheet = Get-Sheet $d
    $totals = Get-Totals
    Assert-That ($sheet.status -eq '4' -and $sheet.arrest -eq '0' -and [int]$totals.arrested -eq [int]$counted.arrested - 1 -and
        [int]$totals.score -lt [int]$counted.score) "killed after all: the arrest is gone (status $($sheet.status), on the sheet $($sheet.arrest), $($totals.arrested) arrested, score $($totals.score))"
    Remove-Target $d

    Write-Host '--- armour-piercing rounds in the torso'
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $e = Get-Fresh
    $hits = @(Get-Shot $e $chest 'torso' -FromBehind)
    Assert-That ($hits -and $hits[-1].status -eq 1) "a first battle rifle AP round in the torso wounds, as the game has it ($(Show $hits))"
    $hits = @(Get-Shot $e $chest 'torso' -FromBehind)
    Assert-That ($hits -and $hits[-1].status -eq 3) "a second puts them down ($(Show $hits))"
    Start-Sleep -Seconds 2
    $hits = @(Get-Shot $e $chest 'torso' -FromBehind)
    Assert-That ([bool]($hits | Where-Object { $_.status -eq 4 }) -or (Get-Sheet $e).status -eq '4' -or
        ($hits -and $hits[-1].after -lt $hits[0].before)) "a later one is no longer held back ($(Show $hits))"
    Remove-Target $e

    $f = Get-Fresh 150
    $hits = @(Get-Shot $f $chest 'torso' -FromBehind)
    Assert-That ($hits -and $hits[-1].status -eq 3) "an AP round that would have killed somebody standing puts them down ($(Show $hits))"
    Remove-Target $f

    Write-Host '--- hollow points'
    $g = Get-Fresh
    Set-Weapon 'Primary_M14' '762x51JHP'
    $hits = @(Get-Shot $g $chest 'torso' -FromBehind)
    # An arm in the way of the first can be enough.
    if ($hits -and $hits[-1].status -ne 4) { $hits += @(Get-Shot $g $chest 'torso' -FromBehind) }
    $fatal = $hits | Where-Object { $_.area -eq 'torso' -and $_.status -eq 4 } | Select-Object -First 1
    Assert-That ($fatal -and $fatal.before - $fatal.damage -gt 0) "a JHP round in the torso that leaves little kills, where the game would leave them alive ($(Show $hits))"
    Remove-Target $g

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
    $h = $free[0]
    Set-Range $h
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $hits = @(Get-Shot $h $leg 'leg')
    Assert-That ($hits -and $hits[-1].status -eq 3) "a civilian shot through the leg with AP is incapacitated ($(Show $hits))"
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
        $hits = @(Get-Shot $t $leg 'leg')
        Start-Sleep -Seconds 2
        $sheet = Get-Sheet $t
        $credits = @(Get-Lines $from "\] wounds: civilian $t, .*counts as arrested")
        Assert-That ($sheet.status -eq '3' -and $sheet.arrest -eq $was -and $credits.Count -eq 0) "gets nothing more from NeoAI when shot (status $($sheet.status), arrest $was -> $($sheet.arrest)) ($(Show $hits))"
        Remove-Target $t
    }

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
    $hits = @(Get-Shot $i $chest 'torso')
    Assert-That ($hits -and $hits[-1].status -eq 4) "off: the torso round that would kill does ($(Show $hits))"
    Set-Range $j
    $hits = @(Get-Shot $j $leg 'leg')
    $last = $hits | Where-Object { $_.area -eq 'leg' } | Select-Object -First 1
    Assert-That ($last -and [math]::Abs($last.applied - $last.damage) -lt 0.1 -and $last.games -lt 0.5) "off: and a battle rifle leg round is the game's again ($(Show $hits))"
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
