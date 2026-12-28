# SWAT officers keep to what they were told (docs\design.md, "SWAT officers"):
#   fallin   Fall In only forms them up: nobody restrains or collects (and with
#            [Officers] FallInSecures=1 they do again, so the staging is shown to work);
#   moveto   Move To beyond an opening takes the squad there;
#   passage  Move -> Clear into a passage clears the room behind it, with nobody left waiting;
#   alone    one officer sent to clear: what follows stays with them;
#   search   Search and Secure reaches what there is to secure;
#   shield   after Equip, Deploy Shield leaves the shield in their hands;
#   yield    an officer on no job still gets out of the player's way and line of fire.
#   wait     Move -> Clear: nobody goes in before all it was given to are there; one officer
#            alone waits for nobody.
# No result counts while the player stood in the officers' way (the staging puts the player
# behind them, and says so from where they all are).
# One mission with everyone but the officers parked, ordered through the game's own menu.
# -Only runs some of them. -Stock also does moveto, passage and search with the master
# switch off, to tell the mod's faults from the game's. Exit 1 on any failure; what could not
# be staged is said so and is not a pass.
param([string[]]$Only = @('fallin', 'yield', 'moveto', 'passage', 'alone', 'search', 'shield'), [switch]$Stock,
    [string]$Map = '', [string]$Into = '', [double]$Above = 0, [switch]$Follow, [switch]$FromBehind, [int]$Team = 5, [switch]$Vanilla, [switch]$Aim, [int]$ThenHold = 0,
    [string]$Cases = '')   # wait: only the cases whose name matches
$ErrorActionPreference = 'Stop'
$Only = @($Only -split ',' | Where-Object { $_ })   # "a,b" also arrives as one string with -File
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
$script:looks = 0; $script:blocked = @{}   # the player in the officers' way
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
# The whole squad's menu (or -Team 1, red, or 2, blue), or with -Member one officer's, over
# whatever the player looks at.
function Open-Order([int]$Member = -1, [int]$Of = 5) {
    Close-Menu
    if ($script:master) {
        if ($Member -ge 0) { return Invoke-Menu 'member' "pos=$Member" }
        [void](Invoke-Menu 'team' "team=$Of"); return Get-Menu
    }
    [void](Invoke-Menu 'team' "team=$Of")   # off: only picks the team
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
                if ($_.alone -eq '1') { ' alone' })$(if ($_.move -eq '3') { " walking $($_.speed)" })$(
                if ($_.inside -ne '-') { " inside $($_.inside)" })"
        }) -join '; '
}
function Write-Officers([string]$When) { Note "$($When): $(Format-Officers (Get-Officers))" }
# Stands the officers round a point, on floor they can walk from. Nobody inside anybody else:
# the snap to the floor can bring two places to one.
# Whether the navmesh gives `$Who` a whole way from where they are to `$To` (where a character
# stands). Teleported onto a patch of it with no way off, they would stand there for good.
function Test-Reaches($Who, $To) {
    $way = Send-Stage "wayto who=$Who pos=$(Format-Vec $To)" -AllowFail
    return $way.Ok -and $way.Message -match 'partial=0'
}
# What the navmesh gives an officer towards the goal they have, for one who is not getting there.
function Format-Way($Officer) {
    if ($Officer.goal -eq '-' -or $Officer.goal -eq '0,0,0') { return 'no goal' }
    $id = @($script:squad | Where-Object { $_.name -eq $Officer.name })[0].id
    $goal = Get-Vec $Officer.goal
    $way = Send-Stage "wayto who=$id pos=$(Format-Vec @($goal[0], $goal[1], ($goal[2] + 90)))" -AllowFail
    return "way to it: $($way.Message), $(@($way.Items).Count) points"
}
# The officers round `$At`, each where they can walk from to `$Reach` (the player, else).
function Move-Officers($At, $Reach = $null) {
    if ($null -eq $Reach) { $Reach = Get-Player }
    $offsets = @(@(0, 0), @(90, 0), @(-90, 0), @(0, 90), @(0, -90), @(90, 90), @(-90, -90), @(90, -90),
        @(-90, 90), @(170, 0), @(-170, 0), @(0, 170), @(0, -170), @(180, 90), @(-180, 90), @(180, -90), @(-180, -90),
        @(260, 0), @(-260, 0), @(0, 260), @(0, -260), @(180, 180), @(-180, 180), @(180, -180), @(-180, -180))
    $next = 0; $placed = 0
    $taken = [System.Collections.ArrayList]@()
    [void]$taken.Add((Get-Player))
    foreach ($officer in $script:squad) {
        while ($next -lt $offsets.Count) {
            $to = Format-Vec @(($At[0] + $offsets[$next][0]), ($At[1] + $offsets[$next][1]), $At[2])
            $next++
            $reply = Send-Stage "teleport who=$($officer.id) pos=$to nav=1" -AllowFail
            if (-not $reply.Ok) { continue }
            $there = Get-Vec (ConvertFrom-StageText $reply.Message).pos
            if (@($taken | Where-Object { (Get-Flat $_ $there) -lt 75 }).Count) { continue }
            if (-not (Test-Reaches $officer.id $Reach)) { Note "  no way off $(Format-Vec $there): another place"; continue }
            [void]$taken.Add($there); $placed++; break
        }
    }
    return $placed
}
function Get-Player { , (Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos) }

# ---- The player out of everyone's way -------------------------------------------------------
# A player who stands in the officers' way makes its own failures, so no result counts while
# one did. Whom they are in the way of: anyone they touch (bodies are 34 cm across the middle),
# or stand between and where that one is going.
# The officers a player at `$p` would be in the way of: up against them, or on their next steps.
function Get-Blocked($Officers, $p = $null) {
    if ($null -eq $p) { $p = Get-Player }
    @($Officers | Where-Object {
            $o = Get-Vec $_.pos
            if ([Math]::Abs($o[2] - $p[2]) -gt 150) { return $false }
            if ((Get-Flat $o $p) -lt 80) { return $true }
            if ($_.goal -eq '-' -or $_.goal -eq '0,0,0') { return $false }
            $g = Get-Vec $_.goal
            $dx = $g[0] - $o[0]; $dy = $g[1] - $o[1]; $length = $dx * $dx + $dy * $dy
            if ($length -lt 1) { return $false }
            $t = (($p[0] - $o[0]) * $dx + ($p[1] - $o[1]) * $dy) / $length
            # Only their next few steps: further on, the way there need not be straight.
            if ($t -le 0 -or $t -ge 1 -or $t * [Math]::Sqrt($length) -gt 250) { return $false }
            (Get-Flat $p @(($o[0] + $t * $dx), ($o[1] + $t * $dy))) -lt 70
        } | ForEach-Object { $_.name -replace '.*_C_', '' })
}
function Watch-Player($Officers) {
    $script:looks++
    $blocked = @(Get-Blocked $Officers)
    if ($blocked) {
        Note "  the player is in the way of $($blocked -join ', ') at $(Format-Vec (Get-Player))"
        foreach ($name in $blocked) { $script:blocked[$name] = 1 }
    }
}
function Reset-Player { $script:looks = 0; $script:blocked = @{} }
# After a staging: whether the player kept clear throughout it.
function Assert-Out-Of-Way([string]$What) {
    if ($script:blocked.Count) { Skip-Check "$($What): the player stood in the way of $(@($script:blocked.Keys) -join ', ')" }
    else { Note "$($What): the player was in nobody's way ($($script:looks) looks)" }
    Reset-Player
}
# The player behind the whole squad: back from the way's near side, further from it than anyone,
# at the first place that is clear of everyone and of where they are going.
function Step-Back($Way) {
    $officers = Get-Officers
    $rear = ($officers | ForEach-Object { Get-Past (Get-Vec $_.pos) $Way.Mid $Way.Beyond } | Measure-Object -Minimum).Minimum
    $behind = [Math]::Max(0, -$rear - (Get-Flat $Way.From $Way.Mid))
    $x = $Way.From[0] - $Way.Mid[0]; $y = $Way.From[1] - $Way.Mid[1]; $length = [Math]::Sqrt($x * $x + $y * $y)
    foreach ($aside in 0, 150, -150, 300, -300) {
        foreach ($more in 250, 180, 350, 450, 550, 150) {
            $to = Get-Back $Way.From $Way.Mid ($behind + $more)
            $to = @(($to[0] - $y / $length * $aside), ($to[1] + $x / $length * $aside), $to[2])
            if (Set-Clear $to $officers) { return }
        }
    }
    Note 'no clear place behind them for the player'
    Step-Away
}
# The player to `$To`, if that is clear of the officers.
function Set-Clear($To, $Officers) {
    $reply = Send-Stage "teleport who=player pos=$(Format-Vec $To) nav=1" -AllowFail
    if (-not $reply.Ok) { return $false }
    $there = Get-Vec (ConvertFrom-StageText $reply.Message).pos
    if (@($Officers | Where-Object { (Get-Flat (Get-Vec $_.pos) $there) -lt 150 }).Count) { return $false }
    return -not @(Get-Blocked $Officers $there).Count
}
# The player well away from all of it, for what takes the officers wherever they like: beside
# the way between rooms furthest from any of them.
function Step-Away {
    $officers = Get-Officers
    $far = @(Get-Ways | Sort-Object -Descending {
            $at = $_.From
            ($officers | ForEach-Object { Get-Flat (Get-Vec $_.pos) $at } | Measure-Object -Minimum).Minimum })
    foreach ($way in $far | Select-Object -First 10) {
        if (Set-Clear $way.From $officers) { return }
    }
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
# Everybody told to hold, from the generic page: the menu at a door has no Hold.
function Hold-All {
    # Looking up: an order goes to whoever the look meets.
    [void](Send-Stage 'face who=player pos=0,0,0 pitch=85')
    $menu = Open-Order
    if (-not @($menu.Lines | Where-Object { $_.Type -eq 8 }).Count) { $menu = Invoke-Menu 'back' }
    if (-not (Use-Order $menu 8)) { Note "no Hold offered, the others are not held: $(Format-Menu $menu)" }
    Close-Menu
}
# Nobody left holding: a search would go back to it when done.
function Release-All {
    [void](Send-Stage 'face who=player pos=0,0,0 pitch=85')
    $menu = Open-Order
    if (-not (Use-Order $menu 2, 3, 4, 5, 6)) { Note "no Fall In offered: $(Format-Menu $menu)" }
    Close-Menu
    Start-Sleep -Seconds 2
}
# The squad stands falling in at the near side of a way, the player in front of them.
function Set-AtWay($Way, [switch]$Walked) {
    [void](Move-Officers (Get-Back $Way.From $Way.Mid $(if ($Walked) { 400 } else { 220 })) $Way.From)
    Set-View $Way.From $Way.Beyond
    $menu = Open-Order
    [void](Use-Order $menu 2, 3, 4, 5, 6)
    Close-Menu
    # -Walked: they are left where they walked to themselves, as with a player.
    if ($Walked) { [void](Wait-Still 15) }
    else {
        Start-Sleep -Seconds 4
        [void](Move-Officers (Get-Back $Way.From $Way.Mid 220) $Way.From)
    }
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
    # "Here" is whatever the look meets, an officer in the way included: they all hold, where
    # they formed up behind the player.
    $type = if ($Member -ge 0) { 91 } else { 1 }
    foreach ($try in 1..3) {
        if ($Member -ge 0) { Hold-All }
        Set-View $Way.From $Way.Beyond
        $menu = Open-Order $Member
        if ($script:master -and -not @($menu.Lines | Where-Object { $_.Type -eq $type }).Count) { $menu = Invoke-Menu 'back' }
        $looked = (Send-Stage 'looked').Items -join ' '
        Note "menu looks $looked"
        # Looking through the way met an officer: the game would send them to that officer.
        if ($looked -notmatch 'what=CyberneticsSwat') {
            $text = Use-Order $menu $type
            Close-Menu
            # ...and as it was given: one can walk into the line while the menu is up.
            if (((Send-Stage 'looked').Items -join ' ') -notmatch 'what=CyberneticsSwat') { return $text }
        }
        Close-Menu
        if ($try -lt 3) { Set-AtWay $Way }
    }
    Note 'an officer stayed in the line of sight'
    return $null
}
# The officers once they have stopped moving, or after `$Seconds`.
function Wait-Still([int]$Seconds = 30) {
    $last = ''
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Seconds 3
        $now = Get-Officers
        Watch-Player $now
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
            Set-AtWay $way -Walked
            Set-Master $run.On
            $label = "$(if ($run.On) { 'NeoAI on' } else { 'master off' }), $(if ($run.Member -ge 0) { 'one officer' } else { 'the squad' }), $kind$(if (-not $run.Through) { ', MoveThroughDoorways=0' })"
            Reset-Player
            $from = @(Get-SessionLog).Count
            $text = Invoke-Move $way $run.Member
            if (-not $text) { Skip-Check "moveto: no Move To ($label)"; continue }
            Step-Back $way
            Start-Sleep -Seconds 1
            $goals = @(Get-Officers | ForEach-Object { if ($_.goal -ne '-') { "$($_.name -replace '.*_C_', '') $([int](Get-Past (Get-Vec $_.goal) $way.Mid $way.Beyond))" } })
            Write-Looked $label
            $officers = Wait-Still
            Note "$($label): rooms $($way.Room)->$($way.Other), goals given (cm past) $($goals -join ', ')"
            Write-Officers $label
            $sent = @($officers | Where-Object { $run.Member -lt 0 -or $_.alone -eq '1' })
            $past = @($sent | ForEach-Object { [int](Get-Past (Get-Vec $_.pos) $way.Mid $way.Beyond) })
            $there = @($past | Where-Object { $_ -gt 0 }).Count
            if (-not $run.On -or -not $run.Through) { Note "$($label): $there of $($sent.Count) beyond ($($past -join '/') cm past)"; Reset-Player; continue }
            # Every officer sent must be beyond it, or still walking to a spot beyond it. Any
            # other is named with what they are doing, and fails the check.
            $behind = {
                    (Get-Past (Get-Vec $_.pos) $way.Mid $way.Beyond) -le 0 -and
                    -not ([int]$_.speed -gt 20 -and $_.goal -ne '-' -and (Get-Past (Get-Vec $_.goal) $way.Mid $way.Beyond) -gt 0) }
            $left = @($sent | Where-Object $behind)
            if ($left.Count) {
                # Whoever stopped in the doorway has yet to be moved on, and one who waited for
                # another to get through has yet to follow: looked at once more.
                Start-Sleep -Seconds 4
                $officers = Wait-Still
                $sent = @($officers | Where-Object { $run.Member -lt 0 -or $_.alone -eq '1' })
                $past = @($sent | ForEach-Object { [int](Get-Past (Get-Vec $_.pos) $way.Mid $way.Beyond) })
                $there = @($past | Where-Object { $_ -gt 0 }).Count
                Note "$($label): looked again after $($left.Count) behind: $($past -join '/') cm past"
                $left = @($sent | Where-Object $behind)
            }
            foreach ($one in $left) {
                Note "  left behind: $($one.name -replace '.*_C_', '') $($one.activity) at $($one.pos) to $($one.goal), path status $($one.move), speed $($one.speed), inside $($one.inside), $(Format-Way $one)"
            }
            Assert-That ($left.Count -eq 0) "Move To beyond takes them there ($label; $($past -join '/') cm past, $($left.Count) left behind)"
            # Nor is anyone stepped out of the doorway back to the side they were sent from.
            $back = @(@(Get-SessionLog) | Select-Object -Skip $from | Where-Object {
                    $_ -match 'movement: CyberneticsSwat\S+ steps to (-?\d+),(-?\d+) \(out of a doorway\)' -and
                    (Get-Past @([double]$Matches[1], [double]$Matches[2], $way.Mid[2]) $way.Mid $way.Beyond) -lt 0 })
            foreach ($line in $back) { Note "  $line" }
            Assert-That ($back.Count -eq 0) "nobody is turned back out of the doorway ($label; $($back.Count) steps back)"
            Assert-Out-Of-Way $label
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
function Invoke-Clear($Way, [int]$Member = -1, [int]$Of = 5) {
    Set-View $Way.From $Way.Mid
    $menu = Open-Order $Member $Of
    $text = Use-Order $menu 37, 43, 49
    Close-Menu
    if (-not $text) { Note "no clear order offered: $(Format-Menu $menu)" }
    return $text
}
# The player behind them, on foot, as a player follows: walking after the last of them while
# there is room, never up to them, looking on to the next door (sights up: set aim=1).
function Follow-Behind($Passage, $Officers) {
    [void](Send-Stage "face who=player pos=$(Format-Vec $Passage.Out.Mid) pitch=0")
    $p = Get-Player
    $mid = $Passage.In.Mid; $beyond = $Passage.In.Beyond
    $gap = ($Officers | ForEach-Object { Get-Flat (Get-Vec $_.pos) $p } | Measure-Object -Minimum).Minimum
    if ($gap -lt 260) { return }
    # Towards the hindmost one; through the first door by its middle, not through the wall.
    $last = @($Officers | Sort-Object { Get-Flat (Get-Vec $_.pos) $Passage.Out.Mid } -Descending)[0]
    $to = Get-Vec $last.pos
    if ((Get-Past $p $mid $beyond) -lt -30 -and (Get-Past $to $mid $beyond) -gt 0) { $to = $mid }
    [void](Send-Stage "motion who=player mode=walk to=$(Format-Vec $to) speed=150")
    Start-Sleep -Milliseconds ([int](1000 * [Math]::Min(1.2, ($gap - 220) / 150)))
    [void](Send-Stage 'motion who=player mode=stop')
    $script:walks++
}
# Watches a clear and what follows it until nobody has been clearing or searching for 12 s.
# Returns who has been in the room `$Behind`, and what the follow-ups gave to whom.
function Watch-Clear([int]$Behind, [int]$From, [int]$Seconds = 120, [scriptblock]$Meanwhile = $null) {
    $visited = @{}; $rooms = @{}
    $idle = 0
    $next = 0
    $until = (Get-Date).AddSeconds($Seconds)
    do {
        Start-Sleep -Seconds 2
        $now = Get-Officers
        foreach ($officer in $now) {
            if ([int]$officer.room -eq $Behind) { $visited[$officer.name] = 1 }
            if (-not $rooms[$officer.name]) { $rooms[$officer.name] = @{} }
            $rooms[$officer.name][[int]$officer.room] = 1
        }
        Watch-Player $now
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
    [pscustomobject]@{ Officers = $now; Visited = @($visited.Keys); Rooms = $rooms; Followed = $followed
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
        Reset-Player
        if (-not (Invoke-Clear $in)) { continue }
        Step-Back $in
        $tried++; $rooms[$in.Other] = 1
        Note "door $($in.Door), room $($in.Room) -> room $($in.Other) -> door $($passage.Out.Door) -> room $($passage.Out.Other) ($([int]$passage.Length) cm, $($passage.Ways) ways)"
        $script:walks = 0
        [void](Send-Stage 'set who=player aim=1')
        $seen = Watch-Clear $passage.Out.Other $from -Meanwhile { param($now) Follow-Behind $passage $now }
        [void](Send-Stage 'set who=player aim=0')
        Note "the player followed them: $($script:walks) walks, ending $([int](Get-Past (Get-Player) $in.Mid $in.Beyond)) cm past the first door"
        if (-not $script:walks) { Skip-Check "passage, door $($in.Door): the player never got to follow" }
        # While it lasts, up to the search that follows it: nobody stepped aside or held.
        $lines = @(@(Get-SessionLog) | Select-Object -Skip $from)
        $over = 0
        while ($over -lt $lines.Count -and $lines[$over] -notmatch 'as the search after a clear') { $over++ }
        $during = @($lines | Select-Object -First $over)
        $steps = @($during | Where-Object { $_ -match 'movement: CyberneticsSwat\S+ steps to ' }).Count
        $holds = @($during | Where-Object { $_ -match 'movement: CyberneticsSwat\S+ waits for a line of fire' }).Count
        Assert-That ($steps -eq 0 -and $holds -eq 0) "following them in moves or holds nobody on the clear ($steps steps, $holds holds)"
        if ($over -eq $lines.Count) {
            $still = @($seen.Officers | Where-Object { $_.activity -match 'BreachAndClear' })
            foreach ($one in $still) { Note "  still at it: $($one.name -replace '.*_C_', '') r$($one.room) at $($one.pos) to $($one.goal), path status $($one.move)" }
        }
        Assert-That ($over -lt $lines.Count) "the clear is finished"
        Assert-Out-Of-Way "passage, door $($in.Door)"
        if (-not $seen.NextRoom.Count) { Note 'the game did not go on to another room'; continue }
        $went++; $rooms[$passage.Out.Other] = 1
        $on = @($seen.NextRoom.Name | Sort-Object -Unique)
        # On past the first room: the game may take the next one through either of its doors.
        $through = @($seen.Officers | Where-Object {
                @($seen.Rooms[$_.name].Keys | Where-Object { $_ -ne $in.Room -and $_ -ne $in.Other }).Count }).Count
        $went2 = ($seen.Officers | ForEach-Object { "$($_.name -replace '.*_C_', '') r$(($seen.Rooms[$_.name].Keys | Sort-Object) -join ',')" }) -join '; '
        Note "sent on: $($on.Count) of $($seen.Officers.Count); were in rooms: $went2"
        Assert-That ($on.Count -eq $seen.Officers.Count) "the clear goes on with the whole squad ($($on.Count) of $($seen.Officers.Count) sent)"
        Assert-That ($through -eq $seen.Officers.Count) "nobody is left waiting on the way through ($through of $($seen.Officers.Count) got past room $($in.Other))"
        if ($Stock) {
            Note 'the same with the master switch off is not staged: the room is cleared now'
        }
    }
    if (-not $tried) { Skip-Check 'passage: no way on through to clear' }
    elseif (-not $went) { Note "passage: the game went on to a further room after none of $tried clears, so that part was not exercised" }
}

# -Into <name>, with -Only into: the squad told to clear a room named so from each room that
# leads into it, the player standing there. All of them have to get in.
function Test-Into {
    $names = @{}
    foreach ($item in (Send-Stage 'rooms who=player all=1').Items) {
        $way = ConvertFrom-StageText $item
        $ids = $way.rooms -split ','; $called = $way.names -split ','
        foreach ($i in 0, 1) { $names[[int]$ids[$i]] = $called[$i] }
    }
    $target = @($names.Keys | Where-Object { $names[$_] -match $Into })
    Note "rooms: $(($names.Keys | Sort-Object | ForEach-Object { "$_=$($names[$_])" }) -join ' ')"
    if (-not $target) { Skip-Check "into: no room named like $Into"; return }
    $ways = @(Get-Ways | Where-Object { $_.Other -in $target -and $_.Room -notin $target })
    if (-not $ways) { Skip-Check "into: no way into $Into"; return }
    # -FromBehind: ordered from each room one step further back, at its door into the room that
    # leads in. They have to clear that one and go on.
    if ($FromBehind) {
        $next = @($ways.Room | Sort-Object -Unique)
        $ways = @(Get-Ways | Where-Object { $_.Other -in $next -and $_.Room -notin $next -and $_.Room -notin $target })
        if (-not $ways) { Skip-Check "into: no room behind the one that leads into $Into"; return }
    }
    foreach ($way in $ways) {
        $label = "$($names[$way.Room]) -> $($names[$way.Other]) ($(if ($way.Door -ge 0) { "door $($way.Door)" } else { 'no door' }), from $(Format-Vec $way.From))"
        Set-Master $true
        Open-Way $way
        Set-AtWay $way -Walked
        $from = @(Get-SessionLog).Count
        Reset-Player
        # -Vanilla: the order given by the game itself, to compare with.
        if ($Vanilla) { Set-Master $false }
        $ordered = @(Get-Officers | Where-Object { $Team -eq 5 -or [int]$_.team -eq $Team } | ForEach-Object name)
        Note "told to clear: $(if ($Vanilla) { 'vanilla, ' })team $Team, $(($ordered -replace '.*_C_', '') -join ', ')"
        if (-not (Invoke-Clear $way -Of $Team)) { Note "into $($label): no clear order there"; continue }
        # -Aim: the player stays at the door, sights up the way through it, which puts whoever
        # goes ahead "in their way". Else they stand behind everyone, out of it.
        if ($Aim) {
            # 1 m short of the door: aiming counts as through it only within 1.5 m.
            Set-View (Get-Back $way.From $way.Mid -50) $way.Beyond
            [void](Send-Stage 'set who=player aim=1')
        }
        else { Step-Back $way }
        # -ThenHold <team>: with the squad on its way, that team is told something else.
        if ($ThenHold) {
            Start-Sleep -Seconds 1
            [void](Send-Stage 'face who=player pos=0,0,0 pitch=85')
            $menu = Open-Order -Of $ThenHold
            if (-not (Use-Order $menu 8)) { Skip-Check "into: no Hold for team ${ThenHold}: $(Format-Menu $menu)" }
            Close-Menu
            $ordered = @(Get-Officers | Where-Object { [int]$_.team -ne $ThenHold } | ForEach-Object name)
            Note "then told to Hold: team $ThenHold, which leaves $(($ordered -replace '.*_C_', '') -join ', ') on the clear"
        }
        $script:highest = @{}; $script:trail = @{}; $script:walks = 0
        $seen = Watch-Clear $way.Other $from -Seconds 180 -Meanwhile {
            param($now)
            foreach ($one in $now) {
                $z = (Get-Vec $one.pos)[2]
                if (-not $script:highest.ContainsKey($one.name) -or $z -gt $script:highest[$one.name]) { $script:highest[$one.name] = $z }
                if (-not $script:trail.ContainsKey($one.name)) { $script:trail[$one.name] = [System.Collections.Generic.List[object]]::new() }
                $script:trail[$one.name].Add((Get-Vec $one.pos))
            }
            # -Follow: the player right behind them, where the lowest of them has just been.
            if ($Follow) {
                $last = @($now | Sort-Object { (Get-Vec $_.pos)[2] })[0]
                $points = $script:trail[$last.name]
                for ($i = $points.Count - 1; $i -ge 0; $i--) {
                    $p = $points[$i]
                    if (@($now | Where-Object { $v = Get-Vec $_.pos; (Get-Flat $v $p) -lt 150 -and [Math]::Abs($v[2] - $p[2]) -lt 120 }).Count) { continue }
                    if ((Send-Stage "teleport who=player pos=$(Format-Vec $p) nav=1" -AllowFail).Ok) { $script:walks++ }
                    break
                }
            }
        }
        # Those the order was not given to have no business in there.
        $pulled = @($seen.Officers | Where-Object { $who = $_.name; $who -notin $ordered -and @($seen.Rooms[$who].Keys | Where-Object { $_ -in $target }).Count })
        $given = @($seen.Followed | Where-Object { $_.Name -notin $ordered })
        $seen.Officers = @($seen.Officers | Where-Object { $_.name -in $ordered })
        $in = @($seen.Officers | Where-Object { $who = $_.name; @($seen.Rooms[$who].Keys | Where-Object { $_ -in $target }).Count })
        $where = ($seen.Officers | ForEach-Object { $who = $_.name; "$($who -replace '.*_C_', '') were in $(($seen.Rooms[$who].Keys | Sort-Object | ForEach-Object { $names[$_] }) -join '+'), ends at $($_.pos) doing $($_.activity)" }) -join '; '
        Note "into $($label): $where"
        if ($Aim) { [void](Send-Stage 'set who=player aim=0') }
        if ($Follow -or $Aim) {
            $aside = @(@(Get-SessionLog) | Select-Object -Skip $from | Where-Object { $_ -match 'movement: CyberneticsSwat\S+ (steps to|waits for a line of fire)' })
            Note "the player moved $($script:walks) times, ending at $(Format-Vec (Get-Player)); steps aside or holds: $($aside.Count)"
            foreach ($line in $aside | Select-Object -First 4) { Note "  $line" }
        }
        Assert-That ($in.Count -eq $seen.Officers.Count) "all of them get into $($(if ($FromBehind) { 'the far room' } else { 'it' })): $label ($($in.Count) of $($seen.Officers.Count))"
        if ($ThenHold) {
            Assert-That ($given.Count -eq 0) "the team told to Hold is given no follow-up ($(($given.Name -replace '.*_C_', '' | Sort-Object -Unique) -join ', ') given)"
        }
        elseif ($Team -ne 5) {
            Assert-That ($pulled.Count -eq 0 -and $given.Count -eq 0) "nobody it was not given to goes in or is given a follow-up ($(($pulled.name -replace '.*_C_', '') -join ', ') in; $(($given.Name -replace '.*_C_', '' | Sort-Object -Unique) -join ', ') given)"
        }
        # -Above: a place reached by stairs is only got to once that high.
        if ($Above) {
            $up = @($seen.Officers | Where-Object { $script:highest[$_.name] -gt $Above })
            Note "highest each stood: $(($seen.Officers | ForEach-Object { "$($_.name -replace '.*_C_', '') $([int]$script:highest[$_.name])" }) -join ', ')"
            Assert-That ($up.Count -eq $seen.Officers.Count) "all of them get up there ($($up.Count) of $($seen.Officers.Count) above $Above)"
        }
        if (-not $FromBehind) { break }
        Release-All
    }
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
        [void](Move-Officers (Get-Back $in.From $in.Mid 450) $in.From)
        Hold-All
        Set-View $in.From $in.Mid
        $menu = Open-Order 0
        if (-not @($menu.Lines | Where-Object { @(37, 43, 49) -contains $_.Type }).Count) { Close-Menu; continue }
        $from = @(Get-SessionLog).Count
        Reset-Player
        [void](Use-Order $menu 37, 43, 49)
        Close-Menu
        Step-Back $in
        Start-Sleep -Seconds 2
        $sent = @(Get-Officers | Where-Object { $_.alone -eq '1' })
        if ($sent.Count -ne 1) { Skip-Check "alone: $($sent.Count) officers marked as sent"; return }
        $tried++; $rooms[$in.Other] = 1
        Note "$($sent[0].name -replace '.*_C_', '') alone: door $($in.Door), room $($in.Room) -> room $($in.Other) -> door $($passage.Out.Door) -> room $($passage.Out.Other)"
        $seen = Watch-Clear $passage.Out.Other $from
        $others = @($seen.Followed | Where-Object { $_.Name -ne $sent[0].name })
        Assert-That ($others.Count -eq 0) "what follows one officer's clear takes nobody else ($($seen.Followed.Count) follow-ups, $($others.Count) to others)"
        Assert-Out-Of-Way "alone, door $($in.Door)"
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
        Watch-Player (Get-Officers)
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
        $now = Get-Officers
        Watch-Player $now
        foreach ($officer in $now) {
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
    # Somewhere the level can be walked to from: a way to where several of its people began,
    # looked for from the mission's start, not from wherever the check before this one ended.
    [void](Send-Stage "teleport who=player pos=$($script:start)")
    $way = $null
    foreach ($try in @(Get-NearWays | Where-Object { $_.Room -ge 0 } | Select-Object -First 12)) {
        Set-View $try.From $try.Mid
        if (@($script:homes | Where-Object { Test-Reaches 'player' $_ }).Count -ge 3) { $way = $try; break }
        Note "  no way from $(Format-Vec $try.From) into the level: another place"
    }
    if (-not $way) { Skip-Check 'search: no way between rooms near'; return }
    Set-View $way.From $way.Mid
    Release-All
    $player = Get-Vec (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
    $ring = @(@(300, 0), @(-300, 0), @(0, 300), @(0, -300), @(220, 220), @(-220, -220), @(220, -220), @(-220, 220))
    $next = 0
    $mine = @($script:civilians | Select-Object -Skip 2 -First 2)
    $dead = @($script:suspects | Select-Object -First 1)
    if (-not $mine) { Skip-Check 'search: no civilians'; return }
    # The officers behind the player and the others round them, all in the one room: only the
    # room looked into is searched.
    [void](Move-Officers (Get-Back $way.From $way.Mid 150) $way.From)
    $room = @(Get-Officers)[0].room
    foreach ($one in $mine + $dead) {
        $name = (ConvertFrom-StageText (Send-Stage "state who=$($one.id)").Message).name
        while ($next -lt $ring.Count) {
            $to = Format-Vec @(($player[0] + $ring[$next][0]), ($player[1] + $ring[$next][1]), $player[2])
            $next++
            if (-not (Send-Stage "teleport who=$($one.id) pos=$to nav=1" -AllowFail).Ok) { continue }
            $there = @((Send-Stage 'securables').Items | ForEach-Object { ConvertFrom-StageText $_ } |
                    Where-Object { $_.name -eq $name })[0]
            if ($there.room -eq $room) { break }
        }
    }
    foreach ($one in $mine) { [void](Send-Stage "surrender who=$($one.id)") }
    foreach ($one in $dead) { [void](Send-Stage "down who=$($one.id)") }
    Start-Sleep -Seconds 2
    Note "securables: $(@((Send-Stage 'securables').Items).Count)"

    # Search Area (Search and Secure once the level is cleared), as the menu gives it, looking
    # at the floor at your feet: the room searched is the one looked into.
    [void](Send-Stage 'face who=player pos=0,0,0 pitch=-80')
    $menu = Open-Order
    Reset-Player
    $text = Use-Order $menu 35, 34
    Close-Menu
    Assert-That ([bool]$text) "the menu gives a search ($text)"
    if ($text) {
        Step-Away
        Start-Sleep -Seconds 2
        Write-Officers "after $text"
        $searching = @(Get-Officers | Where-Object { $_.activity -match 'Search|ArrestTarget|CollectEvidence|ReportTarget' }).Count
        Assert-That ($searching -gt 0) "$text sets them to work ($searching of $($script:squad.Count))"
        if (-not $searching) { foreach ($one in Get-Officers) { Note "  $($one.name -replace '.*_C_', '') at $($one.pos) to $($one.goal), path status $($one.move), $(Format-Way $one)" } }
        $done = Watch-Search $mine
        Assert-That ($done -eq $mine.Count) "$text restrains the civilians who gave up ($done of $($mine.Count))"
        Assert-Out-Of-Way $text
    }

    # Search and Secure, the whole level: as it should be, then as the game has it.
    foreach ($passes in 1, 0) {
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'SearchPassesOver' -Value $passes
        Start-Sleep -Seconds 3
        Step-Away
        [void](Send-Stage "order target=$($mine[0].id) kind=search")
        Reset-Player
        $roam = Watch-Roam $(if ($passes) { 75 } else { 35 })
        Assert-Out-Of-Way "Search and Secure$(if (-not $passes) { ', as the game has it' })"
        if (-not $passes) { Note "as the game has it: $($roam.Stood) stood ($($roam.At)), $($roam.Roamed) got away" }
        else {
            Assert-That ($roam.Stood -eq 0) "Search and Secure leaves nobody standing ($($roam.Stood) stood $($roam.At))"
            Assert-That ($roam.Roamed -ge 2) "they go about the level ($($roam.Roamed) of $($script:squad.Count) got over 4 m away)"
        }
    }
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Officers' -Key 'SearchPassesOver' -Value 1
}
# The other side of leaving clearing officers be: one on no job still gives way.
function Test-Yield {
    Set-Master $true
    $way = @(Get-NearWays | Where-Object { $_.Door -ge 0 -and $_.Room -ge 0 })[0]
    if (-not $way) { Skip-Check 'yield: no door between rooms near'; return }
    Open-Way $way
    [void](Move-Officers (Get-Back $way.From $way.Mid 450))
    Set-View $way.From $way.Mid
    Hold-All
    $one = $script:squad[0]
    $steps = { param($why) @(@(Get-SessionLog) | Select-Object -Skip $from | Where-Object {
                $_ -match "movement: $($one.name) steps to .*\($why\)" }).Count }

    # Standing in the doorway the player walks up to.
    [void](Send-Stage "teleport who=player pos=$(Format-Vec (Get-Back $way.From $way.Mid 150)) nav=1")
    [void](Send-Stage "face who=player pos=$(Format-Vec $way.Mid) pitch=0")
    $from = @(Get-SessionLog).Count
    [void](Send-Stage "teleport who=$($one.id) pos=$(Format-Vec $way.Mid) nav=1")
    [void](Send-Stage "motion who=player mode=walk to=$(Format-Vec $way.Beyond) speed=150")
    Start-Sleep -Milliseconds 3000
    [void](Send-Stage 'motion who=player mode=stop')
    $stepped = & $steps 'out of your way'
    $past = [int](Get-Past (Get-Player) $way.Mid $way.Beyond)
    Assert-That ($stepped -gt 0 -and $past -gt 0) "an officer holding in a doorway steps out of the player's way ($stepped steps, the player got $past cm past it)"

    # Standing in the player's line of fire, in the open of the room.
    [void](Send-Stage "teleport who=player pos=$(Format-Vec (Get-Back $way.From $way.Mid 250)) nav=1")
    [void](Send-Stage "face who=player pos=$(Format-Vec $way.From) pitch=0")
    Start-Sleep -Seconds 1
    $from = @(Get-SessionLog).Count
    [void](Send-Stage "teleport who=$($one.id) pos=$(Format-Vec $way.From) nav=1")
    [void](Send-Stage 'set who=player aim=1')
    Start-Sleep -Seconds 3
    [void](Send-Stage 'set who=player aim=0')
    $stepped = & $steps 'out of a line of fire'
    Assert-That ($stepped -gt 0) "an officer holding steps out of the player's line of fire ($stepped steps)"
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

# Where a late officer can start from: on the near side of the way, a good walk from it.
function Get-FarPlaces($Way, $Ways) {
    $places = @($Ways | Where-Object { $_.Room -eq $Way.Room -and $_.Door -ne $Way.Door } | ForEach-Object { , $_.From }) +
        @($script:homes)
    @($places | Where-Object {
            (Get-Flat $_ $Way.Mid) -gt 600 -and (Get-Flat $_ $Way.Mid) -lt 1200 -and
            [Math]::Abs($_[2] - $Way.Mid[2]) -lt 150 -and (Get-Past $_ $Way.Mid $Way.Beyond) -lt -150
        } | Sort-Object { -(Get-Flat $_ $Way.Mid) })
}
# The officers named `$Names`: the first of them at the way, the others far back from it, so
# that they cannot get there together. Returns how many of the others were placed far.
function Set-Spread($Way, $Ways, [string[]]$Names) {
    Set-AtWay $Way
    $far = @(Get-FarPlaces $Way $Ways)
    $placed = 0; $taken = [System.Collections.ArrayList]@()
    $late = @($script:squad | Where-Object { $_.name -in $Names } | Select-Object -Skip 1)
    foreach ($officer in $late) {
        foreach ($place in $far) {
            $near = @(@(0, 0), @(100, 0), @(0, 100), @(-100, 0), @(0, -100))
            $done = $false
            foreach ($step in $near) {
                $to = @(($place[0] + $step[0]), ($place[1] + $step[1]), $place[2])
                $reply = Send-Stage "teleport who=$($officer.id) pos=$(Format-Vec $to) nav=1" -AllowFail
                if (-not $reply.Ok) { continue }
                $there = Get-Vec (ConvertFrom-StageText $reply.Message).pos
                if ((Get-Flat $there $Way.Mid) -lt 500 -or (Get-Past $there $Way.Mid $Way.Beyond) -gt -100) { continue }
                if (@($taken | Where-Object { (Get-Flat $_ $there) -lt 90 }).Count) { continue }
                if (-not (Test-Reaches $officer.id $Way.From)) { continue }
                [void]$taken.Add($there); $placed++; $done = $true; break
            }
            if ($done) { break }
        }
    }
    Start-Sleep -Seconds 1
    return $placed
}
function Format-Order($Officer, $Way) {
    $at = Get-Vec $Officer.pos
    "$($Officer.name -replace '.*_C_', '') past=$([int](Get-Past $at $Way.Mid $Way.Beyond)) from=$([int](Get-Flat $at $Way.Mid)) " +
        "$($Officer.activity -replace 'Activity.*', '') arr=$($Officer.arrived) slot=$($Officer.slot) num=$($Officer.number) " +
        "on=$($Officer.count) listed=$($Officer.listed) entering=$($Officer.entering) st=$($Officer.status) $($Officer.order) stack=$($Officer.stack) place-door=$($Officer.door) " +
        "goal=$(if ($Officer.goal -in '-', '0,0,0') { 'none' } else { [int](Get-Flat $at (Get-Vec $Officer.goal)) }) spd=$($Officer.speed) move=$($Officer.move)$(if ($Officer.inside -ne '-') { " inside=$($Officer.inside)" })"
}
# Watches the way until everyone on the order is through it. `Early` is who was not there yet
# when the first went through: none may be.
function Watch-Entry($Way, [string[]]$Names, [int]$Seconds = 60) {
    $went = [System.Collections.Generic.List[string]]::new()
    $early = @(); $firstAt = $null; $tick = 0
    $started = Get-Date
    do {
        Start-Sleep -Milliseconds 150
        $now = @(Get-Officers | Where-Object { $_.name -in $Names })
        foreach ($officer in $now) {
            if ($officer.name -in $went -or (Get-Past (Get-Vec $officer.pos) $Way.Mid $Way.Beyond) -le 70) { continue }
            $went.Add($officer.name)
            if ($null -ne $firstAt) { continue }
            $firstAt = ((Get-Date) - $started).TotalSeconds
            $early = @($now | Where-Object { $_.name -notin $went -and (Get-Flat (Get-Vec $_.pos) $Way.Mid) -gt 450 } |
                    ForEach-Object { $_.name })
            Note "  first through at $([Math]::Round($firstAt, 1)) s: $($officer.name -replace '.*_C_', '')"
            foreach ($one in $now) { Note "    $(Format-Order $one $Way)" }
        }
        if (($tick++ % 8) -eq 0 -or $tick -le 4) { foreach ($one in $now) { Note "  t+$([Math]::Round(((Get-Date) - $started).TotalSeconds, 1)) $(Format-Order $one $Way)" } }
    } while ($went.Count -lt $Names.Count -and ((Get-Date) - $started).TotalSeconds -lt $Seconds)
    if ($went.Count -lt $Names.Count) { foreach ($one in $now) { Note "  left: $(Format-Order $one $Way) to $($one.goal) path status $($one.move)" } }
    [pscustomobject]@{ Went = @($went); Early = $early; First = $firstAt }
}
# Move -> Clear waits for everyone it was given to: the squad, a team of two, and one officer
# (who waits for nobody). The squad's order again after one officer had an order of their own,
# which is where the mod comes into the game's order. -Vanilla: the mod is switched off as soon
# as the order is given, and the one-officer cases are left out, there being no such order.
function Test-Wait {
    $ways = @(Get-Ways)
    $doors = @($ways | Where-Object { $_.Door -ge 0 -and @(Get-FarPlaces $_ $ways).Count })
    Note "$($doors.Count) doors with room behind to start far from"
    # More than one of each: whether the game would have let anyone go early depends on the door.
    $cases = @(
        @{ Name = 'the squad'; Of = 5; Member = -1 }
        @{ Name = 'red'; Of = 1; Member = -1 }
        @{ Name = 'the squad again'; Of = 5; Member = -1 }
        @{ Name = 'blue'; Of = 2; Member = -1 }
        @{ Name = 'the squad a third time'; Of = 5; Member = -1 }
        @{ Name = 'one officer'; Of = 5; Member = 0 }
        @{ Name = 'the squad, after one officer had an order'; Of = 5; Member = -1; After = $true }
        @{ Name = 'red, one of the two then called away'; Of = 1; Member = -1; Away = $true })
    if ($Vanilla) { $cases = @($cases | Where-Object { $_.Member -lt 0 -and -not $_.After }) }
    if ($script:Cases) { $cases = @($cases | Where-Object { $_.Name -match $script:Cases }) }
    $rooms = @{}; $next = 0
    foreach ($case in $cases) {
        $staged = $false; $tries = 0
        while (-not $staged -and $next -lt $doors.Count -and $tries++ -lt 5) {
            $way = $doors[$next++]
            if ($rooms[$way.Other]) { continue }   # a cleared room stays cleared
            Set-Master $true
            Release-All
            Open-Way $way
            $team = @(Get-Officers | Where-Object { $case.Of -eq 5 -or [int]$_.team -eq $case.Of } | ForEach-Object name)
            if ($case.After) {
                # One officer told to Move and Clear somewhere else first, and then left to it.
                $other = @($doors | Where-Object { $_.Door -ne $way.Door -and -not $rooms[$_.Other] })[0]
                if (-not $other) { break }
                Open-Way $other
                Set-AtWay $other
                if (-not (Invoke-Clear $other -Member 0)) { continue }
                Step-Back $other
                Start-Sleep -Seconds 12
                $rooms[$other.Other] = 1
                Set-Master $true
                Release-All
            }
            $late = Set-Spread $way $ways $team
            if ($case.Member -lt 0 -and $late -lt $team.Count - 1) { continue }
            Set-View $way.From $way.Mid
            $menu = Open-Order $case.Member $case.Of
            if (-not @($menu.Lines | Where-Object { @(37, 43, 49) -contains $_.Type }).Count) { Close-Menu; continue }
            [void](Use-Order $menu 37, 43, 49)
            Close-Menu
            # Off without Set-Master's wait: what is measured starts now.
            if ($Vanilla) { [void](Send-Stage 'master on=0'); $script:master = $false }
            Start-Sleep -Milliseconds 300
            $names = $team
            if ($case.Member -ge 0) { $names = @(Get-Officers | Where-Object { $_.alone -eq '1' } | ForEach-Object name) }
            # Counted only when all it went to have the order to clear: a door may offer something else.
            $without = @(Get-Officers | Where-Object { $_.name -in $names -and $_.activity -notlike 'TeamBreachAndClear*' })
            if ($names.Count -and $without.Count) {
                Note "$($case.Name): door $($way.Door) gave $(($without.activity | Sort-Object -Unique) -join ', ') to $($without.Count), trying another"
                Set-Master $true
                Release-All
                continue
            }
            if ($case.Away) {
                # Told to fall in on their own before the two have met: the other is not to wait.
                $menu = Open-Order 0
                [void](Use-Order $menu 2, 3, 4, 5, 6)
                Close-Menu
                $gone = @(Get-Officers | Where-Object { $_.alone -eq '1' -and $_.name -in $names } | ForEach-Object name)
                if (-not $gone.Count) { Skip-Check "wait, $($case.Name): the first member key is not one of theirs" }
                $names = @($names | Where-Object { $_ -notin $gone })
            }
            Step-Back $way
            $staged = $true; $rooms[$way.Other] = 1
            Note "$($case.Name): door $($way.Door), $($names.Count) ordered ($(($names -replace '.*_C_', '') -join ', ')), $late far back"
            if (-not $names.Count) { Skip-Check "wait, $($case.Name): nobody marked as sent"; break }
            $seen = Watch-Entry $way $names
            if ($case.Member -ge 0) {
                Assert-That ($null -ne $seen.First -and $seen.First -lt 15) "$($case.Name) goes in without waiting for anyone (after $([Math]::Round([double]$seen.First, 1)) s)"
            }
            elseif ($case.Away) {
                Assert-That ($null -ne $seen.First -and $seen.First -lt 30) "$($case.Name): the one left goes in without them (after $([Math]::Round([double]$seen.First, 1)) s)"
            }
            else {
                Assert-That ($null -ne $seen.First -and -not $seen.Early.Count) "$($case.Name): nobody goes in before all on the order are there ($(($seen.Early -replace '.*_C_', '') -join ', ') still away)"
            }
            Assert-That ($seen.Went.Count -eq $names.Count) "$($case.Name): all on the order get through ($($seen.Went.Count) of $($names.Count))"
            Start-Sleep -Seconds 5
        }
        if (-not $staged) { Skip-Check "wait, $($case.Name): no door to stage it at" }
    }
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
    $script:start = (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos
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
    # Where some of the level's people began: places surely on its navmesh.
    $script:homes = @($script:civilians + $script:suspects | Select-Object -First 8 | ForEach-Object {
            , (Get-Vec (ConvertFrom-StageText (Send-Stage "state who=$($_.id)").Message).pos) })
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
        alone = { Test-Alone }; search = { Test-Search }; shield = { Test-Shield }; yield = { Test-Yield }
        into = { Test-Into }; wait = { Test-Wait } }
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
