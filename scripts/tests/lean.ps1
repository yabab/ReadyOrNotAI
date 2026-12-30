# Free lean by the amount.
#   - an officer and a suspect told to lean part of the way do: the further they are told, the
#     further their eyes go, and to where NeoAI expects them;
#   - Elite suspects peeking at the player go just as far as it takes, and show less for it than
#     all the way would; Untrained ones mostly just lean, and end up anywhere.
# The odds by level are unit tested (tests\test_engage.cpp); this is whether it works on bodies
# and walls. -Map: a level name. About a minute and a half once the level is up.
#   -Measure   only print how far the officers' animation, standing, takes the eyes at every amount,
#              for the shares in mod\src\lean.cpp
# Exit 1 on any failure.
param([string]$Map, [int]$Each = 3, [int]$Seconds = 40, [switch]$Measure)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Mean($Values) { ($Values | Measure-Object -Average).Average }

$out = Join-Path $repo ('out\tests\lean-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    # No dodging: its leans go their own way.
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0
        'Features/Dodge' = 0 }
    if ($Map) { Open-Mission "${Map}?game=coop" } else { Open-Mission }
    [void](Send-Stage 'god on=1')

    $everyone = @(Get-Characters)
    if ($Measure) {
        $officers = @($everyone | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' } | ForEach-Object { [int]$_.id })
        foreach ($id in $officers) {
            [void](Stage "hold who=$id")
            [void](Stage "pose who=$id")
            [void](Stage "aim who=$id seconds=200")
        }
        Start-Sleep -Seconds 2
        foreach ($id in $officers) { [void](Stage "lean who=$id x=0 z=0") }
        $all = @(-40, -30, -20, -10, -5, 5, 10, 20, 30, 40 | ForEach-Object { "$_,0" }) +
            @(-40, -30, -20, -10, 10, 20, 30 | ForEach-Object { "0,$_" }) + '20,-20', '-20,-20'
        # Every amount by two of them, each officer at another one meanwhile.
        $queue = $all + @($all[7..($all.Count - 1)]) + @($all[0..6])
        $went = @{}
        for ($at = 0; $at -lt $queue.Count; $at += $officers.Count) {
            $now = @{}
            for ($k = 0; $k -lt $officers.Count -and $at + $k -lt $queue.Count; $k++) {
                $now[$officers[$k]] = $queue[$at + $k]
                $x, $z = $queue[$at + $k] -split ','
                [void](Stage "lean who=$($officers[$k]) x=$x z=$z keep=1")
            }
            Start-Sleep -Milliseconds 700
            foreach ($id in $now.Keys) { $went[$now[$id]] += , (Point (Fields "lean who=$id").eyes) }
        }
        foreach ($to in $all) {
            Write-Host ('{0,7}: across {1}   up {2}' -f $to,
                (($went[$to] | ForEach-Object { '{0,6:0.0}' -f $_[1] }) -join ' '),
                (($went[$to] | ForEach-Object { '{0,6:0.0}' -f $_[2] }) -join ' '))
        }
        foreach ($id in $officers) { [void](Stage "lean who=$id x=0 z=0 keep=1") }
        Start-Sleep -Milliseconds 700
        return
    }

    # ---- bodies -------------------------------------------------------------------------
    $bodies = @()
    foreach ($role in 'swat', 'suspect') {
        $one = $everyone | Where-Object { $_.role -eq $role -and $_.armed -eq '1' -and $_.down -eq '0' } | Select-Object -First 1
        if (-not $one) { Assert-That $false "somebody of role $role on this map"; continue }
        $bodies += [pscustomobject]@{ role = $role; id = [int]$one.id; went = @{} }
        [void](Stage "hold who=$($one.id)")
        [void](Stage "pose who=$($one.id)")
        [void](Stage "aim who=$($one.id) seconds=60")
    }
    Start-Sleep -Seconds 5  # the gun comes up first: upright is measured against that
    foreach ($to in '10,0', '20,0', '30,0', '40,0', '-20,0', '-40,0', '0,-20', '0,-40', '20,-20') {
        $x, $z = $to -split ','
        foreach ($b in $bodies) {  # each from upright, which is what they are measured against
            [void](Stage "lean who=$($b.id) x=0 z=0")
        }
        Start-Sleep -Milliseconds 700
        foreach ($b in $bodies) { [void](Stage "lean who=$($b.id) x=$x z=$z") }
        Start-Sleep -Milliseconds 800
        foreach ($b in $bodies) {
            $is = Fields "lean who=$($b.id)"
            $eyes = Point $is.eyes; $foreseen = Point $is.expected
            $b.went[$to] = $eyes
            $off = [math]::Sqrt([math]::Pow($eyes[0] - $foreseen[0], 2) + [math]::Pow($eyes[1] - $foreseen[1], 2) +
                [math]::Pow($eyes[2] - $foreseen[2], 2))
            Assert-That ($is.there -eq '1' -and $off -le 20) ('{0,-7} {1,6}: eyes {2,4:0} across {3,4:0} up, expected {4,4:0} and {5,4:0} ({6:0} cm off)' -f `
                    $b.role, $to, $eyes[1], $eyes[2], $foreseen[1], $foreseen[2], $off)
        }
    }
    foreach ($b in $bodies) {
        $side = '10,0', '20,0', '30,0', '40,0' | ForEach-Object { $b.went[$_][1] }
        # The officers' animation does nothing yet at 10.
        $begun = $b.role -eq 'swat' -or $side[0] -gt 2
        Assert-That ($begun -and $side[1] -gt $side[0] -and $side[2] -gt $side[1] -and $side[3] -gt $side[2]) `
            "$($b.role): the further they lean the further the eyes go ($(($side | ForEach-Object { '{0:0}' -f $_ }) -join ', ') cm)"
        [void](Stage "lean who=$($b.id) x=0 z=0")
    }

    # ---- looks --------------------------------------------------------------------------
    [void](Stage 'navsample count=600 radius=7000' 120)
    [void](Initialize-Cast)
    $level = @{}; $ids = @()
    $first = $true
    foreach ($i in 1..(2 * $Each)) {
        $id = Get-Suspect
        if ($null -eq $id) { break }
        $skill = if ($i % 2) { 4 } else { 0 }
        [void](Stage "character who=$id skill=$skill drugged=0")
        # The first settles where the player stands; the rest go round that spot.
        $stay = if ($first) { '' } else { 'stay=1' }
        $placed = Stage "place shooter=$id target=player dist=900 tol=0.45 covermin=0.25 covermax=0.95 seed=$i $stay" 120
        if (-not $placed.Ok) { Write-Host "     no spot for one of level ${skill}: $($placed.Message)"; continue }
        if ($first) { [void](Stage 'navsample count=500 radius=1600 around=player' 120) }  # to go round them
        $first = $false
        $level[(Get-Name $id)] = $skill
        $ids += $id
    }
    Assert-That (@($level.Values | Where-Object { $_ -eq 4 }).Count -ge 1 -and @($level.Values | Where-Object { $_ -eq 0 }).Count -ge 1) `
        "suspects of both levels about the player ($($level.Count))"
    foreach ($id in $ids) { [void](Stage "hold who=$id on=0") }
    $from = Get-LogMark
    Set-Setting 'Features' 'Placement' 1
    Start-Sleep -Seconds ($Seconds / 2)
    foreach ($id in $ids) {  # and once more from other spots
        [void](Stage "place shooter=$id target=player dist=900 tol=0.45 covermin=0.25 covermax=0.95 seed=$(100 + $id) stay=1" 120)
        [void](Stage "hold who=$id on=0")
    }
    Start-Sleep -Seconds ($Seconds / 2)

    $looks = foreach ($line in @(Get-Lines $from '\] LEAN ')) {
        if ($line -match 'LEAN (\S+): (\w+), ([\w-]+), (judges it|guesses): it takes (\d+)% for (.+?), goes to (-?\d+) cm past that, shows (\d+)% \(all the way (\d+)%\)') {
            [pscustomobject]@{ who = $Matches[1]; skill = $Matches[2]; way = $Matches[3]; judged = $Matches[4] -eq 'judges it'
                enough = [int]$Matches[5]; after = $Matches[6]; past = [int]$Matches[7]; shows = [int]$Matches[8]; full = [int]$Matches[9] }
        }
    }
    $looks = @($looks | Where-Object { $_.after -ne 'nothing' })
    $elite = @($looks | Where-Object { $_.skill -eq 'elite' })
    $untrained = @($looks | Where-Object { $_.skill -eq 'untrained' })
    foreach ($group in $elite, $untrained) {
        if (-not $group.Count) { continue }
        Write-Host ('     {0}: {1} looks, {2} judged; takes {3:0}% of the way, {4:0} cm off that on average ({5} to {6}); shows {7:0}%, all the way {8:0}%' -f `
                $group[0].skill, $group.Count, @($group | Where-Object judged).Count, (Mean $group.enough),
            (Mean ($group.past | ForEach-Object { [math]::Abs($_) })), ($group.past | Measure-Object -Minimum).Minimum,
            ($group.past | Measure-Object -Maximum).Maximum, (Mean $group.shows), (Mean $group.full))
    }
    Assert-That ($elite.Count -ge 5 -and $untrained.Count -ge 5) "looks by both to go by ($($elite.Count) and $($untrained.Count))"
    if ($elite.Count -and $untrained.Count) {
        $close = @($elite | Where-Object { $_.past -ge -1 -and $_.past -le 4 }).Count / $elite.Count
        Assert-That ($close -ge 0.9) ('an Elite goes as far as it takes and no further ({0:P0} of looks)' -f $close)
        Assert-That ((Mean ($untrained.past | ForEach-Object { [math]::Abs($_) })) -ge 5) '  an Untrained misses that by a good deal'
        $more = @($elite | Where-Object { $_.shows -gt $_.full + 5 }).Count  # a part of the body counts for 10 or more
        $less = @($elite | Where-Object { $_.shows -lt $_.full }).Count
        Assert-That ($more -eq 0) "  and the Elite never shows more than all the way would ($more of $($elite.Count); less in $less)"
    }
    $off = @(Get-Lines $from 'eyes (\d+) cm from where expected' | ForEach-Object { if ($_ -match 'eyes (\d+) cm') { [int]$Matches[1] } })
    if ($off.Count) { Write-Host ('     eyes from where expected, before that is corrected for: {0} cm' -f ($off -join ', ')) }

    $faults = @(Get-Lines 0 '(?i)\bfault|does not match its signature|Could not detour')
    $faults | ForEach-Object { Write-Host "     $_" }
    Assert-That ($faults.Count -eq 0) 'nothing of NeoAI has faulted'
} finally {
    Write-Host "log: $(Save-SessionLog $out)"
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed: $($failures -join '; ')" } else { 'all passed' })
exit [int]($failures.Count -gt 0)
