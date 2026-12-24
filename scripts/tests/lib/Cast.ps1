# Whom a check or probe stages with, and where. Dot-source after importing GameTest.
#
# The mod no longer knows a character once it is parked under the map, and parking cannot be
# undone. So the suspects still to be used are never parked: everyone else goes at the start,
# and a suspect only once finished with. Once a mission is open: Initialize-Cast, then
# Find-Doors if doors are wanted. (A script's own variables are the same as $script: ones, so
# the names kept here all begin with cast.)

$script:castInPlay = [System.Collections.Generic.List[int]]::new()    # suspects not parked
$script:castWaiting = [System.Collections.Generic.List[int]]::new()   # of those, free to take
$script:castDoors = [System.Collections.Generic.Queue[object]]::new()

function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
function Gap($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }
function Set-Setting($Section, $Key, $Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section $Section -Key $Key -Value $Value
    Start-Sleep -Seconds 2.5   # the mod re-reads the ini every couple of seconds
}

# ---- time --------------------------------------------------------------------------------
# A game in the background can run slowly, and what is timed against it then says nothing.
# Frames a second and game seconds per second, over a second.
function Measure-Clock {
    $before = Fields 'clock'
    $began = Get-Date
    Start-Sleep -Seconds 1
    $after = Fields 'clock'
    $wall = ((Get-Date) - $began).TotalSeconds
    [pscustomobject]@{ fps = ([double]$after.frames - [double]$before.frames) / $wall
        rate = ([double]$after.time - [double]$before.time) / $wall }
}
# Why nothing can be timed just now; nothing when it can.
function Get-Slow {
    $clock = Measure-Clock
    if ($clock.fps -ge 20 -and $clock.rate -ge 0.8) { return $null }
    return 'the game ran at {0:0} frames a second, {1:0.00} times real time' -f $clock.fps, $clock.rate
}

# ---- the log -----------------------------------------------------------------------------
function Get-LogMark { (Get-SessionLog).Count }
# The lines matching $Pattern written since mark $From. Wrap the call in @().
function Get-Lines([int]$From, [string]$Pattern) {
    $log = Get-SessionLog
    $log | Select-Object -Skip $From | Where-Object { $_ -match $Pattern }
}
# Rounds $Name has put through cover since mark $From (Debug Trace).
function Get-Through([string]$Name, [int]$From) {
    $rounds = 0
    foreach ($line in @(Get-Lines $From "through cover ${Name}: [a-z]+, \d+ of \d+ rounds")) {
        if ($line -match ', (\d+) of \d+ rounds') { $rounds += [int]$Matches[1] }
    }
    return $rounds
}
# Grenades and launcher shots $Name has set about since mark $From.
function Get-Throws([string]$Name, [int]$From) {
    @(Get-Lines $From "TACTICS ${Name}: (throws|fires a launcher) at").Count
}

# ---- suspects ----------------------------------------------------------------------------
function Update-Parked { [void](Stage "park keep=$((@($script:castInPlay) + -1) -join ',')") }
# The armed suspects on their feet are the cast; everyone else goes. Returns how many.
function Initialize-Cast {
    $script:castInPlay.Clear(); $script:castWaiting.Clear(); $script:castDoors.Clear()
    foreach ($c in @(Get-Characters)) {
        if ($c.role -eq 'suspect' -and $c.armed -eq '1' -and $c.down -eq '0') {
            $script:castInPlay.Add([int]$c.id); $script:castWaiting.Add([int]$c.id)
        }
    }
    Update-Parked
    return $script:castInPlay.Count
}
# The next free one still standing, of at least $Skill (2 and up are the practised); nothing
# when there is none. -Again: to the back of the line, to be used again.
function Get-Suspect {
    param([int]$Skill = -1, [switch]$Again)
    foreach ($id in @($script:castWaiting)) {
        $state = Fields "state who=$id"
        if ($state.down -ne '0' -or $state.surrendered -ne '0') { [void]$script:castWaiting.Remove($id); continue }
        if ($Skill -ge 0 -and [int](Fields "mind who=$id").skill -lt $Skill) { continue }
        [void]$script:castWaiting.Remove($id)
        if ($Again) { $script:castWaiting.Add($id) }
        return $id
    }
    return $null
}
function Restore-Suspect([int]$Id) { if (-not $script:castWaiting.Contains($Id)) { $script:castWaiting.Add($Id) } }
# Finished with: out of everyone's way for good.
function Remove-Suspect([int[]]$Ids) {
    foreach ($id in $Ids) { [void]$script:castInPlay.Remove($id); [void]$script:castWaiting.Remove($id) }
    Update-Parked
}
# How the log names them.
function Get-Name([int]$Id) { (Fields "state who=$Id").name }

# ---- doors -------------------------------------------------------------------------------
# The shut doors of the rooms the cast stands in, each with a standing point either side:
# found once, before anyone is moved. Returns how many.
function Find-Doors {
    $seen = @{}
    foreach ($id in @($script:castInPlay)) {
        foreach ($item in (Stage "rooms who=$id").Items) {
            $way = ConvertFrom-StageText $item
            if ([int]$way.door -lt 0 -or $way.open -ne '0' -or $seen[$way.door]) { continue }
            $seen[$way.door] = $true
            $script:castDoors.Enqueue([pscustomobject]@{ id = [int]$way.door; mid = Point $way.mid
                    mine = Point $way.mine; beyond = Point $way.beyond })
        }
        if ($script:castDoors.Count -ge 30) { break }
    }
    return $script:castDoors.Count
}
function Test-Shut([int]$Door) {
    foreach ($item in (Stage 'doors range=100000').Items) {
        $d = ConvertFrom-StageText $item
        if ([int]$d.id -eq $Door) { return $d.open -eq '0' }
    }
    return $false
}
# The next door that can still be shut (a kicked one stays open), round and round.
function Get-Door {
    for ($i = $script:castDoors.Count; $i -gt 0; $i--) {
        $door = $script:castDoors.Dequeue()
        $script:castDoors.Enqueue($door)
        [void](Stage "door id=$($door.id) action=close")
        if (Test-Shut $door.id) { return $door }
    }
    return $null
}
# A suspect and a shut door to put them at (mine: their side of it); nothing when either has
# run out.
function Get-AtDoor {
    param([int]$Skill = -1, [switch]$Again)
    $who = Get-Suspect -Skill $Skill -Again:$Again
    if ($null -eq $who) { return $null }
    $door = Get-Door
    if (-not $door) { Restore-Suspect $who; return $null }
    return [pscustomobject]@{ who = $who; door = $door.id; mid = $door.mid; mine = $door.mine; beyond = $door.beyond }
}
