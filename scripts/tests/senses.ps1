# Do the AI act on what they have seen and heard, and do they still fight?
#
# Stages, in one mission:
#   - SWAT fight an armed suspect put in front of them;
#   - suspects the player appears in front of, with [Features] Senses alternately on and off:
#     tracking must not be slower, and shots are fired;
#   - suspects the player then slips away from: no tracking through walls, and the game's
#     "last known position" stays where the player was seen (off: it follows the truth);
#   - an investigator told whom they are after must not be left walking to the truth;
#   - a gunshot is remembered where it sounded from, not exactly;
#   - switching Senses off gives back every target it had withheld;
#   - menu -> mission again: it all still runs, and SWAT carry out an arrest order. (That is
#     done last, with everyone else gone, so that it is the order that is tried and not the
#     officer's luck in a fire fight.)
# Exit 1 on any failure. About eight minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-State($Who) { ConvertFrom-StageText (Send-Stage "state who=$Who").Message }
function Get-Belief($Who, $About = 'player') { ConvertFrom-StageText (Send-Stage "beliefs who=$Who about=$About").Message }
function Get-Gap([string]$A, [string]$B) {
    $x = $A -split ','; $y = $B -split ','
    [math]::Round([math]::Sqrt([math]::Pow([double]$x[0] - [double]$y[0], 2) +
            [math]::Pow([double]$x[1] - [double]$y[1], 2)))
}
function Get-Median([double[]]$Values) {
    if (-not $Values) { return -1 }
    $sorted = @($Values | Sort-Object)
    $sorted[[int][math]::Floor(($sorted.Count - 1) / 2)]
}
function Set-Feature($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5   # the mod re-reads the ini every couple of seconds
}
# The player waits out of sight of $Id, then steps into a spot in front of them.
function Invoke-Appear($Id, [int]$Seed, [double]$Timeout = 3.5) {
    $placed = Send-Stage "place shooter=$Id target=player dist=700 covermin=0.95 seed=$Seed apart=1" -AllowFail -Seconds 120
    if (-not $placed.Ok) { return $null }
    $at = (ConvertFrom-StageText $placed.Message).at
    Start-Sleep -Seconds 2
    $reacted = Send-Stage "react who=$Id target=player at=$at timeout=$Timeout" -Seconds 30 -AllowFail
    if (-not $reacted.Ok) { return $null }   # killed in the meantime
    $result = ConvertFrom-StageText $reacted.Message
    $result['at'] = $at
    return $result
}

$out = Join-Path $repo ('out\tests\senses-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/SensesLog' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0
        'Features/Search' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $swat = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            ForEach-Object { [int]$_.id })
    $civilians = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.ai -eq '1' -and $_.down -eq '0' })
    Assert-That ($swat.Count -ge 2 -and $suspects.Count -ge 14 -and $civilians.Count -ge 1) `
        "characters to use ($($swat.Count) SWAT, $($suspects.Count) armed suspects, $($civilians.Count) civilians)"
    $points = Send-Stage 'navsample count=600 radius=7000' -Seconds 120
    Write-Host $points.Message

    # ---- SWAT still fight --------------------------------------------------------------
    # An officer and an armed suspect put face to face. The game's rules of engagement can
    # leave both holding their fire, so a second pair may try. The officer takes them on if
    # they are seen aiming at the suspect, fire, or get a surrender: a quick fight can be over
    # before anyone can be caught aiming.
    $taken = 0; $engaged = $false; $fought = $false
    foreach ($pair in 0, 1) {
        $officer = $swat[$pair].id
        $enemy = $suspects[$pair]; $taken++
        $shotsBefore = [int](Get-State $officer).fired
        $placed = Send-Stage "place shooter=$officer target=$enemy dist=700 covermin=0.95 seed=$(5 + $pair)" -AllowFail -Seconds 120
        [void](Send-Stage 'release')
        [void](Send-Stage "face who=$officer at=$enemy")
        [void](Send-Stage "face who=$enemy at=$officer")
        foreach ($i in 1..15) {
            Start-Sleep -Seconds 1.5
            $aiming = (Get-Belief $officer $enemy).tracked -eq "$enemy"
            $them = Get-State $enemy
            $mine = [int](Get-State $officer).fired -gt $shotsBefore
            if ($aiming -or $mine -or $them.compliant -eq '1') { $engaged = $true }
            if ($mine -or [int]$them.fired -gt 0 -or $them.compliant -eq '1' -or $them.down -eq '1') {
                $fought = $true; break
            }
        }
        if ($engaged -and $fought) { break }
    }
    Assert-That $engaged 'SWAT take on an armed suspect put in front of them'
    Assert-That $fought 'and it comes to shots or a surrender'

    # ---- everyone else goes: from here each suspect is used once ----------------------
    $listeners = @($civilians | Select-Object -First 4 | ForEach-Object { [int]$_.id })
    $pool = [System.Collections.Generic.List[int]]($suspects | Select-Object -Skip $taken)
    $queue = [System.Collections.Generic.Queue[int]]($pool)
    function Remove-FromPlay($Id) {
        [void]$pool.Remove($Id)
        [void](Send-Stage "park keep=$((@($pool) + $listeners) -join ',')")
    }
    [void](Send-Stage "park keep=$((@($pool) + $listeners) -join ',')")

    # ---- an investigator who knows whom they are after ---------------------------------
    # The game walks such a one to where that character really is. Not every suspect takes
    # up a noise, so several get the chance, each in turn going to the back of the queue.
    # The control (0) first, on suspects who have not yet been through the other case.
    foreach ($on in 0, 1) {
        Set-Feature 'Features' 'Senses' $on
        $tested = $false
        foreach ($attempt in 1..14) {
            if (-not $queue.Count -or $tested) { break }
            $id = $queue.Peek()
            # Shot since they were queued (the officers fight on): no such one to ask about.
            if (-not (Send-Stage "beliefs who=$id about=player" -AllowFail).Ok) { [void]$queue.Dequeue(); continue }
            $hidden = Send-Stage "hide who=player from=$id min=400 max=900" -AllowFail
            if ($hidden.Ok) {
                Start-Sleep -Seconds 1
                [void](Send-Stage 'noise who=player tag=Gunshot loud=2.5')
                $investigating = $false
                foreach ($i in 1..10) {
                    Start-Sleep -Milliseconds 300
                    if ((Get-Belief $id).investigating -eq '1') { $investigating = $true; break }
                }
                if ($investigating) {
                    $named = Send-Stage "quarry who=$id target=player" -AllowFail
                    Start-Sleep -Seconds 1
                    $b = Get-Belief $id
                    # One who has since given the investigation up has nothing left to judge.
                    if ($named.Ok -and $b.investigating -eq '1' -and [double]$b.sightAge -ne 0 -and
                        ([double]$b.sightAge -lt 0 -or [double]$b.sightAge -gt 1.5)) {
                        $tested = $true
                        if ($on) { Assert-That ($b.instigator -eq '-1') "the investigator's quarry is taken away while unseen (instigator $($b.instigator))" }
                        else { Assert-That ($b.instigator -ne '-1') "with Senses off it stays (instigator $($b.instigator))" }
                    }
                }
                if (-not $tested) {
                    $now = Get-Belief $id
                    Write-Host "     not staged with ${id}: investigating $investigating, activity $($now.activity), last sight $($now.sightAge) s ago"
                }
            }
            else { Write-Host "     not staged with ${id}: $($hidden.Message)" }
            $queue.Enqueue($queue.Dequeue())
        }
        Assert-That $tested "an investigator to try it on (Senses $on)"
    }

    # ---- appearing in front of them ----------------------------------------------------
    $times = @{ 1 = @(); 0 = @() }
    $shots = 0; $faced = 0     # appearances with Senses on, and those that drew fire
    foreach ($trial in 1..6) {
        $on = $trial % 2
        $id = $queue.Dequeue()
        Set-Feature 'Features' 'Senses' $on
        $r = Invoke-Appear $id (10 + $trial) -Timeout 6.0
        if ($r) {
            Write-Host "  senses=$on suspect ${id}: seen $($r.seen) tracked $($r.tracked) fired $($r.fired)"
            $times[$on] += [double]$r.tracked
            if ($on) { $faced++; if ([double]$r.fired -ge 0) { $shots++ } }
        }
        Remove-FromPlay $id
    }
    $onHits = @($times[1] | Where-Object { $_ -ge 0 })
    $offHits = @($times[0] | Where-Object { $_ -ge 0 })
    Assert-That ($onHits.Count -ge 2 -and $onHits.Count -ge $times[1].Count - 1) "with Senses on they track who they see ($($onHits.Count) of $($times[1].Count))"
    Assert-That ($offHits.Count -ge 1 -and (Get-Median $onHits) -le (Get-Median $offHits) + 0.35) `
        "and about as fast as stock (median $(Get-Median $onHits) s on, $(Get-Median $offHits) s off)"

    # ---- slipping out of sight ---------------------------------------------------------
    # A trial counts when NeoAI did lose the player (a suspect may follow and see them again)
    # and the game had not put the suspect to sleep for being far from the player.
    $lost = 0; $kept = 0; $tracking = 0; $moved = 0
    Set-Feature 'Features' 'Senses' 1
    foreach ($trial in 1..5) {
        if ($queue.Count -le 1 -or ($lost -ge 2 -and $moved -ge 1)) { break }
        $id = $queue.Dequeue()
        $r = Invoke-Appear $id (20 + $trial) -Timeout 6.0
        if ($r) { $faced++; if ([double]$r.fired -ge 0) { $shots++ } }
        if ($r -and [double]$r.tracked -ge 0) {
            [void](Send-Stage "hold who=$id")   # it must not walk after the player and see them again
            $hidden = Send-Stage "hide who=player from=$id min=500 max=1400" -AllowFail
            if ($hidden.Ok) {
                Start-Sleep -Seconds 1.8
                $b = Get-Belief $id
                Write-Host ("  suspect ${id}: tracked $($b.tracked), NeoAI last saw $($b.sightAge) s ago, game's position " +
                    "$($b.toTruth) cm from the player and $($b.toBelief) cm from NeoAI's belief (tickAge $($b.tickAge))")
                if ([double]$b.sightAge -gt 1.5 -and [double]$b.tickAge -lt 0.5) {
                    $lost++
                    if ($b.tracked -ne '-1' -or $b.canSee -ne '0') { $tracking++ }
                    if ([double]$b.toBelief -lt 60) { $kept++ }
                    if ([double]$b.toTruth -gt 150) { $moved++ }
                }
            }
            [void](Send-Stage 'release')
        }
        Remove-FromPlay $id
    }
    Assert-That ($lost -ge 2) "suspects who lost sight of the player and are still thinking ($lost)"
    Assert-That ($tracking -eq 0) "none keeps tracking someone out of sight ($tracking do)"
    Assert-That ($kept -eq $lost) "the game's last known position is NeoAI's belief ($kept of $lost)"
    Assert-That ($moved -ge 1) "and at least once that is not where the player now is ($moved)"
    # Suspects hesitate by the game's own dice, so this takes every appearance there was;
    # scripts\measure-reaction.ps1 compares the two settings over many.
    Assert-That ($shots -ge 1) "shots are fired with Senses on ($shots of $faced appearances, within 6 s)"

    # ---- a sound is remembered roughly -------------------------------------------------
    Set-Feature 'Features' 'Senses' 1
    $b = $null; $off = -1
    foreach ($id in $listeners) {   # civilians: one who has not seen the player just now
        $hidden = Send-Stage "hide who=player from=$id min=500 max=900" -AllowFail
        if (-not $hidden.Ok) { continue }
        Start-Sleep -Seconds 2
        [void](Send-Stage 'noise who=player tag=Gunshot loud=2.5')
        Start-Sleep -Seconds 1
        $b = Get-Belief $id
        $off = Get-Gap $b.believed $b.truth
        if ([double]$b.sightAge -lt 0 -or [double]$b.sightAge -gt 2.5) { break }
    }
    Assert-That ($b.known -eq '1' -and $off -gt 1 -and $off -le [double]$b.radius + 50) `
        "a gunshot is remembered near, not at, where it was fired (off by $off cm, radius $($b.radius))"

    # ---- switching it off gives the targets back ---------------------------------------
    $id = $queue.Dequeue()
    Set-Feature 'Mod' 'LostSightSeconds' 0      # nobody counts as seen: every target is withheld
    $r = Invoke-Appear $id 31 -Timeout 2.0
    $b = Get-Belief $id
    Assert-That ($r -and [double]$b.view -lt -500 -and $b.tracked -eq '-1') "a withheld target (view $($b.view), tracked $($b.tracked))"
    Set-Feature 'Features' 'Senses' 0
    $b = Get-Belief $id
    Assert-That ([double]$b.view -ge 0 -and $b.tracked -ne '-1') "is given back when Senses is switched off (view $($b.view), tracked $($b.tracked))"
    Set-Feature 'Mod' 'LostSightSeconds' 1.0
    Set-Feature 'Features' 'Senses' 1
    Remove-FromPlay $id

    # ---- menu and back -----------------------------------------------------------------
    [void](Send-Stage 'open map=MainMenu_V2')
    Start-Sleep -Seconds 40
    $world = (Send-Stage 'world' -Seconds 120).Message
    Assert-That ($world -match 'MainMenu' -and $world -match 'characters=0') "back to the menu ($world)"
    Open-Mission
    [void](Send-Stage 'god on=1')
    $there = @(Get-Characters)
    $again = @($there | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    [void](Send-Stage 'navsample count=450 radius=7000' -Seconds 120)
    $hits = 0
    foreach ($s in ($again | Select-Object -First 3)) {
        $r = Invoke-Appear $s.id 41 -Timeout 2.0
        if ($r -and [double]$r.tracked -ge 0) { $hits++ }
    }
    Assert-That ($hits -ge 2) "after menu and a second mission they still track who they see ($hits of 3)"

    # ---- SWAT still take orders --------------------------------------------------------
    $officer = @($there | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })[0].id
    $prisoner = $again[3].id
    [void](Send-Stage "park keep=$officer,$prisoner")
    [void](Send-Stage "place shooter=$officer target=$prisoner dist=500 covermin=0.95 seed=3" -AllowFail -Seconds 120)
    [void](Send-Stage 'release')
    [void](Send-Stage "surrender who=$prisoner")
    Start-Sleep -Seconds 4
    [void](Send-Stage "order kind=restrain target=$prisoner")
    $arrested = $false
    foreach ($i in 1..15) {
        Start-Sleep -Seconds 3
        if ((Get-State $prisoner).arrested -eq '1') { $arrested = $true; break }
    }
    Assert-That $arrested "SWAT carry out an arrest order (after about $($i * 3) s)"

    # ---- what the log says -------------------------------------------------------------
    [void](Send-Stage 'senses')
    $log = Get-SessionLog
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $totals = @{ hidden = 0; shown = 0; flickers = 0; positions = 0; moved = 0; refused = 0 }
    foreach ($line in $log) {
        if ($line -match 'hidden (\d+), shown (\d+), flickers (\d+), investigators \d+, positions (\d+), moved (\d+), looks refused (\d+)') {
            $totals.hidden += [int]$Matches[1]; $totals.shown += [int]$Matches[2]; $totals.flickers += [int]$Matches[3]
            $totals.positions += [int]$Matches[4]; $totals.moved += [int]$Matches[5]; $totals.refused += [int]$Matches[6]
        }
    }
    Write-Host ("  targets withheld $($totals.hidden), given back $($totals.shown), flickers $($totals.flickers), " +
        "positions rewritten $($totals.positions), 'where are they' answered $($totals.moved), head turns refused $($totals.refused)")
    Assert-That ($totals.hidden -ge 1 -and $totals.shown -ge 1) 'targets are withheld and given back in play'
    Assert-That ($totals.flickers -le 5) "no flickering ($($totals.flickers) re-hidden within half a second)"
    Assert-That ($totals.moved -ge 1) "the game's 'where are they' is answered with the believed place"
    $costs = @($log | ForEach-Object {
            if ($_ -match 'cost over (\d+) frames: NeoAI ([\d.]+) ms a frame \(worst ([\d.]+), (\d+) over 1 ms\), traces ([\d.]+) a frame \(worst (\d+)\)') {
                [pscustomobject]@{ avg = [double]$Matches[2]; worst = [double]$Matches[3]; slow = [int]$Matches[4]; traces = [double]$Matches[5]; most = [int]$Matches[6] }
            }
        })
    if ($costs) {
        Write-Host ("  cost: up to {0} ms a frame on average (30 s windows), worst frame {1} ms, up to {2} traces a frame on average, {3} in one" -f
            ($costs.avg | Measure-Object -Maximum).Maximum, ($costs.worst | Measure-Object -Maximum).Maximum,
            ($costs.traces | Measure-Object -Maximum).Maximum, ($costs.most | Measure-Object -Maximum).Maximum)
        Assert-That (($costs.avg | Measure-Object -Maximum).Maximum -lt 1.0) 'under 1 ms a frame on average'
    }
    Write-Host "log: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}

if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the senses checks"; exit 1 }
Write-Host 'PASS'
