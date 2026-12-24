# Are the predicted odds of a hit the hit rates the game produces?
#
#   accuracy.ps1                     stage fights in game, then compare (exit 1 on disagreement)
#   accuracy.ps1 -Plan smoke         two short scenarios: does the machinery work
#   accuracy.ps1 -Plan moving        one walking shooter for each kind of weapon at 10 m
#   accuracy.ps1 -Analyze a.log,b.log   compare saved logs again, without the game
#
# Each scenario puts one armed suspect and the player (god mode) at a chosen range with a
# chosen share of the player in view, with either of them strafing or crouched and the
# shooter's stress fixed, and records every round ([Debug] ShotLog).
param(
    [ValidateSet('full', 'smoke', 'moving')]
    [string]$Plan = 'full',
    [string[]]$Analyze,
    [string]$Out,
    [int]$MinRounds = -1,
    [switch]$TraceLog,
    [string]$Only            # run only the scenarios whose name matches
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$analyzer = Join-Path $PSScriptRoot 'lib\shotlog.py'
if ($MinRounds -lt 0) { $MinRounds = if ($Plan -eq 'smoke') { 10 } else { 500 } }

if ($Analyze) {
    python $analyzer @Analyze --assert --min-rounds $MinRounds
    exit $LASTEXITCODE
}

Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force

# dist in cm; cover = share of the player in view (checked with a few traces when the spot is
# chosen; the record has the real one); move: who strafes.
function New-Scenario {
    param($Name, $Weapon, $Dist, $Cover = 'whole', $Move = 'none', $Crouch = 'none', $Stress = -1,
          $Rounds = 30, $Folder = 'revised', $Seconds = 75)
    $range = switch ($Cover) { 'whole' { @(0.9, 1.01) } 'partly' { @(0.45, 0.8) } 'little' { @(0.08, 0.4) } }
    @{ name = $Name; weapon = $Weapon; folder = $Folder; dist = $Dist; cover = $range; move = $Move
       crouch = $Crouch; stress = $Stress; rounds = $Rounds; seconds = $Seconds }
}

$scenarios = if ($Plan -eq 'moving') {
    # Pistol, PDW, submachine gun, shotgun, rifle, battle rifle, machine gun, on the move.
    @(
        (New-Scenario 'move-pistol'  'Secondary_G19_V2' 1000 -Move shooter -Rounds 90 -Seconds 150),
        (New-Scenario 'move-pdw'     'Primary_P90' 1000 -Move shooter -Rounds 90 -Seconds 150),
        (New-Scenario 'move-smg'     'Primary_MP5A3' 1000 -Move shooter -Rounds 90 -Seconds 150),
        (New-Scenario 'move-shotgun' 'Primary_870mcs' 1000 -Move shooter -Rounds 40 -Seconds 150),
        (New-Scenario 'move-rifle'   'Primary_M4A1' 1000 -Move shooter -Rounds 90 -Seconds 150),
        (New-Scenario 'move-br'      'Primary_G3A3' 1000 -Move shooter -Rounds 90 -Seconds 150),
        (New-Scenario 'move-lmg'     'Primary_M249' 1000 -Folder suspect -Move shooter -Rounds 90 -Seconds 150)
    )
}
elseif ($Plan -eq 'smoke') {
    @(
        (New-Scenario 'rifle-8' 'Primary_M4A1' 800 -Rounds 20),
        (New-Scenario 'pistol-14' 'Secondary_G19_V2' 1400 -Rounds 20)
    )
}
else {
    @(
        (New-Scenario 'rifle-4'        'Primary_M4A1' 400),
        (New-Scenario 'rifle-14'       'Primary_M4A1' 1400 -Rounds 40),
        (New-Scenario 'rifle-25'       'Primary_M4A1' 2500 -Rounds 40),
        (New-Scenario 'rifle-14-part'  'Primary_M4A1' 1400 -Cover partly),
        (New-Scenario 'rifle-8-little' 'Primary_M4A1' 800 -Cover little),
        (New-Scenario 'rifle-14-tmove' 'Primary_M4A1' 1400 -Move target),
        (New-Scenario 'rifle-8-smove'  'Primary_M4A1' 800 -Move shooter),
        (New-Scenario 'ak-18'          'Primary_AK103' 1800 -Stress 0),
        (New-Scenario 'ak-18-stress'   'Primary_AK103' 1800 -Stress 0.9),
        (New-Scenario 'ak-10-tcrouch'  'Primary_AK103' 1000 -Crouch target),
        (New-Scenario 'ak-10-scrouch'  'Primary_AK103' 1000 -Crouch shooter),
        (New-Scenario 'smg-5'          'Primary_MP5A3' 500 -Stress 0),
        (New-Scenario 'smg-12'         'Primary_MP5A3' 1200),
        (New-Scenario 'smg-12-smove'   'Primary_MP5A3' 1200 -Move shooter),
        (New-Scenario 'smg-20'         'Primary_MP5A3' 2000),
        (New-Scenario 'pistol-5'       'Secondary_G19_V2' 500),
        (New-Scenario 'pistol-14'      'Secondary_G19_V2' 1400),
        (New-Scenario 'pistol-10-part' 'Secondary_G19_V2' 1000 -Cover partly),
        (New-Scenario 'pistol-8-tmove' 'Secondary_G19_V2' 800 -Move target),
        (New-Scenario 'akm-10'         'Primary_AKM' 1000 -Folder suspect -Rounds 40),
        (New-Scenario 'akm-18'         'Primary_AKM' 1800 -Folder suspect -Rounds 40),
        (New-Scenario 'lmg-10'         'Primary_M249' 1000 -Folder suspect -Rounds 40),
        (New-Scenario 'lmg-22'         'Primary_M249' 2200 -Folder suspect -Rounds 40),
        (New-Scenario 'br-22-part'     'Primary_G3A3' 2200 -Cover partly),
        (New-Scenario 'shotgun-6'      'Primary_870mcs' 600),
        (New-Scenario 'shotgun-14'     'Primary_870mcs' 1400),
        (New-Scenario 'rifle-18-both'  'Primary_M4A1' 1800 -Move both)
    )
}
if ($Only) { $scenarios = @($scenarios | Where-Object { $_.name -match $Only }) }

if (-not $Out) { $Out = Join-Path $repo ('out\tests\accuracy-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }

# Shot records written since the last call (the stage commands read the log too, so this
# keeps its own place in what has been read).
$script:scanned = 0
function Measure-NewRounds {
    $lines = Get-SessionLog
    $new = 0
    for ($i = $script:scanned; $i -lt $lines.Count; $i++) { if ($lines[$i] -match 'shot-record ') { $new++ } }
    $script:scanned = $lines.Count
    return $new
}

function Invoke-Scenario {
    param($s, [int]$Shooter, [int]$Seed)
    $armed = Send-Stage "arm who=$Shooter weapon=$($s.weapon) folder=$($s.folder)" -AllowFail
    if (-not $armed.Ok) { Write-Host "$($s.name): skipped, $($armed.Message)"; return 0 }
    [void](Send-Stage "set who=$Shooter stress=$($s.stress)")
    $player = if ($s.move -in 'target', 'both') { 'strafe' } else { 'none' }
    $ai = if ($s.move -in 'shooter', 'both') { 'strafe' } else { 'none' }
    [void](Send-Stage "motion who=player mode=$player period=1.2")
    [void](Send-Stage "motion who=$Shooter mode=$ai period=1.4")
    $tcrouch = [int]($s.crouch -eq 'target')
    $scrouch = [int]($s.crouch -eq 'shooter')

    [void](Measure-NewRounds)  # what was fired while setting up is not this scenario's
    $rounds = 0
    $places = 0
    $until = (Get-Date).AddSeconds($s.seconds)
    while ($rounds -lt $s.rounds -and (Get-Date) -lt $until) {
        $places++
        $placed = Send-Stage ("place shooter=$Shooter target=player dist=$($s.dist) tol=0.12 covermin=$($s.cover[0]) " +
            "covermax=$($s.cover[1]) tcrouch=$tcrouch scrouch=$scrouch seed=$($Seed * 100 + $places)") -AllowFail
        if (-not $placed.Ok) { Write-Host "$($s.name): $($placed.Message)"; break }
        [void](Send-Stage "refill who=$Shooter" -AllowFail)
        # Stay at this spot while rounds keep coming.
        $quiet = (Get-Date).AddSeconds(7)
        $spot = (Get-Date).AddSeconds(12)
        while ($rounds -lt $s.rounds -and (Get-Date) -lt $quiet -and (Get-Date) -lt $spot) {
            Start-Sleep -Milliseconds 500
            $new = Measure-NewRounds
            if ($new) { $rounds += $new; $quiet = (Get-Date).AddSeconds(4) }
            if (-not (Test-GameAlive)) { throw 'The game exited.' }
        }
    }
    Write-Host "$($s.name): $rounds rounds from $places spots"
    return $rounds
}

$total = 0
$saved = $null
try {
    $settings = @{
        'Debug/ShotLog'              = 1
        'Debug/Trace'                = [int][bool]$TraceLog
        'Features/SurpriseSurrender' = 0
        'Features/Placement'         = 0
        'Features/Search'            = 0
        'Features/FireDiscipline'    = 0   # long shots are samples too
    }
    Start-GameTest -Settings $settings
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    if ($suspects.Count -lt 1) { throw 'No armed suspect in this mission.' }
    Write-Host "$($characters.Count) characters, $($suspects.Count) armed suspects"
    $pool = @($suspects | Select-Object -First 4 | ForEach-Object { [int]$_.id })
    [void](Send-Stage "park keep=$($pool -join ',')")
    [void](Send-Stage 'navsample count=450 radius=7000' -Seconds 120)

    $current = 0
    $seed = 1
    foreach ($s in $scenarios) {
        $got = Invoke-Scenario $s $pool[$current] $seed
        # A shooter that will not shoot (or has gone) is swapped for the next.
        if ($got -lt 5 -and $pool.Count -gt 1) {
            $current = ($current + 1) % $pool.Count
            $seed++
            $got += Invoke-Scenario $s $pool[$current] $seed
        }
        $total += $got
        $seed++
    }
    # The same with a target that can be hurt, to check the outcome signal without god
    # mode. Last: it usually dies.
    [void](Send-Stage 'god on=0')
    $total += Invoke-Scenario (New-Scenario 'mortal-6' 'Secondary_G19_V2' 600 -Rounds 8 -Seconds 20) $pool[$current] $seed
    $saved = Save-SessionLog $Out
}
finally {
    if (-not $saved) { try { $saved = Save-SessionLog $Out } catch { Write-Host "log not saved: $_" } }
    Stop-GameTest
}

Write-Host "$total rounds; log in $saved"
python $analyzer $saved --assert --min-rounds $MinRounds --json (Join-Path $Out 'records.jsonl') |
    Tee-Object -Variable table
$code = $LASTEXITCODE
# The AKM shoots with NeoAI's recoil, not the game's weak one.
if ($Plan -eq 'full' -and (-not $Only -or 'akm-10' -match $Only)) {
    $akm = 'taken from NeoAI\.ini: .*first pitch 2\.90.*first shot x1\.00, ads x1\.20'
    if (Select-String -LiteralPath $saved -Pattern $akm -Quiet) { Write-Host 'ok    the AKM has its replaced recoil' }
    else { Write-Host 'FAIL  the AKM did not get its replaced recoil'; $code = 1 }
}
Set-Content -LiteralPath (Join-Path $Out 'table.txt') -Value $table -Encoding utf8
exit $code
