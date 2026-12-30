# Do suspects keep off the traps their own side has set ([Features] OwnTraps; docs\design-doors.md,
# "Their own traps")? In one mission, at the first shut door that can be reached from both sides, with
# an alarm trap put on it:
#   1. the suspects know of it within a few seconds; your officers do not;
#   2. a suspect who pushes, pulls or kicks at the door leaves it as it is: shut, the trap live;
#   3. a suspect who means to go through takes the trap off, from the side it is on and from the
#      other, and is then through the door, without setting it off;
#   4. with the door standing open and the trap live, a suspect in the wire does not set it off;
#   5. you still do, by opening the door.
# About two minutes once the level is up. Exit 1 on any failure; the log is kept in out\tests.
#
#   traps.ps1 [-Map RoN_Coyote_BarricadedSuspects_Core]
param([string]$Map = '')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\traps-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-Trap([string]$Who = 'player') { ConvertFrom-StageText (Send-Stage "trap id=$door who=$Who").Message }
function Wait-Trap([scriptblock]$Is, [double]$Seconds) {
    $until = (Get-Date).AddSeconds($Seconds)
    do { Start-Sleep -Milliseconds 300; $trap = Get-Trap } while (-not (& $Is $trap) -and (Get-Date) -lt $until)
    return $trap
}
function Set-At($Who, [int]$Side, [int]$Dist) { (Send-Stage "atdoor who=$Who id=$door side=$Side dist=$Dist nav=1" -AllowFail).Ok }
function Get-Mark { (Get-SessionLog).Count }
function Show-Since([int]$Mark) {
    @((Get-SessionLog) | Select-Object -Skip $Mark | Where-Object { $_ -match 'Traps: |TACTICS ' }) | ForEach-Object { Write-Host "     $_" }
}
# The door shut, with a fresh trap on it that the suspects know of.
function Reset-Trap {
    [void](Send-Stage "door id=$door who=player action=close")
    Start-Sleep -Milliseconds 800
    [void](Send-Stage "trap id=$door do=set")
    return Wait-Trap { param($t) $t.knows -eq '1' } 4
}

try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/OwnTraps' = 1; 'Features/AiDoorPull' = 1; 'Features/SurpriseSurrender' = 0 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $all = @(Get-Characters | Where-Object { $_.down -eq '0' })
    $officers = @($all | Where-Object { $_.role -eq 'swat' } | ForEach-Object { $_.id })
    $suspects = @($all | Where-Object { $_.role -eq 'suspect' } | ForEach-Object { $_.id })
    Assert-That ($suspects.Count -ge 1) "a suspect to do it ($($suspects.Count))"
    $one = $suspects[0]
    [void](Send-Stage "park keep=$one")
    Start-Sleep -Seconds 2

    # A single, shut, unlocked door with no trap, and floor on either side of it.
    $door = -1
    foreach ($line in @((Send-Stage 'doors near=player range=1000000').Items)) {
        $d = ConvertFrom-StageText $line
        if ($d.open -ne '0' -or $d.locked -ne '0' -or $d.broken -ne '0' -or [int]$d.pair -ge 0) { continue }
        $door = [int]$d.id
        if ((Get-Trap).there -eq '0' -and (Set-At $one 1 250) -and (Set-At $one -1 250) -and (Set-At $one 1 100) -and
            (Set-At $one -1 100) -and (Send-Stage "trap id=$door do=set" -AllowFail).Ok) { break }
        $door = -1
    }
    if ($door -lt 0) { throw 'no door here to put a trap on' }
    Write-Host "     door $door"
    foreach ($id in $officers) { [void](Send-Stage "atdoor who=$id id=$door side=1 dist=1500" -AllowFail) }
    [void](Set-At 'player' 1 700)

    Write-Host '---- 1. they know'
    $trap = Wait-Trap { param($t) $t.knows -eq '1' } 4
    Assert-That ($trap.status -eq '0' -and $trap.knows -eq '1') 'the suspects know of a trap put on a door'
    Assert-That ($trap.swat -eq '0') 'and the police do not'

    Write-Host '---- 2. kept from it'
    foreach ($side in 1, -1) {
        foreach ($action in 'push', 'pull', 'kick') {
            [void](Set-At $one $side 90); Start-Sleep -Milliseconds 300
            $mark = Get-Mark
            if ($action -eq 'pull') { [void](Send-Stage "pull who=$one id=$door ajar=0" -AllowFail) }
            else { [void](Send-Stage "door who=$one id=$door action=$action") }
            Start-Sleep -Milliseconds 1500
            $trap = Get-Trap
            Assert-That ($trap.status -eq '0' -and $trap.open -eq '0' -and $trap.broken -eq '0') `
                "side $side`: a suspect's $action leaves the door shut and the trap live (status $($trap.status), open $($trap.open))"
            if ($trap.status -ne '0' -or $trap.open -ne '0') { Show-Since $mark; [void](Reset-Trap) }
        }
    }

    Write-Host '---- 3. through it'
    foreach ($side in 1, -1) {
        [void](Reset-Trap)
        [void](Set-At $one $side 250); Start-Sleep -Milliseconds 500
        $from = Get-Trap $one
        $mark = Get-Mark
        $sent = Send-Stage "trap id=$door who=$one do=through" -AllowFail
        Assert-That $sent.Ok "from the $(if ($from.side -eq '1') { "trap's own" } else { 'far' }) side they set off ($($sent.Message))"
        $trap = Wait-Trap { param($t) $t.status -ne '0' } 30
        Assert-That ($trap.status -eq '2') "they take it off (status $($trap.status): 1 went off, 2 taken off)"
        $trap = Wait-Trap { param($t) $t.open -eq '1' } 8
        Assert-That ($trap.open -eq '1') 'and open the door'
        Start-Sleep -Seconds 4
        $now = Get-Trap $one
        Assert-That ($now.side -ne $from.side) 'and are through it'
        Show-Since $mark
    }

    Write-Host '---- 4. in the wire'
    [void](Reset-Trap)
    # Open, from the side that does not pull the wire: whichever of the two leaves it live.
    [void](Set-At $one 1 400)
    $live = $false
    foreach ($side in 1, -1) {
        [void](Set-At 'player' $side 120)
        [void](Send-Stage "door who=player id=$door action=open"); Start-Sleep -Milliseconds 800
        $trap = Get-Trap
        if ($trap.status -eq '0' -and $trap.open -eq '1') { $live = $true; [void](Set-At 'player' $side 700); break }
        [void](Reset-Trap)
    }
    Assert-That $live 'a door can stand open with its trap live'
    if ($live) {
        $mark = Get-Mark
        foreach ($at in 40, 20, 0, -20, -40) {
            [void](Send-Stage "atdoor who=$one id=$door side=1 dist=$at" -AllowFail); Start-Sleep -Milliseconds 400
        }
        $trap = Get-Trap
        Show-Since $mark
        Assert-That ($trap.status -eq '0') "a suspect passing over the wire does not set it off (status $($trap.status))"
        [void](Set-At $one 1 400)
    }

    Write-Host '---- 5. and you do'
    $went = $false
    foreach ($side in 1, -1) {
        [void](Reset-Trap)
        [void](Set-At 'player' $side 120)
        [void](Send-Stage "door who=player id=$door action=open")
        $trap = Wait-Trap { param($t) $t.status -eq '1' } 2
        $went = $went -or $trap.status -eq '1'
    }
    Assert-That $went 'opened by the player, it goes off'
}
catch { Assert-That $false "stopped: $_ (line $($_.InvocationInfo.ScriptLineNumber))" }
finally {
    try { if (Test-GameAlive) { [void](Save-SessionLog $out) } } catch { Write-Host "log not kept: $_" }
    Stop-GameTest
}
if ($failures.Count) { Write-Host "$($failures.Count) failed; log in $out"; exit 1 }
Write-Host "all passed; log in $out"
