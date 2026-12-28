# Can a suspect and an officer with shotguns run out ([Features] OfficerAmmo)? Each in turn must
# use up every shell carried, never gain one, and stay empty; neither can go down or give up.
#   1. a suspect fires at the player;
#   2. an officer fires at a suspect, their pistol empty so that they stay with the shotgun.
# Everyone in it is in god mode.
# Stops with a failure when a side fires nothing for half a minute. Exit 1 on any failure.
#
#   shotguns.ps1
#   shotguns.ps1 -Map RoN_Coyote_BarricadedSuspects_Core
param([string]$Map = '')
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The shells of $Id's shotgun; nothing when they no longer have one.
function Get-Gun([int]$Id, [string]$With = '') {
    $reply = Send-Stage "gun who=$Id $With" -AllowFail
    if (-not $reply.Ok) { return $null }
    $g = ConvertFrom-StageText $reply.Message
    $spare = 0
    foreach ($n in ($g.slots -split ',')) { if ($n -ne '-') { $spare += [int]$n } }
    [pscustomobject]@{ gun = $g.gun; loaded = [int]$g.shells; spare = $spare; total = [int]$g.shells + $spare
        reloading = $g.reloading; fired = [int]$g.fired }
}

# Neither falls nor gives up while being measured.
function Set-Tough([int]$Id) {
    [void](Send-Stage "god on=1 who=$Id")
    [void](Send-Stage "set who=$Id nerve=1 morale=1")
}

function Set-Apart([int]$Shooter, [string]$Target, [int]$Seed) {
    $reply = Send-Stage "place shooter=$Shooter target=$Target dist=600 tol=0.3 covermin=0.9 seed=$Seed" -AllowFail -Seconds 120
    if (-not $reply.Ok) { Write-Host "     not placed: $($reply.Message)"; return $null }
    return ConvertFrom-StageText $reply.Message
}

# Watches $Id until the shotgun is empty, and ten seconds more. $Stalled is called after half a
# minute with no shell gone; it returns whether to go on.
function Watch-Gun([string]$Role, [int]$Id, [scriptblock]$Stalled) {
    $start = Get-Gun $Id 'nopistol=1'
    Write-Host ('info {0}: {1}, {2} in the gun + {3} carried = {4} shells' -f $Role, $start.gun, $start.loaded,
        $start.spare, $start.total)
    $last = $start; $gained = 0; $stalls = 0
    $began = Get-Date; $changed = $began; $emptySince = $null
    while (((Get-Date) - $began).TotalSeconds -lt 180) {
        Start-Sleep -Milliseconds 400
        $g = Get-Gun $Id
        if (-not $g) { Write-Host "     $Role no longer has the shotgun"; break }
        if ($g.loaded -ne $last.loaded -or $g.spare -ne $last.spare) {
            if ($g.total -gt $last.total) { $gained += $g.total - $last.total }
            $changed = Get-Date
            Write-Host ('     {0,4:0}s {1}: {2} in the gun, {3} carried' -f ($changed - $began).TotalSeconds, $Role,
                $g.loaded, $g.spare)
        }
        $last = $g
        if ($g.total -eq 0) {
            if (-not $emptySince) { $emptySince = Get-Date }
            elseif (((Get-Date) - $emptySince).TotalSeconds -ge 10) { break }
        }
        elseif (((Get-Date) - $changed).TotalSeconds -ge 30) {
            Write-Host "     $Role has fired nothing for 30 s"
            if (++$stalls -gt 4 -or -not (& $Stalled)) { break }
            $changed = Get-Date
        }
    }
    Write-Host ('info {0} at the end: {1} in the gun, {2} carried, {3} rounds seen leaving, reloading={4}' -f $Role,
        $last.loaded, $last.spare, ($last.fired - $start.fired), $last.reloading)
    Assert-That ($gained -eq 0) "$Role never gains a shell (gained $gained)"
    Assert-That ($last.total -eq 0 -and $null -ne $emptySince) "$Role runs out of all $($start.total) shells and stays out"
}

try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0; 'Features/OfficerAmmo' = 1; 'Features/Wounds' = 0 }
    if ($Map) { Open-Mission -Map $Map } else { Open-Mission }
    [void](Send-Stage 'god on=1')
    Start-Sleep -Seconds 3

    $characters = @(Get-Characters | Where-Object { $_.down -eq '0' })
    $officer = [int](@($characters | Where-Object { $_.role -eq 'swat' -and (Get-Gun $_.id) })[0].id)
    $armed = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' })
    $own = @($armed | Where-Object { Get-Gun $_.id })[0]
    $suspect = [int]$(if ($own) { $own.id } else { $armed[0].id })
    if (-not $officer) { throw 'No officer carries a shotgun.' }
    if (-not $own) {
        [void](Send-Stage "arm who=$suspect weapon=Primary_870mcs folder=revised")
        Write-Host 'info no suspect brought a shotgun: one given an 870'
    }
    $others = [System.Collections.Generic.Queue[int]]::new()
    $armed | Where-Object { [int]$_.id -ne $suspect } | Select-Object -First 6 | ForEach-Object { $others.Enqueue([int]$_.id) }

    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    [void](Send-Stage "park keep=$((@($officer, $suspect) + @($others)) -join ',')")
    [void](Send-Stage "hold who=$officer on=1")

    Write-Host '---- the suspect, firing at you'
    Set-Tough $suspect
    $script:seed = 1
    $face = {
        if (Set-Apart $suspect 'player' $script:seed) { [void](Send-Stage "face who=player at=$suspect") }
        $script:seed++
    }
    & $face
    Watch-Gun 'suspect' $suspect { & $face; $true }

    Write-Host '---- your officer, firing at a suspect in front of you'
    [void](Send-Stage "park keep=$((@($officer) + @($others)) -join ',')")
    Set-Tough $officer
    $script:target = $null
    # Another suspect for the officer to shoot at, with a rifle so that they stay a threat.
    $next = {
        if ($null -ne $script:target) { [void](Send-Stage "park keep=$((@($officer) + @($others)) -join ',')") }
        if ($others.Count -eq 0) { return $false }
        $script:target = $others.Dequeue()
        [void](Send-Stage "arm who=$($script:target) weapon=Primary_M4A1 folder=revised" -AllowFail)
        Set-Tough $script:target
        $spot = Set-Apart $officer "$($script:target)" (++$script:seed)
        if ($spot) {
            # You stand behind the officer and to one side, out of the line of fire.
            $a = @($spot.from -split ',' | ForEach-Object { [double]$_ })
            $b = @($spot.to -split ',' | ForEach-Object { [double]$_ })
            $x = $a[0] - $b[0]; $y = $a[1] - $b[1]; $length = [math]::Sqrt($x * $x + $y * $y)
            $seen = $false
            foreach ($side in 130, -130) {
                $at = '{0:0},{1:0},{2:0}' -f ($a[0] + ($x * 160 - $y * $side) / $length),
                    ($a[1] + ($y * 160 + $x * $side) / $length), ($a[2] + 90)
                if ((Send-Stage "teleport who=player pos=$at nav=1" -AllowFail).Ok) { $seen = $true; break }
            }
            if ($seen) { [void](Send-Stage "face who=player at=$($script:target)") }
        }
        return $true
    }
    [void](& $next)
    Watch-Gun 'officer' $officer $next
    $end = ConvertFrom-StageText (Send-Stage "state who=$($script:target)").Message
    Assert-That ($end.down -eq '0') "the officer's target is still standing"

    $lines = @(@(Get-SessionLog) -match '\] reload: ')
    Assert-That ($lines.Count -gt 0) "the officer's reloads went through the mod ($($lines.Count) lines)"
    $lines | Select-Object -Last 3 | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
}
finally {
    $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception')
    Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
    $out = Join-Path $repo ('out\tests\shotguns-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
    try { Write-Host "log: $(Save-SessionLog $out)" } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
