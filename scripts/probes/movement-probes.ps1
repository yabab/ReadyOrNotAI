# The in-game questions of docs/stock-ai/movement-civilians.md that the movement rules
# rest on, answered in one go. Launches the game, stages each question, and puts everything
# back. Do not use the computer while it runs, and close the game first. Answers, with the
# log and screenshots: out\probes\<time>\answers.txt.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\probes\movement-probes.ps1
#   ... -Only P2,P3            some of them
#
#   P1  how fast suspects, SWAT and civilians walk, as the game has them
#   P2  does a held crouch stick while walking, and do they move crouched
#   P3  does a speed multiplier hold, halve the speed, and survive stun, surrender and a
#       holstered gun; do the feet slide (screenshots at 0.5 and 0.8)
#   P5  which action types the game weighs for civilians
#
# Needs the DLL built from this branch installed (scripts\install.ps1). About 6 minutes.
param(
    [string[]]$Only = @('P1', 'P2', 'P3', 'P5'),
    [string]$Mission = 'RoN_Valley_BarricadedSuspects_Core'
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '..\tests\lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\probes\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $out | Out-Null
$answers = Join-Path $out 'answers.txt'

function Say([string]$Text) {
    Write-Host $Text
    Add-Content -LiteralPath $answers -Value $Text -Encoding utf8
}
function Stage([string]$Command, [double]$Seconds = 60) { Send-Stage $Command -Seconds $Seconds -AllowFail }
function Fields([string]$Command) { ConvertFrom-StageText (Stage $Command).Message }
function Point([string]$Text) { , @($Text -split ',' | ForEach-Object { [double]$_ }) }

# The game's window only, and only while it is in front: nothing else on the desktop ends up
# in a picture.
function Save-Screen([string]$Name) {
    try {
        Add-Type -AssemblyName System.Drawing
        if (-not ('NeoAIProbe.Window' -as [type])) {
            Add-Type -Namespace NeoAIProbe -Name Window -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect rect);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
'@
        }
        [void][NeoAIProbe.Window]::SetProcessDPIAware()
        $session = Get-Content -LiteralPath (Get-TestPaths).State -Raw | ConvertFrom-Json
        $window = (Get-Process -Id ([int]$session.pid)).MainWindowHandle
        if ($window -eq [IntPtr]::Zero -or [NeoAIProbe.Window]::GetForegroundWindow() -ne $window) {
            Say "  (no screenshot $Name : the game is not in front)"
            return
        }
        $rect = New-Object NeoAIProbe.Window+Rect
        [void][NeoAIProbe.Window]::GetWindowRect($window, [ref]$rect)
        $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
            $bitmap.Save((Join-Path $out "$Name.png"))
        }
        finally { $graphics.Dispose(); $bitmap.Dispose() }
    }
    catch { Say "  (no screenshot $Name : $_)" }
}
# You, a few metres off with a clear view, facing each other: for the screenshots.
function Watch-From([int]$Who) {
    [void](Stage "place shooter=$Who target=player dist=350 covermin=0.9 seed=$Who" 120)
    Start-Sleep -Milliseconds 800
}
# You out of their sight, so that what is measured is a plain walk.
function Hide-From([int]$Who) {
    [void](Stage 'release')
    [void](Stage "hide who=player from=$Who min=700 max=3000")
}
# Walks them and samples for so long; returns the fastest and the lowest and highest height.
function Measure-Walk([int]$Who, [double]$Seconds = 5, [string]$Shot) {
    $walk = Stage "walk who=$Who min=1200 max=2500"
    if (-not $walk.Ok) { return $null }
    $speeds = @(); $talls = @(); $crouched = 0; $count = 0
    $until = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $s = Fields "status who=$Who"
        $speeds += [double]$s.speed; $talls += [double]$s.tall
        if ($s.crouch -eq '1') { $crouched++ }
        $count++
        if ($Shot -and $count -eq 8) { [void](Stage "face who=player at=$Who"); Start-Sleep -Milliseconds 200; Save-Screen $Shot }
        Start-Sleep -Milliseconds 150
    }
    [pscustomobject]@{ top = ($speeds | Measure-Object -Maximum).Maximum
        tallLow = ($talls | Measure-Object -Minimum).Minimum; tallHigh = ($talls | Measure-Object -Maximum).Maximum
        crouched = $crouched; samples = $count }
}

$characters = $null
# Up to so many of a role, one per archetype first.
function Get-Some([string]$Role, [int]$Count) {
    $of = @($characters | Where-Object { $_.role -eq $Role -and $_.down -eq '0' })
    $kinds = @($of | Group-Object archetype | ForEach-Object { $_.Group[0] })
    # (Select-Object -Unique takes these objects for all alike: make the ids unique.)
    $ids = @($kinds + $of | ForEach-Object { [int]$_.id })
    @($ids | Select-Object -Unique | Select-Object -First $Count)
}

try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Debug/Trace' = 1 }
    Open-Mission $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $characters = @(Get-Characters)
    $subjects = @(Get-Some 'suspect' 4) + @(Get-Some 'swat' 1) + @(Get-Some 'civilian' 2)
    Say "mission $Mission, subjects $($subjects -join ', ')"

    if ($Only -contains 'P1') {
        Say ''; Say 'P1  speeds as the game has them (multiplier, gait, target, top speed walking)'
        foreach ($id in $subjects) {
            $who = $characters | Where-Object { [int]$_.id -eq $id }
            $p = Fields "pace who=$id"
            $m = Measure-Walk $id
            $top = if ($m) { $m.top } else { 'no walk' }
            Say ("  {0} {1} {2}: mult {3} gait {4} target {5}, top {6}" -f $id, $who.role, $who.archetype, $p.mult, $p.gait, $p.target, $top)
        }
    }

    if ($Only -contains 'P2') {
        Say ''; Say 'P2  a held crouch: stays on, height while walking, top speed'
        foreach ($id in @(Get-Some 'suspect' 4) + @(Get-Some 'swat' 1)) {
            Hide-From $id
            $standing = [double](Fields "status who=$id").tall
            [void](Stage "set who=$id crouch=1")
            Start-Sleep -Seconds 1
            $down = Fields "status who=$id"
            $m = Measure-Walk $id
            Watch-From $id
            [void](Stage "set who=$id crouch=1")
            [void](Measure-Walk $id 4 "p2-crouched-$id")
            [void](Stage "set who=$id crouch=free")
            if (-not $m) { Say "  $id : no walk"; continue }
            Say ("  {0}: standing {1:0} cm, crouched {2} (flag {3}); walking: flag set in {4}/{5} samples, height {6:0}-{7:0}, top {8:0} cm/s" -f
                $id, $standing, $down.tall, $down.crouch, $m.crouched, $m.samples, $m.tallLow, $m.tallHigh, $m.top)
        }
        [void](Stage 'release')
    }

    if ($Only -contains 'P3') {
        Say ''; Say 'P3  speed multiplier: top speed at 1 (game), 0.5 and 0.8; does it survive'
        foreach ($id in @(Get-Some 'suspect' 2) + @(Get-Some 'civilian' 1)) {
            Hide-From $id
            $own = Measure-Walk $id
            $line = "  $id : game $($own.top)"
            foreach ($mult in 0.5, 0.8) {
                [void](Stage "pace who=$id mult=$mult")
                $m = Measure-Walk $id
                $line += ", x$mult $($m.top) (multiplier after $((Fields "pace who=$id").mult))"
            }
            Say $line
            Watch-From $id
            foreach ($mult in 0.5, 0.8) {
                [void](Stage "pace who=$id mult=$mult")
                [void](Measure-Walk $id 4 "p3-$id-$($mult * 100)")
            }
            [void](Stage "pace who=$id mult=0.5")
            [void](Stage "stun who=$id seconds=3")
            Start-Sleep -Seconds 5
            Say "    after a flash: multiplier $((Fields "pace who=$id").mult) (0.5 = kept)"
            [void](Stage "holster who=$id")
            Start-Sleep -Seconds 2
            Say "    after holstering: multiplier $((Fields "pace who=$id").mult)"
            [void](Stage "surrender who=$id")
            Start-Sleep -Seconds 3
            Say "    after surrendering: multiplier $((Fields "pace who=$id").mult)"
            [void](Stage "pace who=$id mult=-1")
        }
    }

    if ($Only -contains 'P5') {
        Say ''; Say 'P5  the action types the game weighs for civilians (a shot near each)'
        [void](Stage 'release')
        # The log line comes with the civilians' rules on; the game reads the ini within 2 s.
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key 'Civilians' -Value 1
        Start-Sleep -Seconds 3
        $source = (Get-Some 'suspect' 1)[0]
        foreach ($id in @(Get-Some 'civilian' 4)) {
            $at = Point (Fields "status who=$id").pos
            [void](Stage ("noise who=$source pos={0:0},{1:0},{2:0} tag=Gunshot" -f ($at[0] + 500), $at[1], $at[2]))
        }
        Start-Sleep -Seconds 10
        $seen = @(Get-SessionLog | ForEach-Object {
                if ($_ -match 'civilian (\S+): the game weighs action (\d+) (\S*)') { "$($Matches[2]) $($Matches[3])" }
            } | Sort-Object -Unique)
        foreach ($action in $seen) { Say "  $action" }
        if (-not $seen.Count) { Say '  none seen (is Civilians on?)' }
    }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Say ''
Say "answers: $answers"
