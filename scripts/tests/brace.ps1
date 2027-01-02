# Suspects bracing for someone heard running ([Features] Brace), and the trigger pulled for one
# who has not fired once the enemy is in view, in one mission. The player, behind a shut door
# from a suspect:
#   - going past at 240 cm/s, a jog with the gun on aim, nobody braces;
#   - at 420, which counts as the fastest jog there is (at low ready), the suspect braces: holding
#     where they stand, gun up;
#   - then coming into their sight, they fire.
# Every one braces and may dither for no time here (the chances and times are unit tested), and
# the difficulty is HARD. Exit 1 on any failure. About four minutes. A suspect who has already
# seen the player, or is more than 6 m off when the run past the door starts, rightly does not
# brace, so only some of those tried do.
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

# The player along the far side of the door at $Speed, from $From, for a second. Returns how
# far they got, cm: a wall or furniture can be in the way.
function Move-Player($From, $Along, [int]$Speed) {
    [void](Stage "teleport who=player pos=$(Join-Point $From)")
    Start-Sleep -Milliseconds 500
    $began = Point (Fields 'state who=player').pos
    [void](Stage "motion who=player mode=walk speed=$Speed to=$(Join-Point $Along)")
    Start-Sleep -Milliseconds 1000
    [void](Stage 'motion who=player mode=stop')
    Start-Sleep -Milliseconds 200
    return [int](Gap $began (Point (Fields 'state who=player').pos))
}

$short = ($Map -split '\?')[0] -replace '^RoN_|_BarricadedSuspects_Core$', ''
$out = Join-Path $repo ("out\tests\brace-$short-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Ambush' = 0; 'Features/Brace' = 1
        'resolve/gun_seconds' = 600; 'Mod/DefianceLevel' = 'hard'
        'brace/chance' = '1,1,1'; 'brace/quiet_seconds' = 2; 'brace/hold_seconds' = 20
        'trigger/longest_seconds' = '0,0,0' }
    Open-Mission $Map
    [void](Stage 'god on=1')
    $count = Initialize-Cast
    Assert-That ($count -ge 1) "there are suspects to stage with ($count)"

    $tried = 0; $walkBraced = 0; $braced = 0; $sprung = 0; $fired = 0; $pressed = 0; $slowest = 0.0
    foreach ($id in @($script:castInPlay)) {
        if ($tried -ge 8) { break }
        $state = Fields "state who=$id"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        $at = Point $state.pos
        # A shut door of their room with its far side near enough to be heard through it.
        $door = $null
        foreach ($item in (Stage "rooms who=$id").Items) {
            $way = ConvertFrom-StageText $item
            if ([int]$way.door -lt 0 -or $way.open -ne '0') { continue }
            $beyond = Point $way.beyond
            if ((Gap $at $beyond) -lt 550 -and [math]::Abs($at[2] - $beyond[2]) -lt 150) { $door = $way; break }
        }
        if (-not $door) { continue }
        $beyond = Point $door.beyond; $mine = Point $door.mine
        $dx = $mine[0] - $beyond[0]; $dy = $mine[1] - $beyond[1]
        $long = [math]::Max(1.0, [math]::Sqrt($dx * $dx + $dy * $dy))
        $along = @(($beyond[0] - $dy / $long * 250), ($beyond[1] + $dx / $long * 250), $beyond[2])
        Start-Sleep -Seconds 3   # quiet: what they hear next is a new time
        if ((Get-Ambush $id).phase -ne '0') { continue }
        $tried++
        $mark = Get-LogMark

        $walked = Move-Player $beyond $along 240
        Start-Sleep -Milliseconds 500
        $a = Get-Ambush $id
        if ($a.brace -eq '1') { $walkBraced++ }

        Start-Sleep -Seconds 3
        $ran = Move-Player $beyond $along 420
        $a = Get-Ambush $id
        Write-Host "  suspect $id, $([int](Gap $at $beyond)) cm off behind door $($door.door): walked $walked cm, then ran $ran cm: phase $($a.phase) brace $($a.brace)"
        if ($a.brace -ne '1' -or $a.phase -ne '4') {
            foreach ($line in @(Get-Lines $mark '\] ambush')) { Write-Host "    $($line -replace '^.*?\] ', '')" }
            continue
        }
        $braced++
        Start-Sleep -Seconds 2   # the gun comes up
        Assert-That ((Fields "mind who=$id").aiming -eq '1') "suspect $id, braced, has the gun up"
        $a = Get-Ambush $id
        $off = [double]$a.off
        # Sprung already, it saw the player through the way before being shown: nothing waits.
        if ($a.phase -eq '4') {
            Assert-That ($off -ge 0 -and $off -le 25) "suspect $id, braced, has it on the way in ($off deg off; body $($a.body), view $($a.view), focus $($a.focus))"
        }

        # Into their sight, on the line to what they watch.
        $a = Get-Ambush $id
        $watch = Point $a.watch
        $now = Point (Fields "state who=$id").pos
        $dx = $watch[0] - $now[0]; $dy = $watch[1] - $now[1]
        $long = [math]::Max(1.0, [math]::Sqrt($dx * $dx + $dy * $dy))
        $near = [math]::Min(350.0, $long * 0.8)
        $inView = @(($now[0] + $dx / $long * $near), ($now[1] + $dy / $long * $near), ($now[2] - 4))
        $before = [int](Fields "state who=$id").fired
        [void](Stage "teleport who=player nav=1 pos=$(Join-Point $inView)")
        $since = Get-Date; $seen = $false; $shot = $null; $press = $false
        while (((Get-Date) - $since).TotalSeconds -lt 6 -and $null -eq $shot) {
            $a = Get-Ambush $id
            if ($a.phase -eq '5') { $seen = $true }
            if ($a.pressed -eq '1') { $press = $true }
            if ([int](Fields "state who=$id").fired -gt $before) { $shot = ((Get-Date) - $since).TotalSeconds }
            Start-Sleep -Milliseconds 200
        }
        if ($seen) { $sprung++ }
        if ($press) { $pressed++ }
        if ($null -ne $shot) { $fired++; $slowest = [math]::Max($slowest, $shot) }
        Write-Host ('    shown to them: seen {0}, trigger pulled for them {1}, fired {2}' -f $seen, $press,
            $(if ($null -eq $shot) { 'no' } else { 'after {0:0.0} s' -f $shot }))
        if ($null -eq $shot) {
            $a = Get-Ambush $id
            Write-Host "    the trigger's last word: $($a.said) ($($a.ago) s ago), gun $($a.off) deg off what they watch"
        }
        foreach ($line in @(Get-Lines $mark '\] (ambush|late shot)')) { Write-Host "    $($line -replace '^.*?\] ', '')" }
        [void](Stage "teleport who=player pos=$(Join-Point $beyond)")
        Remove-Suspect $id
    }

    Assert-That ($tried -ge 1) "some suspect has a shut door near to be run past ($tried)"
    Assert-That ($walkBraced -eq 0) "walking braces nobody ($walkBraced of $tried)"
    Assert-That ($braced -ge 1) "running braces them ($braced of $tried)"
    if ($braced) {
        Assert-That ($sprung -eq $braced) "those braced see the player come ($sprung of $braced)"
        Assert-That ($fired -eq $sprung) "and fires ($fired of $sprung)"
        Assert-That ($slowest -le 3.0) ('soon after seeing them (the slowest after {0:0.0} s)' -f $slowest)
        Assert-That ($pressed -ge 1) "the trigger was pulled for at least one of them ($pressed)"
    }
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
