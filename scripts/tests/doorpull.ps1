# Does a hold of the use key open or peek a door towards the player, and a press still push
# it away? Presses of your own bound keys, on doors of the default mission.
#
#   doorpull.ps1          exit 1 on failure; results and screenshots in out\tests\doorpull-*
#   doorpull.ps1 -Parts "panel,double"    only the parts whose names have those words
#
# The keys are posted to the game's window and to nothing else, so it need not be in front and
# what you are typing elsewhere is left alone. Should the game not take them there, its own
# use-key handlers are called instead (the stage's `usekey`); the report says which it was.
param([string]$Parts = '')
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Import-Module "$PSScriptRoot\lib\GameTest.psm1" -Force
$out = Join-Path $repo ('out\tests\doorpull-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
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
# Stands `dist` cm off the door's panel and looks at one of its spots. The reading after it.
function Stand([int]$Id, [int]$Side, [int]$Dist, [string]$Part) {
    $there = Send-Stage "atdoor who=player id=$Id side=$Side dist=$Dist nav=1" -AllowFail
    if (-not $there.Ok) { return $null }
    Start-Sleep -Milliseconds 400
    $look = Send-Stage "lookat id=$Id part=$Part" -AllowFail
    if (-not $look.Ok) { return $null }
    Start-Sleep -Milliseconds 600
    return Get-Door $Id
}
# Looks at the spot again from where the player stands.
function Look([int]$Id, [string]$Part) {
    [void](Send-Stage "lookat id=$Id part=$Part" -AllowFail)
    Start-Sleep -Milliseconds 600
    return Get-Door $Id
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

$status = 1
try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Features/Lean' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $officer = @($characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' }) | Select-Object -First 1
    [void](Send-Stage "park keep=$($officer.id)")
    [void](Send-Stage "hold who=$($officer.id) on=1")  # not trailing the player into a doorway
    Start-Sleep -Seconds 1
    $officerHome = (ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message).pos

    $key = Get-BoundLetter 'UseOnly'; if (-not $key) { $key = Get-BoundLetter 'Use' }
    $other = Get-BoundLetter 'Use'
    Say "keys: interact $key, use $other"
    Assert-That ([bool]$key) 'a keyboard key is bound to interact'
    $faults = { @((Get-SessionLog) | Where-Object { $_ -match "does not match its signature|Could not detour a door's use|part of NeoAI is off|NeoAI disabled" }) }
    Assert-That ((& $faults).Count -eq 0) "the hook went in $(& $faults)"

    # ---- Which doors ------------------------------------------------------------------------
    $near = (Send-Stage 'doors near=player range=6000').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } |
        Where-Object { $_.open -eq '0' } | Sort-Object { [double]$_.dist }
    Say "closed doors within 60 m: $(@($near).Count)"
    $any = [int]@($near)[0].id
    if (-not (Test-Key 'posted' $any)) {
        Assert-That (Test-Key 'handler' $any) "the game takes a use key"
    }
    Say "keys reach the game: $(if ($script:how -eq 'posted') { 'posted to its window' } else { 'by calling its own handlers' })"
    $single = @(); $double = $null
    $script:shown = 0
    foreach ($door in $near) {
        if ($single.Count -ge 3 -and $double) { break }
        $info = Get-Door $door.id
        if ([double]$info.width -lt 60 -or [math]::Abs([double]$info.yaw) -gt 1 -or $info.oneway -ne '0') { continue }
        $isDouble = $info.sub -ne '0'
        if ($isDouble -and [math]::Abs([double](Get-Door ([int]$info.sub)).yaw) -gt 1) {
            Reset-Door ([int]$info.sub)   # the game opens some doors at random
        }
        if (($isDouble -and $double) -or (-not $isDouble -and $single.Count -ge 3)) { continue }
        :tries foreach ($side in 1, -1) {
            foreach ($dist in 110, 80) {
                $seen = Stand $door.id $side $dist $(if ($isDouble) { 'both' } else { 'open' })
                if ($seen -and $script:shown -lt 10) { $script:shown++; Show-Door "tried $($door.id) side $side dist $dist" $seen }
                if ($seen -and $seen.spot -eq 'open' -and $seen.opens -eq '1') {
                    $pick = [pscustomobject]@{ Id = [int]$door.id; Side = $side; Lockable = $seen.lockable; Locked = $seen.locked }
                    if ($isDouble) { $double = $pick } else { $single += $pick }
                    Say "      picked door $($door.id), side $side, $dist cm, lockable $($seen.lockable), double $isDouble"
                    break tries
                }
            }
        }
    }
    Assert-That ($single.Count -ge 1) "a two-way door to try ($($single.Count) single, $([int][bool]$double) double)"
    $a = $single[0]

    # ---- The handle: prompt, press, close, hold ---------------------------------------------
    Invoke-Part 'the handle' {
        $now = Stand $a.Id $a.Side 110 'open'
        Assert-That ($now.offered -eq '1' -and $now.line -eq '1') 'at the handle of a closed door the pull is offered, with its line'
        Save-Screen 'a1-prompt-open'

        Send-Press $key
        $now = Get-Door $a.Id; Show-Door 'after a press' $now
        Assert-That ((Get-Swung $now) -eq -1 -and [math]::Abs([double]$now.yaw) -gt 45) 'a press opens it away from the player, as ever'
        $now = Look $a.Id 'open'
        Show-Door 'looking at the open door' $now
        Assert-That ($now.offered -eq '0' -and $now.line -eq '0') 'with the prompt on Close there is no pull line'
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
        $movedTo = Point $now.pos
        $moved = [math]::Sqrt([math]::Pow($movedTo[0] - $stoodAt[0], 2) + [math]::Pow($movedTo[1] - $stoodAt[1], 2))
        Say ("      stepped {0:0} cm; {1} cm from the open panel, capsule {2}" -f $moved, $now.clear, (Get-Radius $now))
        Assert-That ((Get-Swung $now) -eq 1 -and [math]::Abs([double]$now.yaw) -gt 45) 'a hold opens it fully towards the player'
        Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'and the player is clear of the panel'
        Save-Screen 'a4-pulled-open'
    }

    # ---- The way through a pulled door, for the AI ------------------------------------------
    Invoke-Part 'the AI and a pulled door' {
        $far = Stand $a.Id (-$a.Side) 170 'open'
        if ($far) {
            $from = $far.pos
            $near2 = Send-Stage "atdoor who=$($officer.id) id=$($a.Id) side=$($a.Side) dist=250 nav=1" -AllowFail
            $start = (ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message).pos
            $path = ConvertFrom-StageText (Send-Stage "path from=$start to=$from").Message
            Say "      path through the pulled door: found=$($path.found) partial=$($path.partial) length=$($path.length)"
            Assert-That ($near2.Ok -and $path.found -eq '1' -and $path.partial -eq '0') 'there is an AI way through the pulled door'
            [void](Send-Stage "hold who=$($officer.id) on=0")
            [void](Send-Stage 'order kind=move target=player')
            $target = Point $from; $closest = 1e9
            for ($i = 0; $i -lt 24 -and $closest -gt 200; $i++) {
                Start-Sleep -Milliseconds 500
                $at = Point (ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message).pos
                $closest = [math]::Min($closest, [math]::Sqrt([math]::Pow($at[0] - $target[0], 2) + [math]::Pow($at[1] - $target[1], 2)))
            }
            $now = Get-Door $a.Id
            Say ("      officer got within {0:0} cm; door yaw {1}" -f $closest, $now.yaw)
            Assert-That ($closest -le 250) 'an officer ordered to the far side gets there'
        }
        else { Say '      NOT STAGED: no floor on the far side of the door' }

        # An AI's close, which is the game's own, works on a pulled door.
        [void](Send-Stage "door who=$($officer.id) id=$($a.Id) action=close")
        Start-Sleep -Milliseconds 1500
        Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 0) 'an officer can close the pulled door'
        [void](Send-Stage "hold who=$($officer.id) on=1")
        [void](Send-Stage "teleport who=$($officer.id) pos=$officerHome")  # out of the later parts' way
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
            $movedTo = Point $now.pos
            $moved = [math]::Sqrt([math]::Pow($movedTo[0] - $stoodAt[0], 2) + [math]::Pow($movedTo[1] - $stoodAt[1], 2))
            Say ("      stepped {0:0} cm; yaw {1} of {2}; {3} cm clear" -f $moved, $now.yaw, $now.max, $now.clear)
            Assert-That ((Get-Swung $now) -eq 1 -and $moved -gt 10) 'close to the door the player steps back and the door comes'
            Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'and is not caught by it'
            Reset-Door $a.Id
        }
        else { Say '      NOT STAGED: no spot at 65 cm' }
    }

    # ---- The panel: peek --------------------------------------------------------------------
    Invoke-Part 'the panel' {
        # With a lock nobody knows the hold is Check Lock: a press at the handle finds out.
        $now = Stand $a.Id $a.Side 100 'peek'
        if ($now.lockcheck -eq '1') {
            [void](Stand $a.Id $a.Side 110 'open')
            Send-Press $key
            Reset-Door $a.Id
            $now = Stand $a.Id $a.Side 100 'peek'
        }
        Show-Door 'at the panel' $now
        Assert-That ($now.spot -eq 'peek' -and $now.offered -eq '1' -and $now.line -eq '1') 'at the panel the pull peek is offered'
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
        Reset-Door $a.Id
        $now = Stand $a.Id $a.Side 100 'peek'
        Send-Hold $key
        $now = Get-Door $a.Id; Show-Door 'after a peek hold' $now
        Assert-That ((Get-Swung $now) -eq 1 -and [math]::Abs([math]::Abs([double]$now.yaw) - $peek) -lt 5) `
            'a hold peeks it the same way towards the player'
        Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1) 'clear of the panel'
        $now = Look $a.Id 'peek'
        Assert-That ($now.offered -eq '0') 'with a second press closing it there is no pull line'
        Save-Screen 'b2-pulled-peek'
        if ($now.spot -eq 'peek') {
            Send-Press $key
            Assert-That ((Get-Swung (Get-Door $a.Id)) -eq 0) 'and a press closes the pulled peek'
        }
        Reset-Door $a.Id
    }

    # ---- A lock nobody knows: the game's Check Lock keeps the hold ----------------------------
    Invoke-Part 'an unknown lock' {
        $locked = @($single | Select-Object -Skip 1 | Where-Object { $_.Lockable -eq '1' }) | Select-Object -First 1
        if ($locked) {
            $now = Stand $locked.Id $locked.Side 100 'peek'
            Show-Door 'unknown lock' $now
            if ($now.spot -eq 'peek' -and $now.lockcheck -eq '1') {
                Assert-That ($now.offered -eq '0' -and $now.line -eq '0') 'where the hold checks the lock there is no pull peek'
                Save-Screen 'c1-check-lock'
                Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'PullPeekOverLockCheck' -Value 1
                Start-Sleep -Seconds 2
                $now = Look $locked.Id 'peek'
                Assert-That ($now.offered -eq '1') 'with PullPeekOverLockCheck=1 it is offered'
                Set-IniValue -Path (Get-TestPaths).Ini -Section 'Doors' -Key 'PullPeekOverLockCheck' -Value 0
                Start-Sleep -Seconds 2
                $now = Look $locked.Id 'peek'
                Send-Hold $key
                $now = Look $locked.Id 'peek'
                Show-Door 'after holding for the lock' $now
                Assert-That ((Get-Swung $now) -eq 0 -and $now.lockcheck -eq '0') 'and without it the hold still checks the lock'
                Reset-Door $locked.Id
            }
            else { Say '      NOT STAGED: no door with a lock check at the panel' }
        }
        else { Say '      NOT STAGED: no second lockable door' }
    }

    # ---- One way, master switch -------------------------------------------------------------
    Invoke-Part 'one way and master switch' {
        [void](Send-Stage "door id=$($a.Id) action=oneway")
        $now = Stand $a.Id $a.Side 110 'open'
        Assert-That ($now.offered -eq '0' -and $now.line -eq '0') 'a one-way door offers no pull'
        [void](Send-Stage "door id=$($a.Id) action=oneway")

        [void](Send-Stage 'master on=0')
        $now = Look $a.Id 'open'
        Assert-That ($now.offered -eq '0' -and $now.line -eq '0') 'switched off (Insert) there is no pull line'
        Send-Hold $key
        Assert-That ((Get-Swung (Get-Door $a.Id)) -eq -1) 'and a held key opens the door as the game does'
        [void](Send-Stage 'master on=1')
        Reset-Door $a.Id
    }

    # ---- Double doors -----------------------------------------------------------------------
    Invoke-Part 'double doors' {
        if ($double) {
            $now = Stand $double.Id $double.Side 130 'both'
            if ($now.spot -eq 'open' -and $now.offered -eq '1') {
                $second = [int]$now.sub
                Send-Hold $key
                $now = Get-Door $double.Id; Show-Door 'double, first leaf' $now
                $leaf = Get-Door $second; Show-Door 'double, second leaf' $leaf
                Assert-That ((Get-Swung $now) -eq 1 -and (Get-Swung $leaf) -eq 1) 'a hold pulls both leaves of a double door'
                Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1 -and [double]$leaf.clear -ge (Get-Radius $now) - 1) `
                    'and the player is clear of both'
                Reset-Door $double.Id; Reset-Door $second
            }
            else { Say '      NOT STAGED: the double door offers nothing here' }
        }
        else { Say '      NOT STAGED: no double door found' }
    }

    # ---- Someone standing where the leaf comes ----------------------------------------------
    # The player gets out of the way; anyone else is the game's to deal with, as when a door is
    # pushed into them. What must not happen is a panel left through somebody.
    Invoke-Part 'someone in the way' {
        Reset-Door $a.Id
        # In the leaf's way by the hinge, so that the handle can still be looked at past them.
        $now = Stand $a.Id $a.Side 125 'open'
        $hinge = Point $now.hinge; $mid = Point $now.mid; $me = Point $now.pos
        $length = [math]::Sqrt([math]::Pow($mid[0] - $hinge[0], 2) + [math]::Pow($mid[1] - $hinge[1], 2))
        $ux = ($mid[0] - $hinge[0]) / $length; $uy = ($mid[1] - $hinge[1]) / $length
        $along = ($me[0] - $hinge[0]) * $ux + ($me[1] - $hinge[1]) * $uy
        $nx = $me[0] - $hinge[0] - $along * $ux; $ny = $me[1] - $hinge[1] - $along * $uy
        $off = [math]::Sqrt($nx * $nx + $ny * $ny); $nx /= $off; $ny /= $off
        $spot = '{0:0},{1:0},{2:0}' -f ($hinge[0] + 30 * $ux + 55 * $nx), ($hinge[1] + 30 * $uy + 55 * $ny), $me[2]
        $there = Send-Stage "teleport who=$($officer.id) pos=$spot" -AllowFail
        [void](Send-Stage "hold who=$($officer.id) on=1")
        Start-Sleep -Seconds 1
        $now = Look $a.Id 'open'
        if ($there.Ok -and $now -and $now.spot -eq 'open' -and $now.offered -eq '1') {
            $before = Point (ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message).pos
            Send-Hold $key
            Start-Sleep -Seconds 2
            $now = Get-Door $a.Id; Show-Door 'after a hold with an officer in the way' $now
            $state = ConvertFrom-StageText (Send-Stage "state who=$($officer.id)").Message
            $at = Point $state.pos
            # From the officer to the panel: hinge to the far end, which is as far past the middle.
            $hinge = Point $now.hinge; $mid = Point $now.mid
            $vx = 2 * ($mid[0] - $hinge[0]); $vy = 2 * ($mid[1] - $hinge[1])
            $t = (($at[0] - $hinge[0]) * $vx + ($at[1] - $hinge[1]) * $vy) / ($vx * $vx + $vy * $vy)
            $t = [math]::Max(0, [math]::Min(1, $t))
            $gap = [math]::Sqrt([math]::Pow($at[0] - $hinge[0] - $t * $vx, 2) + [math]::Pow($at[1] - $hinge[1] - $t * $vy, 2))
            $shoved = [math]::Sqrt([math]::Pow($at[0] - $before[0], 2) + [math]::Pow($at[1] - $before[1], 2))
            Say ("      door yaw {0}; officer moved {1:0} cm, {2:0} cm from the panel, down={3}" -f $now.yaw, $shoved, $gap, $state.down)
            Save-Screen 'd1-officer-in-the-way'
            Assert-That ($state.down -eq '0' -and $gap -ge 25) 'nobody is left with the panel through them'
            Assert-That ([double]$now.clear -ge (Get-Radius $now) - 1 -or (Get-Swung $now) -eq 0) 'and the player is not caught'
        }
        else { Say "      NOT STAGED: officer placed=$($there.Ok) spot=$($now.spot) offered=$($now.offered)" }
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
