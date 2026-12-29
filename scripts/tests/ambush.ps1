# Suspects lying in wait for a fight they have heard ([Features] Ambush), with the game's own
# gunfire and flashbang, in one mission (-Map: run it on several whose layouts differ): the
# player fires a few rounds where one suspect stood, and a flashbang goes off there.
#   - nobody has set out before a noise;
#   - others who hear it go and hold a place off a doorway or passageway on their own floor,
#     with the gun up on it, out of most of the sight of whoever comes through;
#   - those too far off for the game to walk (asleep) are put in place out of anyone's sight;
#   - coming through that way, the player is taken on;
#   - with Ambush=0 nobody goes.
# The chance to go is set to 1 and the wait to a second or two, so that one launch says
# something; the chance itself is unit tested. Exit 1 on any failure. About four minutes.
param([string]$Map = 'RoN_Tower_BarricadedSuspects_Core')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-Ambush([int]$Id) { Fields "ambush who=$Id" }
# A few rounds, then a flashbang: the player's own weapon is suppressed and carries 15 m, so
# the flashbang is what the rest of the level hears.
function Make-Trouble([double[]]$At) {
    foreach ($n in 1..3) { [void](Stage 'trigger secs=0.2' 30); Start-Sleep -Milliseconds 700 }
    [void](Stage 'give who=player item=Grenade_Flashbang_V2')
    Assert-That (Stage "bang who=player pos=$(Join-Point $At)").Ok 'a flashbang goes off where the shots were'
}

$short = ($Map -split '\?')[0] -replace '^RoN_|_BarricadedSuspects_Core$', ''   # without ?game=coop
$out = Join-Path $repo ("out\tests\ambush-$short-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Ambush' = 1; 'Features/Tactics' = 1
        'Features/SurpriseSurrender' = 0; 'ambush/join_chance' = '1,1,1,1,1'; 'ambush/delay_max_seconds' = 2
        'ambush/quiet_seconds' = 8 }
    Open-Mission $Map
    [void](Stage 'god on=1')
    $count = Initialize-Cast
    Assert-That ($count -ge 3) "there are suspects to stage with ($count)"
    $ids = @($script:castInPlay)

    # (The game's own screams and shouts may have started something already.)
    $early = @($ids | Where-Object { (Get-Ambush $_).phase -ne '0' }).Count
    $told = @(Get-Lines 0 '\] ambush .*: hears ').Count
    Assert-That ($early -eq 0 -or $told -gt 0) "nobody is setting up with nothing heard ($early at it, $told had heard)"

    # The shots come from where the suspect with the most others within earshot stands, and
    # that one is taken out of it: the others only hear.
    $at = @{}
    foreach ($id in $ids) { $at[$id] = Point (Fields "state who=$id").pos }
    $first = $ids | Sort-Object -Descending {
        $mine = $_
        @($ids | Where-Object { $_ -ne $mine -and (Gap $at[$_] $at[$mine]) -gt 900 -and (Gap $at[$_] $at[$mine]) -lt 3500 }).Count
    } | Select-Object -First 1
    $from = $at[$first]
    # Those the game holds still when the player stands where the shots come from.
    $far = @{}
    foreach ($id in $ids) { if ($id -ne $first -and (Gap $at[$id] $from) -gt 2500) { $far[$id] = $true } }
    Remove-Suspect $first
    $ids = @($ids | Where-Object { $_ -ne $first })
    [void](Stage "teleport who=player pos=$(Join-Point $from)")
    Start-Sleep -Seconds 2   # the game wakes those the player is near
    $mark = Get-LogMark
    Make-Trouble $from

    # Somewhere a suspect has settled, or nobody is going to.
    $holding = @{}
    $seen = @{}
    $until = (Get-Date).AddSeconds(45)
    while ((Get-Date) -lt $until) {
        $going = 0
        foreach ($id in $ids) {
            $a = Get-Ambush $id
            if ($a.phase -ne '0') { $seen[$id] = [int]$a.phase }
            if ($a.phase -eq '4') { $holding[$id] = $a } else { $holding.Remove($id) }
            if ($a.phase -match '^[123]$') { $going++ }
        }
        if ($holding.Count -ge 2 -and -not $going) { break }
        Start-Sleep -Seconds 2
    }
    # The game leaves the pose of one off screen as it was, gun and all: what a player would
    # see of them is measured with their pose kept up.
    foreach ($id in @($holding.Keys)) { [void](Stage "pose who=$id") }
    Start-Sleep -Seconds 3   # the gun comes up
    foreach ($line in @(Get-Lines $mark '\] ambush')) { Write-Host "  $($line -replace '^.*?\] ', '')" }
    Assert-That ($seen.Count -ge 1) "some who heard it set out ($($seen.Count) of $($ids.Count))"
    Assert-That ($holding.Count -ge 1) "some take up a place ($($holding.Count))"
    $farSet = @($seen.Keys | Where-Object { $far[$_] }).Count
    $farHeld = @($holding.Keys | Where-Object { $far[$_] }).Count
    Write-Host "  of those over 25 m off: $($far.Count) there, $farSet set out, $farHeld in place"
    if ($farSet) { Assert-That ($farHeld -ge 1) "one too far off for the game to walk is in place too ($farHeld of $farSet)" }

    $checked = [System.Collections.Generic.List[object]]::new()
    $doorWays = 0; $openWays = 0; $floors = @{}
    foreach ($id in @($holding.Keys)) {
        $a = Get-Ambush $id
        if ($a.phase -ne '4') { continue }   # moved on since
        $state = Fields "state who=$id"
        $mind = Fields "mind who=$id"
        $watch = Point $a.watch
        $spot = Point $a.spot
        $gap = Gap (Point $state.pos) $watch
        if ([int]$a.doorid -ge 0) { $doorWays++ } else { $openWays++ }
        $floors[[int][math]::Round($spot[2] / 300.0)] = $true
        # Posed: the game animates them (seen by the player), or the mod does (within 20 m).
        $awake = (Fields "status who=$id").relevant -eq '1' -and (Gap (Point $state.pos) (Point (Fields 'state who=player').pos)) -lt 1900
        # One just woken is still turning onto it.
        for ($n = 0; $awake -and $n -lt 8 -and ([double]$a.off -lt 0 -or [double]$a.off -gt 25); $n++) {
            Start-Sleep -Milliseconds 500
            $a = Get-Ambush $id
            $mind = Fields "mind who=$id"
        }
        Write-Host ("  suspect {0}: {1:0} cm from the {2} it watches, muzzle {3} deg off, shows {4}, aiming {5}, floor height {6:0}, {7}, aware {8}" -f `
            $id, $gap, $(if ([int]$a.doorid -ge 0) { 'door' } else { 'passageway' }), $a.off, $a.shown, $mind.aiming, $spot[2],
            $(if ($awake) { 'awake' } else { 'asleep' }), $a.aware)
        if ($awake -and [double]$a.off -gt 25) {
            Write-Host "    looks $($a.focus) deg off it (at $($a.look), watches $($a.watch), player at $(Join-Point $from)), placing $($a.place); $((Stage "doing who=$id").Message)"
            Write-Host "    $((Stage "status who=$id").Message); from the muzzle: $((Stage "cover who=$id at=$($a.watch)").Message)"
        }
        # The game poses nobody it holds still: their gun is checked when they are woken below.
        if ($awake) {
            Write-Host "    $((Stage "status who=$id").Message -replace '^.*(pitch=\S+).*(anim=\S+).*$', '$1 $2') off=$($a.off)"
            Assert-That ($mind.aiming -eq '1') "suspect $id has the gun up"
            Assert-That ([double]$a.off -ge 0 -and [double]$a.off -le 25) "suspect $id has it on the way in ($($a.off) deg off)"
        }
        Assert-That ($gap -ge 150 -and $gap -le 1300) "suspect $id stands back from it ($([int]$gap) cm)"
        Assert-That ([double]$a.shown -le 0.75) "suspect $id is not stood in the open to it (shows $($a.shown))"
        Assert-That ([math]::Abs($watch[2] - 100 - $spot[2]) -le 130) "suspect $id waits on the floor it watches"
        $checked.Add([pscustomobject]@{ id = $id; watch = $watch; mid = Point $a.mid; door = [int]$a.doorid
                far = [bool]$far[$id]; asleep = -not $awake })
    }
    Write-Host "  watched: $doorWays doors, $openWays passageways, on $($floors.Count) floor levels"

    # Those put in place while the game held them still: come near, behind their shut door,
    # and the game poses them again.
    $woken = 0
    $sleepers = @($checked | Where-Object { $_.asleep -and $_.door -ge 0 })
    foreach ($one in $sleepers) {
        if ($woken -ge 3) { break }
        if ((Get-Ambush $one.id).phase -ne '4') { continue }
        $dx = $one.mid[0] - $one.watch[0]; $dy = $one.mid[1] - $one.watch[1]
        $long = [math]::Max(1.0, [math]::Sqrt($dx * $dx + $dy * $dy))
        [void](Stage "door id=$($one.door) action=close")
        $awake = $false
        # Nearer when there is no floor that far beyond the door, or it wakes nobody from there.
        foreach ($back in 400, 250, 150) {
            $beyond = @(($one.mid[0] + $dx / $long * $back), ($one.mid[1] + $dy / $long * $back), ($one.watch[2] - 4))
            if (-not (Stage "teleport who=player nav=1 pos=$(Join-Point $beyond)").Ok) { continue }
            $until = (Get-Date).AddSeconds(7)
            do {
                Start-Sleep -Milliseconds 500
                $a = Get-Ambush $one.id
                $awake = (Fields "status who=$($one.id)").relevant -eq '1'
            } while ((Get-Date) -lt $until -and $a.phase -eq '4' -and
                (-not $awake -or [double]$a.off -lt 0 -or [double]$a.off -gt 25))
            if ($awake -or $a.phase -ne '4') { break }
        }
        if ($a.phase -ne '4' -or -not $awake) {   # saw the player, or not woken from there
            Write-Host "  suspect $($one.id): not checked (phase $($a.phase), awake $awake)"
            continue
        }
        $woken++
        Write-Host "    $((Stage "status who=$($one.id)").Message -replace '^.*(pitch=\S+).*(anim=\S+).*$', '$1 $2')"
        Write-Host "  suspect $($one.id), woken: muzzle $($a.off) deg off, aware $($a.aware), holding $($a.held)"
        if ([double]$a.off -gt 25 -or [double]$a.off -lt 0) {
            Write-Host "    looks $($a.focus) deg off it (at $($a.look), watches $($a.watch)), placing $($a.place); $((Stage "doing who=$($one.id)").Message)"
            Write-Host "    $((Stage "status who=$($one.id)").Message)"
        }
        Assert-That ((Fields "mind who=$($one.id)").aiming -eq '1') "suspect $($one.id), woken, has the gun up"
        Assert-That ([double]$a.off -ge 0 -and [double]$a.off -le 25) "suspect $($one.id), woken, has it on the way in ($($a.off) deg off)"
    }
    if ($sleepers.Count) { Assert-That ($woken -ge 1) "some put in place far off are woken and looked at ($woken)" }

    # Through their way: just inside it, where someone coming in would be. Several of them, and
    # where each gun points once the player is in sight.
    $took = $false; $walked = 0; $raised = 0
    foreach ($one in @($checked | Sort-Object { -not $_.far })) {   # the far ones first
        if ($walked -ge 5) { break }
        if ((Get-Ambush $one.id).phase -ne '4') { continue }
        $dx = $one.watch[0] - $one.mid[0]; $dy = $one.watch[1] - $one.mid[1]
        $long = [math]::Max(1.0, [math]::Sqrt($dx * $dx + $dy * $dy))
        $inside = @(($one.mid[0] + $dx / $long * 60), ($one.mid[1] + $dy / $long * 60), ($one.watch[2] - 4))
        if ($one.door -ge 0) {
            [void](Stage "door id=$($one.door) action=unlock")
            [void](Stage "door id=$($one.door) action=open")
        }
        $firedBefore = [int](Fields "state who=$($one.id)").fired
        [void](Stage "teleport who=player pos=$(Join-Point $inside)")
        $sprung = $false; $fired = $false; $since = $null; $gun = @()
        $until = (Get-Date).AddSeconds(8)
        while ((Get-Date) -lt $until -and -not ($sprung -and $fired -and ((Get-Date) - $since).TotalSeconds -gt 3)) {
            if (-not $sprung -and (Get-Ambush $one.id).phase -eq '5') { $sprung = $true; $since = Get-Date }
            if ([int](Fields "state who=$($one.id)").fired -gt $firedBefore) { $fired = $true }
            if ($sprung) {
                $s = Fields "status who=$($one.id) at=player"
                $gun += '{0:0.0}s {1} deg (pitch {2})' -f ((Get-Date) - $since).TotalSeconds, $s.gunoff, $s.pitch
            }
            Start-Sleep -Milliseconds 400
        }
        Write-Host "  walked in on suspect $($one.id)$(if ($one.far) { ' (was far off)' }): sprung $sprung, fired $fired"
        if ($sprung -and -not $fired) {
            $a = Get-Ambush $one.id
            Write-Host "    the trigger's last word: $($a.said) ($($a.ago) s ago), pulled for them $($a.pressed)"
        }
        if ($gun.Count) {
            Write-Host "    gun off the player: $($gun -join '; ')"
            $walked++
            $best = @($gun | ForEach-Object { [double]($_ -replace '^\S+ (-?\d+) deg.*$', '$1') } | Where-Object { $_ -ge 0 } |
                    Sort-Object | Select-Object -First 1)
            if ($best.Count -and $best[0] -le 25) { $raised++ }
        }
        if ($sprung -or $fired) { $took = $true }
        [void](Stage "teleport who=player pos=$(Join-Point $from)")
        Start-Sleep -Seconds 1
    }
    if ($walked) { Assert-That ($raised -eq $walked) "with the player in sight the gun comes onto them ($raised of $walked)" }
    else { Write-Host '  nobody who noticed the player could be watched' }
    Assert-That $took 'coming through the way they watch, the player is taken on'

    Set-Setting 'Features' 'Ambush' 0
    Start-Sleep -Seconds 10   # quiet long enough for a new episode
    [void](Stage "teleport who=player pos=$(Join-Point $from)")
    Make-Trouble $from
    Start-Sleep -Seconds 8
    $off = @($ids | Where-Object { (Get-Ambush $_).phase -ne '0' }).Count
    Assert-That ($off -eq 0) "with Ambush=0 nobody sets up ($off)"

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
