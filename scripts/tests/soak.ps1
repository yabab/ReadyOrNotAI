# A mission played by script with everything on: the squad moved from suspect to suspect, with
# shouts, shots, kicked doors and flashbangs. It asks only whether anything breaks: a fault, a
# crash, a frame cost out of hand, walks that are asked for and never happen. How the game
# feels is not something a script can tell.
#
#   soak.ps1                                              the Valley, and the Tower (Lily Order)
#   soak.ps1 -Minutes 10 -Map RoN_Tower_BarricadedSuspects_Core
#   soak.ps1 -Analyze <neoai.log>                         the figures of a kept log, no game
param(
    [string[]]$Map = @('RoN_Valley_BarricadedSuspects_Core', 'RoN_Tower_BarricadedSuspects_Core'),
    [double]$Minutes = 6,
    [string]$Analyze
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-Everyone {
    @((Send-Stage 'list').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) })
}
# One figure over the mission, from the mod's half-minute summaries. The tactics line counts
# from the start of the level; the others count the half minute only.
function Get-Total($Log, [string]$Line, [string]$Figure) {
    $sum = 0; $last = 0
    foreach ($found in $Log -match "\] ${Line}: ") {
        if ($found -match "(\d+) $Figure") { $last = [int]$Matches[1]; $sum += $last }
    }
    if ($Line -eq 'tactics') { return $last }
    return $sum
}

# What a log says of the run.
function Test-Log($log) {
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $faults | Select-Object -First 5 | ForEach-Object { Write-Host "     $_" }

    $cost = @($log | Where-Object { $_ -match 'cost over \d+ frames: NeoAI ([\d.]+) ms a frame \(worst ([\d.]+)' } |
        ForEach-Object { [void]($_ -match 'NeoAI ([\d.]+) ms a frame \(worst ([\d.]+)')
            [pscustomobject]@{ mean = [double]$Matches[1]; worst = [double]$Matches[2] } })
    if ($cost.Count) {
        $mean = ($cost | Measure-Object mean -Maximum).Maximum
        $worst = ($cost | Measure-Object worst -Maximum).Maximum
        Assert-That ($mean -lt 2.0) "cost: up to $mean ms a frame on average in any 30 s, worst frame $worst ms"
    }
    else { Assert-That $false 'the mod reported its frame cost' }

    Write-Host ("info tactics: {0} advanced, {1} went round, {2} gave ground, {3} doors, {4} kicked, {5} flashed; throws {6}, away {7}, lost {8}" -f
        (Get-Total $log 'tactics' 'advanced'), (Get-Total $log 'tactics' 'went round'),
        (Get-Total $log 'tactics' 'gave ground'), (Get-Total $log 'tactics' 'doors'),
        (Get-Total $log 'tactics' 'kicked'), (Get-Total $log 'tactics' 'flashed'),
        (Get-Total $log 'tactics' 'throws'), (Get-Total $log 'tactics' 'away'), (Get-Total $log 'tactics' 'lost'))
    Write-Host ("info civilians: {0} froze, {1} cowered, {2} hid, {3} fled, {4} times nowhere to go, {5} gave up" -f
        (Get-Total $log 'civilians' 'froze'), (Get-Total $log 'civilians' 'cowered'),
        (Get-Total $log 'civilians' 'hid'), (Get-Total $log 'civilians' 'fled'),
        (Get-Total $log 'civilians' 'times nowhere to go'), (Get-Total $log 'civilians' 'gave up'))
    Write-Host ("info movement: {0} stepped aside, {1} out of doorways, {2} waits for a line of fire" -f
        (Get-Total $log 'movement' 'stepped aside'), (Get-Total $log 'movement' 'out of doorways'),
        (Get-Total $log 'movement' 'waits for a line of fire'))
    $walks = @($log -match 'civilian \S+: told to move').Count
    $stuck = @($log -match 'civilian \S+: not moving').Count
    $asleep = @($log -match 'civilian \S+: not moving: .*awake 0').Count
    Write-Host "info civilian walks asked for $walks, found standing still $stuck ($asleep of them asleep)"

    # A suspect who is asked again and again to walk somewhere they cannot get to.
    $failed = @($log | Where-Object { $_ -match 'TACTICS (\S+): gives up going: cannot get' } |
        ForEach-Object { if ($_ -match 'TACTICS (\S+): gives up') { $Matches[1] } } | Group-Object)
    $most = if ($failed.Count) { ($failed | Measure-Object Count -Maximum).Maximum } else { 0 }
    $total = if ($failed.Count) { ($failed | Measure-Object Count -Sum).Sum } else { 0 }
    Assert-That ($most -le 8) "no suspect keeps walking into the same trouble: $total walks given up by $($failed.Count) suspects, at most $most by one"
    @($log -match 'tactics: walk failed ') | Select-Object -First 6 | ForEach-Object { Write-Host "     $_" }
}

if ($Analyze) {
    Test-Log ([System.Collections.Generic.List[string]](Get-Content -LiteralPath $Analyze))
    if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the soak checks"; exit 1 }
    Write-Host 'PASS'
    exit 0
}

foreach ($mission in $Map) {
    Write-Host "---- $mission"
    $began = Get-Date
    try {
        Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/CoverFire' = 1; 'Features/Tactics' = 1
            'Features/Throwables' = 1; 'Features/Movement' = 1; 'Features/Yield' = 1
            'Features/CrouchUnderFire' = 1; 'Features/Civilians' = 1; 'Features/Company' = 1
            'Features/Defiance' = 1 }
        Open-Mission $mission
        [void](Stage 'god on=1')
        $all = Get-Everyone
        $suspects = @($all | Where-Object { $_.role -eq 'suspect' })
        $carrying = @($suspects | Where-Object { $_.carries -ne '-' })
        Write-Host ("info {0} suspects, {1} civilians, {2} SWAT; suspects with grenades or launchers: {3}" -f
            $suspects.Count, @($all | Where-Object { $_.role -eq 'civilian' }).Count,
            @($all | Where-Object { $_.role -eq 'swat' }).Count, $carrying.Count)
        $carrying | ForEach-Object { Write-Host "     $($_.archetype) $($_.id): $($_.carries)" }
        [void](Stage 'navsample count=600 radius=7000' 120)

        $seen = @{}
        $slowest = $null
        $until = (Get-Date).AddMinutes($Minutes)
        $stop = 0
        while ((Get-Date) -lt $until -and (Test-GameAlive)) {
            $stop++
            $all = Get-Everyone
            $alive = @($all | Where-Object { $_.down -eq '0' -and ($_.role -eq 'suspect' -or $_.role -eq 'civilian') })
            if (-not $alive.Count) { break }
            # Whoever has been visited least, suspects four to a civilian; those who carry something first.
            $role = if ($stop % 5 -eq 0) { 'civilian' } else { 'suspect' }
            $pool = @($alive | Where-Object { $_.role -eq $role })
            if (-not $pool.Count) { $pool = $alive }
            $next = $pool | Sort-Object { [int]$seen[$_.id] }, { $_.carries -eq '-' }, { [int]$_.id } |
                Select-Object -First 1
            $seen[$next.id] = 1 + [int]$seen[$next.id]
            $placed = Stage "place shooter=player target=$($next.id) dist=800 covermin=0.3 seed=$stop" 120
            if (-not $placed.Ok) { [void](Stage "hide who=player from=$($next.id) min=400 max=900" 120) }
            # The squad catches up on every other stop, and walks on the others.
            if ($stop % 2 -eq 0) {
                $me = Point (Fields 'state who=player').pos
                $offset = 0
                foreach ($officer in $all | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' }) {
                    $offset += 90
                    [void](Stage "teleport who=$($officer.id) pos=$(Join-Point @(($me[0] - $offset), ($me[1] + 60), $me[2])) nav=1")
                }
            }
            [void](Stage "face who=player at=$($next.id)")
            Start-Sleep -Seconds 3
            [void](Stage 'yell who=player')
            if ($stop % 3 -eq 0) { [void](Stage 'trigger secs=0.3' 30) }
            if ($stop % 4 -eq 0) {
                $door = @((Stage 'doors near=player range=1500').Items | ForEach-Object {
                        [pscustomobject](ConvertFrom-StageText $_) } |
                        Where-Object { $_.open -eq '0' } | Sort-Object { [double]$_.dist }) | Select-Object -First 1
                if ($door) { [void](Stage "door id=$($door.id) who=player action=kick") }
            }
            if ($stop % 6 -eq 0) {
                $at = (Fields "state who=$($next.id)").pos
                if ($at) { [void](Stage "bang who=player pos=$at") }
            }
            Start-Sleep -Seconds 7
            if ($stop % 5 -eq 0) {
                $slow = Get-Slow
                if ($slow) { $slowest = $slow }
            }
        }
        Assert-That (Test-GameAlive) "the game is still running after $stop stops"
        if (Test-GameAlive) {
            Start-Sleep -Seconds 31   # the mod's last summaries
            $all = Get-Everyone
            Write-Host ("info left standing: {0} suspects, {1} civilians, {2} SWAT" -f
                @($all | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' }).Count,
                @($all | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' }).Count,
                @($all | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' }).Count)
        }
        Test-Log (Get-SessionLog)
        $dumps = @(Get-ChildItem "$env:LOCALAPPDATA\ReadyOrNot\Saved\Crashes" -ErrorAction SilentlyContinue |
            Where-Object { $_.CreationTime -gt $began })
        Assert-That ($dumps.Count -eq 0) "no crash reports ($($dumps.Count))"
        if ($slowest) { Write-Host "info $slowest" }
        Write-Host "log: $((Get-TestPaths).Log)"
    }
    finally {
        $out = Join-Path $repo ('out\tests\soak-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
        New-Item -ItemType Directory -Force $out | Out-Null
        Copy-Item -LiteralPath (Get-TestPaths).Log (Join-Path $out 'neoai.log') -ErrorAction SilentlyContinue
        Write-Host "kept: $out"
        Stop-GameTest
    }
}
if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the soak checks"; exit 1 }
Write-Host 'PASS'
