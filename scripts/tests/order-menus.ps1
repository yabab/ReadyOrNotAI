# What the SWAT order menus say about one officer (docs\design.md, "SWAT orders"). Short, so
# it can be run often; orders.ps1 checks that the orders reach whom they should.
#
# One mission with everyone but the officers parked, all through the stage's "menu" command,
# which calls what the keys call:
#   - every menu about one officer (their key, looking at them, at a door, TO GENERIC) is
#     headed "Codename: Name", and the team's menus are not;
#   - a member's key has the player say the codename, not the team's name;
#   - with the squad fallen in, or stacked up at a door, "Swap With" reads "N. Codename" for
#     who is N-th in the queue;
#   - the heading of one officer's menu is in [Orders] IndividualColour on every page of it, and
#     not on the TO GENERIC page, which is the team's, of an officer looked at;
#   - an order to one officer flashes in that colour, a team's order does not;
#   - Cover and Focus told to one officer are two different orders: Cover takes them out of the
#     line to watch the spot, Focus only turns them and they stay in it;
#   - while a team has an order waiting, a member's menu, theirs or the other team's, still finds
#     the door looked at and stays in a page it is in; the team's own shows Execute and Cancel.
# -Map picks the level (RoN_<Name>_BarricadedSuspects_Core); doors and officers' places
# differ from one to the next. The log is kept in out\tests as it goes. Exit 1 on any failure.
param([string]$Map)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\order-menus-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Keep-Log { [void](Save-SessionLog $out) }

function Get-Menu {
    $items = @((Send-Stage 'menu do=show').Items)
    $menu = [pscustomobject]@{ Open = $false; Depth = 0; BottomText = ''; Title = ''; Heading = $false; Colour = ''; Lines = @() }
    if ($items.Count -eq 0 -or $items[0] -notmatch
        '^open=1 team=\d+ depth=(?<depth>-?\d+) member=\S+ bottom=-?\d+ heading=(-?\d+) colour=(\S+) bottomtext=(.*?) title=(.*)$') {
        return $menu
    }
    $menu.Open = $true; $menu.Depth = [int]$Matches['depth']
    $menu.Colour = $Matches[2]; $menu.BottomText = $Matches[3]; $menu.Title = $Matches[4]
    # ESlateVisibility 1 and 2: collapsed and hidden.
    $menu.Heading = @(0, 3, 4) -contains [int]$Matches[1]
    $menu.Lines = @($items | Select-Object -Skip 1 | ForEach-Object {
            if ($_ -match '^line=([\d.]+) type=(\d+) subs=(\d+) target=.*? target2=(.*?) text=(.*)$') {
                [pscustomobject]@{ Path = $Matches[1]; Type = [int]$Matches[2]; Subs = [int]$Matches[3]
                    Target2 = $Matches[4]; Text = $Matches[5] }
            }
        })
    return $menu
}
function Invoke-Menu([string]$Do, [string]$With = '') {
    [void](Send-Stage "menu do=$Do $With" -AllowFail)
    Start-Sleep -Milliseconds 700   # the menu rebuilds its page every 0.15 s
    return Get-Menu
}
function Close-Menu { [void](Invoke-Menu 'close') }
# Presses the keys that lead to the first order of this type; false when there is none, or
# when the menu stays up, as it does for an order the game has greyed out.
function Press-Order($Menu, [int]$Type) {
    $line = @($Menu.Lines | Where-Object { $_.Subs -eq 0 -and $_.Type -eq $Type })[0]
    if (-not $line) { return $false }
    $after = $Menu
    foreach ($part in ($line.Path -split '\.')) { $after = Invoke-Menu 'line' "line=$part" }
    return -not $after.Open
}
# A member's own page: at a door or a suspect their key shows that page first.
function Open-Member([int]$Position) {
    $menu = Invoke-Menu 'member' "pos=$Position"
    if ($menu.BottomText -eq 'TO GENERIC') { $menu = Invoke-Menu 'back' }
    return $menu
}
function Get-Squad {
    @((Send-Stage 'squad').Items | ForEach-Object {
            if ($_ -match '^name=(\S+) codename=(\S+) team=(\d+) area=(\d+) place=(-?\d+) line=(-?\d+) activity=(\S+) pos=\S+ look=(-?\d+) last=(.*?) held=') {
                [pscustomobject]@{ Name = $Matches[1]; Codename = $Matches[2]; Team = [int]$Matches[3]
                    Area = [int]$Matches[4]; Place = [int]$Matches[5]; Line = [int]$Matches[6]; Activity = $Matches[7]
                    Look = [int]$Matches[8]; LastName = $Matches[9] }
            }
        })
}
# What heads a menu about one officer. (The game shows its headings in capitals: -eq does not care.)
function Get-Title($Officer) { "$($Officer.Codename): $($Officer.LastName)" }
function Test-MemberTitle($Menu) { $Menu.Heading -and $Menu.Title -match '^(Alpha|Bravo|Charlie|Delta):' }
# The last order's flash: the team its entry was dressed for, and its colours.
function Get-Flash {
    $line = @((Send-Stage 'menu do=flash').Items | Where-Object { $_ -match '^override=' })[0]
    if ($line -notmatch 'entryteam=(-?\d+) .*?border=(\S+) image=(\S+) label=(\S+)') { return $null }
    [pscustomobject]@{ Team = [int]$Matches[1]; Border = $Matches[2]; Image = $Matches[3]; Label = $Matches[4]; Line = $line }
}
# Whether the menu's heading has this red, green and blue.
function Test-TitleColour($Menu, [double[]]$Colour) {
    Test-Painted ([pscustomobject]@{ Border = $Menu.Colour; Image = ''; Label = '' }) $Colour
}
# Whether any part of a flash has this red, green and blue.
function Test-Painted($Flash, [double[]]$Colour) {
    foreach ($part in $Flash.Border, $Flash.Image, $Flash.Label) {
        $rgb = @($part -split ',' | ForEach-Object { [double]::Parse($_, [cultureinfo]::InvariantCulture) })
        if ($rgb.Count -ge 3 -and [math]::Abs($rgb[0] - $Colour[0]) -lt 0.02 -and
            [math]::Abs($rgb[1] - $Colour[1]) -lt 0.02 -and [math]::Abs($rgb[2] - $Colour[2]) -lt 0.02) { return $true }
    }
    return $false
}
# [Orders] IndividualColour of mod\NeoAI.ini as the game's linear red, green and blue.
function Get-IndividualColour {
    $found = Select-String -LiteralPath (Join-Path $repo 'mod\NeoAI.ini') -Pattern '^IndividualColour=#?([0-9A-Fa-f]{6})'
    $hex = $found.Matches[0].Groups[1].Value
    foreach ($i in 0, 2, 4) {
        $shown = [Convert]::ToInt32($hex.Substring($i, 2), 16) / 255.0
        if ($shown -le 0.04045) { $shown / 12.92 } else { [math]::Pow(($shown + 0.055) / 1.055, 2.4) }
    }
}
# The session log from line `$Mark` on.
function Get-LogSince([int]$Mark) { @((Get-SessionLog) | Select-Object -Skip $Mark) }
function At-Player { (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos -split ',' }
# The player looks straight up: nothing in view, so the menus have no context.
function Set-LookingAtNothing {
    $at = @(At-Player)
    [void](Send-Stage "face who=player pos=$($at[0]),$($at[1]),$($at[2]) pitch=85")
    Start-Sleep -Milliseconds 500
}

function Set-Feature($Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key 'Orders' -Value $Value
    Start-Sleep -Seconds 3   # the mod re-reads the ini every couple of seconds
}
# The player turns to look level towards `$Degrees` (the world's yaw).
function Set-Looking([double]$Degrees) {
    $at = @(At-Player)
    $x = [double]$at[0] + 1000 * [math]::Cos($Degrees * [math]::PI / 180)
    $y = [double]$at[1] + 1000 * [math]::Sin($Degrees * [math]::PI / 180)
    [void](Send-Stage ('face who=player pos={0:0},{1:0},{2}' -f $x, $y, $at[2]))
    Start-Sleep -Milliseconds 500
}
function Get-Officer([string]$Codename) { @(Get-Squad | Where-Object { $_.Codename -eq $Codename })[0] }
# The smallest turn between two headings, in degrees.
function Get-Turn([double]$From, [double]$To) { [math]::Abs((($To - $From) % 360 + 540) % 360 - 180) }

# Stands the officers on the floor at the player's side of a door, further from it than the
# player and so out of view; how many could be placed.
function Move-Squad([string]$Door, [int]$Side) {
    $placed = 0; $dist = 280
    foreach ($officer in $officers) {
        while ($dist -le 1000) {
            $reply = Send-Stage "atdoor who=$($officer.id) id=$Door side=$Side dist=$dist nav=1" -AllowFail
            $dist += 90
            if ($reply.Ok) { $placed++; break }
        }
    }
    Start-Sleep -Seconds 2
    return $placed
}
# A menu's places in the queue of `$Officer` that do not name who holds them. The holder is in
# the line fallen in, or at the same door on the officer's side (79..82) or the other (83..86);
# the places to move to (87..90) only have to be written the same way.
function Test-QueueNames($Menu, $Officer, $Squad) {
    $seen = 0; $wrong = @()
    foreach ($entry in $Menu.Lines | Where-Object { $_.Subs -eq 0 -and $_.Type -ge 79 -and $_.Type -le 90 }) {
        $seen++
        $place = ($entry.Type - 79) % 4
        $named = $entry.Text -match "$($place + 1)\. (Alpha|Bravo|Charlie|Delta|Open)" -and $entry.Text -notmatch '[()]\s*(Alpha|Bravo|Charlie|Delta|Open)|(Alpha|Bravo|Charlie|Delta|Open)\s*\)'
        if ($named -and $entry.Type -le 86) {
            $holder = if ($Officer.Line -ge 0) { @($Squad | Where-Object { $_.Line -eq $place })[0] }
            else {
                $area = $Officer.Area
                if ($entry.Type -ge 83) { $area = @(0, 2, 1, 4, 3)[$area] }
                @($Squad | Where-Object { $_.Area -eq $area -and $_.Place -eq $place })[0]
            }
            $named = $entry.Text.Contains("$($place + 1). $(if ($holder) { $holder.Codename } else { 'Open' })")
        }
        if (-not $named) { $wrong += "'$($entry.Text)' (type $($entry.Type))" }
    }
    [pscustomobject]@{ Seen = $seen; Wrong = $wrong }
}

$positions = @{ Alpha = 0; Bravo = 1; Charlie = 2; Delta = 3 }
$individual = @(Get-IndividualColour)
try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Debug/Trace' = 1 }
    # Without the game mode some levels open with nobody in them.
    if ($Map) { Open-Mission -Map $(if ($Map -match '\?game=') { $Map } else { "$($Map)?game=coop" }) }
    else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $officers = @(Get-Characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })
    [void](Send-Stage "park keep=$(($officers | ForEach-Object { $_.id }) -join ',')")
    Start-Sleep -Seconds 2
    $squad = @(Get-Squad)
    Assert-That ($squad.Count -eq 4 -and @($squad | Where-Object { $positions.ContainsKey($_.Codename) }).Count -eq 4) `
        "four officers with codenames ($(($squad | ForEach-Object { Get-Title $_ }) -join ', '))"

    # ---- The team's name, when the game wants to say it ---------------------------------
    # The game names the picked team as a menu opens, when the pick has changed. With the mod
    # off a team key only picks, so the member's key that follows is the first menu of it.
    Set-LookingAtNothing
    Set-Feature 0
    [void](Invoke-Menu 'team' 'team=1')
    Set-Feature 1
    $mark = (Get-SessionLog).Count
    [void](Open-Member $positions.Charlie)
    Start-Sleep -Seconds 1
    Close-Menu
    $heard = Get-LogSince $mark
    $held = @($heard | Where-Object { $_ -match 'Orders: not said, one officer is addressed: \[CALL\]Prefix' })
    Assert-That ($held.Count -ge 1) "the game's team line is held back at a member's key ($($held.Count))"
    Assert-That (@($heard | Where-Object { $_ -match "Orders: the player says 'Charlie' " }).Count -eq 1) `
        'and the codename is said instead'
    Start-Sleep -Seconds 2
    $mark = (Get-SessionLog).Count
    [void](Invoke-Menu 'team' 'team=2')
    Start-Sleep -Seconds 1
    Close-Menu
    Assert-That (@(Get-LogSince $mark | Where-Object { $_ -match 'The player says \[CALL\]Prefix' }).Count -ge 1) `
        "a team key still says the team's name"
    Start-Sleep -Seconds 1
    Keep-Log

    # ---- Fall In, so that there is a queue to name ---------------------------------------
    Set-LookingAtNothing
    $menu = Invoke-Menu 'team' 'team=5'
    Assert-That (-not (Test-MemberTitle $menu)) "the team's menu has no member's name over it ($($menu.Title))"
    Assert-That (Press-Order $menu 3) 'the squad is told to fall in'
    Close-Menu
    $until = (Get-Date).AddSeconds(30)
    do { Start-Sleep -Seconds 2; $squad = @(Get-Squad) }
    while (@($squad | Where-Object { $_.Line -lt 0 }).Count -gt 0 -and (Get-Date) -lt $until)
    Assert-That (@($squad | Where-Object { $_.Line -ge 0 }).Count -eq $squad.Count) `
        "all have a place in the line ($(($squad | ForEach-Object { "$($_.Codename) $($_.Line)" }) -join ', '))"

    # ---- The member keys: heading, voice, queue places ----------------------------------
    foreach ($officer in $squad) {
        $mark = (Get-SessionLog).Count
        $menu = Open-Member $positions[$officer.Codename]
        Assert-That ($menu.Open -and $menu.Heading -and $menu.Title -eq (Get-Title $officer)) `
            "$($officer.Codename)'s key: headed '$($menu.Title)'"
        Assert-That (Test-TitleColour $menu $individual) "in the individual colour ($($menu.Colour))"
        Start-Sleep -Seconds 1
        $heard = Get-LogSince $mark
        $said = @($heard | Where-Object { $_ -match "Orders: the player says '$($officer.Codename)' " })
        $team = @($heard | Where-Object { $_ -match 'The player says \[CALL\]Prefix' })
        Assert-That ($said.Count -eq 1 -and $team.Count -eq 0) `
            "$($officer.Codename)'s key: the player says the codename, not a team's name ($($said.Count), $($team.Count))"

        $line = @(Get-Squad)
        $queue = Test-QueueNames $menu (@($line | Where-Object { $_.Codename -eq $officer.Codename })[0]) $line
        Assert-That ($queue.Seen -ge 4 -and $queue.Wrong.Count -eq 0) `
            "$($officer.Codename)'s Swap With names the line ($($queue.Seen) entries; $($queue.Wrong -join ', '))"
        $sub = @($menu.Lines | Where-Object { $_.Subs -gt 0 })[0]
        if ($sub) {
            $menu = Invoke-Menu 'line' "line=$($sub.Path)"
            Assert-That ($menu.Open -and (Test-TitleColour $menu $individual)) `
                "and the page behind '$($sub.Text)' too ($($menu.Colour))"
        }
        Close-Menu
        # The colour must not stay behind on the team's pages.
        $menu = Invoke-Menu 'team' 'team=1'
        $sub = @($menu.Lines | Where-Object { $_.Subs -gt 0 })[0]
        if ($sub) {
            $menu = Invoke-Menu 'line' "line=$($sub.Path)"
            Assert-That ($menu.Open -and -not (Test-TitleColour $menu $individual)) `
                "red team's '$($sub.Text)' is headed in its own colour ($($menu.Colour))"
        }
        Close-Menu
        Start-Sleep -Seconds 1
    }
    Keep-Log

    # ---- One officer's order against the team's: the flash, Cover and Focus ------------
    # Each is told with the player looking the other way from where the officer looks. Cover
    # is one of the team's orders given to them alone; Focus is their own.
    $alpha = Get-Officer 'Alpha'
    Set-Looking ($alpha.Look + 180)
    $menu = Open-Member $positions.Alpha
    Assert-That (Press-Order $menu 7) 'Alpha is told to cover'
    $flash = Get-Flash
    Assert-That ($flash -and (Test-Painted $flash $individual)) "it flashes in the individual colour ($($flash.Line))"
    Close-Menu
    $charlie = Get-Officer 'Charlie'
    Set-Looking ($charlie.Look + 180)
    $menu = Open-Member $positions.Charlie
    Assert-That (Press-Order $menu 96) 'Charlie is told to focus here'
    $flash = Get-Flash
    Assert-That ($flash -and (Test-Painted $flash $individual)) "it flashes in the individual colour ($($flash.Line))"
    Close-Menu
    Start-Sleep -Seconds 5
    $covering = Get-Officer 'Alpha'
    $focusing = Get-Officer 'Charlie'
    Assert-That ($covering.Activity -match 'Cover' -and $covering.Line -lt 0) `
        "Cover: Alpha leaves the line and covers ($($alpha.Activity) line $($alpha.Line), then $($covering.Activity) line $($covering.Line))"
    Assert-That ($focusing.Activity -eq $charlie.Activity -and $focusing.Line -ge 0) `
        "Focus: Charlie stays in the line ($($charlie.Activity) line $($charlie.Line), then $($focusing.Activity) line $($focusing.Line))"
    Assert-That ((Get-Turn $charlie.Look $focusing.Look) -gt 45) `
        "and turns to the spot (looked $($charlie.Look), now $($focusing.Look))"

    Set-LookingAtNothing
    $menu = Invoke-Menu 'team' 'team=1'
    Assert-That (Press-Order $menu 8) 'red team is told to hold'
    $flash = Get-Flash
    Assert-That ($flash -and -not (Test-Painted $flash $individual)) "a team's order flashes in its own colour ($($flash.Line))"
    Close-Menu
    Keep-Log

    # ---- Looking at an officer, and at a door -------------------------------------------
    $found = $null
    foreach ($officer in $officers) {
        [void](Send-Stage "face who=player at=$($officer.id)")
        Start-Sleep -Milliseconds 800
        $menu = Invoke-Menu 'open'
        $told = @($menu.Lines | Where-Object { $_.Type -ge 96 -and $_.Type -le 100 -and $_.Target2 -ne 'none' })
        $own = @($menu.Lines | Where-Object { $_.Type -ge 91 -and $_.Type -le 100 })
        if ($own.Count) {
            $found = $menu
            break
        }
        Close-Menu
    }
    Assert-That ($null -ne $found) "an officer's menu by looking at them"
    if ($found) {
        $names = @(Get-Squad | ForEach-Object { Get-Title $_ })
        Assert-That ($found.Heading -and $names -contains $found.Title) "it is headed by them ('$($found.Title)')"
        Assert-That (Test-TitleColour $found $individual) "in the individual colour ($($found.Colour))"
        $generic = Invoke-Menu 'back'
        Assert-That ($generic.Heading -and $generic.Title -eq $found.Title) "TO GENERIC keeps the heading ('$($generic.Title)')"
        Assert-That (-not (Test-TitleColour $generic $individual)) "in the team page's colour ($($generic.Colour))"
        # An order of their own from this menu, which the game itself flashes white.
        $again = Invoke-Menu 'back'
        Assert-That (Press-Order $again 97) 'their own order: focus on my position'
        $flash = Get-Flash
        Assert-That ($flash -and (Test-Painted $flash $individual)) "it flashes in the individual colour ($($flash.Line))"
        Close-Menu
    }

    # A door where the menu offers Stack Up and where the squad can walk up to it: two at
    # least must stack up, so that there is a queue.
    $doors = @((Send-Stage 'doors near=player range=20000').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } |
            Where-Object { $_.open -eq '0' -and $_.locked -eq '0' } | Sort-Object { [double]$_.dist } | Select-Object -First 30)
    $stacked = @(); $tried = 0
    foreach ($door in $doors) {
        foreach ($side in 1, -1) {
            [void](Send-Stage "atdoor who=player id=$($door.id) side=$side dist=150")
            Start-Sleep -Milliseconds 800
            $menu = Invoke-Menu 'team' 'team=5'
            $offered = $menu.BottomText -eq 'TO GENERIC' -and @($menu.Lines | Where-Object { $_.Type -eq 19 }).Count -gt 0
            Close-Menu
            if (-not $offered -or (Move-Squad $door.id $side) -lt 2) { continue }
            $tried++
            [void](Send-Stage "atdoor who=player id=$($door.id) side=$side dist=150")
            Start-Sleep -Seconds 1
            $menu = Invoke-Menu 'member' 'pos=0'
            $alpha = @(Get-Squad | Where-Object { $_.Codename -eq 'Alpha' })[0]
            Assert-That ($menu.BottomText -eq 'TO GENERIC' -and $menu.Heading -and $menu.Title -eq (Get-Title $alpha)) `
                "Alpha's key at door $($door.id): headed '$($menu.Title)'"
            Close-Menu
            $menu = Invoke-Menu 'team' 'team=5'
            if (-not (Press-Order $menu 19)) { Close-Menu; continue }
            $until = (Get-Date).AddSeconds(45)
            do { Start-Sleep -Seconds 3; $squad = @(Get-Squad) }
            while (@($squad | Where-Object { $_.Area -eq 0 }).Count -gt 0 -and (Get-Date) -lt $until)
            $stacked = @($squad | Where-Object { $_.Area -ne 0 })
            Write-Host "     door $($door.id): $(($squad | ForEach-Object { "$($_.Codename) $($_.Area):$($_.Place)" }) -join ', ')"
            if ($stacked.Count -ge 2) { break }
            Close-Menu
        }
        if ($stacked.Count -ge 2 -or $tried -ge 4) { break }
    }
    Assert-That ($stacked.Count -ge 2) "the squad stacks up at a door ($($stacked.Count) of $($squad.Count) stacked, $($doors.Count) doors listed)"
    foreach ($officer in $stacked) {
        $menu = Open-Member $positions[$officer.Codename]
        $queue = Test-QueueNames $menu $officer @(Get-Squad)
        Assert-That ($queue.Seen -ge 1 -and $queue.Wrong.Count -eq 0) `
            "$($officer.Codename), stacked $($officer.Area):$($officer.Place), queue places named ($($queue.Seen) entries; $($queue.Wrong -join ', '))"
        Assert-That ($menu.Title -eq (Get-Title $officer)) "and headed '$($menu.Title)'"
        Close-Menu
    }

    # ---- A member's menu while a team has an order waiting -------------------------------
    [void](Send-Stage "atdoor who=player id=$($door.id) side=$side dist=150")
    Start-Sleep -Seconds 1
    $menu = Invoke-Menu 'team' 'team=1'
    # Something to do at the door that is not Stack Up, or failing that any order of one key.
    $wait = @($menu.Lines | Where-Object { $_.Subs -eq 0 -and @(19, 102, 103) -notcontains $_.Type })[0]
    if ($wait) {
        $keys = @($wait.Path -split '\.')
        for ($i = 0; $i -lt $keys.Count - 1; $i++) { [void](Invoke-Menu 'line' "line=$($keys[$i])") }
        [void](Invoke-Menu 'queue' "line=$($keys[-1])")
    }
    Close-Menu
    $menu = Invoke-Menu 'team' 'team=1'
    $queued = @($menu.Lines | Where-Object { $_.Type -eq 102 }).Count -gt 0
    Assert-That $queued "red team has an order waiting, and its menu shows Execute ($($wait.Text))"
    Close-Menu
    if ($queued) {
        foreach ($codename in 'Alpha', 'Charlie') {     # of the team with the order, and of the other
            $menu = Invoke-Menu 'member' "pos=$($positions[$codename])"
            Assert-That ($menu.BottomText -eq 'TO GENERIC' -and @($menu.Lines | Where-Object { $_.Type -eq 102 }).Count -eq 0) `
                "red's order waiting, ${codename}'s menu finds the door ('$($menu.BottomText)', $($menu.Lines.Count) lines)"
            $page = @($menu.Lines | Where-Object { $_.Subs -gt 0 -and $_.Path -notmatch '\.' })[0]
            if ($page) {
                $in = Invoke-Menu 'line' "line=$($page.Path)"
                Start-Sleep -Seconds 1                  # several rebuilds
                $after = Get-Menu
                Assert-That ($in.Depth -ne $menu.Depth -and $after.Depth -eq $in.Depth) `
                    "and it stays in '$($page.Text)' (depth $($menu.Depth), $($in.Depth), then $($after.Depth))"
            }
            else { Assert-That $false "${codename}'s menu has a page to enter" }
            Close-Menu
        }
        $menu = Invoke-Menu 'team' 'team=1'
        Assert-That (Press-Order $menu 103) "red's order is cancelled"
        Close-Menu
    }
}
finally {
    try { if (Test-GameAlive) { Keep-Log } } catch { Write-Host "log not kept: $_" }
    Stop-GameTest
}
if ($failures.Count) {
    Write-Host "$($failures.Count) failed; log in $out"
    exit 1
}
Write-Host "all passed; log in $out"
