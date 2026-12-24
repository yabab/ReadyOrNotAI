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
# Then with real key presses (only while the game window is in front): the bindings of
# Input.ini and NeoAI.ini, and that F11 does not change the window.
# Exit 1 on any failure.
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
        Title = ''; Lines = @() }
    if ($items.Count -eq 0 -or
        $items[0] -notmatch '^open=1 team=(\d+) depth=(-?\d+) member=(\S+) bottom=(-?\d+) bottomtext=(.*?) title=(.*)$') {
        return $menu
    }
    $menu.Open = $true
    $menu.Team = [int]$Matches[1]; $menu.Depth = [int]$Matches[2]; $menu.Member = $Matches[3]
    $menu.Bottom = [int]$Matches[4]; $menu.BottomText = $Matches[5]; $menu.Title = $Matches[6]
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
            if ($_ -match '^name=(\S+) codename=(\S+) team=(\d+) area=(\d+) place=(-?\d+) activity=(\S+) pos=(\S+) held=(.*?) weapons=(.*)$') {
                [pscustomobject]@{ Name = $Matches[1]; Codename = $Matches[2]; Team = [int]$Matches[3]
                    Area = [int]$Matches[4]; Place = [int]$Matches[5]; Activity = $Matches[6]; Position = $Matches[7]
                    Held = $Matches[8]; Weapons = @($Matches[9] -split '\|') }
            }
        })
}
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
'@
function Get-KeyCode([string]$Name) {
    if ($Name -match '^F(\d+)$') { return 0x6F + [int]$Matches[1] }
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
# Presses a key, only into the game.
function Send-GameKey([string]$Name) {
    $code = Get-KeyCode $Name
    if (-not $code -or -not (Test-GameInFront)) { return $false }
    $scan = [byte][NeoAITest.Window]::MapVirtualKey($code, 0)
    $extended = [uint32]$(if ($Name -eq 'Insert' -or $Name -eq 'Home') { 1 } else { 0 })
    [NeoAITest.Window]::keybd_event([byte]$code, $scan, $extended, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 120
    [NeoAITest.Window]::keybd_event([byte]$code, $scan, $extended -bor 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 900
    return $true
}

$types = @{ MoveTo = 1; FallIn = 2..6; StackUp = 19; SwapWith = 79..90 }
$out = Join-Path $repo ('out\tests\orders-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    # Trace: the log then says what the menu code was doing, step by step.
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Debug/Trace' = 1 }
    Open-Mission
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
        Assert-That ($menu.Open -and $menu.Member -eq $officer.Codename -and
            $menu.Title -eq $officer.Codename.ToUpper()) "$($officer.Codename)'s menu opens under their name (title $($menu.Title))"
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
        Close-Menu
    }

    # ---- TO GENERIC / TO CONTEXTUAL at a door -------------------------------------------
    $doors = @((Send-Stage 'doors near=player range=8000').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } |
            Sort-Object { [double]$_.dist } | Select-Object -First 12)
    $door = $null
    foreach ($candidate in $doors) {
        foreach ($side in 1, -1) {
            [void](Send-Stage "atdoor who=player id=$($candidate.id) side=$side dist=150")
            Start-Sleep -Seconds 1
            $menu = Invoke-Menu 'team' 'team=5'
            if ($menu.BottomText -eq 'TO GENERIC' -and (Find-Order $menu $types.StackUp)) {
                $door = [pscustomobject]@{ Id = $candidate.id; Side = $side }
                break
            }
            Close-Menu
        }
        if ($door) { break }
    }
    Assert-That ($null -ne $door) "a door the menu takes as context ($($doors.Count) tried)"
    if ($door) {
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
            $until = (Get-Date).AddSeconds(45)
            do { Start-Sleep -Seconds 2; $after = @(Get-Squad) }
            while ((@($after | Where-Object { $_.Codename -eq $one.Codename })[0].Area -eq 0) -and (Get-Date) -lt $until)
            Start-Sleep -Seconds 4
            $after = @(Get-Squad)
            $stacked = @($after | Where-Object { $_.Area -ne 0 } | ForEach-Object { $_.Codename })
            Assert-That ($stacked.Count -eq 1 -and $stacked[0] -eq $one.Codename) `
                "only $($one.Codename) stacks up (stacked: $($stacked -join ', '); activities $(($after | ForEach-Object { "$($_.Codename)=$($_.Activity)" }) -join ' '))"
            $others = @($after | Where-Object { $_.Codename -ne $one.Codename } | Where-Object {
                    $name = $_.Codename
                    @($before | Where-Object { $_.Codename -eq $name })[0].Activity -ne $_.Activity
                })
            Assert-That ($others.Count -eq 0) "the others carry on as before ($(($others | ForEach-Object { $_.Codename }) -join ', '))"
        }

        # ---- Places in the queue --------------------------------------------------------
        [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=250")
        Start-Sleep -Seconds 1
        $menu = Invoke-Menu 'team' 'team=5'
        $stack = Find-Order $menu $types.StackUp
        if ($stack) {
            Press-Path $stack.Path
            $until = (Get-Date).AddSeconds(60)
            do { Start-Sleep -Seconds 2; $after = @(Get-Squad) }
            while (@($after | Where-Object { $_.Area -eq 0 }).Count -gt 0 -and (Get-Date) -lt $until)
        }
        $after = @(Get-Squad)
        Assert-That (@($after | Where-Object { $_.Area -ne 0 }).Count -eq $after.Count) `
            "the squad stacks up ($(($after | ForEach-Object { "$($_.Codename) $($_.Area):$($_.Place)" }) -join ', '))"
        $seen = 0; $wrong = @()
        foreach ($officer in $after | Where-Object { $_.Area -ne 0 }) {
            [void](Invoke-Menu 'member' "pos=$($positions[$officer.Codename])")
            $menu = Get-Menu
            if ($menu.BottomText -eq 'TO GENERIC') { $menu = Invoke-Menu 'back' }   # their own orders
            foreach ($line in $menu.Lines | Where-Object { $types.SwapWith -contains $_.Type -and $_.Subs -eq 0 }) {
                $seen++
                $named = $line.Text -match '[1-4]\. (Alpha|Bravo|Charlie|Delta|\(open\))'
                if ($named -and $line.Type -le 82) {   # the same side of the door
                    $place = $line.Type - 79
                    $holder = @($after | Where-Object { $_.Area -eq $officer.Area -and $_.Place -eq $place })[0]
                    $want = "$($place + 1). $(if ($holder) { $holder.Codename } else { '(open)' })"
                    $named = $line.Text.Contains($want)
                }
                if (-not $named) { $wrong += "$($officer.Codename): $($line.Text)" }
                elseif ($seen -le 4) { Write-Host "     $($officer.Codename): $($line.Text)" }
            }
            Close-Menu
        }
        Assert-That ($seen -ge 1 -and $wrong.Count -eq 0) "places in the queue carry who holds them ($seen lines; $($wrong -join ' / '))"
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
        Write-Host 'skip real key presses: the game window is not in front'
    }
    else {
        foreach ($bind in @{ Action = 'SelectElementRed'; Team = 1 }, @{ Action = 'SelectElementBlue'; Team = 2 },
            @{ Action = 'SelectElementGold'; Team = 5 }) {
            $key = Get-BoundKey $bind.Action
            $sent = Send-GameKey $key
            $menu = Get-Menu
            Assert-That ($sent -and $menu.Open -and $menu.Team -eq $bind.Team) "$key ($($bind.Action)) opens the menu of team $($bind.Team)"
            Close-Menu
        }
        $size = New-Object NeoAITest.Window+Rect
        [void][NeoAITest.Window]::GetClientRect((Get-Process -Id (Get-GamePid)).MainWindowHandle, [ref]$size)
        foreach ($codename in 'Alpha', 'Bravo', 'Charlie', 'Delta') {
            if ($names -notcontains $codename) { continue }
            $key = Get-ModKey "${codename}Key"
            $sent = Send-GameKey $key   # with the last member's menu still open
            $menu = Get-Menu
            Assert-That ($sent -and $menu.Open -and $menu.Member -eq $codename) "$key opens $codename's menu"
        }
        Start-Sleep -Seconds 2
        $now = New-Object NeoAITest.Window+Rect
        [void][NeoAITest.Window]::GetClientRect((Get-Process -Id (Get-GamePid)).MainWindowHandle, [ref]$now)
        Assert-That ($now.Right -eq $size.Right -and $now.Bottom -eq $size.Bottom) `
            "F11 leaves the window alone ($($size.Right)x$($size.Bottom) -> $($now.Right)x$($now.Bottom))"
        Close-Menu

        if ($door) {
            [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=150")
            Start-Sleep -Seconds 1
            [void](Invoke-Menu 'team' 'team=5')
            $back = Get-BoundKey 'SwatInputKeyBack'
            [void](Send-GameKey $back)
            $first = (Get-Menu).BottomText
            [void](Send-GameKey $back)
            $second = (Get-Menu).BottomText
            Assert-That ($first -eq 'TO CONTEXTUAL' -and $second -eq 'TO GENERIC') "$back switches the pages ($first, then $second)"
            Close-Menu
        }

        $mark = (Get-SessionLog).Count
        [void](Send-GameKey (Get-BoundKey 'SelectElementRed'))
        Close-Menu
        $toggled = @((Get-SessionLog) | Select-Object -Skip $mark | Where-Object { $_ -match 'Behaviour changes' })
        Assert-That ($toggled.Count -eq 0) 'the red team key leaves the master switch alone'
        $key = Get-ModKey 'MasterKey'
        $mark = (Get-SessionLog).Count
        [void](Send-GameKey $key)
        [void](Send-GameKey $key)
        $toggled = @((Get-SessionLog) | Select-Object -Skip $mark | Where-Object { $_ -match 'Behaviour changes' })
        Assert-That ($toggled.Count -eq 2 -and $toggled[0] -match 'OFF' -and $toggled[1] -match 'ON') "$key is the master switch"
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
    Stop-GameTest
}
if ($failures.Count) {
    Write-Host "`n$($failures.Count) failed"
    exit 1
}
Write-Host "`nall passed"
