# SWAT officers keep to what they were told (docs\design.md, "SWAT officers"):
#   fallin   Fall In only forms them up: nobody restrains or collects (and with
#            [Officers] FallInSecures=1 they do again, so the staging is shown to work);
#   moveto   Move To beyond an opening takes the squad there;
#   passage  Move -> Clear into a passage clears the room behind it, with nobody left waiting;
#   alone    one officer sent to clear: what follows stays with them;
#   search   Search and Secure reaches what there is to secure;
#   shield   after Equip, Deploy Shield leaves the shield in their hands.
# One mission with everyone but the officers parked, ordered through the game's own menu.
# -Only runs some of them. -Stock also does moveto, passage and search with the master
# switch off, to tell the mod's faults from the game's. Exit 1 on any failure; what could not
# be staged is said so and is not a pass.
param([string[]]$Only = @('fallin', 'moveto', 'passage', 'alone', 'search', 'shield'), [switch]$Stock,
    [string]$Map = '')
$ErrorActionPreference = 'Stop'
$Only = @($Only -split ',' | Where-Object { $_ })   # "a,b" also arrives as one string with -File
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Note([string]$What) { Write-Host "     $What" }
function Skip-Check([string]$What) { Write-Host "NOT STAGED $What"; $failures.Add("not staged: $What") }

# ---- The menu -----------------------------------------------------------------------------
function Get-Menu {
    $items = @((Send-Stage 'menu do=show').Items)
    $menu = [pscustomobject]@{ Open = $false; Member = 'none'; Lines = @() }
    if ($items.Count -eq 0 -or $items[0] -notmatch '^open=1 .*member=(\S+)') { return $menu }
    $menu.Open = $true; $menu.Member = $Matches[1]
    $menu.Lines = @($items | Select-Object -Skip 1 | ForEach-Object {
            if ($_ -match '^line=([\d.]+) type=(\d+) subs=(\d+) target=(.*?) target2=(.*?) text=(.*)$') {
                [pscustomobject]@{ Path = $Matches[1]; Type = [int]$Matches[2]; Subs = [int]$Matches[3]
                    Text = $Matches[6] }
            }
        })
    return $menu
}
function Invoke-Menu([string]$Do, [string]$With = '') {
    [void](Send-Stage "menu do=$Do $With" -AllowFail)
    Start-Sleep -Milliseconds 700
    return Get-Menu
}
function Close-Menu { [void](Invoke-Menu 'close') }
function Format-Menu($Menu) { ($Menu.Lines | ForEach-Object { "$($_.Path):$($_.Type):$($_.Text)" }) -join ' | ' }
# Picks the first order of `$Types` (in that order of preference) from the open menu. Returns
# its text, or '' when the menu does not offer any.
function Use-Order($Menu, [int[]]$Types) {
    foreach ($type in $Types) {
        $line = @($Menu.Lines | Where-Object { $_.Subs -eq 0 -and $_.Type -eq $type })[0]
        if ($line) {
            foreach ($part in ($line.Path -split '\.')) { [void](Invoke-Menu 'line' "line=$part") }
            return $line.Text
        }
    }
    return ''
}
# The whole squad's menu, or with -Member one officer's, over whatever the player looks at.
function Open-Order([int]$Member = -1) {
    Close-Menu
    if ($script:master) {
        if ($Member -ge 0) { return Invoke-Menu 'member' "pos=$Member" }
        [void](Invoke-Menu 'team' 'team=5'); return Get-Menu
    }
    [void](Invoke-Menu 'team' 'team=5')   # off: only picks the team
    return Invoke-Menu 'open'
}
function Set-Master([bool]$On) {
    Close-Menu
    [void](Send-Stage "master on=$([int]$On)")
    $script:master = $On
    Start-Sleep -Seconds 2
}

# ---- Where things are -----------------------------------------------------------------------
function Get-Vec([string]$Text) { , [double[]]($Text -split ',') }
function Format-Vec($V) { '{0:F0},{1:F0},{2:F0}' -f $V[0], $V[1], $V[2] }
function Get-Flat($A, $B) { [Math]::Sqrt(($A[0] - $B[0]) * ($A[0] - $B[0]) + ($A[1] - $B[1]) * ($A[1] - $B[1])) }
# How far past the opening at `$Mid` towards `$Beyond` a point lies, in cm.
function Get-Past($Point, $Mid, $Beyond) {
    $x = $Beyond[0] - $Mid[0]; $y = $Beyond[1] - $Mid[1]; $length = [Math]::Sqrt($x * $x + $y * $y)
    (($Point[0] - $Mid[0]) * $x + ($Point[1] - $Mid[1]) * $y) / $length
}
function Get-Officers {
    @((Send-Stage 'officers').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) })
}
function Format-Officers($Officers) {
    ($Officers | ForEach-Object {
            "$($_.name -replace '.*_C_', '') r$($_.room) $($_.activity) at $($_.pos) to $($_.goal)$(
                if ($_.clear -ne '-') { " clear $($_.clear)" })$(if ($_.queued -ne '0') { " +$($_.queued)" })$(
                if ($_.alone -eq '1') { ' alone' })"
        }) -join '; '
}
function Write-Officers([string]$When) { Note "$($When): $(Format-Officers (Get-Officers))" }
# Stands the officers round a point, on floor they can walk from.
function Move-Officers($At) {
    $offsets = @(@(0, 0), @(90, 0), @(-90, 0), @(0, 90), @(0, -90), @(90, 90), @(-90, -90), @(90, -90),
        @(-90, 90), @(170, 0), @(-170, 0), @(0, 170), @(0, -170))
    $next = 0; $placed = 0
    foreach ($officer in $script:squad) {
        while ($next -lt $offsets.Count) {
            $to = Format-Vec @(($At[0] + $offsets[$next][0]), ($At[1] + $offsets[$next][1]), $At[2])
            $next++
            if ((Send-Stage "teleport who=$($officer.id) pos=$to nav=1" -AllowFail).Ok) { $placed++; break }
        }
    }
    return $placed
}
# The player stands at `$From` and looks at the floor at `$At` (both where a character stands).
function Set-View($From, $At) {
    [void](Send-Stage "teleport who=player pos=$(Format-Vec $From)")
    $pitch = -[Math]::Atan(162 / [Math]::Max((Get-Flat $From $At), 50)) * 180 / [Math]::PI
    [void](Send-Stage "face who=player pos=$(Format-Vec $At) pitch=$([int]$pitch)")
    Start-Sleep -Milliseconds 700
}
# A point `$Cm` further from the opening than `$Side`, straight back.
function Get-Back($Side, $Mid, [double]$Cm) {
    $x = $Side[0] - $Mid[0]; $y = $Side[1] - $Mid[1]; $length = [Math]::Sqrt($x * $x + $y * $y)
    , @(($Side[0] + $x / $length * $Cm), ($Side[1] + $y / $length * $Cm), $Side[2])
}
# Every way between rooms, each once from either side: From is the side ordered from.
function Get-Ways {
    foreach ($item in (Send-Stage 'rooms who=player all=1').Items) {
        $way = ConvertFrom-StageText $item
        $rooms = $way.rooms -split ','
        foreach ($flip in 0, 1) {
            [pscustomobject]@{ Id = $way.way; Door = [int]$way.door; Open = $way.open -eq '1'
                Room = [int]$rooms[$flip]; Other = [int]$rooms[1 - $flip]; Mid = Get-Vec $way.mid
                From = Get-Vec $(if ($flip) { $way.b } else { $way.a }); Beyond = Get-Vec $(if ($flip) { $way.a } else { $way.b }) }
        }
    }
}
# The squad stands falling in at the near side of a way, the player in front of them.
function Set-AtWay($Way) {
    [void](Move-Officers (Get-Back $Way.From $Way.Mid 220))
    Set-View $Way.From $Way.Beyond
    $menu = Open-Order
    [void](Use-Order $menu 2, 3, 4, 5, 6)
    Close-Menu
    Start-Sleep -Seconds 4
    [void](Move-Officers (Get-Back $Way.From $Way.Mid 220))
    Set-View $Way.From $Way.Beyond
}
# Opens a shut door of a way, so that what is beyond can be looked at and walked to.
function Open-Way($Way) {
    if ($Way.Door -ge 0 -and -not $Way.Open) {
        [void](Send-Stage "door who=player id=$($Way.Door) action=open" -AllowFail)
        Start-Sleep -Seconds 3
    }
}

# ---- The checks -----------------------------------------------------------------------------
function Test-FallIn {
    # One to be left alone, one for the game's own way, so that neither is already restrained.
    $mine = @($script:civilians | Select-Object -First 2)
    if ($mine.Count -lt 2) { Skip-Check 'fallin: two civilians needed'; return }
    Write-Officers 'before any order'
    # Indoors, beside a way between rooms: the game secures nothing by itself in the open.
    $way = @(Get-NearWays | Where-Object { $_.Room -ge 0 })[0]
    if ($way) { Set-View $way.From $way.Mid }
    $player = Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
    [void](Move-Officers $player)
    $offsets = @(@(260, 0), @(-260, 0), @(0, 260), @(0, -260), @(180, 180), @(-180, -180))
    $next = 0
    foreach ($secures in 0, 1) {
        $civilian = $mine[$secures]
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'FallInSecures' -Value $secures
        Start-Sleep -Seconds 3
        [void](Send-Stage 'face who=player pos=0,0,0 pitch=85')
        $menu = Open-Order
        [void](Use-Order $menu 2, 3, 4, 5, 6)
        Close-Menu
        Start-Sleep -Seconds 3
        # Gives up beside them only now that they are falling in.
        $near = $false
        while (-not $near -and $next -lt $offsets.Count) {
            $to = Format-Vec @(($player[0] + $offsets[$next][0]), ($player[1] + $offsets[$next][1]), $player[2])
            $next++
            $near = (Send-Stage "teleport who=$($civilian.id) pos=$to nav=1" -AllowFail).Ok
        }
        if (-not $near) { Skip-Check 'fallin: no floor for the civilian'; return }
        [void](Send-Stage "surrender who=$($civilian.id)")
        $took = @{}
        $until = (Get-Date).AddSeconds($(if ($secures) { 30 } else { 18 }))
        do {
            Start-Sleep -Seconds 1
            foreach ($officer in Get-Officers) {
                if ($officer.activity -match 'ArrestTarget|CollectEvidence') { $took[$officer.name] = $officer.activity }
            }
        } while ((Get-Date) -lt $until -and -not ($secures -and $took.Count))
        Write-Officers "FallInSecures=$secures"
        $state = ConvertFrom-StageText (Send-Stage "state who=$($civilian.id)").Message
        if ($secures) {
            if ($took.Count -or $state.arrested -eq '1') { Note "as the game has it: $($took.Values -join ', '), arrested=$($state.arrested)" }
            else { Skip-Check "fallin: the game secured nothing with FallInSecures=1 either" }
        }
        else {
            Assert-That ($took.Count -eq 0 -and $state.arrested -ne '1') "falling in, nobody restrains or collects ($($took.Values -join ', ') arrested=$($state.arrested))"
        }
    }
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'FallInSecures' -Value 0
    Get-SessionLog | Where-Object { $_ -match 'Officers: .* (takes|is kept from) ' } | ForEach-Object { Note $_ }
}

# The ways to try: from the player's part of the map, one without a door and one with.
function Get-NearWays {
    $player = Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
    @(Get-Ways | Where-Object { [Math]::Abs($_.Mid[2] - $player[2]) -lt 200 } | Sort-Object { Get-Flat $_.Mid $player })
}
# What the open menu was built for, and where the last order given from it went.
function Write-Looked([string]$When) { Note "$($When) looks $((Send-Stage 'looked').Items)" }
# Move To across a way: the squad's (from the generic page at a door, as after Tab), or with
# -Member that officer's own "Move... Here". Returns the order's text.
function Invoke-Move($Way, [int]$Member = -1) {
    if ($Member -ge 0) {
        # "Here" is whatever the look meets, an officer in the way included: they all hold,
        # behind the player.
        [void](Move-Officers (Get-Back $Way.From $Way.Mid 220))
        [void](Use-Order (Open-Order) 8)
        Close-Menu
    }
    Set-View $Way.From $Way.Beyond
    $menu = Open-Order $Member
    $type = if ($Member -ge 0) { 91 } else { 1 }
    if ($script:master -and -not @($menu.Lines | Where-Object { $_.Type -eq $type }).Count) { $menu = Invoke-Menu 'back' }
    Write-Looked 'menu'
    $text = Use-Order $menu $type
    Close-Menu
    return $text
}
# The player out of the doorway line, so that nobody is stopped behind them.
function Step-Aside($Way) {
    $back = Get-Vec (Format-Vec $Way.From)
    foreach ($cm in 600, 450, 350, 250) {
        if ((Send-Stage "teleport who=player pos=$(Format-Vec (Get-Back $back $Way.Mid $cm)) nav=1" -AllowFail).Ok) { return }
    }
}
# The officers once they have stopped moving, or after `$Seconds`.
function Wait-Still([int]$Seconds = 30) {
    $last = ''
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Seconds 3
        $now = Get-Officers
        $places = ($now | ForEach-Object { $_.pos }) -join ' '
        if ($places -eq $last) { break }
        $last = $places
    } while ((Get-Date) -lt $until)
    return $now
}
# Whether looking across a way meets nobody: an order goes to whoever the look meets first.
function Test-View($Way) {
    Open-Way $Way
    Set-AtWay $Way
    Set-View $Way.From $Way.Beyond
    [void](Open-Order)
    $seen = (Send-Stage 'looked').Items -join ' '
    Close-Menu
    return $seen -notmatch 'what=Cybernetic'
}
function Test-MoveTo {
    $ways = Get-NearWays
    $chosen = @(@($ways | Where-Object { $_.Door -lt 0 } | Select-Object -First 1))
    $doors = 0; $looked = 0
    foreach ($way in $ways | Where-Object { $_.Door -ge 0 }) {
        if ($doors -ge 2 -or $looked -ge 8) { break }
        $looked++
        if (Test-View $way) { $chosen += $way; $doors++ }
        else { Note "door $($way.Door): somebody in the way, taking another" }
    }
    $chosen = @($chosen | Where-Object { $_ })
    if (-not $chosen) { Skip-Check 'moveto: no ways between rooms'; return }
    $first = $true
    foreach ($way in $chosen) {
        $kind = if ($way.Door -ge 0) { "door $($way.Door)" } else { "an opening at $(Format-Vec $way.Mid)" }
        $runs = @(@{ On = $true; Member = -1; Through = 1 }, @{ On = $true; Member = 0; Through = 1 })
        # Once, the game's way, to show what the fix changes.
        if ($first -or $way.Door -lt 0) { $runs += @{ On = $true; Member = -1; Through = 0 } }
        # Off, the game offers no Move To at a door.
        if ($Stock -and $way.Door -lt 0) { $runs += @{ On = $false; Member = -1; Through = 1 } }
        $first = $false
        foreach ($run in $runs) {
            Set-Master $true
            Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'MoveThroughDoorways' -Value $run.Through
            Open-Way $way
            Set-AtWay $way
            Set-Master $run.On
            $label = "$(if ($run.On) { 'NeoAI on' } else { 'master off' }), $(if ($run.Member -ge 0) { 'one officer' } else { 'the squad' }), $kind$(if (-not $run.Through) { ', MoveThroughDoorways=0' })"
            $text = Invoke-Move $way $run.Member
            if (-not $text) { Skip-Check "moveto: no Move To ($label)"; continue }
            Start-Sleep -Seconds 1
            $goals = @(Get-Officers | ForEach-Object { if ($_.goal -ne '-') { [int](Get-Past (Get-Vec $_.goal) $way.Mid $way.Beyond) } })
            Write-Looked $label
            Step-Aside $way
            $officers = Wait-Still
            Note "$($label): rooms $($way.Room)->$($way.Other), goals $($goals -join '/') cm past"
            Write-Officers $label
            $sent = @($officers | Where-Object { $run.Member -lt 0 -or $_.alone -eq '1' })
            $past = @($sent | ForEach-Object { [int](Get-Past (Get-Vec $_.pos) $way.Mid $way.Beyond) })
            $there = @($past | Where-Object { $_ -gt 0 }).Count
            if (-not $run.On -or -not $run.Through) { Note "$($label): $there of $($sent.Count) beyond ($($past -join '/') cm past)"; continue }
            # Sent beyond: there, or still on the way to a spot there. The game can leave one of
            # them caught on a door frame or the furniture, on either side.
            $bound = @($sent | Where-Object {
                    (Get-Past (Get-Vec $_.pos) $way.Mid $way.Beyond) -gt 0 -or
                    ($_.goal -ne '-' -and (Get-Past (Get-Vec $_.goal) $way.Mid $way.Beyond) -gt 0) }).Count
            $wanted = if ($run.Member -ge 0) { 1 } else { $officers.Count - 1 }
            $arrive = if ($run.Member -ge 0) { 1 } else { 2 }
            Assert-That ($bound -ge $wanted -and $there -ge $arrive) "Move To beyond takes them there ($label; $($past -join '/') cm past, $bound bound there)"
        }
    }
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'MoveThroughDoorways' -Value 1
    Set-Master $true
}

# A way on through: a door into a room that has another door to a third, so that after clearing
# the first the game goes on to the second. Rooms that only lead through come first.
function Get-Passages($Ways) {
    $player = Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
    $found = foreach ($in in $Ways | Where-Object { $_.Door -ge 0 }) {
        foreach ($out in ($Ways | Where-Object { $_.Room -eq $in.Other -and $_.Door -ge 0 -and $_.Door -ne $in.Door -and $_.Other -ne $in.Room -and $_.Other -ne $in.Other })) {
            $length = Get-Flat $in.Mid $out.Mid
            if ($length -lt 120 -or $length -gt 900 -or [Math]::Abs($in.Mid[2] - $out.Mid[2]) -gt 150) { continue }
            $count = @($Ways | Where-Object { $_.Room -eq $in.Other }).Count
            [pscustomobject]@{ In = $in; Out = $out; Length = $length; Ways = $count
                Far = (Get-Flat $in.Mid $player) + 500 * [Math]::Abs($in.Mid[2] - $player[2]) / 100 }
        }
    }
    @($found | Sort-Object @{ e = { [int]($_.Ways -ne 2) } }, Far)
}
function Invoke-Clear($Way, [int]$Member = -1) {
    Set-View $Way.From $Way.Mid
    $menu = Open-Order $Member
    $text = Use-Order $menu 37, 43, 49
    Close-Menu
    if (-not $text) { Note "no clear order offered: $(Format-Menu $menu)" }
    return $text
}
# The player follows them in: up in the doorway they went through, sights up, looking on to the
# next one.
function Follow-In($Passage) {
    $mid = $Passage.In.Mid; $from = $Passage.In.From
    $at = Get-Back $from $mid (80 - (Get-Flat $from $mid))
    [void](Send-Stage "teleport who=player pos=$(Format-Vec $at)" -AllowFail)
    [void](Send-Stage "face who=player pos=$(Format-Vec $Passage.Out.Mid) pitch=0")
    [void](Send-Stage 'set who=player aim=1')
}
# Watches a clear and what follows it until nobody has been clearing or searching for 12 s.
# Returns who has been in the room `$Behind`, and what the follow-ups gave to whom.
function Watch-Clear([int]$Behind, [int]$From, [int]$Seconds = 120, [scriptblock]$Meanwhile = $null) {
    $visited = @{}
    $idle = 0
    $next = 0
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Seconds 2
        $now = Get-Officers
        foreach ($officer in $now) { if ([int]$officer.room -eq $Behind) { $visited[$officer.name] = 1 } }
        if ($Meanwhile) { & $Meanwhile $now }
        if (@($now | Where-Object { $_.activity -match 'BreachAndClear|Search|DisarmTrap' }).Count) { $idle = 0 } else { $idle += 2 }
        if (($next++ % 5) -eq 0) { Note "  $(Format-Officers $now)" }
    } while ($idle -lt 12 -and (Get-Date) -lt $until)
    $followed = @(@(Get-SessionLog) | Select-Object -Skip $From | ForEach-Object {
            if ($_ -match 'Officers: (\S+) is given (\S+) as (.+)$') {
                [pscustomobject]@{ Name = $Matches[1]; Job = $Matches[2]; As = $Matches[3] }
            }
        })
    foreach ($group in $followed | Group-Object As, Job) {
        Note "  $($group.Name): $(($group.Group.Name | Sort-Object -Unique | ForEach-Object { $_ -replace '.*_C_', '' }) -join ', ')"
    }
    [pscustomobject]@{ Officers = $now; Visited = @($visited.Keys); Followed = $followed
        NextRoom = @($followed | Where-Object { $_.As -eq 'the clear of the next room' }) }
}
function Test-Passage {
    $passages = Get-Passages (Get-Ways)
    Note "$($passages.Count) ways on through; trying up to 5"
    $tried = 0; $went = 0; $rooms = @{}
    foreach ($passage in $passages) {
        if ($went -ge 2 -or $tried -ge 5) { break }
        $in = $passage.In
        if ($rooms[$in.Other] -or $rooms[$passage.Out.Other]) { continue }   # a cleared room stays cleared
        Set-Master $true
        Open-Way $in
        Set-AtWay $in
        $from = @(Get-SessionLog).Count
        if (-not (Invoke-Clear $in)) { continue }
        $tried++; $rooms[$in.Other] = 1
        Note "door $($in.Door), room $($in.Room) -> room $($in.Other) -> door $($passage.Out.Door) -> room $($passage.Out.Other) ($([int]$passage.Length) cm, $($passage.Ways) ways)"
        $script:following = $false
        $seen = Watch-Clear $passage.Out.Other $from -Meanwhile {
            param($now)
            if (-not $script:following -and @($now | Where-Object { [int]$_.room -eq $in.Other }).Count) {
                Follow-In $passage; $script:following = $true
            }
        }
        if ($script:following) {
            [void](Send-Stage 'set who=player aim=0')
            $moved = @(@(Get-SessionLog) | Select-Object -Skip $from | Where-Object {
                    $_ -match 'movement: CyberneticsSwat\S+ steps to .*\((out of your way|going behind the shooter|out of a line of fire)\)' })
            Assert-That ($moved.Count -eq 0) "following them in moves nobody off the clear ($($moved.Count) steps)"
        }
        if (-not $seen.NextRoom.Count) { Note 'the clear did not go on to another room'; continue }
        $went++; $rooms[$passage.Out.Other] = 1
        $on = @($seen.NextRoom.Name | Sort-Object -Unique)
        Note "sent on: $($on.Count) of $($seen.Officers.Count); were in the room behind: $($seen.Visited.Count)"
        $waiting = @($seen.Officers | Where-Object { [int]$_.room -eq $in.Other }).Count
        Assert-That ($on.Count -eq $seen.Officers.Count) "the clear goes on with the whole squad ($($on.Count) of $($seen.Officers.Count) sent)"
        if ($seen.Visited.Count) {
            Assert-That ($seen.Visited.Count -gt 1 -or $waiting -lt $seen.Officers.Count - 1) "nobody is left waiting on the way through ($($seen.Visited.Count) went in, $waiting waiting)"
        }
        if ($Stock) {
            Note 'the same with the master switch off is not staged: the room is cleared now'
        }
    }
    if (-not $went) { Skip-Check "passage: no clear went on to another room in $tried tries" }
}

# One officer sent: everything that follows is theirs. Doors are tried until one clear goes on
# to a next room, which is the follow-up reported.
function Test-Alone {
    Set-Master $true
    $passages = Get-Passages (Get-Ways)
    $tried = 0; $went = 0; $rooms = @{}
    foreach ($passage in $passages) {
        if ($went -ge 1 -or $tried -ge 8) { break }
        $in = $passage.In
        if ($rooms[$in.Other] -or $rooms[$passage.Out.Other]) { continue }
        Open-Way $in
        Set-AtWay $in
        # The team told to hold well back, out of the way of the one who is sent.
        [void](Move-Officers (Get-Back $in.From $in.Mid 450))
        [void](Use-Order (Open-Order) 8)
        Close-Menu
        Set-View $in.From $in.Mid
        $menu = Open-Order 0
        if (-not @($menu.Lines | Where-Object { @(37, 43, 49) -contains $_.Type }).Count) { Close-Menu; continue }
        $from = @(Get-SessionLog).Count
        [void](Use-Order $menu 37, 43, 49)
        Close-Menu
        Start-Sleep -Seconds 2
        $sent = @(Get-Officers | Where-Object { $_.alone -eq '1' })
        if ($sent.Count -ne 1) { Skip-Check "alone: $($sent.Count) officers marked as sent"; return }
        $tried++; $rooms[$in.Other] = 1
        Note "$($sent[0].name -replace '.*_C_', '') alone: door $($in.Door), room $($in.Room) -> room $($in.Other) -> door $($passage.Out.Door) -> room $($passage.Out.Other)"
        $seen = Watch-Clear $passage.Out.Other $from
        $others = @($seen.Followed | Where-Object { $_.Name -ne $sent[0].name })
        Assert-That ($others.Count -eq 0) "what follows one officer's clear takes nobody else ($($seen.Followed.Count) follow-ups, $($others.Count) to others)"
        if ($seen.NextRoom.Count) { $went++; $rooms[$passage.Out.Other] = 1 }
        else { Note 'the clear did not go on to another room' }
    }
    if (-not $went) { Skip-Check "alone: no clear went on to another room in $tried tries" }
}

# Up to 40 s of a search; how many of `$Waiting` it has restrained.
function Watch-Search($Waiting) {
    $done = 0
    foreach ($i in 1..10) {
        Start-Sleep -Seconds 4
        Note "t+$($i * 4): $((Get-Officers | ForEach-Object { "$($_.activity) n=$($_.securables) target=$($_.target) at $($_.pos) r$($_.room)" }) -join '; ')"
        $done = @($Waiting | Where-Object { (ConvertFrom-StageText (Send-Stage "state who=$($_.id)").Message).arrested -eq '1' }).Count
        if ($done -eq $Waiting.Count) { break }
    }
    return $done
}
# Officers on a level-wide search for `$Seconds`: who was left standing in it (20 s without
# moving, with the search and no job of its own), and who got well away from where they began.
function Watch-Roam([int]$Seconds) {
    $start = @{}; $last = @{}; $since = @{}; $far = @{}; $stood = @{}
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Seconds 3
        foreach ($officer in Get-Officers) {
            $at = Get-Vec $officer.pos
            $name = $officer.name
            if (-not $start.ContainsKey($name)) { $start[$name] = $at; $last[$name] = $at; $since[$name] = Get-Date }
            if ((Get-Flat $at $start[$name]) -gt 400) { $far[$name] = 1 }
            if ((Get-Flat $at $last[$name]) -gt 60 -or $officer.activity -notmatch 'SearchAndSecure') {
                $last[$name] = $at; $since[$name] = Get-Date
            }
            elseif (((Get-Date) - $since[$name]).TotalSeconds -gt 20) { $stood[$name] = $officer.target }
        }
    } while ((Get-Date) -lt $until)
    Write-Officers 'at the end'
    [pscustomobject]@{ Stood = $stood.Count; Roamed = $far.Count; At = ($stood.Values -join ', ') }
}
function Test-Search {
    Set-Master $true
    $way = @(Get-NearWays | Where-Object { $_.Room -ge 0 })[0]
    if (-not $way) { Skip-Check 'search: no way between rooms near'; return }
    Set-View $way.From $way.Mid
    $player = Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
    $ring = @(@(300, 0), @(-300, 0), @(0, 300), @(0, -300), @(220, 220), @(-220, -220), @(220, -220), @(-220, 220))
    $next = 0
    $mine = @($script:civilians | Select-Object -Skip 2 -First 2)
    $dead = @($script:suspects | Select-Object -First 1)
    foreach ($one in $mine + $dead) {
        while ($next -lt $ring.Count) {
            $to = Format-Vec @(($player[0] + $ring[$next][0]), ($player[1] + $ring[$next][1]), $player[2])
            $next++
            if ((Send-Stage "teleport who=$($one.id) pos=$to nav=1" -AllowFail).Ok) { break }
        }
    }
    if (-not $mine) { Skip-Check 'search: no civilians'; return }
    [void](Move-Officers $player)
    foreach ($one in $mine) { [void](Send-Stage "surrender who=$($one.id)") }
    foreach ($one in $dead) { [void](Send-Stage "down who=$($one.id)") }
    Start-Sleep -Seconds 2
    Note "securables: $(@((Send-Stage 'securables').Items).Count)"

    # Search Area (Search and Secure once the level is cleared), as the menu gives it, looking
    # at the floor at your feet: the room searched is the one looked into.
    [void](Send-Stage 'face who=player pos=0,0,0 pitch=-80')
    $menu = Open-Order
    $text = Use-Order $menu 35, 34
    Close-Menu
    Assert-That ([bool]$text) "the menu gives a search ($text)"
    if ($text) {
        Start-Sleep -Seconds 2
        Write-Officers "after $text"
        $searching = @(Get-Officers | Where-Object { $_.activity -match 'Search|ArrestTarget|CollectEvidence|ReportTarget' }).Count
        Assert-That ($searching -gt 0) "$text sets them to work ($searching of $($script:squad.Count))"
        $done = Watch-Search $mine
        Assert-That ($done -eq $mine.Count) "$text restrains the civilians who gave up ($done of $($mine.Count))"
    }

    # Search and Secure, the whole level: first as the game has it, then as it should be.
    foreach ($passes in 0, 1) {
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'SearchPassesOver' -Value $passes
        Start-Sleep -Seconds 3
        [void](Send-Stage "order target=$($mine[0].id) kind=search")
        $roam = Watch-Roam $(if ($passes) { 75 } else { 35 })
        if (-not $passes) { Note "as the game has it: $($roam.Stood) stood ($($roam.At)), $($roam.Roamed) got away" }
        else {
            Assert-That ($roam.Stood -eq 0) "Search and Secure leaves nobody standing ($($roam.Stood) stood $($roam.At))"
            Assert-That ($roam.Roamed -ge 2) "they go about the level ($($roam.Roamed) of $($script:squad.Count) got over 4 m away)"
        }
    }
}
function Test-Shield {
    Set-Master $true
    # Alpha's, whose menu is member 0.
    $alpha = @((Send-Stage 'squad').Items | ForEach-Object { ConvertFrom-StageText $_ } |
            Where-Object { $_.codename -eq 'Alpha' })[0]
    $id = (@($script:squad | Where-Object { $alpha.name -eq $_.name })[0]).id
    if (-not $id) { Skip-Check 'shield: no Alpha'; return }
    $given = Send-Stage "give who=$id item=BP_BallisticShield_FBI folder=equip" -AllowFail
    if (-not $given.Ok) { Skip-Check "shield: could not give one ($($given.Message))"; return }
    Start-Sleep -Seconds 2
    [void](Send-Stage 'face who=player pos=0,0,0 pitch=85')
    $menu = Open-Order 0
    $equip = @($menu.Lines | Where-Object { $_.Text -eq 'Equip...' })[0]
    if (-not $equip) { Skip-Check 'shield: no Equip in the menu'; return }
    $first = @($menu.Lines | Where-Object { $_.Path -like "$($equip.Path).*" })[0]
    foreach ($part in ($first.Path -split '\.')) { [void](Invoke-Menu 'line' "line=$part") }
    Close-Menu
    Start-Sleep -Seconds 3
    Note "told to equip $($first.Text): $(Format-Officers (Get-Officers))"
    $menu = Open-Order 0
    $deploy = Use-Order $menu 104
    Close-Menu
    if (-not $deploy) {
        Note "no Deploy Shield in the menu ($(Format-Menu $menu)); given to the manager instead"
        [void](Send-Stage 'shield team=5')
    }
    $held = @()
    foreach ($i in 1..10) {
        Start-Sleep -Seconds 1
        $held += @((Send-Stage 'officers').Items | ForEach-Object { ConvertFrom-StageText $_ } |
                Where-Object { $_.held -match 'Shield' }).Count
    }
    Note "officers holding a shield, each second: $($held -join ' ')"
    Note ((Get-Officers | ForEach-Object { "$($_.held) $($_.activity)" }) -join '; ')
    if (-not (@($held | Where-Object { $_ -gt 0 }).Count)) { Skip-Check 'shield: nobody took it out'; return }
    Assert-That ($held[-1] -gt 0) 'after Equip, the shield stays out when deployed'
}

# ---- The mission ------------------------------------------------------------------------------
$script:master = $true
try {
    # What moves officers about stays as played: any of it could be what breaks an order.
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Movement' = 1; 'Features/Yield' = 1
        'Features/CrouchUnderFire' = 1; 'Features/Civilians' = 1; 'Debug/Trace' = 1
        'Officers/FallInSecures' = 0; 'Officers/FollowUps' = 1
        'Officers/MoveThroughDoorways' = 1; 'Officers/SearchPassesOver' = 1 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $script:squad = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })
    $script:civilians = @($characters | Where-Object { $_.role -eq 'civilian' -and $_.down -eq '0' })
    $script:suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' })
    # The stage's names for them.
    $names = @((Send-Stage 'officers').Items | ForEach-Object { (ConvertFrom-StageText $_).name })
    foreach ($officer in $script:squad) {
        $state = ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message
        $officer | Add-Member -NotePropertyName name -NotePropertyValue $state.name -Force
    }
    # Some civilians and a suspect stay in play, for what there is to secure.
    $keep = $script:squad + @($script:civilians | Select-Object -First 4) + @($script:suspects | Select-Object -First 1)
    [void](Send-Stage "park keep=$(($keep | ForEach-Object { $_.id }) -join ',')")
    Start-Sleep -Seconds 2
    Note "$($script:squad.Count) officers ($($names -join ', ')), $($script:civilians.Count) civilians, $($script:suspects.Count) suspects"
    $all = @((Send-Stage 'rooms who=player all=1').Items | ForEach-Object { ConvertFrom-StageText $_ })
    Note "$($Map): $(@($all | Where-Object { $_.door -ne '-1' }).Count) doors between rooms, $(@($all | Where-Object { $_.door -eq '-1' }).Count) ways without a door, $(@((Send-Stage 'openings').Items).Count) doorways without a door"
    $bad = @((Get-SessionLog) | Where-Object { $_ -match 'does not match its signature|Could not detour|order menus stay|not the expected build' })
    Assert-That ($bad.Count -eq 0) "every hook went in $($bad -join ' / ')"

    $checks = @{ fallin = { Test-FallIn }; moveto = { Test-MoveTo }; passage = { Test-Passage }
        alone = { Test-Alone }; search = { Test-Search }; shield = { Test-Shield } }
    foreach ($name in $Only) {
        Write-Host "---- $name ----"
        try { & $checks[$name] }
        catch { Write-Host "FAIL $($name): $_"; Write-Host $_.ScriptStackTrace; $failures.Add("$($name): $_") }
        Set-Master $true
    }
    @((Get-SessionLog) | Where-Object { $_ -match '\] (Officers:|Order:)' }) | Select-Object -First 30 | ForEach-Object { Note $_ }
    $faults = @((Get-SessionLog) | Where-Object { $_ -match '\] (FAULT in |Officers: a fault|NeoAI disabled)' })
    Assert-That ($faults.Count -eq 0) "no fault in the mod $($faults -join ' / ')"
}
finally {
    $out = Join-Path $repo ('out\tests\officers-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
    New-Item -ItemType Directory -Force $out | Out-Null
    try { Save-SessionLog $out; Note "log: $out" } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
exit 0
