# The in-game questions of docs/stock-ai/movement-civilians.md that the movement rules
# rest on, answered in one go. Launches the game, stages each question, and puts everything
# back. Do not use the computer while it runs, and close the game first. Answers, with the
# log and screenshots: out\probes\<time>\answers.txt.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\probes\movement-probes.ps1
#   ... -Only P2,P3            some of them
#
#   P1  how fast suspects, SWAT and civilians walk, as the game has them
#   P2  does getting down show: height standing and walking with no crouch, with the game's
#       crouch flag and with the engine's own Crouch(); for civilians, with the game's
#       cowering montage
#   P3  does a speed multiplier hold, halve the speed, and survive stun, surrender and a
#       holstered gun; do the feet slide (screenshots at 0.5 and 0.8). The game eases a
#       character to a new speed over several seconds: the speed come to is what is told
#   P5  which action types the game weighs for civilians
#
# Only characters who walk when told are asked about. A question that could not be answered is
# listed at the end, and the exit code is 1.
#
# Needs the DLL built from this branch installed (scripts\install.ps1). About 10 minutes (an
# estimate).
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
function Join-Point($P) { '{0:0},{1:0},{2:0}' -f $P[0], $P[1], $P[2] }
$unanswered = [System.Collections.Generic.List[string]]::new()
function Note-Unanswered([string]$What) { Say "  NOT ANSWERED: $What"; $unanswered.Add($What) }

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
# Walks them from a stand (from $From, so that walks can be compared) and samples for so long;
# returns the fastest once under way, how far they got, and the lowest and highest height.
# Nothing when they did not walk.
function Measure-Walk([int]$Who, [double]$Seconds = 5, [string]$Shot, $From) {
    if ($From) {
        [void](Stage "teleport who=$Who pos=$(Join-Point $From)")
        Start-Sleep -Milliseconds 500
    }
    $start = Point (Fields "status who=$Who").pos
    $walk = Stage "walk who=$Who min=1500 max=3000"
    if (-not $walk.Ok) { return $null }
    $speeds = @(); $talls = @(); $crouched = 0; $count = 0
    $began = Get-Date
    $until = $began.AddSeconds($Seconds)
    while ((Get-Date) -lt $until) {
        $s = Fields "status who=$Who"
        # The first second is getting going, with whatever they were doing before it.
        if ((Get-Date) -ge $began.AddSeconds(1)) { $speeds += [double]$s.speed; $talls += [double]$s.tall }
        if ($s.crouch -eq '1') { $crouched++ }
        $count++
        if ($Shot -and $count -eq 8) { [void](Stage "face who=player at=$Who"); Start-Sleep -Milliseconds 200; Save-Screen $Shot }
        Start-Sleep -Milliseconds 150
    }
    $end = Point (Fields "status who=$Who").pos
    $moved = [math]::Sqrt([math]::Pow($end[0] - $start[0], 2) + [math]::Pow($end[1] - $start[1], 2))
    if ($moved -lt 80 -or -not $speeds.Count) { return $null }
    # What they came to: the middle of the last few samples in which they were still walking.
    $last = @($speeds | Where-Object { $_ -gt 10 } | Select-Object -Last 9 | Sort-Object)
    $steady = if ($last.Count) { $last[[int]($last.Count / 2 - 0.5)] } else { 0 }
    [pscustomobject]@{ top = ($speeds | Measure-Object -Maximum).Maximum; steady = $steady; moved = $moved
        tallLow = ($talls | Measure-Object -Minimum).Minimum; tallHigh = ($talls | Measure-Object -Maximum).Maximum
        crouched = $crouched; samples = $count }
}
# The lowest and highest height over two seconds of standing.
function Measure-Stand([int]$Who) {
    $talls = @()
    foreach ($i in 1..8) { $talls += [double](Fields "status who=$Who").tall; Start-Sleep -Milliseconds 250 }
    $range = $talls | Measure-Object -Minimum -Maximum
    '{0:0}-{1:0}' -f $range.Minimum, $range.Maximum
}
function Format-Walk($Walk) {
    if (-not $Walk) { return 'did not walk' }
    'height {0:0}-{1:0}, top {2:0} cm/s' -f $Walk.tallLow, $Walk.tallHigh, $Walk.top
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
# Up to so many of a role who walk when told: the game will not move everybody.
function Get-Walkers([string]$Role, [int]$Count) {
    $found = @()
    foreach ($id in @(Get-Some $Role 1000)) {
        if ($found.Count -ge $Count) { break }
        Hide-From $id
        if (Measure-Walk $id 3) { $found += $id }
    }
    return $found
}

try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Debug/Trace' = 1 }
    Open-Mission $Mission
    [void](Stage 'god on=1')
    [void](Stage 'navsample count=600 radius=7000' 120)
    $characters = @(Get-Characters)
    $before = Fields 'clock'
    $began = Get-Date
    Start-Sleep -Seconds 1
    $after = Fields 'clock'
    $wall = ((Get-Date) - $began).TotalSeconds
    Say ('the game ran at {0:0} frames a second, {1:0.00} times real time' -f (([double]$after.frames -
                [double]$before.frames) / $wall), (([double]$after.time - [double]$before.time) / $wall))
    $suspects = @(); $officers = @(); $civilians = @()
    if (@($Only | Where-Object { $_ -in 'P1', 'P2', 'P3' }).Count) {
        $suspects = @(Get-Walkers 'suspect' 4)
        $officers = @(Get-Walkers 'swat' 1)
        $civilians = @(Get-Walkers 'civilian' 2)
    }
    $subjects = $suspects + $officers + $civilians
    Say "mission $Mission, subjects who walk $($subjects -join ', ')"

    if ($Only -contains 'P1') {
        Say ''; Say 'P1  speeds as the game has them (multiplier, gait, target, top speed walking)'
        if ($suspects.Count -eq 0 -or $officers.Count -eq 0 -or $civilians.Count -eq 0) {
            Note-Unanswered "P1 for every role: walkers found $($suspects.Count) suspects, $($officers.Count) SWAT, $($civilians.Count) civilians"
        }
        foreach ($id in $subjects) {
            $who = $characters | Where-Object { [int]$_.id -eq $id }
            Hide-From $id
            $p = Fields "pace who=$id"
            $m = Measure-Walk $id
            $top = if ($m) { $m.top } else { 'did not walk' }
            Say ("  {0} {1} {2}: mult {3} gait {4} target {5}, top {6}" -f $id, $who.role, $who.archetype, $p.mult, $p.gait, $p.target, $top)
        }
    }

    if ($Only -contains 'P2') {
        Say ''; Say 'P2  getting down: no crouch, the game''s flag, the engine''s Crouch(), a civilian''s cowering'
        foreach ($id in $suspects + $officers + $civilians) {
            Hide-From $id
            $here = Point (Fields "status who=$id").pos
            [void](Stage "set who=$id crouch=free")
            Start-Sleep -Seconds 1
            $stand = @{ none = Measure-Stand $id }
            $walk = @{ none = Measure-Walk $id 5 '' $here }
            [void](Stage "teleport who=$id pos=$(Join-Point $here)")
            [void](Stage "set who=$id crouch=1")
            Start-Sleep -Seconds 1
            $stand.flag = Measure-Stand $id
            $walk.flag = Measure-Walk $id 5 '' $here
            [void](Stage "set who=$id crouch=free")
            [void](Stage "teleport who=$id pos=$(Join-Point $here)")
            [void](Stage "set who=$id uecrouch=1")
            Start-Sleep -Seconds 1
            $stand.engine = Measure-Stand $id
            $walk.engine = Measure-Walk $id 5 '' $here
            [void](Stage "set who=$id uecrouch=0")
            Say "  $id :"
            foreach ($way in 'none', 'flag', 'engine') {
                Say ("    {0,-6} standing height {1} cm; walking {2}" -f $way, $stand[$way], (Format-Walk $walk[$way]))
                if (-not $walk[$way]) { Note-Unanswered "P2 for $id, walking with $way" }
            }
            if ($civilians -contains $id) {
                [void](Stage "teleport who=$id pos=$(Join-Point $here)")
                [void](Stage "hold who=$id on=1")
                [void](Stage "set who=$id cower=1")
                Start-Sleep -Milliseconds 1500
                $playing = (Fields "status who=$id").cower
                Say ("    cower  standing height {0} cm (montage playing {1})" -f (Measure-Stand $id), $playing)
                Watch-From $id
                Save-Screen "p2-cowering-$id"
                [void](Stage "set who=$id cower=0")
                [void](Stage 'release')
            }
            Watch-From $id
            [void](Stage "set who=$id crouch=1")
            [void](Measure-Walk $id 4 "p2-crouched-$id")
            [void](Stage "set who=$id crouch=free")
        }
        if (-not ($suspects + $officers).Count) { Note-Unanswered 'P2: nobody walked' }
        [void](Stage 'release')
    }

    if ($Only -contains 'P3') {
        Say ''; Say 'P3  speed multiplier: the speed come to at 1 (game), 0.5 and 0.8; does it survive'
        foreach ($id in @($suspects | Select-Object -First 2) + @($civilians | Select-Object -First 1)) {
            Hide-From $id
            $here = Point (Fields "status who=$id").pos
            $own = Measure-Walk $id 9 '' $here
            $line = "  $id : game $(if ($own) { $own.steady } else { 'did not walk' })"
            if (-not $own) { Note-Unanswered "P3 for $id at the game's speed" }
            foreach ($mult in 0.5, 0.8) {
                [void](Stage "pace who=$id mult=$mult")
                $m = Measure-Walk $id 9 '' $here
                $line += ", x$mult $(if ($m) { $m.steady } else { 'did not walk' }) (multiplier after $((Fields "pace who=$id").mult))"
                if (-not $m) { Note-Unanswered "P3 for $id at x$mult" }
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
        if (-not $suspects.Count -or -not $civilians.Count) { Note-Unanswered 'P3: no suspect or no civilian walked' }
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
            $made = Stage ("noise who=$source pos={0:0},{1:0},{2:0} tag=Gunshot gun=1" -f ($at[0] + 500), $at[1], $at[2])
            if (-not $made.Ok) { Note-Unanswered "P5: no shot could be made near $id ($($made.Message))" }
        }
        Start-Sleep -Seconds 10
        $log = Get-SessionLog   # handed over whole: piped straight from the call it is one object
        $seen = @($log | ForEach-Object {
                if ($_ -match 'civilian (\S+): the game weighs action (\d+) (\S*)') { "$($Matches[2]) $($Matches[3])" }
            } | Sort-Object -Unique)
        foreach ($action in $seen) { Say "  $action" }
        if (-not $seen.Count) { Note-Unanswered 'P5: the game weighed no action for a civilian (is Civilians on?)' }
    }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "no log saved: $_" }
    Stop-GameTest
}
Say ''
Say "answers: $answers"
if ($unanswered.Count) { Say "$($unanswered.Count) not answered"; exit 1 }
