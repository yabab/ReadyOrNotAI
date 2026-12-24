# Do door breaches and screams frighten the people who hear them, once each?
#
# Stages, in one mission: a door kicked, a door rammed and a door blown near suspects (the
# game reports each both as a noise and as a door event: one fright either way); the same
# noise reported twice; a cry of pain, a voice line that is not one, and a death scream.
# Reads who was frightened from neoai.log ([Debug] SensesLog). Exit 1 on any failure.
# About three minutes. A death is staged by its noise: nobody is killed.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-State($Who) { ConvertFrom-StageText (Send-Stage "state who=$Who").Message }

# Log lines written while $Do runs and for $Seconds after.
function Get-LogDuring([scriptblock]$Do, [double]$Seconds = 3) {
    $from = (Get-SessionLog).Count
    & $Do
    Start-Sleep -Seconds $Seconds
    $log = Get-SessionLog
    return , @($log | Select-Object -Skip $from)
}
# 'breach: NAME at ...' lines as objects.
function Get-Breaches($Lines) {
    foreach ($line in $Lines) {
        if ($line -match '^\[\s*([\d.]+)\] breach: (\S+) at (\d+) cm, stress ([\d.]+) -> ([\d.]+)') {
            [pscustomobject]@{ at = [double]$Matches[1]; who = $Matches[2]; cm = [int]$Matches[3]
                before = [double]$Matches[4]; after = [double]$Matches[5] }
        }
    }
}
# True when somebody was frightened twice within two seconds.
function Test-Repeated($Breaches) {
    $last = @{}
    foreach ($b in $Breaches) {
        if ($last.ContainsKey($b.who) -and $b.at - $last[$b.who] -lt 1.9) { return $true }
        $last[$b.who] = $b.at
    }
    return $false
}

$out = Join-Path $repo ('out\tests\stress-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/SensesLog' = 1; 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0
        'Features/Search' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $suspects = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' })
    [void](Send-Stage 'navsample count=450 radius=7000' -Seconds 120)

    # ---- doors -------------------------------------------------------------------------
    $used = @{}
    $index = 0
    foreach ($action in 'kick', 'ram', 'explode') {
        $done = $false
        while (-not $done -and $index -lt $suspects.Count) {
            $s = $suspects[$index++]
            $doors = @((Send-Stage "doors near=$($s.id) range=700").Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) })
            $door = $doors | Where-Object { $_.open -eq '0' -and -not $used.ContainsKey($_.id) } |
                Sort-Object { [double]$_.dist } | Select-Object -First 1
            if (-not $door) { continue }
            $used[$door.id] = $true
            $p = $door.pos -split ','
            # beside the door, so that those near it are awake
            [void](Send-Stage "teleport who=player pos=$([double]$p[0] + 120),$([double]$p[1] + 120),$([double]$p[2] + 100)")
            Start-Sleep -Seconds 3
            $lines = Get-LogDuring { [void](Send-Stage "door id=$($door.id) who=player action=$action") } 4
            $breaches = @(Get-Breaches $lines)
            if (-not $breaches) { continue }   # nobody within earshot was awake: try another
            $done = $true
            Assert-That ($breaches.Count -ge 1) "$action of a door frightens those who hear it ($($breaches.Count): $(($breaches | ForEach-Object { "$($_.cm) cm $($_.before)->$($_.after)" }) -join ', '))"
            Assert-That (-not (Test-Repeated $breaches)) "$action counts once for each of them"
            $events = @($lines | Where-Object { $_ -match '\] door bang: ' }).Count
            Assert-That ($events -ge 1) "the game's door events for the $action reach the mod ($events)"
        }
        if (-not $done) { Assert-That $false "$action of a door frightens those who hear it (no door found where anyone did)" }
    }

    # ---- one bang reported more than once; a ram's noise -------------------------------
    # Stress only goes so high, so the listeners are the calmest there are, civilians before
    # suspects: they are not in the middle of a fire fight.
    function Get-Calmest([int]$Count) {
        $everyone = @(Get-Characters | Where-Object { $_.ai -eq '1' -and $_.role -ne 'swat' -and $_.down -eq '0' })
        @($everyone | ForEach-Object {
                $state = Get-State $_.id
                [pscustomobject]@{ id = $_.id; name = $state.name; role = $_.role; stress = [double]$state.stress }
            } | Sort-Object { $_.role -ne 'civilian' -or $_.stress -gt 0.8 }, stress | Select-Object -First $Count)
    }
    foreach ($tag in 'KickDoor', 'RamDoor') {
        $frights = 0
        foreach ($a in @(Get-Calmest 3)) {
            $where = (Get-State $a.id).pos
            $p = $where -split ','
            [void](Send-Stage "teleport who=player pos=$([double]$p[0] + 150),$([double]$p[1] + 150),$($p[2])")
            Start-Sleep -Seconds 3   # awake
            $lines = Get-LogDuring {
                [void](Send-Stage "noise who=player tag=$tag loud=2 pos=$where")
                [void](Send-Stage "noise who=player tag=$tag loud=2 pos=$where")
            } 1.5
            $mine = @(Get-Breaches $lines | Where-Object { $_.who -eq $a.name })
            $frights = $mine.Count
            if ($frights) { break }   # none: they did not hear it or could not be more frightened
        }
        Assert-That ($frights -eq 1) "two reports of one $tag frighten a listener once ($frights frights)"
        if ($frights) { Assert-That ($mine[0].after -gt $mine[0].before) "  and raise their stress ($($mine[0].before) -> $($mine[0].after))" }
        Start-Sleep -Seconds 3
    }

    # ---- screams -----------------------------------------------------------------------
    Start-Sleep -Seconds 5
    $calm = @(Get-Calmest 6)
    $listener = $calm[0]
    $screamer = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' -and $_.id -ne $listener.id } |
            Select-Object -First 1)[0]
    $screamerName = (Get-State $screamer.id).name
    # Only the two of them from here on: in a fire fight the listener gets shot, and the
    # screamer's own cries make the staged ones part of the same scream. (A parked character
    # is out of the game for good, which is why the screams come last.)
    [void](Send-Stage "park keep=$($listener.id),$($screamer.id)")
    # A listener already as frightened as they can be would not be seen to hear anything.
    [void](Send-Stage "set who=$($listener.id) stress=0.2")
    [void](Send-Stage "set who=$($listener.id) stress=-1")
    [void](Send-Stage "place shooter=$($listener.id) target=$($screamer.id) dist=300 covermin=0.5 seed=8" -Seconds 120)
    [void](Send-Stage 'release')
    $p = (Get-State $listener.id).pos -split ','
    [void](Send-Stage "teleport who=player pos=$([double]$p[0] + 150),$([double]$p[1] + 150),$($p[2])")
    Start-Sleep -Seconds 5
    $pattern = "scream: $screamerName \((.+)\) heard by $($listener.name) at (\d+) cm, stress ([\d.]+) -> ([\d.]+)"
    # Released, the screamer may have walked off by now: back beside the listener for the cry.
    $p = (Get-State $listener.id).pos -split ','
    [void](Send-Stage "teleport who=$($screamer.id) pos=$([double]$p[0] + 200),$($p[1]),$($p[2])")
    $lines = Get-LogDuring { [void](Send-Stage "voice who=$($screamer.id) key=[BARK]Pain") } 1.5
    $heard = @($lines | Where-Object { $_ -match $pattern })
    Assert-That ($heard.Count -eq 1) "a cry of pain is a scream to someone near ($($heard.Count))"
    if ($heard -and $heard[0] -match $pattern) {
        Assert-That ([double]$Matches[4] -ge [double]$Matches[3]) "  and does not calm them (stress $($Matches[3]) -> $($Matches[4]), $($Matches[2]) cm)"
    }
    # "No scream" says something only if the line was spoken: the game may refuse to cut into
    # one, so another cry is tried until one is heard.
    function Test-Spoken($Lines, $Key) {
        [bool]($Lines | Where-Object { $_.Contains("voice: $screamerName $Key") })
    }
    $again = $null
    foreach ($key in '[BARK]Flashed', '[BARK]Gassed', '[BARK]Pain') {
        $lines = Get-LogDuring { [void](Send-Stage "voice who=$($screamer.id) key=$key" -AllowFail) } 0.5
        if (Test-Spoken $lines $key) { $again = $lines; break }
    }
    Assert-That ($null -ne $again) 'a second cry is spoken at once'
    if ($null -ne $again) {
        Assert-That (-not ($again | Where-Object { $_ -match "scream: $screamerName " })) '  and is the same scream'
    }
    Start-Sleep -Seconds 4
    $lines = Get-LogDuring { [void](Send-Stage "voice who=$($screamer.id) key=[BARK]Hesitating" -AllowFail) } 1.5
    Assert-That (Test-Spoken $lines '[BARK]Hesitating') 'a hesitation is spoken'
    Assert-That (-not ($lines | Where-Object { $_ -match "scream: $screamerName \(\[BARK\]Hesitating" })) '  and is not a scream'
    Start-Sleep -Seconds 4
    # A cry of the screamer's own a moment before makes this one part of it, and the game does
    # not hand every staged noise to anyone: more than once, then.
    $died = $false
    foreach ($try in 1..5) {
        $lines = Get-LogDuring { [void](Send-Stage "noise who=$($screamer.id) tag=DeathScream loud=2") } 1.5
        $died = [bool]($lines | Where-Object { $_ -match "scream: $screamerName \(death\)" })
        if ($died) { break }
        Start-Sleep -Seconds 5
    }
    Assert-That $died 'a death scream is heard'

    $log = Get-SessionLog
    $faults = @($log | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $log | Where-Object { $_ -match 'So far this level' } | Select-Object -Last 1 | ForEach-Object { Write-Host "  $($_ -replace '^\[[^\]]+\] ', '')" }
    Write-Host "log: $(Save-SessionLog $out)"
}
finally {
    Stop-GameTest
}

if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the stress checks"; exit 1 }
Write-Host 'PASS'
