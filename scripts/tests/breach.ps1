# Who gets through a locked door ([Breach]), in one mission (-Map: run it on several whose
# layouts differ):
#   - a civilian of a listed kind, shut in with every way out locked, who would run from a shot
#     outside, kicks a door and it gives; with Civilians=none they stay;
#   - a suspect pushing at a locked door shoots the lock (with a shotgun) or kicks it, and it
#     gives; double doors too, where the mission has them;
#   - with Kick=none and Shotgun=none they stay their side of it.
# Postures go by each suspect's nerve, so several get the chance. A case that could not be
# staged fails. Exit 1 on any failure. About five minutes.
param([string]$Map = 'RoN_WetMarket_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-DoorState([int]$Id) {
    $items = (Stage "doors range=1000000 id=$Id").Items
    if ($items) { ConvertFrom-StageText @($items)[0] }
}
# The leaves of a door: itself, and the other one of a double door.
function Get-Leaves([int]$Id) {
    $pair = [int](Get-DoorState $Id).pair
    if ($pair -ge 0 -and $pair -ne $Id) { @($Id, $pair) } else { @($Id) }
}
# Shut and locked, every leaf; false when it cannot be (broken, or the game keeps it open).
function Lock-Door([int]$Id) {
    foreach ($leaf in Get-Leaves $Id) {
        [void](Stage "door id=$leaf action=close")
        [void](Stage "door id=$leaf action=lock")
    }
    Start-Sleep -Milliseconds 300
    foreach ($leaf in Get-Leaves $Id) {
        $d = Get-DoorState $leaf
        if ($d.open -ne '0' -or $d.broken -ne '0' -or $d.locked -ne '1') { return $false }
    }
    return $true
}
function Test-Gave([int]$Id) {
    foreach ($leaf in Get-Leaves $Id) {
        $d = Get-DoorState $leaf
        if ($d.open -eq '1' -or $d.broken -eq '1') { return $true }
    }
    return $false
}
# The ways out of the room someone stands in.
function Get-Ways([int]$Who) { @((Stage "rooms who=$Who").Items | ForEach-Object { ConvertFrom-StageText $_ }) }

# A civilian in a room with doors all round, every one locked, and a shot just outside one.
# $Expect: whether they should go for a door.
function Test-ShutIn($Civilian, $Room, [bool]$Expect) {
    foreach ($way in $Room.ways) { if (-not (Lock-Door $way.door)) { return $null } }
    $first = $Room.ways[0]
    [void](Stage 'release')
    [void](Stage "teleport who=$($Civilian.id) pos=$($first.mine)")
    # The shot comes from across the way: heard, the civilian kept awake, and not so close
    # that they stand frozen.
    $here = Point $first.mine
    $from = @($script:points | Where-Object { $g = Gap (Point $_) $here; $g -gt 1100 -and $g -lt 1800 } |
            Select-Object -First 1)
    [void](Stage "teleport who=player pos=$(if ($from) { $from[0] } else { $first.beyond })")
    [void](Stage "civ who=$($Civilian.id) temper=runner reset=1")
    Start-Sleep -Milliseconds 1800   # the game wakes those the player is near
    # Calm when the shot comes: one already frightened stiff stays where they are.
    [void](Stage "set who=$($Civilian.id) stress=0")
    [void](Stage 'trigger secs=0.05' 30)
    $went = $false; $kicked = $false; $gave = $false
    $until = (Get-Date).AddSeconds($(if ($Expect) { 24 } else { 8 }))   # up to three kicks
    while ((Get-Date) -lt $until) {
        $s = Fields "civ who=$($Civilian.id)"
        if ([int]$s.exit -ge 0) { $went = $true }
        if ($s.kicking -eq '1') { $kicked = $true }
        foreach ($way in $Room.ways) { if (Test-Gave $way.door) { $gave = $true } }
        if ($gave) { break }
        Start-Sleep -Milliseconds 500
    }
    # One who put their hands up meanwhile (the game's own surrender) says nothing of the door.
    if (-not $kicked -and (Fields "state who=$($Civilian.id)").surrendered -eq '1') {
        Write-Host "  civilian $($Civilian.id) gave themselves up instead: another one"
        return $null
    }
    Write-Host ("  civilian {0}: {1} ways out, all locked; went for one {2}, kicked {3}; a door gave {4}" -f `
        $Civilian.id, $Room.ways.Count, $went, $kicked, $gave)
    if (-not $went -or ($Expect -and -not $gave)) {
        Write-Host "    $((Stage "civ who=$($Civilian.id)").Message)"
        Write-Host "    civilian at $((Fields "state who=$($Civilian.id)").pos), put at $($first.mine); player at $((Fields 'state who=player').pos)"
        foreach ($line in @(Get-Lines 0 "civilian $((Get-Name $Civilian.id))") | Select-Object -Last 8) { Write-Host "    $line" }
    }
    return [pscustomobject]@{ went = $went; kicked = $kicked; gave = $gave }
}

# A suspect on one side of a locked door, hearing the player fire on the other. What they
# decided at it is read from the log.
# Long enough for the three kicks the mod gives a door, as for the civilians above.
function Hear-Locked([int]$Who, $Door, [double]$Seconds = 24) {
    [void](Stage 'release')
    if (-not (Lock-Door $Door.id)) { return $null }
    if (-not (Stage "atdoor who=$Who id=$($Door.id) side=1 dist=130 nav=1").Ok) { return $null }
    if (-not (Stage "atdoor who=player id=$($Door.id) side=-1 dist=250 nav=1").Ok) { return $null }
    [void](Stage "set who=$Who health=1 stress=0")   # calm enough to push on
    [void](Stage "face who=$Who at=player")
    Start-Sleep -Milliseconds 1800
    $name = Get-Name $Who
    $mark = Get-LogMark
    [void](Stage "noise who=player pos=$((Fields 'state who=player').pos) tag=Gunshot loud=2.5")
    $until = (Get-Date).AddSeconds($Seconds)
    $entry = $null
    while ((Get-Date) -lt $until) {
        $lines = @(Get-Lines $mark "TACTICS ${name}: at a door: ")
        if ($lines.Count) { $entry = $lines[0] -replace '^.*at a door: ', '' }
        if ($entry -eq 'hold' -or (Test-Gave $Door.id)) { break }
        Start-Sleep -Milliseconds 700
    }
    $result = [pscustomobject]@{ entry = $entry; forced = $entry -eq 'kick' -or $entry -eq 'shoot-lock'
        gave = Test-Gave $Door.id }
    Write-Host ("  suspect {0} at door {1}{2}: {3}; gave {4}" -f $Who, $Door.id, $(if ($Door.double) { ' (double)' }),
        $(if ($entry) { $entry } else { 'did not come to it' }), $result.gave)
    return $result
}

$short = ($Map -split '\?')[0] -replace '^RoN_|_BarricadedSuspects_Core$', ''   # without ?game=coop
$out = Join-Path $repo ("out\tests\breach-$short-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Tactics' = 1; 'Features/Civilians' = 1
        'Features/Throwables' = 0; 'Features/Search' = 0; 'Features/Ambush' = 0; 'Features/SurpriseSurrender' = 0 }
    Open-Mission $Map
    [void](Stage 'god on=1')

    # The rooms everyone starts in, with their ways, before anyone is moved.
    $everyone = @(Get-Characters | Where-Object { $_.role -ne 'player' -and $_.down -eq '0' })
    $rooms = @(foreach ($c in $everyone) { [pscustomobject]@{ who = [int]$c.id; ways = @(Get-Ways $c.id) } })
    $civilians = @($everyone | Where-Object { $_.role -eq 'civilian' })
    $script:points = @($rooms | ForEach-Object { $_.ways } | ForEach-Object { $_.mine; $_.beyond })
    # Rooms with doors all round, those farthest from any suspect first: a gunman close by
    # is another matter to a civilian.
    $gunmen = @($everyone | Where-Object { $_.role -eq 'suspect' } | ForEach-Object { , (Point $_.pos) })
    $closed = @($rooms | Where-Object { $_.ways.Count -and -not @($_.ways | Where-Object { [int]$_.door -lt 0 }).Count } |
            Sort-Object -Descending { $at = Point $_.ways[0].mine; ($gunmen | ForEach-Object { Gap $at $_ } | Measure-Object -Minimum).Minimum })
    Write-Host "$Map`: $($civilians.Count) civilians, $($closed.Count) rooms with doors all round"

    if ($civilians.Count -and $closed.Count) {
        $went = $null; $i = 0
        $tried = 0
        $civilian = $null
        foreach ($room in $closed) {
            $i++
            # The first who has not given up yet.
            $next = @($civilians | Where-Object { (Fields "state who=$($_.id)").surrendered -ne '1' }) | Select-Object -First 1
            if (-not $next) { break }
            if (-not $civilian -or $next.id -ne $civilian.id) {
                $civilian = $next
                Set-Setting 'Breach' 'Civilians' $civilian.archetype
            }
            $r = Test-ShutIn $civilian $room $true
            if ($r) { $went = $r; $tried++ }
            if (($r -and $r.went) -or $tried -ge 4) { break }
        }
        Write-Host "  rooms whose doors would not all lock: $($i - $tried) of $i looked at"
        Assert-That ($null -ne $went -and $went.went) "a civilian ($($civilian.archetype)) shut in goes for a locked door"
        Assert-That ($null -ne $went -and $went.kicked -and $went.gave) '... and kicks it open'
        Set-Setting 'Breach' 'Civilians' 'none'
        $stayed = $null
        $next = @($civilians | Where-Object { (Fields "state who=$($_.id)").surrendered -ne '1' }) | Select-Object -First 1
        if ($next) { $civilian = $next }
        foreach ($room in @($closed | Select-Object -Skip $i) + @($closed | Select-Object -First $i)) {
            $stayed = Test-ShutIn $civilian $room $false
            if ($stayed) { break }
        }
        # (A suspect may force one of those doors meanwhile: only what the civilian does counts.)
        if ($stayed) { Assert-That (-not $stayed.went -and -not $stayed.kicked) 'with Civilians=none they do not go for a door' }
    }
    else { Assert-That $false 'the civilian case could not be staged here' }

    # Every shut door of the mission, a leaf of a double door standing for both.
    $seen = @{}
    $doors = @(foreach ($item in (Stage 'doors range=1000000').Items) {
            $d = ConvertFrom-StageText $item
            if ($seen[[int]$d.id] -or $d.open -ne '0' -or $d.broken -ne '0') { continue }
            $seen[[int]$d.id] = $true
            if ([int]$d.pair -ge 0) { $seen[[int]$d.pair] = $true }
            [pscustomobject]@{ id = [int]$d.id; double = [int]$d.pair -ge 0 }
        })
    $double = [System.Collections.Generic.Queue[object]]::new()
    $single = [System.Collections.Generic.Queue[object]]::new()
    foreach ($d in $doors) { if ($d.double) { $double.Enqueue($d) } else { $single.Enqueue($d) } }
    Write-Host "doors to try: $($single.Count) single, $($double.Count) double"

    $count = Initialize-Cast
    # Nobody's VIP forces a door.
    Remove-Suspect @($everyone | Where-Object { $_.archetype -match 'VIP' } | ForEach-Object { [int]$_.id })
    Assert-That ($count -ge 1) "there are suspects to stage with ($count)"
    Assert-That ($doors.Count -ge 1) "there are doors to stage at ($($doors.Count))"

    $pushed = [System.Collections.Generic.List[int]]::new()
    $reached = [System.Collections.Generic.List[object]]::new()   # doors somebody came to
    $forced = 0; $gave = 0; $doubleForced = 0; $doubleGave = 0
    # A door with another way round it is gone round, so it takes a few: a double door not
    # forced goes to the back of its line for the next suspect.
    for ($i = 0; $i -lt 40 -and ($forced -lt 4 -or ($double.Count -and $doubleGave -lt 1)); $i++) {
        $who = Get-Suspect -Again
        if ($null -eq $who) { break }
        # Double doors until one has given, within reason (a kick can fail); then whatever is left.
        if ($double.Count -and $doubleGave -lt 1 -and ($forced -ge 4 -or $i % 2 -eq 0 -or -not $single.Count)) {
            $door = $double.Dequeue()
        }
        elseif ($single.Count) { $door = $single.Dequeue() }
        else { break }
        $r = Hear-Locked $who $door
        if ($r -and $r.entry) { $reached.Add($door) }
        if (-not $r -or -not $r.forced) { if ($r -and $door.double) { $double.Enqueue($door) }; continue }
        $forced++
        $pushed.Add($who)
        if ($r.gave) { $gave++ }
        if ($door.double) { $doubleForced++; if ($r.gave) { $doubleGave++ } else { $double.Enqueue($door) } }
    }
    Assert-That ($forced -ge 1) "suspects force locked doors ($forced)"
    Assert-That ($forced -ge 1 -and $gave -ge [Math]::Max(1, $forced - 2)) "... and they give ($gave of $forced)"
    if ($doors | Where-Object { $_.double }) {
        Assert-That ($doubleGave -ge 1) "a locked double door gives ($doubleGave of $doubleForced)"
    }
    else { Write-Host '  no double door found here' }

    Set-Setting 'Breach' 'Kick' 'none'
    Set-Setting 'Breach' 'Shotgun' 'none'
    $held = 0; $wrong = 0; $n = 0
    # The doors somebody has already come to, then the rest.
    foreach ($door in @($reached) + @($doors)) {
        if ($held -ge 2 -or $n -ge 16 -or -not $pushed.Count) { break }
        $r = Hear-Locked $pushed[$n % $pushed.Count] $door
        if (-not $r) { continue }
        $n++
        if ($r.forced -or $r.gave) { $wrong++ }
        elseif ($r.entry -eq 'hold') { $held++ }
    }
    Assert-That ($held -ge 1 -and $wrong -eq 0) "nobody listed, they hold at it ($held held, $wrong got through)"

    $faults = @(Get-Lines 0 'FAULT in ').Count
    Assert-That ($faults -eq 0) "no fault logged ($faults)"
}
catch {
    Assert-That $false "the run stopped: $($_.Exception.Message)"
    Write-Host $_.ScriptStackTrace
}
finally {
    try { Write-Host "log: $(Save-SessionLog $out)" }
    catch { Write-Host "log not saved: $($_.Exception.Message)" }
    Stop-GameTest
}

if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
