# Wounds ([Features] Wounds, BattleRifleLimbs, IncapArrest), with the player's own rounds fired
# at suspects and a civilian two metres away: the game as it is with them off; then armour-piercing
# rounds putting down rather than killing, hollow points killing, battle rifles hurting limbs
# more than the game's own, and somebody incapacitated and restrained counting as arrested on
# the score sheet and in the mission's counts.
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
# The player and whoever is to be shot, two metres apart in the open.
function Set-Range([int]$Id) {
    $z = $script:spot[2] + 92
    [void](Stage ('teleport who=player pos={0},{1},{2}' -f $script:spot[0], $script:spot[1], $z))
    [void](Stage ('teleport who={3} pos={0},{1},{2}' -f ($script:spot[0] + 200), $script:spot[1], $z, $Id))
    [void](Stage "hold who=$Id")
    Start-Sleep -Milliseconds 800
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
function Invoke-Shot([int]$Id, [string]$Bone, [switch]$FromBehind) {
    [void](Stage "face who=$Id at=player turn=$(if ($FromBehind) { 180 } else { 0 })")
    Start-Sleep -Milliseconds 400
    [void](Stage "aimat who=$Id bone=$Bone")
    Start-Sleep -Milliseconds 500
    [void](Stage "aimat who=$Id bone=$Bone")
    [void](Stage 'refill who=player')
    # Chosen again each time: the game went back to the first kind after a shot.
    [void](Stage "ammo who=player row=$($script:row)")
    $from = Get-LogMark
    [void](Stage 'trigger secs=0.02')
    Start-Sleep -Milliseconds 500
    foreach ($line in @(Get-Lines $from "\] wound: victim=$Id ")) {
        if ($line -match 'row=(\S+) bone=(\S+) area=(\S+) games=(\S+) damage=(\S+) applied=(\S+) health=(\S+)->(\S+) of=(\S+) status=(\d+)->(\d+)') {
            [pscustomobject]@{ row = $Matches[1]; bone = $Matches[2]; area = $Matches[3]; games = [double]$Matches[4]
                damage = [double]$Matches[5]; applied = [double]$Matches[6]; before = [double]$Matches[7]
                after = [double]$Matches[8]; status = [int]$Matches[11] }
        }
    }
}

# Fires until a round lands on one of the parts asked for, healing in between; the first that did.
function Get-Hit([int]$Id, [string[]]$Bones, [string]$Area, [switch]$FromBehind, [int]$Pool = 0) {
    foreach ($bone in $Bones) {
        if ($Pool) { [void](Stage "set who=$Id max=$Pool") }
        $hit = @(Invoke-Shot $Id $bone -FromBehind:$FromBehind) | Where-Object { $_.area -match "^($Area)$" } |
            Select-Object -First 1
        if ($hit) { return $hit }
    }
    return $null
}
function Show($Hit) {
    if (-not $Hit) { return 'no hit' }
    '{0} on {1} ({2}): {3:0} applied of {4:0}, {5:0} -> {6:0}, status {7}' -f $Hit.row, $Hit.area, $Hit.bone,
        $Hit.applied, $Hit.damage, $Hit.before, $Hit.after, $Hit.status
}

function Get-Sheet([int]$Id) {
    $r = Stage "sheet who=$Id"
    $sheet = ConvertFrom-StageText $r.Message
    $sheet.arrest = @($r.Items | Where-Object { $_ -match '^bonus=Arrest ' } | ForEach-Object {
            (ConvertFrom-StageText $_).given }) | Select-Object -First 1
    return $sheet
}
function Get-Totals { ConvertFrom-StageText (Stage 'totals').Message }

# Armed suspects in turn, each used once.
$script:queue = [System.Collections.Generic.Queue[int]]::new()
function Get-Fresh {
    if (-not $script:queue.Count) { return $null }
    $id = $script:queue.Dequeue()
    Set-Range $id
    return $id
}
function Remove-Target([int]$Id) {
    [void](Stage ('teleport who={3} pos={0},{1},{2}' -f ($script:spot[0] + 200), ($script:spot[1] + 3000),
            ($script:spot[2] + 92), $Id))
}

$leg = 'thigh_RI', 'thigh_LE'
$chest = 'spine_2', 'spine_3', 'spine_1'

$out = Join-Path $repo ('out\tests\wounds-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Features/Wounds' = 0; 'Features/BattleRifleLimbs' = 0; 'Features/IncapArrest' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    foreach ($hook in 'TakeDamage', 'DecreaseHealth', 'GetSuspectCount', 'GetCivilianCount') {
        Assert-That (@(@(Get-SessionLog) -match "Detoured $hook").Count -ge 1) "$hook is hooked"
    }
    $all = @(Get-Characters)
    $suspects = @($all | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    $civilians = @($all | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    Assert-That ($suspects.Count -ge 7 -and $civilians.Count -ge 1) "enough people: $($suspects.Count) suspects, $($civilians.Count) civilians"
    foreach ($id in $suspects) { $script:queue.Enqueue($id) }
    # Everyone to be shot later stays on the floor plan; the rest are sent out of the way.
    [void](Send-Stage "park keep=$(($suspects + $civilians) -join ',')")
    foreach ($id in $suspects + $civilians) { [void](Stage "hold who=$id") }
    $arena = Send-Stage 'arena radius=350'
    if (-not $arena.Ok) { throw 'no open spot' }
    $script:spot = Point (ConvertFrom-StageText $arena.Message).pos

    # --- damage, measured on one man with a pool too large to empty -----------------------
    $m = Get-Fresh
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $stock = Get-Hit $m $leg 'leg' -Pool 100000
    Assert-That ($stock -and [math]::Abs($stock.applied - $stock.damage) -lt 0.1 -and $stock.games -lt 0.5) "off: a battle rifle AP round in the leg is the game's ($(Show $stock))"
    Set-Setting 'Features' 'BattleRifleLimbs' 1
    $more = Get-Hit $m $leg 'leg' -Pool 100000
    Assert-That ($more -and $stock -and $more.applied -gt 2.5 * $stock.applied) "on: it takes $(if ($stock -and $more) { '{0:0.0}' -f ($more.applied / $stock.applied) }) times as much ($(Show $more))"
    Set-Weapon 'Primary_M4A1' '556x45FMJ'
    $other = Get-Hit $m $leg 'leg' -Pool 100000
    Assert-That ($other -and [math]::Abs($other.applied - $other.damage) -lt 0.1) "an assault rifle's limbs are left alone ($(Show $other))"
    Remove-Target $m

    # --- the game as it is ----------------------------------------------------------------
    Set-Setting 'Features' 'BattleRifleLimbs' 0
    $a = Get-Fresh
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $hit = Get-Hit $a $chest 'torso' -FromBehind
    Assert-That ($hit -and $hit.status -eq 4) "off: one battle rifle AP round in the torso kills ($(Show $hit))"
    Remove-Target $a

    # --- armour-piercing rounds -----------------------------------------------------------
    Set-Setting 'Features' 'Wounds' 1
    Set-Setting 'Features' 'BattleRifleLimbs' 1
    $b = Get-Fresh
    $hit = Get-Hit $b $leg 'leg'
    Assert-That ($hit -and $hit.status -eq 3 -and $hit.after -gt 20) "a battle rifle AP round in the leg puts them down, not dead ($(Show $hit))"
    $again = Get-Hit $b $leg 'leg'
    Assert-That ($again -and $again.status -eq 3) "and another does not kill them ($(Show $again))"
    $before = Get-Totals
    $sheet = Get-Sheet $b
    Assert-That ($sheet.arrest -eq '0') 'incapacitated and not yet restrained: no arrest on the score sheet'
    [void](Stage "cuff who=$b")
    Start-Sleep -Seconds 2
    $sheet = Get-Sheet $b
    $totals = Get-Totals
    Assert-That ($sheet.complete -eq '1' -and $sheet.status -eq '3') "restrained while incapacitated (status $($sheet.status))"
    Assert-That ($sheet.arrest -eq '0') 'with IncapArrest off the game gives no arrest for it'
    Set-Setting 'Features' 'IncapArrest' 1
    $sheet = Get-Sheet $b
    $totals = Get-Totals
    Assert-That ($sheet.arrest -eq '1') 'with it on, the arrest is on the sheet'
    Assert-That ([int]$totals.arrested -eq [int]$before.arrested + 1) "and counted as arrested ($($before.arrested) -> $($totals.arrested))"
    Assert-That ([int]$totals.killed -eq [int]$before.killed - 1) "not as killed ($($before.killed) -> $($totals.killed))"
    Remove-Target $b

    $c = Get-Fresh
    $hit = Get-Hit $c $chest 'torso' -FromBehind
    Assert-That ($hit -and $hit.status -eq 3) "a battle rifle AP round in the torso puts somebody standing down, not dead ($(Show $hit))"
    Start-Sleep -Seconds 2
    $hit = Get-Hit $c $chest 'torso' -FromBehind
    Assert-That ($hit -and $hit.status -eq 4) "a later one kills ($(Show $hit))"
    Remove-Target $c

    # --- hollow points --------------------------------------------------------------------
    $d = Get-Fresh
    Set-Weapon 'Primary_M4A1' '556x45JHP'
    $hit = Get-Hit $d $chest 'torso' -FromBehind
    Assert-That ($hit -and $hit.status -eq 4) "a rifle JHP round in the torso kills ($(Show $hit))"
    Remove-Target $d

    # --- a civilian -----------------------------------------------------------------------
    $e = $civilians[0]
    Set-Range $e
    Set-Weapon 'Primary_M14' '762x51FMJ'
    $before = Get-Totals
    $hit = Get-Hit $e $leg 'leg'
    Assert-That ($hit -and $hit.status -eq 3) "a civilian hit in the leg is incapacitated ($(Show $hit))"
    [void](Stage "cuff who=$e")
    Start-Sleep -Seconds 2
    $sheet = Get-Sheet $e
    $totals = Get-Totals
    Assert-That ($sheet.arrest -eq '1' -and [int]$totals.civarrested -eq [int]$before.civarrested + 1 -and
        [int]$totals.civkilled -eq [int]$before.civkilled) "and, restrained, counts as secured, not killed ($($totals.civarrested) arrested, $($totals.civkilled) killed)"
    Remove-Target $e

    # --- the master switch ----------------------------------------------------------------
    [void](Send-Stage 'master on=0')
    Start-Sleep -Seconds 1
    $f = Get-Fresh
    $hit = Get-Hit $f $leg 'leg'
    Assert-That ($hit -and [math]::Abs($hit.applied - $hit.damage) -lt 0.1 -and $hit.status -ne 3) "master off: the leg takes the game's damage ($(Show $hit))"
    $hit = Get-Hit $f $chest 'torso' -FromBehind
    Assert-That ($hit -and $hit.status -eq 4) "and the torso round kills ($(Show $hit))"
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
