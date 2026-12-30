# Can the AI pull a door, and get through one somebody holds shut ([Features] AiDoorPull,
# BlockedDoors, KickStun; docs\design-doors.md)? In one mission, at the first shut door that can be
# reached from both sides:
#   1. the menu of the door has "Pull Door..." as its last line, the game's lines as they were;
#   2. told to, an officer pulls it ajar, then open, towards themselves; the plain Open Door still
#      pushes it away;
#   3. a suspect would pull it sometimes and push it sometimes, to look and to go in, and does
#      both;
#   4. a suspect pushing it at an officer who stands against it pulls or kicks it, and it opens;
#   5. a door kicked open stuns an officer, a suspect and you behind it, for a moment.
# About a minute and a half once the level is up. Exit 1 on any failure; the log is kept in
# out\tests.
#
#   doors-ai.ps1 [-Map RoN_Coyote_BarricadedSuspects_Core]
param([string]$Map = '')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\doors-ai-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-Lines {
    @((Send-Stage 'menu do=show').Items | ForEach-Object {
            if ($_ -match '^line=([\d.]+) type=(\d+) subs=(\d+) .*? text=(.*)$') {
                [pscustomobject]@{ Path = $Matches[1]; Type = [int]$Matches[2]; Subs = [int]$Matches[3]; Text = $Matches[4] }
            }
        })
}
function Invoke-Menu([string]$Do) { [void](Send-Stage "menu do=$Do" -AllowFail); Start-Sleep -Milliseconds 600 }
# The team is given the order with these words, by the keys that lead to it.
function Send-Order([string]$Words) {
    Invoke-Menu 'team team=5'
    $line = @(Get-Lines | Where-Object { $_.Subs -eq 0 -and $_.Text -eq $Words })[0]
    if (-not $line) { Invoke-Menu 'close'; return $false }
    foreach ($part in ($line.Path -split '\.')) { Invoke-Menu "line line=$part" }
    return $true
}

# As the player sees it: `midside` is above 0 where the leaf's middle has come to their side.
function Get-Leaf { ConvertFrom-StageText (Send-Stage "doorinfo id=$door").Message }
function Wait-Leaf([scriptblock]$Is, [double]$Seconds) {
    $until = (Get-Date).AddSeconds($Seconds)
    do { Start-Sleep -Milliseconds 300; $leaf = Get-Leaf } while (-not (& $Is $leaf) -and (Get-Date) -lt $until)
    return $leaf
}
function Close-Door {
    [void](Send-Stage "door id=$door who=player action=close")
    [void](Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -lt 1 } 3)
}
function Set-At($Who, [int]$Side, [int]$Dist) { (Send-Stage "atdoor who=$Who id=$door side=$Side dist=$Dist nav=1" -AllowFail).Ok }
function Get-Since([int]$Mark, [string]$Pattern) { @((Get-SessionLog) | Select-Object -Skip $Mark | Where-Object { $_ -match $Pattern }) }
function Get-Mark { (Get-SessionLog).Count }
function Show-Leaf([string]$What, $Leaf) { Write-Host "     $What`: yaw $($Leaf.yaw), target $($Leaf.target), side $($Leaf.midside), room $($Leaf.clear)" }

try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Orders' = 1; 'Features/AiDoorPull' = 1
        'Features/BlockedDoors' = 1; 'Features/KickStun' = 1; 'Features/SurpriseSurrender' = 0 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $all = @(Get-Characters | Where-Object { $_.down -eq '0' })
    $officers = @($all | Where-Object { $_.role -eq 'swat' } | ForEach-Object { $_.id })
    $suspects = @($all | Where-Object { $_.role -eq 'suspect' } | ForEach-Object { $_.id })
    Assert-That ($officers.Count -ge 1 -and $suspects.Count -ge 2) "officers and suspects to do it ($($officers.Count), $($suspects.Count))"
    [void](Send-Stage "park keep=$($officers -join ',')")
    Start-Sleep -Seconds 2

    # A single, shut, unlocked door that swings both ways, with floor on either side of it.
    $door = -1
    foreach ($line in @((Send-Stage 'doors near=player range=1000000').Items)) {
        $d = ConvertFrom-StageText $line
        if ($d.open -ne '0' -or $d.locked -ne '0' -or $d.broken -ne '0' -or [int]$d.pair -ge 0) { continue }
        $door = [int]$d.id
        if (-not ((Set-At 'player' 1 260) -and (Set-At 'player' -1 260) -and (Set-At 'player' 1 80) -and
                (Set-At 'player' -1 50) -and (Set-At 'player' 1 260))) { $door = -1; continue }
        $l = Get-Leaf
        if ($l.oneway -eq '0' -and $l.trap -eq '0' -and $l.wedge -eq '0' -and [math]::Abs([double]$l.yaw) -lt 1) { break }
        $door = -1
    }
    if ($door -lt 0) { throw 'no door here to try it at' }
    Write-Host "     door $door"

    Write-Host '---- 1. the menu of a door'
    $dist = 170
    foreach ($id in $officers) { [void](Set-At $id 1 $dist); $dist += 70 }
    [void](Set-At 'player' 1 260)
    [void](Send-Stage "lookat id=$door part=open")
    Start-Sleep -Milliseconds 700
    Invoke-Menu 'team team=5'
    $lines = Get-Lines
    Invoke-Menu 'close'
    $top = @($lines | Where-Object { $_.Path -notmatch '\.' })
    $pull = @($top | Where-Object { $_.Text -eq 'Pull Door...' })[0]
    Assert-That ($pull -and $pull.Path -eq "$($top.Count)" -and $pull.Subs -eq 2) "Pull Door... is the last of $($top.Count) lines, with two behind it"
    Assert-That (@($top | Where-Object { $_.Type -eq 29 -and $_.Subs -eq 0 }).Count -eq 1) 'the game''s Open Door is still there'

    Write-Host '---- 2. an officer is told to'
    $mark = Get-Mark
    Assert-That (Send-Order 'Pull Door Ajar') 'Pull Door Ajar is given'
    $leaf = Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -gt 5 } 12
    Start-Sleep -Milliseconds 700; $leaf = Get-Leaf
    Show-Leaf 'ajar' $leaf
    Assert-That ([double]$leaf.midside -gt 0 -and [math]::Abs([double]$leaf.yaw) -gt 5 -and [math]::Abs([double]$leaf.yaw) -lt 45) `
        'an officer pulls it ajar, towards them'
    [void](Send-Stage "lookat id=$door part=open"); Start-Sleep -Milliseconds 500
    Assert-That (Send-Order 'Pull Door Open') 'Pull Door Open is given at a door standing ajar'
    $leaf = Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -gt 60 } 12
    Show-Leaf 'open' $leaf
    Assert-That ([double]$leaf.midside -gt 0 -and [math]::Abs([double]$leaf.yaw) -gt 60) 'and pulls it open the same way'
    Get-Since $mark 'Doors: ' | ForEach-Object { Write-Host "     $_" }
    Close-Door
    $dist = 170
    foreach ($id in $officers) { [void](Set-At $id 1 $dist); $dist += 70 }
    [void](Send-Stage "lookat id=$door part=open"); Start-Sleep -Milliseconds 500
    Assert-That (Send-Order 'Open Door') 'the plain Open Door is given'
    $leaf = Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -gt 45 } 12
    Show-Leaf 'pushed' $leaf
    Assert-That ([double]$leaf.midside -lt 0 -and [math]::Abs([double]$leaf.yaw) -gt 45) 'and it is pushed away, as ever'
    Close-Door

    Write-Host '---- 3. a suspect chooses'
    $one = $suspects[0]
    foreach ($id in $officers) { [void](Send-Stage "atdoor who=$id id=$door side=1 dist=700" -AllowFail) }
    [void](Set-At $one 1 80)
    Start-Sleep -Milliseconds 500
    $asked = ConvertFrom-StageText (Send-Stage "pull who=$one id=$door ask=1000").Message
    Write-Host "     of 1000: pulls ajar $($asked.ajar), pulls open $($asked.open)"
    Assert-That ([int]$asked.ajar -gt 0 -and [int]$asked.ajar -lt 1000) 'to look, they pull it at times and push it at others'
    Assert-That ([int]$asked.open -gt 0 -and [int]$asked.open -lt 1000) 'and to go in'
    [void](Send-Stage "pull who=$one id=$door ajar=0")
    $leaf = Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -gt 60 } 5
    Show-Leaf 'pulled' $leaf
    Assert-That ([double]$leaf.midside -gt 0 -and [math]::Abs([double]$leaf.yaw) -gt 60) 'they pull it open, out of its way first'
    Close-Door
    [void](Set-At $one 1 80); Start-Sleep -Milliseconds 300
    [void](Send-Stage "door who=$one id=$door action=push")
    $leaf = Wait-Leaf { param($l) [math]::Abs([double]$l.yaw) -gt 45 } 4
    Assert-That ([double]$leaf.midside -lt 0 -and [math]::Abs([double]$leaf.yaw) -gt 45) 'and can push it'
    Close-Door

    Write-Host '---- 4. held shut'
    $answers = @()
    foreach ($try in 1..3) {
        [void](Set-At $one 1 80); [void](Set-At $officers[0] -1 50)
        Start-Sleep -Milliseconds 400
        $mark = Get-Mark
        [void](Send-Stage "door who=$one id=$door action=push")
        $leaf = Wait-Leaf { param($l) @(Get-Since $mark 'which was held shut').Count -and [math]::Abs([double]$l.yaw) -gt 45 } 9
        $met = Get-Since $mark 'Doors: .*(is against it|which was held shut|is struck|pulled)'
        $met | ForEach-Object { Write-Host "     $_" }
        Assert-That (@($met | Where-Object { $_ -match 'is against it' }).Count -ge 1) "try $try`: the officer behind it stops it"
        Assert-That ([math]::Abs([double]$leaf.yaw) -gt 45) "and the suspect gets it open (yaw $($leaf.yaw))"
        $answers += @($met | Where-Object { $_ -match ' (pulls|kicks) ' } | ForEach-Object { $null = $_ -match ' (pulls|kicks) '; $Matches[1] })
        Close-Door
    }
    Assert-That ($answers.Count -ge 1) "by pulling or kicking it ($($answers -join ', '))"

    Write-Host '---- 5. a kicked door'
    foreach ($who in $officers[0], $suspects[1], 'player') {
        $kicker = if ($who -eq $suspects[1]) { $officers[-1] } else { $one }
        if ($who -ne 'player') { [void](Set-At 'player' 1 400) } else { [void](Send-Stage "atdoor who=$($officers[0]) id=$door side=1 dist=700" -AllowFail) }
        [void](Set-At $kicker 1 80); $behind = Set-At $who -1 50
        Start-Sleep -Milliseconds 400
        $mark = Get-Mark
        [void](Send-Stage "door who=$kicker id=$door action=kick")
        Start-Sleep -Milliseconds 900
        $struck = Get-Since $mark 'is struck by a door kicked open'
        $struck | ForEach-Object { Write-Host "     $_" }
        $seconds = if ($struck.Count -and $struck[0] -match ': ([\d.]+) s') { [double]$Matches[1] } else { 0 }
        Assert-That ($behind -and $struck.Count -eq 1 -and $seconds -ge 0.4 -and $seconds -le 2.3) "$who behind it is stunned for a moment ($seconds s)"
        if ($who -ne $officers[0]) { [void](Send-Stage "atdoor who=$who id=$door side=-1 dist=500" -AllowFail) }
        Close-Door
        Start-Sleep -Milliseconds 1500
    }
}
catch { Assert-That $false "stopped: $_ (line $($_.InvocationInfo.ScriptLineNumber))" }
finally {
    try { if (Test-GameAlive) { [void](Save-SessionLog $out) } } catch { Write-Host "log not kept: $_" }
    Stop-GameTest
}
if ($failures.Count) { Write-Host "$($failures.Count) failed; log in $out"; exit 1 }
Write-Host "all passed; log in $out"
