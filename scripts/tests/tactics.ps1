# Fighting and searching from what each AI knows:
#   - common suspects are Untrained (in a second mission: the first has none);
#   - the game's target is the enemy NeoAI chose, with one enemy in view and with two;
#   - a suspect who loses the player goes to look where they were seen, not where they are,
#     and does not with Search=0;
#   - a suspect who has only heard something takes up a position on a way in, and does not
#     with BeforeContact=0;
#   - the G3A3's 200 cm low-ready offset is left out of an AI's gun, and is obeyed with
#     G3A3LowReady=1 (read off one put in a suspect's hands; the player's own gun is lowered
#     by its length whatever this says, which lowready.ps1 checks).
# Reads the mod's state through the stage (tactics, mind, beliefs). Who goes to look and who
# waits is each character's own, so several get the chance. The session log is kept however
# the run ends. Exit 1 on any failure. About ten minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
# A mission whose suspects are all of the common kind.
$commonMission = 'RoN_Dealer_BarricadedSuspects_Core'

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
# The mod no longer knows a character who has been parked under the map, or has gone: what is
# asked about one reads as nothing going on.
function Read-About([string]$Command, [hashtable]$Gone) {
    $answer = Send-Stage $Command -AllowFail
    if ($answer.Ok) { return ConvertFrom-StageText $answer.Message }
    return $Gone
}
function Get-State($Who) { Read-About "state who=$Who" @{} }
function Get-Mind($Who) { Read-About "mind who=$Who" @{} }
function Get-Belief($Who, $About) { Read-About "beliefs who=$Who about=$About" @{ sightAge = '-1' } }
function Get-Tactics($Who) {
    Read-About "tactics who=$Who" @{ search = 'idle'; place = 'idle'; approach = '0'; chosen = '-1'; tracked = '-1' }
}
function Get-Gap([string]$A, [string]$B) {
    $x = $A -split ','; $y = $B -split ','
    [math]::Round([math]::Sqrt([math]::Pow([double]$x[0] - [double]$y[0], 2) +
            [math]::Pow([double]$x[1] - [double]$y[1], 2)))
}
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5   # the mod re-reads the ini every couple of seconds
}

# The next suspect still up for it. Each is taken once: what one has seen stays with them.
$script:queue = [System.Collections.Generic.Queue[int]]::new()
function Get-Next {
    while ($script:queue.Count) {
        $id = $script:queue.Dequeue()
        $state = Get-State $id
        if ($state.down -eq '0' -and $state.surrendered -eq '0') { return $id }
    }
    return $null
}
function Remove-FromPlay($Id) {
    [void]$script:pool.Remove([int]$Id)
    [void](Send-Stage "park keep=$((@($script:pool) + $script:keep) -join ',')")
}
# The suspect watches a spot; the player steps into it. Returns where, once they track them.
$script:seed = 60
function Show-Player($Id, [double]$Dist = 700) {
    [void](Send-Stage 'release')
    $script:seed++
    $placed = Send-Stage "place shooter=$Id target=player dist=$Dist covermin=0.95 seed=$script:seed apart=1" -AllowFail -Seconds 120
    if (-not $placed.Ok) { return $null }
    $at = (ConvertFrom-StageText $placed.Message).at
    Start-Sleep -Seconds 1
    $reacted = Send-Stage "react who=$Id target=player at=$at timeout=4" -Seconds 30 -AllowFail
    if (-not $reacted.Ok) { return $null }
    if ([double](ConvertFrom-StageText $reacted.Message).tracked -lt 0) { return $null }
    return $at
}
# The player goes out of sight; what the suspect does over the next $Seconds.
function Watch-Loss($Id, [double]$Seconds = 22) {
    [void](Send-Stage 'release')
    $hidden = Send-Stage "hide who=player from=$Id min=700 max=2500" -AllowFail
    if (-not $hidden.Ok) { return $null }
    # Who goes to look is each one's own, and the frightened mostly stay: held calm (until the
    # next release), so that enough of them are of a mind to.
    [void](Send-Stage "set who=$Id stress=0.05" -AllowFail)
    $result = [pscustomobject]@{ hiddenAt = (ConvertFrom-StageText $hidden.Message).pos; first = $null; from = $null
        moved = 0; states = [System.Collections.Generic.List[string]]::new() }
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $t = Get-Tactics $Id
        $state = Get-State $Id
        if ($state.down -ne '0') { break }
        $result.states.Add($t.search)
        if ($t.search -ne 'idle' -and -not $result.first) { $result.first = $t; $result.from = $state.pos }
        if ($result.from) { $result.moved = [math]::Max($result.moved, (Get-Gap $result.from $state.pos)) }
        Start-Sleep -Milliseconds 700
    }
    return $result
}

$out = Join-Path $repo ('out\tests\tactics-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 1
        'Features/Search' = 1; 'Features/ThreatChoice' = 1; 'Placement/BeforeContact' = 1
        # Lying in wait also sets suspects up on a way in, from a shot heard: ambush.ps1 checks it.
        'Features/Ambush' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $player = [int]@($characters | Where-Object { $_.role -eq 'player' })[0].id
    $officers = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    Assert-That ($suspects.Count -ge 12 -and $officers.Count -ge 1) `
        "characters to use ($($suspects.Count) armed suspects, $($officers.Count) SWAT)"

    # ---- the G3A3's offset -------------------------------------------------------------
    # A new one each time, in the hands of a suspect who is then left out of what follows.
    $pattern = "weapon G3A3 .*low ready \d at ([\d.]+) cm \(the game's offset ([\d.]+)"
    $armedOnes = @($suspects | Select-Object -Last 2 | ForEach-Object { [int]$_.id })
    foreach ($obey in 0, 1) {
        Set-Setting 'Features' 'G3A3LowReady' $obey
        $from = (Get-SessionLog).Count
        $armed = Send-Stage "arm who=$($armedOnes[$obey]) folder=revised weapon=Primary_G3A3" -AllowFail
        if (-not $armed.Ok) { Assert-That $false "a G3A3 for a suspect ($($armed.Message))"; continue }
        $line = $null
        foreach ($i in 1..20) {
            Start-Sleep -Milliseconds 500
            $log = Get-SessionLog
            $line = $log | Select-Object -Skip $from | Where-Object { $_ -match $pattern } | Select-Object -First 1
            if ($line) { break }
        }
        if (-not $line -or $line -notmatch $pattern) {
            Assert-That $false "a line in the log for the G3A3 (G3A3LowReady=$obey)"
            continue
        }
        $at = [double]$Matches[1]; $offset = [double]$Matches[2]
        if ($obey) {
            Assert-That ($offset -ge 100 -and $at -ge $offset) "obeyed with G3A3LowReady=1 (low ready at $at cm, offset $offset)"
        }
        else { Assert-That ($offset -lt 100 -and $at -lt 150) "left out by default (low ready at $at cm, offset $offset)" }
    }
    Set-Setting 'Features' 'G3A3LowReady' 0

    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    $script:pool = [System.Collections.Generic.List[int]]@($suspects | ForEach-Object { [int]$_.id } |
            Where-Object { $armedOnes -notcontains $_ })
    $script:keep = @($officers[0])
    [void](Send-Stage "park keep=$((@($script:pool) + $script:keep) -join ',')")
    foreach ($id in $script:pool) { $script:queue.Enqueue($id) }

    # ---- whom they take on -------------------------------------------------------------
    $followed = 0; $samples = 0
    foreach ($attempt in 1..3) {
        if ($samples -ge 2) { break }
        $id = Get-Next
        if ($null -eq $id) { break }
        if (-not (Show-Player $id)) { Remove-FromPlay $id; continue }
        Start-Sleep -Seconds 1
        $t = Get-Tactics $id
        $samples++
        if ($t.chosen -ne '-1' -and $t.tracked -eq $t.chosen) { $followed++ }
        Write-Host "  suspect ${id}: chosen $($t.chosen), tracked $($t.tracked) (player $player)"
        Remove-FromPlay $id
    }
    Assert-That ($samples -ge 1 -and $followed -ge $samples - 1) `
        "the enemy chosen is the one the game tracks ($followed of $samples)"

    # Two in view: the officer in front of the suspect, the player further off.
    $officer = $officers[0]
    $both = 0; $agreed = 0; $onNearer = 0
    foreach ($attempt in 1..3) {
        if ($both -ge 1) { break }
        $id = Get-Next
        if ($null -eq $id) { break }
        [void](Send-Stage 'release')
        $placed = Send-Stage "place shooter=$id target=player dist=900 covermin=0.95 seed=$(90 + $attempt)" -AllowFail -Seconds 120
        if ($placed.Ok) {
            $p = ConvertFrom-StageText $placed.Message
            $a = $p.from -split ','; $b = $p.to -split ','
            # Partway to the player and a step to one side.
            $dx = [double]$b[0] - [double]$a[0]; $dy = [double]$b[1] - [double]$a[1]
            $length = [math]::Sqrt($dx * $dx + $dy * $dy)
            $x = [double]$a[0] + $dx * 0.45 - $dy / $length * 120
            $y = [double]$a[1] + $dy * 0.45 + $dx / $length * 120
            $at = '{0:F0},{1:F0},{2:F0}' -f $x, $y, ([double]$a[2] + 92)
            [void](Send-Stage "react who=$id target=$officer at=$at timeout=1.5" -Seconds 30 -AllowFail)
            [void](Send-Stage "face who=$id at=$officer" -AllowFail)
            $mine = Get-Belief $id $officer
            $other = Get-Belief $id $player
            if ([double]$mine.sightAge -ge 0 -and [double]$mine.sightAge -lt 0.5 -and
                [double]$other.sightAge -ge 0 -and [double]$other.sightAge -lt 0.5) {
                $t = Get-Tactics $id
                if ($t.chosen -ne '-1') {
                    $both++
                    if ($t.tracked -eq $t.chosen) { $agreed++ }
                    if ($t.chosen -eq "$officer") { $onNearer++ }
                    Write-Host "  suspect ${id}: both in view, chosen $($t.chosen) (officer $officer), tracked $($t.tracked)"
                }
            }
        }
        Remove-FromPlay $id
    }
    Assert-That ($both -ge 1 -and $agreed -eq $both) `
        "with two in view the tracked one is the chosen one ($agreed of $both, the nearer chosen $onNearer times)"
    $script:keep = @()   # the officer is done with
    [void](Send-Stage "park keep=$((@($script:pool) + @(-1)) -join ',')")

    # ---- going to look -----------------------------------------------------------------
    $looked = $null; $looker = $null; $tried = 0; $where = $null
    foreach ($attempt in 1..7) {
        if ($looked -or $script:queue.Count -le 4) { break }
        $id = Get-Next
        if ($null -eq $id) { break }
        $at = Show-Player $id
        if ($at) {
            $watched = Watch-Loss $id
            if ($watched) {
                $tried++
                Write-Host "  suspect ${id}: $(($watched.states | Select-Object -Unique) -join ',')"
                if ($watched.first) { $looked = $watched; $looker = $id; $where = $at }
            }
        }
        if ($null -eq $looker) { Remove-FromPlay $id }
    }
    Assert-That ($null -ne $looked) "a suspect who lost sight of the player goes to look ($tried tried)"
    if ($looked) {
        $goal = $looked.first.searchGoal
        Assert-That ($looked.first.quarry -eq "$player") "for the one they lost (quarry $($looked.first.quarry))"
        if ($looked.first.stops -eq '0') {
            $toSeen = Get-Gap $goal $where
            $toNow = Get-Gap $goal $looked.hiddenAt
            Assert-That ($toSeen -lt 300 -and $toSeen -lt $toNow) `
                "where they were seen ($toSeen cm from there, $toNow cm from where they are)"
        }
        Assert-That ($looked.moved -gt 100) "and they walk ($($looked.moved) cm)"

        # The same one, who is known to go, with the feature off.
        Set-Setting 'Features' 'Search' 0
        if (Show-Player $looker) {
            $watched = Watch-Loss $looker 14
            Assert-That ($null -ne $watched -and -not $watched.first) 'with Search=0 they do not'
        }
        else { Assert-That $false "suspect ${looker} seeing the player again (Search=0)" }
        Set-Setting 'Features' 'Search' 1
        Remove-FromPlay $looker
    }

    # ---- placed before first contact ---------------------------------------------------
    foreach ($on in 1, 0) {
        Set-Setting 'Placement' 'BeforeContact' $on
        $ways = 0; $tried = 0
        foreach ($attempt in 1..4) {
            if (($on -and $ways) -or (-not $on -and $tried -ge 2)) { break }
            $id = Get-Next
            if ($null -eq $id) { break }
            [void](Send-Stage 'release')
            $hidden = Send-Stage "hide who=player from=$id min=600 max=1400" -AllowFail
            if ($hidden.Ok) {
                Start-Sleep -Seconds 1
                [void](Send-Stage 'noise who=player tag=Gunshot loud=2.5')
                $tried++
                foreach ($i in 1..18) {
                    Start-Sleep -Seconds 1
                    $t = Get-Tactics $id
                    if ($t.approach -eq '1' -and $t.place -ne 'idle') {
                        $ways++
                        Write-Host "  suspect ${id}: $($t.place), watching $($t.watch), peek $($t.peek)"
                        break
                    }
                }
            }
            Remove-FromPlay $id
        }
        if ($on) { Assert-That ($ways -ge 1) "a suspect who only heard takes up a position on a way in ($ways of $tried)" }
        else { Assert-That ($tried -ge 1 -and $ways -eq 0) "with BeforeContact=0 none does ($ways of $tried)" }
    }
    Set-Setting 'Placement' 'BeforeContact' 1

    # ---- common suspects ---------------------------------------------------------------
    [void](Send-Stage 'open map=MainMenu_V2')
    Start-Sleep -Seconds 40
    Open-Mission -Map $commonMission
    [void](Send-Stage 'god on=1')
    $common = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.archetype -eq 'Suspect_Common' })
    $others = @($common | ForEach-Object { (Get-Mind $_.id).skill } | Where-Object { $_ -ne '0' })
    Assert-That ($common.Count -ge 1 -and $others.Count -eq 0) `
        "common suspects are Untrained ($($common.Count) on $commonMission, $($others.Count) are not)"

    # ---- what the log says -------------------------------------------------------------
    Start-Sleep -Seconds 31   # one more summary
    $log = Get-SessionLog
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $log | Where-Object { $_ -match '\] (search:|placement:|Placement:)|choices \d+' } | Select-Object -Last 8 |
        ForEach-Object { Write-Host "  $_" }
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
