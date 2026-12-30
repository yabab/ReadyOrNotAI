# The SWAT order menus (docs\design.md, "SWAT orders"): do they show what they should, and do
# the orders reach whom they should?
#
# One mission with everyone but the officers parked. First through the stage's "menu" command,
# which calls what the keys call:
#   - the four member keys open that member's menu, under their codename, with Equip;
#   - the team keys open the team's menu;
#   - at a door the bottom line switches TO GENERIC and TO CONTEXTUAL, with BACK;
#   - an order from a member's menu reaches that member only;
#   - with the squad stacked up, places in the queue are named "2. Delta" and the like;
#   - Equip changes what a member holds, and it stays in their hands;
#   - the master switch and [Features] Orders=0 give the game its own menus back.
# Then with real key presses (only while the game window is in front): the game's bindings of
# Input.ini and the member keys of NeoAI.ini (whatever the player has bound to the member menus
# is set aside for the run), and that F11 does not change the window. This moves the mouse
# pointer to the middle of the game window and clicks its middle button there.
# Where a stack up or the BACK key fails, the same is asked of the game's own menu, so the
# output says whether the mod or the staging is at fault.
# -Map picks another level (RoN_<Name>_BarricadedSuspects_Core). Exit 1 on any failure.
param([string]$Map)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# ---- The menu and the squad, as the stage tells them ------------------------------------
function Get-Menu {
    $items = @((Send-Stage 'menu do=show').Items)
    $menu = [pscustomobject]@{ Open = $false; Team = 0; Depth = 0; Member = 'none'; Bottom = -1; BottomText = ''
        Title = ''; Heading = $false; Lines = @() }
    if ($items.Count -eq 0 -or $items[0] -notmatch
        '^open=1 team=(\d+) depth=(-?\d+) member=(\S+) bottom=(-?\d+) heading=(-?\d+) colour=\S+ bottomtext=(.*?) title=(.*)$') {
        return $menu
    }
    $menu.Open = $true
    $menu.Team = [int]$Matches[1]; $menu.Depth = [int]$Matches[2]; $menu.Member = $Matches[3]
    $menu.Bottom = [int]$Matches[4]; $menu.BottomText = $Matches[6]; $menu.Title = $Matches[7]
    # ESlateVisibility 1 and 2: collapsed and hidden.
    $menu.Heading = @(0, 3, 4) -contains [int]$Matches[5]
    $menu.Lines = @($items | Select-Object -Skip 1 | ForEach-Object {
            if ($_ -match '^line=([\d.]+) type=(\d+) subs=(\d+) target=(.*?) target2=(.*?) text=(.*)$') {
                [pscustomobject]@{ Path = $Matches[1]; Type = [int]$Matches[2]; Subs = [int]$Matches[3]
                    Target = $Matches[4]; Target2 = $Matches[5]; Text = $Matches[6] }
            }
        })
    return $menu
}
# Does one thing to the menu and returns what it then shows.
function Invoke-Menu([string]$Do, [string]$With = '') {
    [void](Send-Stage "menu do=$Do $With" -AllowFail)
    Start-Sleep -Milliseconds 700   # the menu rebuilds its page every 0.15 s
    return Get-Menu
}
function Close-Menu { [void](Invoke-Menu 'close') }
function Get-Top($Menu) { @($Menu.Lines | Where-Object { $_.Path -notmatch '\.' }) }
function Find-Order($Menu, [int[]]$Types) {
    @($Menu.Lines | Where-Object { $_.Subs -eq 0 -and $Types -contains $_.Type })[0]
}
# Presses the keys that lead to a line.
function Press-Path([string]$Path) {
    foreach ($part in ($Path -split '\.')) { [void](Invoke-Menu 'line' "line=$part") }
}
function Get-Squad {
    @((Send-Stage 'squad').Items | ForEach-Object {
            if ($_ -match '^name=(\S+) codename=(\S+) team=(\d+) area=(\d+) place=(-?\d+) line=(-?\d+) activity=(\S+) pos=(\S+) look=\S+ last=(.*?) held=(.*?) weapons=(.*)$') {
                [pscustomobject]@{ Name = $Matches[1]; Codename = $Matches[2]; Team = [int]$Matches[3]
                    Area = [int]$Matches[4]; Place = [int]$Matches[5]; Line = [int]$Matches[6]; Activity = $Matches[7]
                    Position = $Matches[8]; LastName = $Matches[9]; Held = $Matches[10]
                    Weapons = @($Matches[11] -split '\|') }
            }
        })
}
# What heads a menu about one officer. (The game shows its headings in capitals: -eq does not care.)
function Get-Title($Officer) { "$($Officer.Codename): $($Officer.LastName)" }
# Whether a member's title is up: the team's menus must not carry one.
function Test-MemberTitle($Menu) { $Menu.Heading -and $Menu.Title -match '^(Alpha|Bravo|Charlie|Delta):' }
function Set-Feature($Value) {
    Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key 'Orders' -Value $Value
    Start-Sleep -Seconds 3   # the mod re-reads the ini every couple of seconds
}
# The player looks straight up: nothing in view, so the menus have no context.
function Set-LookingAtNothing {
    $at = (ConvertFrom-StageText (Send-Stage 'state who=player').Message).pos -split ','
    [void](Send-Stage "face who=player pos=$($at[0]),$($at[1]),$($at[2]) pitch=85")
    Start-Sleep -Milliseconds 500
}

# ---- Real key presses -------------------------------------------------------------------
Add-Type -Namespace NeoAITest -Name Window -MemberDefinition @'
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
[DllImport("user32.dll")] public static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
[StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
[DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window, out Rect rect);
[StructLayout(LayoutKind.Sequential)] public struct Point { public int X, Y; }
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr window, ref Point point);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
'@
$digits = 'One', 'Two', 'Three', 'Four', 'Five', 'Six', 'Seven', 'Eight', 'Nine'
function Get-KeyCode([string]$Name) {
    if ($Name -match '^F(\d+)$') { return 0x6F + [int]$Matches[1] }
    if ($digits -contains $Name) { return 0x31 + $digits.IndexOf($Name) }
    switch ($Name) { 'Tab' { 0x09 } 'Insert' { 0x2D } 'Home' { 0x24 } default { 0 } }
}
# The key bound to an action: the user's Input.ini.
function Get-BoundKey([string]$Action) {
    $ini = "$env:LOCALAPPDATA\ReadyOrNot\Saved\Config\Windows\Input.ini"
    $line = Select-String -LiteralPath $ini -Pattern "ActionName=`"$Action`".*Key=(\w+)\)" | Select-Object -First 1
    if ($line) { return $line.Matches[0].Groups[1].Value }
    return ''
}
function Get-ModKey([string]$Name) {
    $line = Select-String -LiteralPath (Join-Path $repo 'mod\NeoAI.ini') -Pattern "^$Name=(\w+)" | Select-Object -First 1
    if ($line) { return $line.Matches[0].Groups[1].Value }
    return ''
}
function Get-GamePid { [uint32](Get-Content -LiteralPath (Get-TestPaths).State -Raw | ConvertFrom-Json).pid }
function Test-GameInFront {
    $owner = [uint32]0
    [void][NeoAITest.Window]::GetWindowThreadProcessId([NeoAITest.Window]::GetForegroundWindow(), [ref]$owner)
    $owner -eq (Get-GamePid)
}
# A real press says nothing when the game window is not the one listening: the player may be at
# the computer and click elsewhere. Each press notes that, and the check of what it did then
# fails as unmeasurable rather than blaming the mod.
$script:away = ''       # who was in front instead, at a press since the last check
$script:pressed = @()   # what has been pressed since the last check
$script:pressMark = 0   # the log's length before the first of them
function Get-FrontName {
    $owner = [uint32]0
    [void][NeoAITest.Window]::GetWindowThreadProcessId([NeoAITest.Window]::GetForegroundWindow(), [ref]$owner)
    $process = Get-Process -Id $owner -ErrorAction SilentlyContinue
    if ($process) { return $process.ProcessName }
    return 'no window'
}
# True when the game is in front; if not, the next check is told.
function Test-Listening {
    if (Test-GameInFront) { return $true }
    $script:away = Get-FrontName
    return $false
}
function Add-Press([string]$Name) {
    if (-not $script:pressed) { $script:pressMark = (Get-SessionLog).Count }
    $script:pressed += $Name
}
# A check of what real presses did. A failure says which of them the game saw (the mod's trace
# of the keys the player's controller holds).
function Assert-Press([bool]$Passed, [string]$What) {
    if ($script:away) {
        Assert-That $false "$What (unmeasurable: the game window was not in front, $($script:away) was)"
    }
    else {
        if (-not $Passed -and $script:pressed) {
            $since = @((Get-SessionLog) | Select-Object -Skip $script:pressMark)
            $seen = @($script:pressed | Where-Object { $name = $_; $since -match "Input: the game has $name down" })
            $What = "$What [sent $($script:pressed -join ', '); the game saw $(if ($seen) { $seen -join ', ' } else { 'none of them' })]"
        }
        Assert-That $Passed $What
    }
    $script:away = ''; $script:pressed = @()
}
# Presses a key, only into the game.
function Send-GameKey([string]$Name) {
    $code = Get-KeyCode $Name
    if (-not $code) { return $false }
    Add-Press $Name
    if (-not (Test-Listening)) { return $false }
    $scan = [byte][NeoAITest.Window]::MapVirtualKey($code, 0)
    $extended = [uint32]$(if ($Name -eq 'Insert' -or $Name -eq 'Home') { 1 } else { 0 })
    [NeoAITest.Window]::keybd_event([byte]$code, $scan, $extended, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 120
    $held = Test-Listening
    [NeoAITest.Window]::keybd_event([byte]$code, $scan, $extended -bor 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 900
    return $held
}
# A middle click in the middle of the game window, only into the game.
function Send-GameClick {
    Add-Press 'MiddleMouseButton'
    if (-not (Test-Listening)) { return $false }
    $window = (Get-Process -Id (Get-GamePid)).MainWindowHandle
    $size = New-Object NeoAITest.Window+Rect
    [void][NeoAITest.Window]::GetClientRect($window, [ref]$size)
    $middle = New-Object NeoAITest.Window+Point
    $middle.X = [int]($size.Right / 2); $middle.Y = [int]($size.Bottom / 2)
    [void][NeoAITest.Window]::ClientToScreen($window, [ref]$middle)
    [void][NeoAITest.Window]::SetCursorPos($middle.X, $middle.Y)
    [NeoAITest.Window]::mouse_event(0x20, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 120
    $held = Test-Listening
    [NeoAITest.Window]::mouse_event(0x40, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 900
    return $held
}
# Opens the menu as a player does, with the OpenSwatCommand button. A player has also clicked
# into the game window long before that; a mission the stage started never has been, and then a
# widget can hold the keyboard and take Tab for itself. The first click of all may only do that.
function Open-ByButton {
    Close-Menu
    if ((Get-BoundKey 'OpenSwatCommand') -ne 'MiddleMouseButton' -or -not (Send-GameClick)) { return $false }
    if (-not (Get-Menu).Open) { [void](Send-GameClick) }
    return (Get-Menu).Open
}
# How many key presses have reached the menu's handler since line `$Mark` of the log.
function Get-KeysHeard([int]$Mark) {
    @((Get-SessionLog) | Select-Object -Skip $Mark | Where-Object { $_ -match 'Orders step: menu key' }).Count
}

# ---- Staging ----------------------------------------------------------------------------
# Stands the officers on the floor at the player's side of a door, further from it than the
# player and so out of view. A stack up is only fair to ask of officers who can walk there.
# Returns how many could be placed.
function Move-Squad($Door) {
    $placed = 0; $dist = 280
    foreach ($officer in $officers) {
        while ($dist -le 1000) {
            $reply = Send-Stage "atdoor who=$($officer.id) id=$($Door.Id) side=$($Door.Side) dist=$dist nav=1" -AllowFail
            $dist += 90
            if ($reply.Ok) { $placed++; break }
        }
    }
    Start-Sleep -Seconds 2
    return $placed
}
# Every officer's place in a queue, waiting for up to 60 s for all of `$Who` to have one.
function Wait-Stacked([string[]]$Who) {
    $until = (Get-Date).AddSeconds(60)
    do { Start-Sleep -Seconds 2; $squad = @(Get-Squad) }
    while (@($squad | Where-Object { $Who -contains $_.Codename -and $_.Area -eq 0 }).Count -gt 0 -and
        (Get-Date) -lt $until)
    return $squad
}
function Format-Queue($Squad) {
    ($Squad | ForEach-Object { "$($_.Codename) $($_.Area):$($_.Place) $($_.Activity) at $($_.Position)" }) -join ', '
}
# The team's Stack Up from the game's own menu, at the same door from the same start: says
# whether a failed stack up is the mod's doing or the staging's.
function Test-StockStack($Door) {
    Set-Feature 0
    [void](Invoke-Menu 'team' 'team=5')   # off: only picks the team
    Set-LookingAtNothing
    $fallIn = Find-Order (Invoke-Menu 'open') $types.FallIn
    if ($fallIn) { Press-Path $fallIn.Path; Start-Sleep -Seconds 3 }   # out of any queue
    Close-Menu
    [void](Move-Squad $Door)
    [void](Send-Stage "atdoor who=player id=$($Door.Id) side=$($Door.Side) dist=150")
    Start-Sleep -Seconds 1
    Write-Host "     control, before: $(Format-Queue @(Get-Squad))"
    $stack = Find-Order (Invoke-Menu 'open') $types.StackUp
    if (-not $stack) { Write-Host "     control: the game's own menu offers no Stack Up here" }
    else {
        Press-Path $stack.Path
        $stood = @(Wait-Stacked $names)
        $script:stockStacked = @($stood | Where-Object { $_.Area -ne 0 }).Count
        Write-Host "     control, the game's own Stack Up: $(Format-Queue $stood)"
    }
    Close-Menu
    Set-Feature 1
}

$types = @{ MoveTo = 1; FallIn = 2..6; StackUp = 19; SwapWith = 79..90 }
$out = Join-Path $repo ('out\tests\orders-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
Hide-MemberKeys
try {
    # Trace: the log then says what the menu code was doing, step by step.
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Debug/Trace' = 1 }
    # Without the game mode some levels open with nobody in them.
    if ($Map) { Open-Mission -Map $(if ($Map -match '\?game=') { $Map } else { "$($Map)?game=coop" }) }
    else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $officers = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })
    [void](Send-Stage "park keep=$(($officers | ForEach-Object { $_.id }) -join ',')")
    Start-Sleep -Seconds 2

    $hooks = @((Get-SessionLog) | Where-Object { $_ -match 'order menus stay|only pick the team|put away again|not the expected build' })
    Assert-That ($hooks.Count -eq 0) "every hook went in $($hooks -join ' / ')"
    $squad = @(Get-Squad)
    $names = @($squad | ForEach-Object { $_.Codename })
    Assert-That ($squad.Count -ge 2 -and @($names | Sort-Object -Unique).Count -eq $squad.Count -and
        $names -notcontains '?') "officers have codenames of their own ($($names -join ', '))"
    $squad | ForEach-Object { Write-Host "     $($_.Codename): team $($_.Team), holds $($_.Held), carries $($_.Weapons -join ' / ')" }

    # ---- Member keys --------------------------------------------------------------------
    Set-LookingAtNothing
    $positions = @{ Alpha = 0; Bravo = 1; Charlie = 2; Delta = 3 }
    foreach ($officer in $squad) {
        $menu = Invoke-Menu 'member' "pos=$($positions[$officer.Codename])"
        $equip = @($menu.Lines | Where-Object { $_.Text -eq 'Equip...' })[0]
        $told = @($menu.Lines | Where-Object { $_.Target2 -eq $officer.Name })
        Assert-That ($menu.Open -and $menu.Member -eq $officer.Codename -and $menu.Heading -and
            $menu.Title -eq (Get-Title $officer)) `
            "$($officer.Codename)'s menu is headed '$(Get-Title $officer)' (title $($menu.Title), shown: $($menu.Heading))"
        Assert-That ((Get-Top $menu).Count -ge 1 -and (Get-Top $menu).Count -le 9 -and
            (Find-Order $menu $types.FallIn) -and $told.Count -ge 1) `
            "it has the team's orders, told to them ($(($menu.Lines | Where-Object { $_.Path -notmatch '\.' } | ForEach-Object { $_.Text }) -join ' | '))"
        Assert-That ($equip -and $equip.Subs -ge 1) "and Equip with their weapons ($($equip.Subs))"
    }
    Close-Menu

    # ---- Team keys ----------------------------------------------------------------------
    foreach ($team in 1, 2, 5) {
        $menu = Invoke-Menu 'team' "team=$team"
        Assert-That ($menu.Open -and $menu.Team -eq $team -and $menu.Member -eq 'none' -and $menu.Lines.Count -ge 1 -and
            $menu.BottomText -notmatch '^TO ') "team $team's key opens its menu"
        Assert-That (-not (Test-MemberTitle $menu)) "with no member's name over it ($($menu.Title))"
        Close-Menu
    }

    # ---- TO GENERIC / TO CONTEXTUAL at a door -------------------------------------------
    $doors = @((Send-Stage 'doors near=player range=8000').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } |
            Where-Object { $_.open -eq '0' -and $_.locked -eq '0' } | Sort-Object { [double]$_.dist } |
            Select-Object -First 20)
    $door = $null
    foreach ($candidate in $doors) {
        foreach ($side in 1, -1) {
            $at = [pscustomobject]@{ Id = $candidate.id; Side = $side }
            [void](Send-Stage "atdoor who=player id=$($at.Id) side=$side dist=150")
            Start-Sleep -Seconds 1
            $menu = Invoke-Menu 'team' 'team=5'
            $offered = $menu.BottomText -eq 'TO GENERIC' -and (Find-Order $menu $types.StackUp)
            Close-Menu
            # The officers come too: the mission's start can be floors away, with no way on foot.
            if (-not $offered -or (Move-Squad $at) -lt $officers.Count) { continue }
            [void](Send-Stage "atdoor who=player id=$($at.Id) side=$side dist=150")
            Start-Sleep -Seconds 1
            $menu = Invoke-Menu 'team' 'team=5'
            if ($menu.BottomText -eq 'TO GENERIC' -and (Find-Order $menu $types.StackUp)) { $door = $at; break }
            Close-Menu
        }
        if ($door) { break }
    }
    Assert-That ($null -ne $door) "a door the menu takes as context, with room for the officers ($($doors.Count) tried)"
    if ($door) {
        Write-Host "     door $($door.Id), side $($door.Side): $(Format-Queue @(Get-Squad))"
        $contextual = @($menu.Lines | ForEach-Object { $_.Text }) -join '|'
        Assert-That ($menu.Bottom -eq 3 -and $menu.BottomText -eq 'TO GENERIC') "the door's page offers TO GENERIC"
        $generic = Invoke-Menu 'back'
        Assert-That ($generic.BottomText -eq 'TO CONTEXTUAL' -and (Find-Order $generic $types.FallIn) -and
            (@($generic.Lines | ForEach-Object { $_.Text }) -join '|') -ne $contextual) 'BACK shows the team page, which offers TO CONTEXTUAL'
        $again = Invoke-Menu 'back'
        Assert-That ($again.BottomText -eq 'TO GENERIC' -and
            (@($again.Lines | ForEach-Object { $_.Text }) -join '|') -eq $contextual) 'and BACK returns to the door'
        $sub = @(Get-Top $again | Where-Object { $_.Subs -gt 0 })[0]
        if ($sub) {
            $inside = Invoke-Menu 'line' "line=$($sub.Path)"
            $returned = Invoke-Menu 'back'
            Assert-That ($inside.Depth -eq 1 -and $returned.Depth -eq 0 -and $returned.BottomText -eq 'TO GENERIC') `
                "in a submenu ($($sub.Text)) BACK goes up a level"
        }
        Close-Menu

        # ---- A member's order reaches them alone ----------------------------------------
        $one = @($squad | Where-Object { $_.Codename -eq 'Bravo' })[0]
        if (-not $one) { $one = $squad[-1] }
        $menu = Invoke-Menu 'member' "pos=$($positions[$one.Codename])"
        $stack = Find-Order $menu $types.StackUp
        Assert-That ($menu.BottomText -eq 'TO GENERIC' -and $stack -and $stack.Target2 -eq $one.Name) `
            "$($one.Codename)'s menu at the door has the door's orders, for them"
        if ($stack) {
            $before = @(Get-Squad)
            Press-Path $stack.Path
            [void](Wait-Stacked @($one.Codename))
            Start-Sleep -Seconds 4
            $after = @(Get-Squad)
            $stacked = @($after | Where-Object { $_.Area -ne 0 } | ForEach-Object { $_.Codename })
            $alone = $stacked.Count -eq 1 -and $stacked[0] -eq $one.Codename
            Assert-That $alone "only $($one.Codename) stacks up (stacked: $($stacked -join ', '); $(Format-Queue $after))"
            $others = @($after | Where-Object { $_.Codename -ne $one.Codename } | Where-Object {
                    $name = $_.Codename
                    @($before | Where-Object { $_.Codename -eq $name })[0].Activity -ne $_.Activity
                })
            Assert-That ($others.Count -eq 0) "the others carry on as before ($(($others | ForEach-Object { $_.Codename }) -join ', '))"
        }

        # ---- Two sent one at a time to the same side ------------------------------------
        [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=150")
        Start-Sleep -Seconds 1
        $sent = @()
        foreach ($codename in @($names | Where-Object { $_ -in 'Alpha', 'Bravo' })) {
            $menu = Invoke-Menu 'member' "pos=$($positions[$codename])"
            $left = Find-Order $menu 21   # Stack Up Left
            if (-not $left) { Close-Menu; continue }
            Press-Path $left.Path
            [void](Wait-Stacked @($codename))
            Start-Sleep -Seconds 8
            $sent += $codename
        }
        if ($sent.Count -eq 2) {
            $pair = @(Get-Squad | Where-Object { $sent -contains $_.Codename })
            $from = $pair[0].Position -split ','; $to = $pair[1].Position -split ','
            $apart = [math]::Sqrt([math]::Pow([double]$from[0] - [double]$to[0], 2) +
                [math]::Pow([double]$from[1] - [double]$to[1], 2))
            Assert-That ($pair[0].Area -ne 0 -and $pair[0].Area -eq $pair[1].Area -and
                $pair[0].Place -ne $pair[1].Place -and $apart -gt 40) `
                "sent left one at a time, they queue there ($(Format-Queue $pair), $([int]$apart) cm apart)"
        }
        else { Write-Host "     not tried: no Stack Up Left on a member's menu at this door" }

        # ---- Places in the queue --------------------------------------------------------
        [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=250")
        Start-Sleep -Seconds 1
        $menu = Invoke-Menu 'team' 'team=5'
        $stack = Find-Order $menu $types.StackUp
        if ($stack) {
            Press-Path $stack.Path
            [void](Wait-Stacked $names)
        }
        $after = @(Get-Squad)
        $count = @($after | Where-Object { $_.Area -ne 0 }).Count
        $everyone = $count -eq $after.Count
        $full = "the squad stacks up ($(Format-Queue $after))"
        $seen = 0; $wrong = @()
        foreach ($officer in $after | Where-Object { $_.Area -ne 0 }) {
            [void](Invoke-Menu 'member' "pos=$($positions[$officer.Codename])")
            $menu = Get-Menu
            if ($menu.BottomText -eq 'TO GENERIC') { $menu = Invoke-Menu 'back' }   # their own orders
            foreach ($line in $menu.Lines | Where-Object { $types.SwapWith -contains $_.Type -and $_.Subs -eq 0 }) {
                $seen++
                # "N. Codename" or "N. Open"; the game's "(Other Side)" may follow.
                $named = $line.Text -match '[1-4]\. (Alpha|Bravo|Charlie|Delta|Open)'
                if ($named -and $line.Type -le 82) {   # the same side of the door
                    $place = $line.Type - 79
                    $holder = @($after | Where-Object { $_.Area -eq $officer.Area -and $_.Place -eq $place })[0]
                    $want = "$($place + 1). $(if ($holder) { $holder.Codename } else { 'Open' })"
                    $named = $line.Text.Contains($want)
                }
                if (-not $named) { $wrong += "$($officer.Codename): $($line.Text)" }
                elseif ($seen -le 4) { Write-Host "     $($officer.Codename): $($line.Text)" }
            }
            Close-Menu
        }
        Assert-That ($seen -ge 1 -and $wrong.Count -eq 0) "places in the queue carry who holds them ($seen lines; $($wrong -join ' / '))"

        # Is a failed stack up the mod's doing? The same from the game's own menu tells: not
        # every door has a place for all.
        $script:stockStacked = 0
        if (-not ($alone -and $everyone)) { Test-StockStack $door }
        Assert-That ($everyone -or ($script:stockStacked -gt 0 -and $count -ge $script:stockStacked)) $full
    }

    # ---- Equip --------------------------------------------------------------------------
    Set-LookingAtNothing
    $one = @(Get-Squad)[0]
    $menu = Invoke-Menu 'member' "pos=$($positions[$one.Codename])"
    if ($menu.BottomText -eq 'TO GENERIC') { $menu = Invoke-Menu 'back' }
    $equip = @($menu.Lines | Where-Object { $_.Text -eq 'Equip...' })[0]
    $choice = @($menu.Lines | Where-Object { $equip -and $_.Path.StartsWith("$($equip.Path).") -and $_.Text -ne $one.Held })[-1]
    Assert-That ($null -ne $choice) "$($one.Codename) has another weapon than $($one.Held)"
    if ($choice) {
        Press-Path $choice.Path
        Start-Sleep -Seconds 5
        $held = @(Get-Squad | Where-Object { $_.Codename -eq $one.Codename })[0].Held
        Assert-That ($held -eq $choice.Text -and -not (Get-Menu).Open) "Equip: $($one.Codename) takes $($choice.Text) (holds $held)"
        Start-Sleep -Seconds 20
        $held = @(Get-Squad | Where-Object { $_.Codename -eq $one.Codename })[0].Held
        Assert-That ($held -eq $choice.Text) "and still has it 20 s later (holds $held)"
    }
    Close-Menu

    # ---- Off means the game's own -------------------------------------------------------
    [void](Send-Stage 'master on=0')
    Start-Sleep -Seconds 1
    $menu = Invoke-Menu 'team' 'team=5'
    Assert-That (-not $menu.Open) 'master switch off: a team key only picks the team'
    $menu = Invoke-Menu 'member' 'pos=0'
    Assert-That (-not $menu.Open) 'master switch off: no member menus'
    [void](Send-Stage 'master on=1')
    Set-Feature 0
    $menu = Invoke-Menu 'team' 'team=5'
    Assert-That (-not $menu.Open) '[Features] Orders=0: a team key only picks the team'
    Set-Feature 1
    if ($door) {
        [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=150")
        Start-Sleep -Seconds 1
        [void](Invoke-Menu 'team' 'team=5')
        [void](Send-Stage 'master on=0')
        Start-Sleep -Seconds 1
        $menu = Get-Menu
        Assert-That ($menu.Open -and $menu.BottomText -notmatch '^TO ' -or $menu.Bottom -eq 1) `
            "master switch off with the menu open: our line goes (bottom $($menu.Bottom) $($menu.BottomText))"
        Close-Menu
        [void](Send-Stage 'master on=1')
    }

    # ---- The keys themselves ------------------------------------------------------------
    Set-LookingAtNothing
    Start-Sleep -Seconds 1
    if (-not (Test-GameInFront)) {
        Assert-That $false "the real key presses (unmeasurable: the game window is not in front, $(Get-FrontName) is)"
    }
    else {
        Assert-Press (Open-ByButton) 'the OpenSwatCommand button opens the menu'
        Close-Menu
        foreach ($bind in @{ Action = 'SelectElementRed'; Team = 1 }, @{ Action = 'SelectElementBlue'; Team = 2 },
            @{ Action = 'SelectElementGold'; Team = 5 }) {
            $key = Get-BoundKey $bind.Action
            $sent = Send-GameKey $key
            $menu = Get-Menu
            Assert-Press ($sent -and $menu.Open -and $menu.Team -eq $bind.Team) "$key ($($bind.Action)) opens the menu of team $($bind.Team)"
            Close-Menu
        }
        $size = New-Object NeoAITest.Window+Rect
        [void][NeoAITest.Window]::GetClientRect((Get-Process -Id (Get-GamePid)).MainWindowHandle, [ref]$size)
        foreach ($codename in 'Alpha', 'Bravo', 'Charlie', 'Delta') {
            if ($names -notcontains $codename) { continue }
            $key = Get-ModKey "${codename}Key"
            $sent = Send-GameKey $key   # with a menu still open
            $menu = Get-Menu
            Assert-Press ($sent -and $menu.Open -and $menu.Member -eq $codename) "$key opens $codename's menu"
            # The game's own key, straight after: which member key, if any, leaves it deaf. Red and
            # blue by turns, as a team key for the team already picked rebuilds nothing.
            $other = if ($codename -in 'Alpha', 'Charlie') { @{ Action = 'SelectElementRed'; Team = 1 } }
            else { @{ Action = 'SelectElementBlue'; Team = 2 } }
            $sent = Send-GameKey (Get-BoundKey $other.Action)
            $menu = Get-Menu
            Assert-Press ($sent -and $menu.Open -and $menu.Member -eq 'none' -and $menu.Team -eq $other.Team) `
                "after $key the game still takes $(Get-BoundKey $other.Action): team $($other.Team)'s menu replaces $codename's"
        }
        Start-Sleep -Seconds 2
        $now = New-Object NeoAITest.Window+Rect
        [void][NeoAITest.Window]::GetClientRect((Get-Process -Id (Get-GamePid)).MainWindowHandle, [ref]$now)
        Assert-That ($now.Right -eq $size.Right -and $now.Bottom -eq $size.Bottom) `
            "F11 leaves the window alone ($($size.Right)x$($size.Bottom) -> $($now.Right)x$($now.Bottom))"
        Close-Menu
        [void](Send-GameKey (Get-BoundKey 'SelectElementGold'))
        Assert-Press (Get-Menu).Open 'the game still gets its own keys after the member keys'
        Close-Menu

        if ($door) {
            $back = Get-BoundKey 'SwatInputKeyBack'
            # The same key in the game's own menu first: whether a real BACK gets there at all.
            Set-Feature 0
            [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=150")
            Start-Sleep -Seconds 1
            [void](Open-ByButton)
            $sub = @(Get-Top (Get-Menu) | Where-Object { $_.Subs -gt 0 })[0]
            $inside = $left = [pscustomobject]@{ Depth = -1 }
            if ($sub) {
                [void](Send-GameKey (Get-BoundKey "SwatInputKey$($digits[[int]$sub.Path - 1])"))
                $inside = Get-Menu
                [void](Send-GameKey $back)
                $left = Get-Menu
            }
            Assert-Press ($inside.Depth -eq 1 -and $left.Depth -eq 0) `
                "control, the game's own menu: a number key opens $($sub.Text) and $back goes back (depth $($inside.Depth), then $($left.Depth))"
            Close-Menu
            Set-Feature 1

            [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=150")
            Start-Sleep -Seconds 1
            [void](Open-ByButton)
            $mark = (Get-SessionLog).Count
            [void](Send-GameKey $back)
            $first = (Get-Menu).BottomText
            [void](Send-GameKey $back)
            $second = (Get-Menu).BottomText
            Assert-Press ($first -eq 'TO CONTEXTUAL' -and $second -eq 'TO GENERIC') `
                "$back switches the pages ($first, then $second; $(Get-KeysHeard $mark) of 2 presses reached the menu)"
            Close-Menu
        }

        $mark = (Get-SessionLog).Count
        [void](Send-GameKey (Get-BoundKey 'SelectElementRed'))
        Assert-Press (Get-Menu).Open 'and the game still gets its keys after BACK'
        Close-Menu
        $toggled = @((Get-SessionLog) | Select-Object -Skip $mark | Where-Object { $_ -match 'Behaviour changes' })
        Assert-That ($toggled.Count -eq 0) 'the red team key leaves the master switch alone'
        $key = Get-ModKey 'MasterKey'
        $mark = (Get-SessionLog).Count
        [void](Send-GameKey $key)
        [void](Send-GameKey $key)
        $toggled = @((Get-SessionLog) | Select-Object -Skip $mark | Where-Object { $_ -match 'Behaviour changes' })
        Assert-Press ($toggled.Count -eq 2 -and $toggled[0] -match 'OFF' -and $toggled[1] -match 'ON') "$key is the master switch"
    }

    Assert-That (Test-GameAlive) 'the game is still running'
    $faults = @((Get-SessionLog) | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults in the log $($faults | Select-Object -First 3)"

    # ---- A fault in the menu code stays there (last: the menus are off afterwards) -------
    Set-LookingAtNothing
    Close-Menu
    $whole = @(Get-Squad)
    $mark = (Get-SessionLog).Count
    [void](Send-Stage 'menu do=fault')   # half-way through the next member page
    $menu = Invoke-Menu 'member' "pos=$($positions[$whole[0].Codename])"
    Start-Sleep -Seconds 2
    $said = @((Get-SessionLog) | Select-Object -Skip $mark)
    Assert-That (@($said | Where-Object { $_ -cmatch 'FAULT in the order menus at step .member page' }).Count -eq 1) `
        'the injected fault is reported with its step'
    Assert-That (@($said | Where-Object { $_ -cmatch 'NeoAI disabled' }).Count -eq 0) 'and leaves NeoAI running'
    Assert-That (@(Get-Squad).Count -eq $whole.Count) "the squad list is whole ($(@(Get-Squad).Count) of $($whole.Count))"
    Assert-That (-not (Get-Menu).Open) 'the menu it broke is closed'
    $menu = Invoke-Menu 'team' 'team=5'
    Assert-That (-not $menu.Open) "a team key is the game's own again"
    $menu = Invoke-Menu 'member' 'pos=0'
    Assert-That (-not $menu.Open) 'and there are no member menus'
    Assert-That (Test-GameAlive) 'the game is still running'
}
finally {
    try { if (Test-GameAlive) { [void](Save-SessionLog $out) } } catch { Write-Host "log not saved: $_" }
    try { Stop-GameTest } finally { Restore-InputIni }
}
if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
