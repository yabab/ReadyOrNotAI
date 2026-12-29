# Does a hold of the use key open or peek a door towards the player, and a press still push
# it away? Presses of your own bound keys, on the doors of a mission.
#
#   doorpull.ps1 [-Map RoN_Port_BarricadedSuspects_Core]
#                                  exit 1 on failure; results and screenshots in out\tests\doorpull-*
#   doorpull.ps1 -Parts "panel,double"    only the parts whose names have those words
#
# One map does not have every kind of door: run it on several. Port has the one-way frames;
# Hospital, WetMarket, Campus and Tower have double doors; WetMarket and Tower have locks,
# Hospital none. A part a map cannot stage says NOT STAGED. Some maps (Hospital) load with no AI
# unless opened as co-op: -Map "RoN_Hospital_BarricadedSuspects_Core?game=coop".
#
# The keys are posted to the game's window and to nothing else, so it need not be in front and
# what you are typing elsewhere is left alone. Should the game not take them there, its own
# use-key handlers are called instead (the stage's `usekey`); the report says which it was.
param([string]$Parts = '', [string]$Map = '')
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Import-Module "$PSScriptRoot\lib\GameTest.psm1" -Force
$tag = if ($Map) { $Map -replace '\?.*$', '' -replace '^RoN_', '' -replace '_BarricadedSuspects_Core$', '' } else { 'default' }
$out = Join-Path $repo ("out\tests\doorpull-$tag-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $out | Out-Null
$report = Join-Path $out 'report.txt'
$script:failed = 0

function Say([string]$Text) { Write-Host $Text; Add-Content -LiteralPath $report -Value $Text -Encoding utf8 }
function Assert-That([bool]$Condition, [string]$What) {
    if ($Condition) { Say "PASS  $What" } else { Say "FAIL  $What"; $script:failed++ }
}

# One part that goes wrong does not take the rest with it: a launch is dear.
function Invoke-Part([string]$Name, [scriptblock]$Body) {
    if ($Parts -and -not ($Parts -split ',' | Where-Object { $Name -like "*$($_.Trim())*" })) { return }
    Say "-- $Name"
    # The game locks and unlocks doors of its own accord: said, so that a part can be read.
    try {
        Say ("      doors locked now: {0}; match: {1}" -f
            @((Send-Stage 'doors near=player range=1000000').Items | Where-Object { $_ -match ' locked=1 ' }).Count,
            (Send-Stage 'mission' -AllowFail).Message)
    }
    catch { }
    try { & $Body }
    catch {
        if (-not (Test-GameAlive)) { throw }
        Assert-That $false "$Name stopped: $_ (line $($_.InvocationInfo.ScriptLineNumber))"
    }
}

# ---- Key presses ------------------------------------------------------------------------
Add-Type -Namespace NeoAIDoors -Name Window -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wparam, IntPtr lparam);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
[StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect rect);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr window, IntPtr dc, uint flags);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
'@
[void][NeoAIDoors.Window]::SetProcessDPIAware()
function Get-GameWindow {
    $id = (Get-Content -LiteralPath (Get-TestPaths).State -Raw | ConvertFrom-Json).pid
    (Get-Process -Id $id).MainWindowHandle
}
# A letter the game's Input.ini binds to the action.
function Get-BoundLetter([string]$Action) {
    $ini = "$env:LOCALAPPDATA\ReadyOrNot\Saved\Config\Windows\Input.ini"
    foreach ($line in Select-String -LiteralPath $ini -Pattern "ActionName=`"$Action`".*Key=([A-Z])\)") {
        return $line.Matches[0].Groups[1].Value
    }
    return ''
}
$script:how = 'posted'   # or 'handler'
function Get-Which([string]$Letter) { if ($Letter -eq $key) { 1 } else { 2 } }
function Set-Key([string]$Letter, [bool]$Down) {
    if ($script:how -eq 'handler') {
        [void](Send-Stage "usekey which=$(Get-Which $Letter) down=$([int]$Down)")
        return
    }
    $code = [int][char]$Letter
    $bits = [long]1 -bor ([long][NeoAIDoors.Window]::MapVirtualKey($code, 0) -shl 16)
    if (-not $Down) { $bits = $bits -bor [long]3221225472 }
    $message = if ($Down) { 0x100 } else { 0x101 }   # WM_KEYDOWN, WM_KEYUP
    [void][NeoAIDoors.Window]::PostMessage((Get-GameWindow), $message, [IntPtr]$code, [IntPtr]$bits)
}
function Send-Press([string]$Letter) {
    # A handler call takes too long there and back to time a press from here.
    if ($script:how -eq 'handler') { [void](Send-Stage "usekey which=$(Get-Which $Letter) for=0.12") }
    else { Set-Key $Letter $true; Start-Sleep -Milliseconds 120; Set-Key $Letter $false }
    Start-Sleep -Milliseconds 2200
}
# Down for well past the hold time.
function Send-Hold([string]$Letter) {
    Set-Key $Letter $true
    Start-Sleep -Milliseconds 900
    Set-Key $Letter $false
    Start-Sleep -Milliseconds 2000
}
# Down too short to be anything but a tap, and two of them close together. Only posted keys can
# be timed this finely.
function Send-Tap([string]$Letter) { Set-Key $Letter $true; Start-Sleep -Milliseconds 60; Set-Key $Letter $false }
function Send-DoubleTap([string]$Letter) {
    Send-Tap $Letter; Start-Sleep -Milliseconds 80; Send-Tap $Letter
    Start-Sleep -Milliseconds 2200
}
function Get-Checks { @((Get-SessionLog) | Where-Object { $_ -match 'Doors: double tap; the lock is checked' }).Count }
# Does the game take the key: the player holds "use" while it is down, and not after.
function Test-Key([string]$Way, [int]$Door) {
    $script:how = $Way
    Set-Key $key $true; Start-Sleep -Milliseconds 500
    $down = (Get-Door $Door).down
    Set-Key $key $false; Start-Sleep -Milliseconds 500
    return ($down -eq '1' -and (Get-Door $Door).down -eq '0')
}

# The game window's own picture, whatever is in front of it.
function Save-Screen([string]$Name) {
    try {
        Add-Type -AssemblyName System.Drawing
        $window = Get-GameWindow
        $rect = New-Object NeoAIDoors.Window+Rect
        [void][NeoAIDoors.Window]::GetWindowRect($window, [ref]$rect)
        $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        try {
            $dc = $graphics.GetHdc()
            try { $drawn = [NeoAIDoors.Window]::PrintWindow($window, $dc, 2) }
            finally { $graphics.ReleaseHdc($dc) }
            if ($drawn) { $bitmap.Save((Join-Path $out "$Name.png")) }
            else { Say "      (no screenshot $Name)" }
        }
        finally { $graphics.Dispose(); $bitmap.Dispose() }
    }
    catch { Say "      (no screenshot $Name : $_)" }
}

# ---- Doors --------------------------------------------------------------------------------
function Get-Door([int]$Id) { ConvertFrom-StageText (Send-Stage "doorinfo id=$Id").Message }
function Show-Door([string]$What, $Door) {
    Say ("      $What : " + (($Door.Keys | Sort-Object | ForEach-Object { "$_=$($Door[$_])" }) -join ' '))
}
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }
function Get-Apart($A, $B) { [math]::Sqrt([math]::Pow($A[0] - $B[0], 2) + [math]::Pow($A[1] - $B[1], 2)) }
# Stands `dist` cm off the door's panel and looks at one of its spots. The reading after it.
function Stand([int]$Id, [int]$Side, [int]$Dist, [string]$Part) {
    # Straight after a move across the level the game may not have the spot in view yet, and now
    # and then only being put there again gets it there.
    foreach ($try in 1..3) {
        $there = Send-Stage "atdoor who=player id=$Id side=$Side dist=$Dist nav=1" -AllowFail
        if (-not $there.Ok) { return $null }
        Start-Sleep -Milliseconds 400
        $look = Send-Stage "lookat id=$Id part=$Part" -AllowFail
        if (-not $look.Ok) { return $null }
        Start-Sleep -Milliseconds (600 * $try)
        $seen = Get-Door $Id
        if ($seen.spot -ne 'none') { break }
    }
    return $seen
}
# Looks at the spot again from where the player stands.
function Look([int]$Id, [string]$Part) {
    [void](Send-Stage "lookat id=$Id part=$Part" -AllowFail)
    Start-Sleep -Milliseconds 600
    return Get-Door $Id
}
# A side and distance from which the spot is looked at and offers to open (-Shut: or does not,
# as at a door known to be locked).
function Find-Stance([int]$Id, [string]$Part, [int[]]$Dists = @(110, 80), [switch]$Shut) {
    foreach ($side in 1, -1) {
        foreach ($dist in $Dists) {
            $seen = Stand $Id $side $dist $Part
            $spot = if ($Part -eq 'peek') { 'peek' } else { 'open' }
            if ($seen -and $seen.spot -eq $spot -and ($Shut -or $seen.opens -eq '1')) {
                return [pscustomobject]@{ Id = $Id; Side = $side; Dist = $dist; Lockable = $seen.lockable }
            }
        }
    }
}
function Reset-Door([int]$Id) {
    [void](Send-Stage "door id=$Id action=close")
    Start-Sleep -Milliseconds 1500
}
# Which way the panel went: 1 towards the player, -1 away, 0 shut.
function Get-Swung($Door) {
    if ([math]::Abs([double]$Door.yaw) -lt 2) { return 0 }
    if ([double]$Door.midside -gt 0) { return 1 }
    return -1
}
function Get-Radius($Door) { [double]$Door.room - 10 }  # the capsule's, without the margin
# The fourth line as the player sees it (read off its widget): "HOLD <key> TO PULL DOOR ...".
function Test-Line($Door, [string]$Words = 'pull_door') { $Door.drawn -match "^hold_.+_to_$Words" }
function Test-NoLine($Door) { $Door.offered -eq '0' -and $Door.drawn -notmatch 'pull_door' }
# Along a closed door from its hinge (u), and square to it towards the player (n).
function Get-Axes($Door) {
    $hinge = Point $Door.hinge; $mid = Point $Door.mid; $me = Point $Door.pos
    $length = Get-Apart $mid $hinge
    $ux = ($mid[0] - $hinge[0]) / $length; $uy = ($mid[1] - $hinge[1]) / $length
    $along = ($me[0] - $hinge[0]) * $ux + ($me[1] - $hinge[1]) * $uy
    $nx = $me[0] - $hinge[0] - $along * $ux; $ny = $me[1] - $hinge[1] - $along * $uy
    $off = [math]::Sqrt($nx * $nx + $ny * $ny)
    [pscustomobject]@{ Hinge = $hinge; Me = $me; Ux = $ux; Uy = $uy; Nx = $nx / $off; Ny = $ny / $off; Off = $off }
}
function Get-State([int]$Who) { ConvertFrom-StageText (Send-Stage "state who=$Who").Message }
# Puts the officer on a spot and keeps them there.
function Set-Officer([double]$X, [double]$Y, [double]$Z) {
    $there = Send-Stage ('teleport who={0} pos={1:0},{2:0},{3:0}' -f $officer.id, $X, $Y, $Z) -AllowFail
    [void](Send-Stage "hold who=$($officer.id) on=1")
    Start-Sleep -Seconds 1
    return $there.Ok
}
function Send-OfficerHome {
    [void](Send-Stage "hold who=$($officer.id) on=1")
    [void](Send-Stage "teleport who=$($officer.id) pos=$officerHome")
}
function Test-Usable($Info) {
    [double]$Info.width -ge 60 -and [math]::Abs([double]$Info.yaw) -le 1 -and
        $Info.trap -ne '1' -and $Info.wedge -ne '1' -and $Info.broken -ne '1'
}

$status = 1
try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Features/Lean' = 0 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    Say ("characters: {0} officers, {1} suspects" -f @($characters | Where-Object { $_.role -eq 'swat' }).Count,
        @($characters | Where-Object { $_.role -eq 'suspect' }).Count)
    $officer = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' }) | Select-Object -First 1
    # One suspect is left standing, far off and held: with every suspect parked the mission is as
    # good as over, and the game may then take the locks off the doors.
    $me = "$(@($characters | Where-Object { $_.role -eq 'player' })[0].pos)" -split ','
    $spare = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' } | Sort-Object {
            $p = $_.pos -split ','
            [math]::Pow([double]$p[0] - [double]$me[0], 2) + [math]::Pow([double]$p[1] - [double]$me[1], 2)
        }) | Select-Object -Last 1
    [void](Send-Stage "park keep=$($officer.id),$($spare.id)")
    if ($spare) { [void](Send-Stage "hold who=$($spare.id) on=1") }
    $officerHome = ''
    if ($officer) {
        [void](Send-Stage "hold who=$($officer.id) on=1")  # not trailing the player into a doorway
        Start-Sleep -Seconds 1
        $officerHome = (Get-State $officer.id).pos
    }

    $key = Get-BoundLetter 'UseOnly'; if (-not $key) { $key = Get-BoundLetter 'Use' }
    $other = Get-BoundLetter 'Use'
    Say "map: $tag; keys: interact $key, use $other"
    Assert-That ([bool]$key) 'a keyboard key is bound to interact'
    $faults = { @((Get-SessionLog) | Where-Object { $_ -match "does not match its signature|Could not detour (a door's use|a prompt line)|part of NeoAI is off|NeoAI disabled" }) }
    Assert-That ((& $faults).Count -eq 0) "the hook went in $(& $faults)"

    # ---- Which doors ------------------------------------------------------------------------
    $closed = @((Send-Stage 'doors near=player range=1000000').Items | ForEach-Object { ConvertFrom-StageText $_ } |
        Where-Object { $_.open -eq '0' } | Sort-Object { [double]$_.dist })
    $any = [int]$closed[0].id
    if (-not (Test-Key 'posted' $any)) {
        Assert-That (Test-Key 'handler' $any) 'the game takes a use key'
    }
    Say "keys reach the game: $(if ($script:how -eq 'posted') { 'posted to its window' } else { 'by calling its own handlers' })"

    $all = @()
    foreach ($door in $closed) {
        $info = Get-Door ([int]$door.id)
        $info['id'] = [int]$door.id
        $info['dist'] = [double]$door.dist
        $all += $info
    }
    $usable = @($all | Where-Object { Test-Usable $_ })
    $plain = @($usable | Where-Object { $_.sub -eq '0' -and $_.oneway -eq '0' -and $_.locked -eq '0' } |
        Sort-Object { $_.lockable -ne '1' }, { $_.dist })
    $lockedDoors = @($usable | Where-Object { $_.sub -eq '0' -and $_.oneway -eq '0' -and $_.locked -eq '1' })
    $pairs = @($usable | Where-Object { $_.sub -ne '0' -and $_.oneway -eq '0' -and [int]$_.id -lt [int]$_.sub })
    $oneWay = @($usable | Where-Object { $_.oneway -eq '1' })
    Say ("doors: {0} closed; two-way single unlocked {1} (lockable {2}), locked {3}, double pairs {4}, one-way {5}, trapped {6}" -f
        $all.Count, $plain.Count, @($plain | Where-Object { $_.lockable -eq '1' }).Count, $lockedDoors.Count,
        $pairs.Count, $oneWay.Count, @($all | Where-Object { $_.trap -eq '1' }).Count)

    $single = @()
    foreach ($info in $plain) {
        if ($single.Count -ge 4) { break }
        $pick = Find-Stance $info.id 'open'
        if ($pick) {
            $single += $pick
            Say "      picked door $($pick.Id), side $($pick.Side), $($pick.Dist) cm, lockable $($pick.Lockable)"
        }
    }
    Assert-That ($single.Count -ge 1) "a two-way door to try ($($single.Count) found)"
    $a = $single[0]

    # ---- The handle: prompt, press, close, hold ---------------------------------------------
    Invoke-Part 'the handle' {
        $now = Stand $a.Id $a.Side 110 'open'
        Show-Door 'at the handle' $now
        Assert-That ($now.offered -eq '1' -and (Test-Line $now 'pull_door_open')) `
            "at the handle of a closed door the pull is offered, with its line on screen ($($now.drawn))"
        Save-Screen 'a1-prompt-open'

        Send-Press $key
        $now = Get-Door $a.Id; Show-Door 'after a press' $now
        Assert-That ((Get-Swung $now) -eq -1 -and [math]::Abs([double]$now.yaw) -gt 45) 'a press opens it away from the player, as ever'
        $now = Look $a.Id 'open'
        Show-Door 'looking at the open door' $now
        Assert-That (Test-NoLine $now) 'with the door open there is no pull line'
        Save-Screen 'a2-prompt-close'
        if ($now.spot -eq 'open') { Send-Press $key } else { Reset-Door $a.Id }
        $now = Get-Door $a.Id
        Assert-That ((Get-Swung $now) -eq 0) 'and a press closes it'
        Reset-Door $a.Id

        # A press is done as the key comes up, so that a hold can be told from it. With a long
        # hold time, so that there is time to look while it is down.
        $now = Stand $a.Id $a.Side 110 'open'
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'HoldSeconds' -Value 4
        Start-Sleep -Seconds 2
        Set-Key $key $true
        Start-Sleep -Milliseconds 900
        $midway = Get-Door $a.Id; Show-Door 'while held' $midway
        Save-Screen 'a3-holding'
        Set-Key $key $false
        Start-Sleep -Milliseconds 1800
        Assert-That (Test-Line $midway) 'the line stays while the key is down'
        Assert-That ([double]$midway.progress -gt 0 -and (Get-Swung $midway) -eq 0) `
            'while the key is down the door waits and the prompt fills'
        Assert-That ((Get-Swung (Get-Door $a.Id)) -eq -1) 'and coming up short of the hold it is a press'
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'HoldSeconds' -Value 0.45
        Start-Sleep -Seconds 2
        Reset-Door $a.Id

        $now = Stand $a.Id $a.Side 110 'open'
        $stoodAt = Point $now.pos
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a hold' $now
        Say ("      stepped {0:0} cm; {1} cm from the open panel, capsule {2}" -f (Get-Apart (Point $now.pos) $stoodAt), $now.clear, (Get-Radius $now))
        Assert-That ((Get-Swung $now) -eq 1 -and [math]::Abs([double]$now.yaw) -gt 45) 'a hold opens it fully towards the player'
        Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'and the player is clear of the panel'
        Save-Screen 'a4-pulled-open'
        Reset-Door $a.Id
    }

    # ---- The way through a pulled door, for the AI ------------------------------------------
    Invoke-Part 'the AI and a pulled door' {
        if (-not $officer) { Say '      NOT STAGED: no officer'; return }
        $now = Stand $a.Id $a.Side 110 'open'
        Send-Hold $key
        Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 1) 'the door is pulled open for the officer'
        $far = Stand $a.Id (-$a.Side) 170 'open'
        if ($far) {
            $from = $far.pos
            $near = Send-Stage "atdoor who=$($officer.id) id=$($a.Id) side=$($a.Side) dist=250 nav=1" -AllowFail
            $start = (Get-State $officer.id).pos
            $path = ConvertFrom-StageText (Send-Stage "path from=$start to=$from who=$($officer.id)").Message
            Say "      officer at $start, goal $from"
            Say "      path through the pulled door: found=$($path.found) partial=$($path.partial) length=$($path.length) points=$($path.points)"
            Assert-That ($near.Ok -and $path.found -eq '1' -and $path.partial -eq '0') 'there is an AI way through the pulled door'
            [void](Send-Stage "hold who=$($officer.id) on=0")
            [void](Send-Stage 'order kind=move target=player')
            $target = Point $from; $closest = 1e9
            for ($i = 0; $i -lt 24 -and $closest -gt 200; $i++) {
                Start-Sleep -Milliseconds 500
                $closest = [math]::Min($closest, (Get-Apart (Point (Get-State $officer.id).pos) $target))
            }
            $now = Get-Door $a.Id
            Say ("      officer got within {0:0} cm; door yaw {1}" -f $closest, $now.yaw)
            Assert-That ($closest -le 250) 'an officer ordered to the far side gets there'
        }
        else { Say '      NOT STAGED: no floor on the far side of the door' }

        # An AI's close, which is the game's own, works on a pulled door. The officer closes it
        # from the side it did not come to, out of its way.
        $near = Send-Stage "atdoor who=$($officer.id) id=$($a.Id) side=$(-$a.Side) dist=150 nav=1" -AllowFail
        [void](Send-Stage "hold who=$($officer.id) on=1")
        Start-Sleep -Milliseconds 1500
        $now = Get-Door $a.Id; Show-Door 'before the officer closes it' $now
        [void](Send-Stage "door who=$($officer.id) id=$($a.Id) action=close")
        Start-Sleep -Milliseconds 2000
        $now = Get-Door $a.Id
        if ((Get-Swung $now) -ne 0) {
            Show-Door 'after the officer closed it' $now
            $state = Get-State $officer.id
            Say "      officer at $($state.pos), door at $($now.hinge) to $($now.mid)"
        }
        Assert-That ((Get-Swung $now) -eq 0) 'an officer can close the pulled door'
        # The order to move would have them open the door again whenever they are put near it.
        [void](Send-Stage 'order kind=hold target=player')
        Send-OfficerHome
        Reset-Door $a.Id
    }

    # ---- The other use key ------------------------------------------------------------------
    Invoke-Part 'the other use key' {
        if ($other -and $other -ne $key) {
            $now = Stand $a.Id $a.Side 110 'open'
            Send-Hold $other
            Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 1) "a hold of $other (Use) pulls as well"
            Reset-Door $a.Id
        }
    }

    # ---- Close up: the step out of the way --------------------------------------------------
    Invoke-Part 'close up' {
        $now = Stand $a.Id $a.Side 65 'open'
        if ($now -and $now.spot -eq 'open') {
            $stoodAt = Point $now.pos
            Show-Door 'standing close' $now
            Send-Hold $key
            $now = Get-Door $a.Id; Show-Door 'after a hold close up' $now
            $moved = Get-Apart (Point $now.pos) $stoodAt
            Say ("      stepped {0:0} cm; yaw {1} of {2}; {3} cm clear" -f $moved, $now.yaw, $now.max, $now.clear)
            Assert-That ((Get-Swung $now) -eq 1 -and $moved -gt 10) 'close to the door the player steps back and the door comes'
            Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'and is not caught by it'
            Reset-Door $a.Id
        }
        else { Say '      NOT STAGED: no spot at 65 cm' }
    }

    # ---- The panel: peek --------------------------------------------------------------------
    Invoke-Part 'the panel' {
        # A lock nobody knows adds Check Lock here, looked at further down: a press at the handle
        # finds out, for the ordinary panel.
        $now = Stand $a.Id $a.Side 100 'peek'
        if ($now.lockcheck -eq '1') {
            [void](Stand $a.Id $a.Side 110 'open')
            Send-Press $key
            Reset-Door $a.Id
            $now = Stand $a.Id $a.Side 100 'peek'
        }
        Show-Door 'at the panel' $now
        Assert-That ($now.spot -eq 'peek' -and $now.offered -eq '1' -and (Test-Line $now 'pull_door_ajar')) `
            "at the panel the pull peek is offered, with its line on screen ($($now.drawn))"
        Save-Screen 'b1-prompt-peek'
        # The door's own tick empties this spot's ring, so it is looked at on the screen too.
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'HoldSeconds' -Value 4
        Start-Sleep -Seconds 2
        Set-Key $key $true
        Start-Sleep -Milliseconds 2000
        Save-Screen 'b1-holding-peek'
        Set-Key $key $false
        Start-Sleep -Milliseconds 1800
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'HoldSeconds' -Value 0.45
        Start-Sleep -Seconds 2
        Reset-Door $a.Id
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Press $key
        $now = Get-Door $a.Id; Show-Door 'after a peek press' $now
        $peek = [math]::Abs([double]$now.yaw)
        Assert-That ((Get-Swung $now) -eq -1 -and $peek -lt 45) 'a press peeks it away from the player'
        # In the middle of a peek the game says Open, and the hold closes.
        $now = Stand $a.Id $a.Side 110 'open'
        Show-Door 'at the middle of a peek' $now
        Assert-That ($now.offered -eq '1' -and (Test-Line $now 'close_door')) `
            "in the middle of a peek the hold offered is Close ($($now.drawn))"
        Save-Screen 'b2-middle-of-peek'
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a hold in the middle of the peek' $now
        Assert-That ((Get-Swung $now) -eq 0) 'and a hold there closes it'
        $now = Look $a.Id 'open'
        Assert-That ($now.offered -eq '1' -and (Test-Line $now 'pull_door_open')) `
            "after which the line is the pull again ($($now.drawn))"
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Press $key
        [void](Stand $a.Id $a.Side 110 'open')
        Send-Press $key
        Assert-That ([math]::Abs([double](Get-Door $a.Id).yaw) -gt 45) 'and a press there opens it, as ever'
        Reset-Door $a.Id
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a peek hold' $now
        Assert-That ((Get-Swung $now) -eq 1 -and [math]::Abs([math]::Abs([double]$now.yaw) - $peek) -lt 5) `
            'a hold peeks it the same way towards the player'
        Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'clear of the panel'
        $now = Look $a.Id 'peek'
        Assert-That (Test-NoLine $now) 'with a second press closing it there is no pull line'
        Save-Screen 'b2-pulled-peek'
        if ($now.spot -eq 'peek') {
            Send-Press $key
            Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 0) 'and a press closes the pulled peek'
        }
        Reset-Door $a.Id

        # The middle of a pulled peek: the game says Close there, and the hold still pulls.
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Hold $key
        $now = Stand $a.Id $a.Side 110 'open'
        Show-Door 'at the middle of the pulled peek' $now
        Assert-That ($now.offered -eq '1' -and (Test-Line $now 'pull_door_open')) `
            "in the middle of a pulled peek the pull open is offered too ($($now.drawn))"
        Save-Screen 'b3-middle-of-pulled-peek'
        Send-Press $key
        Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 0) 'and a press there still closes it'
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Hold $key
        [void](Stand $a.Id $a.Side 110 'open')
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a hold in the middle of the pulled peek' $now
        Assert-That ((Get-Swung $now) -eq 1 -and [math]::Abs([double]$now.yaw) -gt 45) 'a hold there opens it fully towards the player'
        Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'and the player is clear of it'
        Reset-Door $a.Id
    }

    # ---- A lock nobody knows -----------------------------------------------------------------
    # The game's Check Lock is a hold at the panel; with the pull on it is a double tap, so that
    # the hold can pull there too.  `forget` makes a lock unknown again, so one door serves.
    $double = '^double_?tap_.+check'
    $held = '^hold_.+check'
    function Find-Unknown {
        foreach ($one in @($single | Where-Object { $_.Lockable -eq '1' })) {
            [void](Send-Stage "door id=$($one.Id) action=forget")
            $now = Stand $one.Id $one.Side 100 'peek'
            if ($now -and $now.spot -eq 'peek' -and $now.lockcheck -eq '1') { return $one }
        }
    }
    # The door shut and its lock unknown, the player at its panel.
    function Restand($Door) {
        Reset-Door $Door.Id
        [void](Send-Stage "door id=$($Door.Id) action=forget")
        return Stand $Door.Id $Door.Side 100 'peek'
    }
    function Set-Pull([int]$On) {
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key 'DoorPull' -Value $On
        Start-Sleep -Seconds 2
    }
    Invoke-Part 'check lock is a double tap' {
        if ($script:how -ne 'posted') { Say '      NOT STAGED: keys cannot be posted to the window'; return }
        $door = Find-Unknown
        if (-not $door) { Say '      NOT STAGED: no lock to check at a panel'; return }
        $now = Get-Door $door.Id; Show-Door 'a lock nobody knows' $now
        Assert-That ($now.drawn2 -match $double) "Check Lock says it is a double tap ($($now.drawn2))"
        Assert-That ($now.offered -eq '1' -and (Test-Line $now 'pull_door_ajar')) "and the pull peek is offered with it ($($now.drawn))"
        Save-Screen 'c1-check-lock'

        $checks = Get-Checks
        Send-Press $key
        $now = Get-Door $door.Id; Show-Door 'after a press there' $now
        Assert-That ((Get-Swung $now) -eq -1 -and [math]::Abs([double]$now.yaw) -lt 45 -and (Get-Checks) -eq $checks) `
            'a press peeks it, as ever'
        $waited = @((Get-SessionLog) | Select-String 'no second tap ([0-9.]+) s') | Select-Object -Last 1
        if ($waited) { Say "      the press waited $($waited.Matches[0].Groups[1].Value) s for a second tap" }

        [void](Restand $door)
        Send-Hold $key
        $now = Get-Door $door.Id; Show-Door 'after a hold there' $now
        Assert-That ((Get-Swung $now) -eq 1 -and (Get-Checks) -eq $checks) 'a hold peeks it towards the player'

        [void](Restand $door)
        Send-DoubleTap $key
        $now = Get-Door $door.Id; Show-Door 'after a double tap there' $now
        Assert-That ((Get-Checks) -eq $checks + 1 -and $now.known -eq '1') 'a double tap checks the lock'
        Assert-That ((Get-Swung $now) -eq 0 -and [double]$now.target -eq 0) 'and neither peeks nor opens the door'
        $now = Look $door.Id 'peek'; Show-Door 'the lock known' $now
        Assert-That ($now.lockcheck -eq '0' -and $now.drawn2 -notmatch 'check') "the line goes once the lock is known ($($now.drawn2))"
        Reset-Door $door.Id
    }
    # No Check Lock at the handle: two taps there are two presses, as in the game's own.
    Invoke-Part 'two taps at the handle' {
        if ($script:how -ne 'posted') { Say '      NOT STAGED: keys cannot be posted to the window'; return }
        $targets = @()
        try {
            foreach ($pull in 1, 0) {
                Set-Pull $pull
                Reset-Door $a.Id
                [void](Send-Stage "door id=$($a.Id) action=forget")
                [void](Stand $a.Id $a.Side 110 'open')
                $checks = Get-Checks
                Send-DoubleTap $key
                $now = Get-Door $a.Id; Show-Door "two taps at the handle, DoorPull=$pull" $now
                $targets += [double]$now.target
                Assert-That ((Get-Checks) -eq $checks) 'two taps at the handle check no lock'
            }
            Assert-That ($targets[0] -eq $targets[1]) "and do what they do with the pull off ($($targets -join ' / '))"
        }
        finally { Set-Pull 1; Reset-Door $a.Id }
    }
    Invoke-Part 'the pull switched off: the game keeps its hold' {
        $door = Find-Unknown
        if (-not $door) { Say '      NOT STAGED: no lock to check at a panel'; return }
        try {
            Set-Pull 0
            $now = Look $door.Id 'peek'; Show-Door 'DoorPull=0' $now
            Assert-That ($now.drawn2 -match $held -and (Test-NoLine $now)) "with the pull off Check Lock is the game's hold ($($now.drawn2))"
            Save-Screen 'c2-pull-off'
            $checks = Get-Checks
            Send-Hold $key
            $now = Get-Door $door.Id; Show-Door 'after a hold, DoorPull=0' $now
            Assert-That ($now.known -eq '1' -and (Get-Swung $now) -eq 0 -and (Get-Checks) -eq $checks) `
                'and the hold checks it, the game''s own way'
            [void](Restand $door)
            Send-Press $key
            Assert-That ((Get-Swung (Get-Door $door.Id)) -eq -1) 'and a press peeks'
        }
        finally { Set-Pull 1; Reset-Door $door.Id }
    }
    # Locked, and nobody knows it: none of the three gets past the lock.
    Invoke-Part 'an unknown lock that is locked' {
        # The mission's own locked doors first, then one locked for the test: the first that shows
        # a lock which stays on.
        $door = $null; $mine = $false
        foreach ($one in @($lockedDoors) + @($single | Where-Object { $_.Lockable -eq '1' -and $_.Id -ne $a.Id })) {
            $id = [int]$one.id
            $side = $one.Side
            if (-not $side) {
                $stance = Find-Stance $id 'peek' -Shut
                if (-not $stance) { continue }
                $side = $stance.Side
            }
            [void](Send-Stage "door id=$id action=forget")
            $now = Stand $id $side 100 'peek'
            if (-not ($now -and $now.spot -eq 'peek' -and $now.lockcheck -eq '1')) { continue }
            $mine = $now.locked -ne '1'
            if ($mine) {
                [void](Send-Stage "door id=$id action=lock")
                $now = Stand $id $side 100 'peek'
            }
            if ($now.locked -eq '1') { $door = [pscustomobject]@{ Id = $id; Side = $side }; break }
            Say "      the lock did not stay on door $id"
            [void](Send-Stage "door id=$id action=unlock")
        }
        if (-not $door) { Say '      NOT STAGED: no locked door whose lock is untried'; return }
        foreach ($way in 'press', 'hold', 'double tap') {
            $now = Restand $door; Show-Door "locked, before a $way" $now
            if ($way -eq 'press') { Send-Press $key } elseif ($way -eq 'hold') { Send-Hold $key } else { Send-DoubleTap $key }
            $now = Get-Door $door.Id; Show-Door "after a $way at the locked door" $now
            Assert-That ((Get-Swung $now) -eq 0 -and [double]$now.target -eq 0 -and $now.locked -eq '1') `
                "a $way does not open the locked door"
        }
        Assert-That ($now.known -eq '1') 'and the double tap finds it locked'
        if ($mine) { [void](Send-Stage "door id=$($door.Id) action=unlock") }
        Reset-Door $door.Id
    }

    # ---- Locked doors ------------------------------------------------------------------------
    Invoke-Part 'a locked door' {
        $done = 0
        # The mission's own locked doors, as far as they still are, then one locked for the test.
        # The door the other parts use comes last: they want it as it was.
        $candidates = @($lockedDoors) + @($plain | Where-Object { $_.lockable -eq '1' } | Sort-Object { $_.id -eq $a.Id })
        foreach ($info in $candidates) {
            if ($done -ge 2) { break }
            $stance = Find-Stance $info.id 'open' -Shut
            if (-not $stance) { continue }
            $now = Get-Door $info.id
            $mine = $now.locked -ne '1'
            if ($mine) {
                if ($done -ge 1) { continue }
                [void](Send-Stage "door id=$($info.id) action=lock")
                Say "      locked door $($info.id) for the test"
                $now = Stand $info.id $stance.Side $stance.Dist 'open'
                if ($now.locked -ne '1') {
                    [void](Send-Stage "door id=$($info.id) action=unlock")
                    continue
                }
            }
            $done++
            $now = Get-Door $info.id; Show-Door "locked door $($info.id), lock not tried" $now
            Save-Screen "f$done-locked-untried"
            Send-Hold $key
            $now = Get-Door $info.id; Show-Door 'after a hold' $now
            Assert-That ((Get-Swung $now) -eq 0) "a hold does not open locked door $($info.id)"
            Start-Sleep -Seconds 1
            $now = Look $info.id 'open'; Show-Door 'looked at again, the lock known' $now
            Save-Screen "f$done-locked-known"
            Assert-That (Test-NoLine $now) 'with the lock known there is no pull line'
            Send-Press $key
            Assert-That ((Get-Swung (Get-Door $info.id)) -eq 0) 'nor does a press'
            Reset-Door $info.id
            $now = Stand $info.id $stance.Side 100 'peek'
            if ($now -and $now.spot -eq 'peek') {
                Show-Door 'its panel' $now
                Send-Hold $key
                Assert-That ((Get-Swung (Get-Door $info.id)) -eq 0) 'nor does a hold at its panel'
            }
            if ($mine) { [void](Send-Stage "door id=$($info.id) action=unlock") }
            Reset-Door $info.id
        }
        if (-not $done) { Say "      NOT STAGED: no locked door to stand at ($($lockedDoors.Count) on this map)" }
    }

    # ---- One-way frames ----------------------------------------------------------------------
    Invoke-Part 'a one-way frame' {
        $done = 0; $tried = $false
        foreach ($info in $oneWay) {
            if ($done -ge 4 -and ($tried -or $done -ge 10)) { break }
            $counted = $false
            foreach ($side in 1, -1) {
                $dist = 110
                $now = Stand $info.id $side $dist 'open'
                if (-not ($now -and $now.spot -eq 'open')) { $dist = 80; $now = Stand $info.id $side $dist 'open' }
                if (-not ($now -and $now.spot -eq 'open')) { continue }
                $counted = $true
                Show-Door "one-way $($info.id), side $side" $now
                Assert-That (Test-NoLine $now) "one-way door $($info.id), side ${side}: no pull line"
                if ($now.opens -eq '1' -and -not $tried) {
                    Save-Screen 'e1-one-way'
                    Send-Press $key
                    $pressed = Get-Swung (Get-Door $info.id)
                    Reset-Door $info.id
                    # Some frames do not open at all from here: those say nothing about a hold.
                    if ($pressed -ne 0) {
                        $tried = $true
                        $now = Stand $info.id $side $dist 'open'
                        Send-Hold $key
                        $after = Get-Door $info.id; Show-Door 'one-way after a hold' $after
                        Say "      a press swung it $pressed, a hold $(Get-Swung $after) (1 towards the player, -1 away)"
                        Assert-That ((Get-Swung $after) -eq $pressed) 'a held key there does what a press does'
                        Reset-Door $info.id
                    }
                }
            }
            if ($counted) { $done++ }
        }
        if (-not $done) { Say "      NOT STAGED: no one-way door to stand at ($($oneWay.Count) on this map)" }
        elseif (-not $tried) { Say "      NOT ANSWERED: none of $done one-way doors moved on a press" }
    }

    # ---- Little room behind the leaf ---------------------------------------------------------
    Invoke-Part 'a tight space' {
        $done = 0; $looked = 0
        foreach ($info in $plain) {
            if ($done -ge 2 -or $looked -ge 40) { break }
            $looked++
            foreach ($side in 1, -1) {
                if ($done -ge 2) { break }
                # How deep the floor is on that side of the door.
                $there = Send-Stage "atdoor who=player id=$($info.id) side=$side dist=220 nav=1" -AllowFail
                $depth = 0
                if ($there.Ok) { Start-Sleep -Milliseconds 300; $depth = (Get-Axes (Get-Door $info.id)).Off }
                if ($depth -ge 140) { continue }
                $now = Stand $info.id $side 70 'open'
                if (-not ($now -and $now.spot -eq 'open' -and $now.offered -eq '1')) { continue }
                $done++
                $stood = Point $now.pos
                Show-Door ("tight: door {0}, side {1}, floor {2:0} cm deep" -f $info.id, $side, $depth) $now
                Send-Hold $key
                $now = Get-Door $info.id; Show-Door 'after a hold in a tight space' $now
                Save-Screen "g$done-tight"
                Say ("      stepped {0:0} cm; yaw {1} of {2}; {3} cm clear" -f (Get-Apart (Point $now.pos) $stood), $now.yaw, $now.max, $now.clear)
                Assert-That ((Get-Swung $now) -eq 0 -or ((Get-Swung $now) -eq 1 -and [double]$now.clear -ge (Get-Radius $now) - 1)) `
                    "with little room behind (door $($info.id)) the leaf does not catch the player or go the other way"
                Reset-Door $info.id
            }
        }
        if (-not $done) { Say "      NOT STAGED: no shallow side among $looked doors" }
    }

    # ---- Somebody right behind the player ----------------------------------------------------
    Invoke-Part 'hemmed in' {
        if (-not $officer) { Say '      NOT STAGED: no officer'; return }
        Reset-Door $a.Id
        [void](Stand $a.Id $a.Side 110 'open')
        $now = Stand $a.Id $a.Side 70 'open'
        if (-not ($now -and $now.spot -eq 'open')) {
            if ($now) { Show-Door 'no spot at 70 cm' $now }
            Say "      officer at $((Get-State $officer.id).pos)"
            Say '      NOT STAGED: no spot at 70 cm'; return
        }
        $axes = Get-Axes $now
        $placed = Set-Officer ($axes.Me[0] + 80 * $axes.Nx) ($axes.Me[1] + 80 * $axes.Ny) $axes.Me[2]
        $now = Look $a.Id 'open'
        if ($placed -and $now.offered -eq '1' -and (Get-Swung $now) -eq 0) {
            $stood = Point $now.pos
            Send-Hold $key
            $now = Get-Door $a.Id; Show-Door 'after a hold with somebody behind' $now
            Save-Screen 'g3-hemmed-in'
            Say ("      stepped {0:0} cm; yaw {1} of {2}; {3} cm clear" -f (Get-Apart (Point $now.pos) $stood), $now.yaw, $now.max, $now.clear)
            Assert-That ((Get-Swung $now) -eq 0 -or ((Get-Swung $now) -eq 1 -and [double]$now.clear -ge (Get-Radius $now) - 1)) `
                'with somebody behind, the leaf does not catch the player or go the other way'
        }
        else { Say "      NOT STAGED: officer placed=$placed offered=$($now.offered) door yaw=$($now.yaw)" }
        Send-OfficerHome
        Reset-Door $a.Id
    }

    # ---- Prompts on the screen instead -------------------------------------------------------
    # The game's World Space Action Prompts setting turned off (for this run only).
    Invoke-Part 'screen prompts' {
        Reset-Door $a.Id
        [void](Send-Stage 'promptsin where=hud')
        try {
            [void](Stand $a.Id $a.Side 110 'open')
            $now = Look $a.Id 'open'; Show-Door 'prompts on the screen' $now
            Save-Screen 'j1-screen-prompt'
            Assert-That ($now.offered -eq '1' -and (Test-Line $now 'pull_door_open')) `
                "with prompts on the screen the line is there too ($($now.drawn))"
            Send-Hold $key
            $now = Get-Door $a.Id
            Assert-That ((Get-Swung $now) -eq 1) 'and the hold pulls'
            $now = Look $a.Id 'open'
            Assert-That (Test-NoLine $now) 'and the line goes with the door open'
            $door = Find-Unknown
            if ($door) {
                $now = Get-Door $door.Id; Show-Door 'the check on the screen' $now
                Save-Screen 'j2-screen-check'
                Assert-That ($now.drawn2 -match $double) "on the screen the check says double tap too ($($now.drawn2))"
                Reset-Door $door.Id
            }
        }
        finally {
            [void](Send-Stage 'promptsin where=world')
            Reset-Door $a.Id
        }
    }

    # ---- One way by hand, master switch ------------------------------------------------------
    Invoke-Part 'one way by hand and master switch' {
        [void](Send-Stage "door id=$($a.Id) action=oneway")
        $now = Stand $a.Id $a.Side 110 'open'
        Assert-That (Test-NoLine $now) 'a door made one-way offers no pull'
        [void](Send-Stage "door id=$($a.Id) action=oneway")

        # A one-way frame has no pull, and its lock is still checked by a double tap.
        $door = Find-Unknown
        if ($door -and $script:how -eq 'posted') {
            [void](Send-Stage "door id=$($door.Id) action=oneway")
            $now = Restand $door
            Assert-That ($now.drawn2 -match $double -and (Test-NoLine $now)) "one-way: a double tap for the lock, no pull ($($now.drawn2))"
            Send-DoubleTap $key
            $now = Get-Door $door.Id
            Assert-That ($now.known -eq '1' -and [double]$now.target -eq 0) 'and the double tap checks it there too'
            [void](Restand $door)
            Send-Hold $key
            Assert-That ([double](Get-Door $door.Id).target -ne 0) 'and a held key peeks it, as a press would'
            [void](Send-Stage "door id=$($door.Id) action=oneway")
            Reset-Door $door.Id
        }

        $now = Stand $a.Id $a.Side 110 'open'
        Show-Door 'before switching off' $now
        [void](Send-Stage 'master on=0')
        $now = Look $a.Id 'open'
        Assert-That (Test-NoLine $now) 'switched off (Insert) there is no pull line'
        Save-Screen 'i1-switched-off'
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a held key, switched off' $now
        Assert-That ((Get-Swung $now) -eq -1) 'and a held key opens the door as the game does'
        if ($door) {
            $now = Restand $door
            Assert-That ($now.drawn2 -match $held) "and Check Lock is the game's hold again ($($now.drawn2))"
        }
        [void](Send-Stage 'master on=1')
        Reset-Door $a.Id
    }

    # ---- Double doors -----------------------------------------------------------------------
    Invoke-Part 'double doors' {
        $done = 0; $shut = $false
        foreach ($info in $pairs) {
            if ($done -ge 2) { break }
            $second = [int]$info.sub
            if ([math]::Abs([double](Get-Door $second).yaw) -gt 1) { Reset-Door $second }  # some start open
            $stance = Find-Stance $info.id 'both' @(130, 100) -Shut
            if (-not $stance) {
                $seen = Stand $info.id 1 130 'both'
                if ($seen) { Show-Door "no way to stand at pair $($info.id)" $seen }
                continue
            }
            # A locked pair is for showing that neither key gets through it.
            $now = Get-Door $info.id
            if ($now.locked -eq '1' -or (Get-Door $second).locked -eq '1') {
                if ($shut) { continue }
                $shut = $true
                Show-Door "locked double door $($info.id)" $now
                Send-Hold $key
                Assert-That ((Get-Swung (Get-Door $info.id)) -eq 0 -and (Get-Swung (Get-Door $second)) -eq 0) `
                    "a hold does not open locked double door $($info.id)"
                Send-Press $key
                Assert-That ((Get-Swung (Get-Door $info.id)) -eq 0 -and (Get-Swung (Get-Door $second)) -eq 0) 'nor does a press'
                Reset-Door $info.id; Reset-Door $second
                continue
            }
            $done++
            Send-Press $key
            $one = Get-Door $info.id; $two = Get-Door $second
            Assert-That ((Get-Swung $one) -eq -1 -and (Get-Swung $two) -eq -1) "a press opens both leaves of double door $($info.id) away"
            Reset-Door $info.id; Reset-Door $second
            $now = Stand $info.id $stance.Side $stance.Dist 'both'
            Assert-That ($now.offered -eq '1' -and (Test-Line $now)) "the pull is offered for both ($($now.drawn))"
            Save-Screen "h$done-double-prompt"
            Send-Hold $key
            $one = Get-Door $info.id; Show-Door 'double, first leaf' $one
            $two = Get-Door $second; Show-Door 'double, second leaf' $two
            Save-Screen "h$done-double-pulled"
            Assert-That ((Get-Swung $one) -eq 1 -and (Get-Swung $two) -eq 1) 'a hold pulls both leaves'
            Assert-That ([double]$one.clear -ge (Get-Radius $one) - 1 -and [double]$two.clear -ge (Get-Radius $one) - 1) `
                'and the player is clear of both'
            Reset-Door $info.id; Reset-Door $second
        }
        if (-not $done) { Say "      NOT STAGED: no double door to stand at ($($pairs.Count) pairs on this map)" }
    }

    # ---- Someone standing where the leaf comes ----------------------------------------------
    # The player gets out of the way; anyone else is the game's to deal with, as when a door is
    # pushed into them. What must not happen is a panel left through somebody.
    Invoke-Part 'someone in the way' {
        if (-not $officer) { Say '      NOT STAGED: no officer'; return }
        Reset-Door $a.Id
        # In the leaf's way by the hinge, so that the handle can still be looked at past them.
        $now = Stand $a.Id $a.Side 125 'open'
        $axes = Get-Axes $now
        foreach ($spot in @(@(30, 55), @(15, 60), @(5, 75), @(0, 50))) {
            $x = $axes.Hinge[0] + $spot[0] * $axes.Ux + $spot[1] * $axes.Nx
            $y = $axes.Hinge[1] + $spot[0] * $axes.Uy + $spot[1] * $axes.Ny
            $placed = Set-Officer $x $y $axes.Me[2]
            $now = Look $a.Id 'open'
            if ($placed -and $now.offered -eq '1') { break }
            Say "      officer $($spot[0]) cm along, $($spot[1]) cm out: placed=$placed, now at $((Get-State $officer.id).pos)"
            Show-Door 'looked at past the officer' $now
        }
        if ($placed -and $now.spot -eq 'open' -and $now.offered -eq '1') {
            $before = Point (Get-State $officer.id).pos
            Send-Hold $key
            Start-Sleep -Seconds 2
            $now = Get-Door $a.Id; Show-Door 'after a hold with an officer in the way' $now
            $state = Get-State $officer.id
            $at = Point $state.pos
            # From the officer to the panel: hinge to the far end, which is as far past the middle.
            $hinge = Point $now.hinge; $mid = Point $now.mid
            $vx = 2 * ($mid[0] - $hinge[0]); $vy = 2 * ($mid[1] - $hinge[1])
            $t = (($at[0] - $hinge[0]) * $vx + ($at[1] - $hinge[1]) * $vy) / ($vx * $vx + $vy * $vy)
            $t = [math]::Max(0, [math]::Min(1, $t))
            $gap = [math]::Sqrt([math]::Pow($at[0] - $hinge[0] - $t * $vx, 2) + [math]::Pow($at[1] - $hinge[1] - $t * $vy, 2))
            Say ("      door yaw {0}; officer moved {1:0} cm, {2:0} cm from the panel, down={3}" -f $now.yaw, (Get-Apart $at $before), $gap, $state.down)
            Save-Screen 'd1-officer-in-the-way'
            Assert-That ($state.down -eq '0' -and $gap -ge 25) 'nobody is left with the panel through them'
            Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1 -or (Get-Swung $now) -eq 0) 'and the player is not caught'
        }
        else { Say "      NOT STAGED: officer placed=$placed spot=$($now.spot) offered=$($now.offered)" }
        Send-OfficerHome
        Reset-Door $a.Id
    }

    Assert-That ((& $faults).Count -eq 0) "no faults $(& $faults)"
    $status = if ($script:failed) { 1 } else { 0 }
}
finally {
    try {
        @((Get-SessionLog) | Where-Object { $_ -match 'Doors:|a door''s use|use key|part of NeoAI|NeoAI disabled' }) |
            ForEach-Object { Say "      log: $_" }
        [void](Save-SessionLog $out)
    }
    catch { Write-Host "no log: $_" }
    Stop-GameTest
    Say "$($script:failed) failed; results in $out"
}
exit $status
