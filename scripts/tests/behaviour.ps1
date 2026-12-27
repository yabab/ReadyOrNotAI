# The behaviour rules that only show in play, with surprise surrender and placement on.
#
# Stages, in one mission, one suspect at a time:
#   - F7, ShareStress=0 and Stress=0 give the game its own stress value back (first, while
#     nothing has raised it);
#   - the player appears at once after a gunshot (still a surprise), five seconds after it (no
#     longer), and with no warning at all;
#   - a flashbanged suspect stops seeing the player; a gassed one does not;
#   - a flashbang frightens, and does not tell anyone where the thrower is;
#   - steps in the open behind a suspect are heard, steps behind a wall are not;
#   - the aim state NeoAI raises is lowered again, by time and by F7;
#   - [Skills] is re-read while the level runs;
#   - a move ordered over one of placement's is not stopped when placement lets go.
# Reads the mod's state through the stage (mind, beliefs). Exit 1 on any failure.
# About five minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-State($Who) { ConvertFrom-StageText (Send-Stage "state who=$Who").Message }
function Get-Mind($Who) { ConvertFrom-StageText (Send-Stage "mind who=$Who").Message }
function Get-Belief($Who) { ConvertFrom-StageText (Send-Stage "beliefs who=$Who about=player").Message }
function Get-Gap([string]$A, [string]$B) {
    $x = $A -split ','; $y = $B -split ','
    [math]::Round([math]::Sqrt([math]::Pow([double]$x[0] - [double]$y[0], 2) +
            [math]::Pow([double]$x[1] - [double]$y[1], 2)))
}
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5   # the mod re-reads the ini every couple of seconds
}
function Set-Master([int]$On) {
    [void](Send-Stage "master on=$On")
    Start-Sleep -Seconds 1
}

# The next suspect still up for it, put where it watches a spot the player is not yet in.
$script:pool = [System.Collections.Generic.Queue[int]]::new()
$script:seed = 20
# -Fresh: one who has not fired a round or been worked up, so is not expecting anybody.
function Get-Subject([double]$Dist = 700, [switch]$Fresh) {
    for ($tries = $script:pool.Count; $tries -gt 0; $tries--) {
        $id = $script:pool.Dequeue()
        $script:pool.Enqueue($id)   # round again once all have had a turn
        $state = Get-State $id
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { continue }
        if ($Fresh -and ($state.fired -ne '0' -or [double]$state.stress -ge 0.3)) { continue }
        $script:seed++
        $placed = Send-Stage "place shooter=$id target=player dist=$Dist covermin=0.95 seed=$script:seed apart=1" -AllowFail -Seconds 120
        if (-not $placed.Ok) { continue }
        return [pscustomobject]@{ id = $id; at = (ConvertFrom-StageText $placed.Message).at }
    }
    throw 'Ran out of suspects to stage with.'
}
# The player steps into the spot; returns as soon as a second has passed (or a shot).
function Show-Player($Subject) {
    $script:shown = (Send-Stage "react who=$($Subject.id) target=player at=$($Subject.at) timeout=1" -Seconds 30 -AllowFail).Message
}
function Send-Gunshot($Id) {
    $p = (Get-State $Id).pos -split ','
    [void](Send-Stage "noise who=player tag=Gunshot loud=2 pos=$([double]$p[0] + 250),$($p[1]),$($p[2])")
}

# A shot right beside a suspect, and whether they got it at once. The game sometimes holds a
# noise back until something else happens to the listener, and one not yet heard alarms
# nobody. (A real shot reaches NeoAI as it is fired; only a staged one waits on the game.)
function Send-HeardGunshot($Id) {
    $name = (Get-State $Id).name
    $from = (Get-SessionLog).Count
    Send-Gunshot $Id
    Start-Sleep -Milliseconds 700
    $log = Get-SessionLog
    return [bool](@($log | Select-Object -Skip $from) -match "\] heard: $name Gunshot by BasePlayer")
}
# The next suspect who hears such a shot at once, after $Quiet seconds of nothing.
function Get-Alarmed([double]$Quiet = 0, [double]$Dist = 700) {
    for ($try = 0; $try -lt 4; $try++) {
        $s = Get-Subject $Dist
        Start-Sleep -Seconds $Quiet
        # One who has had you in view all along has nothing to be surprised by.
        $seen = [double](Get-Belief $s.id).sightAge
        if ($seen -ge 0 -and $seen -lt $Quiet) { continue }
        if (Send-HeardGunshot $s.id) { break }
    }
    return $s
}
# Whether the game has handed them any noise of the player's but a step since line $From:
# a shot it had held back would pass for a step in heardAge.
function Test-OtherNoise([string]$Name, [int]$From) {
    $log = Get-SessionLog
    return [bool](@($log | Select-Object -Skip $From) -match "\] heard: $Name (?!Footstep |Falling )\S+ by BasePlayer")
}

$out = Join-Path $repo ('out\tests\behaviour-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    # A short stand-down, so that one staging does not carry into the next.
    Start-GameTest -Settings @{ 'Debug/SensesLog' = 1; 'Features/SurpriseSurrender' = 1; 'Features/Placement' = 1
        'surprise/muster_seconds' = 3; 'surprise/stand_down_seconds' = 8 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    Assert-That ($suspects.Count -ge 12) "armed suspects to stage with ($($suspects.Count))"
    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    # Only suspects stay: no officer's steps or voice may put anyone on guard.
    [void](Send-Stage "park keep=$(@($suspects | ForEach-Object { $_.id }) -join ',')")
    foreach ($s in $suspects) { $script:pool.Enqueue([int]$s.id) }

    # ---- the game gets its own stress back ----------------------------------------------
    # The game only ever adds to its value (gunshots, being aimed at), and keeps it, while
    # NeoAI's calms down again: once there has been shooting, the game's own may well be 1
    # whatever NeoAI's says. So this comes first, and F7 off shows what the game's own is.
    $s = Get-Subject
    Start-Sleep -Seconds 3
    Set-Master 0
    $base = [double](Get-Mind $s.id).gamestress
    Set-Master 1
    [void](Send-Stage "set who=$($s.id) stress=0.95")
    Start-Sleep -Seconds 1
    $written = [double](Get-Mind $s.id).gamestress
    # The game's own value can be anywhere (it passes 1 once there has been shooting): ours
    # being there, and gone again with F7, is what is looked for.
    Assert-That ([math]::Abs($written - 0.95) -le 0.03) "NeoAI's stress is written into the game ($base -> $written)"
    Set-Master 0
    $v = [double](Get-Mind $s.id).gamestress
    Assert-That ($v -le $base + 0.15 -and [math]::Abs($v - $written) -gt 0.03) "F7 gives the game its own value back ($v, was $base)"
    Set-Master 1
    Assert-That ([double](Get-Mind $s.id).gamestress -ge 0.9) 'and F7 again writes ours'
    Set-Setting 'Features' 'ShareStress' 0
    $v = [double](Get-Mind $s.id).gamestress
    Assert-That ($v -le $base + 0.15) "ShareStress=0 gives it back too ($v)"
    Set-Setting 'Features' 'ShareStress' 1
    Assert-That ([double](Get-Mind $s.id).gamestress -ge 0.9) '  (and on again)'
    Set-Setting 'Features' 'Stress' 0
    $v = [double](Get-Mind $s.id).gamestress
    Assert-That ($v -le $base + 0.15) "Stress=0 gives it back ($v)"
    Set-Setting 'Features' 'Stress' 1
    [void](Send-Stage 'release')

    # ---- surprise and the muster time --------------------------------------------------
    # The game makes some give up as they are moved, and now and then the player cannot be seen
    # from the spot after all: one still standing who the game says can see them (can=).
    foreach ($try in 1..4) {
        $s = Get-Subject -Fresh
        Start-Sleep -Seconds 10             # whatever alarm the staging raised has lapsed
        $state = Get-State $s.id
        if ($state.compliant -ne '0' -or $state.surrendered -ne '0') { continue }
        Show-Player $s
        if ($script:shown -notmatch 'can=-1') { break }
        Write-Host "     (suspect $($s.id) could not see the player there: another one)"
    }
    $m = Get-Mind $s.id
    Assert-That ([double]$m.surprise -ge 0.4) "appearing with no warning surprises (surprise $($m.surprise))"
    Assert-That ([double]$m.noticed -ge 0 -and [double]$m.noticed -lt 2.5) "  and starts the reaction clock ($($m.noticed) s ago)"

    $s = Get-Alarmed 10
    Show-Player $s                          # at once
    $m = Get-Mind $s.id
    Assert-That ([double]$m.surprise -ge 0.4) "appearing at once after a shot still surprises (surprise $($m.surprise))"
    Assert-That ([double]$m.noticed -lt 2.5) "  and the reaction delay runs from the appearance ($($m.noticed) s ago)"

    $s = Get-Alarmed 10
    Start-Sleep -Seconds 5                  # they have mustered
    Show-Player $s
    $m = Get-Mind $s.id
    Assert-That ($m.mustered -eq '1') "five seconds after a shot they have mustered"
    Assert-That ([double]$m.surprise -le 0.2) "  and appearing in front of them is no surprise (surprise $($m.surprise))"
    Assert-That ($m.surrendered -eq '0') '  so NeoAI offers no surrender'

    # ---- flash blinds, gas does not ----------------------------------------------------
    foreach ($kind in 'flash', 'gas') {
        # Mustered first, so that NeoAI offers no surrender: one who has given up sees nothing
        # and cannot be stunned.
        for ($try = 0; $try -lt 3; $try++) {
            $s = Get-Alarmed
            Start-Sleep -Seconds 5
            Show-Player $s
            Start-Sleep -Seconds 1
            [void](Send-Stage "face who=$($s.id) at=player")
            Start-Sleep -Milliseconds 600
            if ((Get-State $s.id).surrendered -eq '0') { break }
        }
        $before = Get-Belief $s.id
        Assert-That ([double]$before.sightAge -ge 0 -and [double]$before.sightAge -lt 0.6) "before the ${kind}: the player is in view"
        $stun = ConvertFrom-StageText (Send-Stage "stun who=$($s.id) type=$kind seconds=10").Message
        Assert-That ($stun.stunned -eq '1') "the $kind takes hold"
        Start-Sleep -Seconds 2
        [void](Send-Stage "face who=$($s.id) at=player")   # whatever the animation did with them
        Start-Sleep -Milliseconds 700
        $after = Get-Belief $s.id
        $m = Get-Mind $s.id
        if ($kind -eq 'flash') {
            Assert-That ($m.blind -eq '1') 'a flashed suspect counts as blind'
            Assert-That ([double]$after.sightAge -ge 2) "  and sees nothing more (last sight $($after.sightAge) s ago)"
            Assert-That ($m.mustered -eq '0') '  and gathers nothing while it lasts'
        } else {
            Assert-That ($m.blind -eq '0') 'a gassed suspect is not blind'
            Assert-That ([double]$after.sightAge -ge 0 -and [double]$after.sightAge -lt 0.6) "  and still sees (last sight $($after.sightAge) s ago)"
        }
    }

    # ---- a flashbang -------------------------------------------------------------------
    $s = Get-Subject
    Start-Sleep -Seconds 3
    # Stress only goes so high, and they have heard everything so far: calmed first (held for a
    # moment and let go again), so that the flash has room to show.
    [void](Send-Stage "set who=$($s.id) stress=0.3")
    [void](Send-Stage "set who=$($s.id) stress=-1")
    Start-Sleep -Milliseconds 300
    $calm = Get-Mind $s.id
    $p = (Get-State $s.id).pos -split ','
    $burst = "$([double]$p[0] + 120),$($p[1]),$([double]$p[2] - 50)"
    $from = (Get-SessionLog).Count
    $bang = Send-Stage "bang who=player pos=$burst" -AllowFail
    Assert-That $bang.Ok "a flashbang can be set off ($($bang.Message))"
    if ($bang.Ok) {
        Start-Sleep -Seconds 2
        $log = Get-SessionLog
        $lines = @($log | Select-Object -Skip $from)
        Assert-That ([bool]($lines -match '\] Grenade type ')) 'the mod is told it went off'
        $m = Get-Mind $s.id
        Assert-That ([double]$m.stress -ge [double]$calm.stress + 0.1) "a flashbang beside them frightens ($($calm.stress) -> $($m.stress))"
        $b = Get-Belief $s.id
        $gap = if ($b.known -eq '1') { Get-Gap $b.believed $burst } else { -1 }
        Assert-That ($b.known -eq '0' -or $gap -gt 100) "where it burst is not taken for where the thrower is (known=$($b.known), $gap cm from it)"
    }

    # ---- footsteps ---------------------------------------------------------------------
    # In the open behind their back: heard. They are turned away before the player is put
    # there: one who has seen the player turns back to them, and the steps of somebody in view
    # are not listened for.
    $judged = $false
    for ($try = 0; $try -lt 8 -and -not $judged; $try++) {
        $s = Get-Subject 500
        $name = (Get-State $s.id).name
        [void](Send-Stage "face who=$($s.id) pos=$($s.at) turn=180")
        Start-Sleep -Seconds 1
        $from = (Get-SessionLog).Count
        [void](Send-Stage "teleport who=player pos=$($s.at)")
        [void](Send-Stage 'motion who=player mode=strafe period=0.8')
        $clock = [System.Diagnostics.Stopwatch]::StartNew()
        $walked = $false; $heard = $false; $seen = $false
        while (-not $heard -and -not $seen -and $clock.Elapsed.TotalSeconds -lt 4) {
            Start-Sleep -Milliseconds 200
            $b = Get-Belief $s.id
            $status = ConvertFrom-StageText (Send-Stage 'status who=player').Message
            if ([double]$status.speed -gt 150) { $walked = $true }
            # Only what has happened since the player got there.
            $since = $clock.Elapsed.TotalSeconds + 0.5
            $heard = [double]$b.heardAge -ge 0 -and [double]$b.heardAge -le $since
            $seen = [double]$b.sightAge -ge 0 -and [double]$b.sightAge -le $since
        }
        [void](Send-Stage 'motion who=player mode=stop')
        if (-not $walked -or ($seen -and -not $heard) -or ($heard -and (Test-OtherNoise $name $from))) {
            Write-Host "     not judged: you walked $walked, they saw you $seen, heard $heard"
            continue
        }
        $judged = $true
        Assert-That $heard "steps in the open behind them are heard (heard $($b.heardAge) s ago)"
    }
    Assert-That $judged 'a place was found to walk unseen behind somebody''s back'
    # Behind a wall, as far off again: not heard. A spot from which they were seen proves nothing.
    $judged = $false
    for ($try = 0; $try -lt 3 -and -not $judged; $try++) {
        $s = Get-Subject
        $hidden = Send-Stage "hide who=player from=$($s.id) min=500 max=750" -AllowFail
        if (-not $hidden.Ok) { continue }
        Start-Sleep -Seconds 1
        $name = (Get-State $s.id).name
        $from = (Get-SessionLog).Count
        $clock = [System.Diagnostics.Stopwatch]::StartNew()
        [void](Send-Stage 'motion who=player mode=strafe period=0.6')
        $walked = $false
        for ($i = 0; $i -lt 6; $i++) {
            Start-Sleep -Milliseconds 500
            $status = ConvertFrom-StageText (Send-Stage 'status who=player').Message
            if ([double]$status.speed -gt 150) { $walked = $true }
        }
        $b = Get-Belief $s.id
        $since = $clock.Elapsed.TotalSeconds + 0.5
        [void](Send-Stage 'motion who=player mode=stop')
        $seen = [double]$b.sightAge -ge 0 -and [double]$b.sightAge -le $since
        if (-not $walked -or $seen -or (Test-OtherNoise $name $from)) { continue }
        $judged = $true
        # An older sight or sound may still be remembered: only what came in while walking counts.
        Assert-That ([double]$b.heardAge -lt 0 -or [double]$b.heardAge -gt $since) `
            "steps behind a wall 5 to 7 m off are not heard (heard $($b.heardAge) s ago)"
    }
    Assert-That $judged 'a place was found to walk unseen behind a wall'

    # ---- the aim state ------------------------------------------------------------------
    $s = Get-Subject
    [void](Send-Stage "aim who=$($s.id) seconds=3")
    Start-Sleep -Milliseconds 1500
    $m = Get-Mind $s.id
    Assert-That ($m.aiming -eq '1') 'aiming sets the character''s aim state'
    Assert-That ([double]$m.sights -ge 0.99) "  and the sights are up after their raise time ($($m.sights))"
    Start-Sleep -Seconds 3
    Assert-That ((Get-Mind $s.id).aiming -eq '0') '  and it is lowered again when the aim is over'
    [void](Send-Stage "aim who=$($s.id) seconds=30")
    Start-Sleep -Seconds 1
    Set-Master 0
    Assert-That ((Get-Mind $s.id).aiming -eq '0') 'F7 lowers an aim NeoAI raised'
    Set-Master 1

    # ---- [Skills] while the level runs ----------------------------------------------------
    $archetype = (Get-Mind $s.id).archetype
    if (-not $archetype) { $archetype = 'DefaultSuspect' }
    Set-Setting 'Skills' $archetype 'Elite'
    Assert-That ((Get-Mind $s.id).skill -eq '4') "[Skills] $archetype=Elite applies without a restart"
    Set-Setting 'Skills' $archetype 'Untrained'
    Assert-That ((Get-Mind $s.id).skill -eq '0') "  and Untrained after it"

    # ---- a move ordered over placement's own ------------------------------------------------
    $judged = $false
    for ($try = 0; $try -lt 10 -and -not $judged; $try++) {
        $s = Get-Alarmed -Dist 800
        Start-Sleep -Seconds 5                              # mustered: no surrender to offer
        [void](Send-Stage "hold who=$($s.id) on=0")         # a held one's move is stopped every frame
        Show-Player $s
        $walking = $false
        for ($i = 0; $i -lt 40 -and -not $walking; $i++) {
            Start-Sleep -Milliseconds 500
            $m = Get-Mind $s.id
            $walking = $m.placing -eq '1' -and [double]$m.speed -gt 30
        }
        if (-not $walking) { Write-Host "     (not walking: placing $($m.placing), speed $($m.speed))"; continue }
        $walk = Send-Stage "walk who=$($s.id) min=600 max=2500" -AllowFail
        if (-not $walk.Ok) { Write-Host "     ($($walk.Message))"; continue }
        $judged = $true
        Set-Master 0      # placement lets go of everyone
        $m = Get-Mind $s.id
        Assert-That ($m.placing -eq '0') 'F7 ends placement'
        Assert-That ([double]$m.speed -gt 30) "  and leaves the move that replaced its own running (speed $($m.speed))"
        Set-Master 1
    }
    Assert-That $judged 'a suspect was caught walking to a spot and sent elsewhere'

    $log = Get-SessionLog
    # Every shot here is staged beside a suspect, away from the player: a report that puts one
    # where the player stands would be the game telling an AI where they have got to since.
    $shots = @($log | Where-Object { $_ -match '\] heard: \S+ Gunshot by BasePlayer' })
    $leaks = @($shots | Where-Object { $_ -match ' cm off, 0 cm from them ' })
    Assert-That ($shots.Count -ge 1 -and $leaks.Count -eq 0) "a shot handed over is placed where it was made, not where its maker is ($($leaks.Count) of $($shots.Count) reports)"
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    Write-Host "log: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}

if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the behaviour checks"; exit 1 }
Write-Host 'PASS'
