# Are the model's body shapes the shapes a bullet meets?
#
#   silhouette.ps1                        scan staged targets in game, then compare
#   silhouette.ps1 -Analyze a.log,b.log   compare saved logs again, without the game
#
# The player (and some suspects, as SWAT would see them) are placed at several ranges,
# standing and crouched, facing, side on and away, whole and partly hidden; each time a grid
# of bullet-equivalent traces over them is compared with the model's rectangles. Exit 1 when
# the chance of a hit computed from the two differs beyond lib\silhouette.py's limits.
param(
    [string[]]$Analyze,
    [string]$Out,
    [int]$Seeds = 4
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$analyzer = Join-Path $PSScriptRoot 'lib\silhouette.py'
$ini = Join-Path $repo 'mod\NeoAI.ini'

if ($Analyze) {
    python $analyzer @Analyze --assert --ini $ini
    exit $LASTEXITCODE
}

Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
if (-not $Out) { $Out = Join-Path $repo ('out\tests\silhouette-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }

# share of the body in view, checked with a few traces when the spot is chosen
$covers = @{ whole = @(0.9, 1.01); partly = @(0.45, 0.8); little = @(0.08, 0.4) }
$seed = 1
$taken = 0
$saved = $null

function Invoke-Scan {
    param([int]$Shooter, [string]$Target, [int]$Dist, [string]$Cover, [int]$Crouch, [int]$Turn)
    $range = $covers[$Cover]
    $script:seed++
    $placed = Send-Stage ("place shooter=$Shooter target=$Target dist=$Dist tol=0.15 covermin=$($range[0]) " +
        "covermax=$($range[1]) tcrouch=$Crouch turn=$Turn seed=$script:seed") -AllowFail
    if (-not $placed.Ok) { Write-Host "no spot: $Target $Dist $Cover crouch=$Crouch"; return }
    Start-Sleep -Milliseconds 1500  # the pose settles
    $scan = Send-Stage "scan shooter=$Shooter target=$Target step=3" -AllowFail
    if ($scan.Ok) { $script:taken++ }
}

try {
    Start-GameTest -Settings @{
        'Features/SurpriseSurrender' = 0
        'Features/Placement'         = 0
        'Features/Search'            = 0
        'Features/Lean'              = 0
    }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    if ($suspects.Count -lt 3) { throw 'Not enough armed suspects in this mission.' }
    $pool = @($suspects | Select-Object -First 3 | ForEach-Object { [int]$_.id })
    [void](Send-Stage "park keep=$($pool -join ',')")
    [void](Send-Stage 'navsample count=450 radius=7000' -Seconds 120)

    foreach ($round in 1..$Seeds) {
        foreach ($dist in 500, 1000, 1800) {
            foreach ($cover in 'whole', 'partly', 'little') {
                foreach ($crouch in 0, 1) {
                    $turn = (0, 0, 90, 180)[($round + $dist / 100 + $crouch) % 4]
                    Invoke-Scan -Shooter $pool[0] -Target 'player' -Dist $dist -Cover $cover -Crouch $crouch -Turn $turn
                }
            }
        }
        # Suspects as targets, seen by another: what SWAT shoot at.
        foreach ($dist in 600, 1400) {
            foreach ($cover in 'whole', 'partly') {
                foreach ($crouch in 0, 1) {
                    Invoke-Scan -Shooter $pool[0] -Target "$($pool[$round % 2 + 1])" -Dist $dist -Cover $cover `
                        -Crouch $crouch -Turn (($round % 2) * 90)
                }
            }
        }
    }
    Write-Host "$taken scans"
    $saved = Save-SessionLog $Out
}
finally {
    if (-not $saved) { try { $saved = Save-SessionLog $Out } catch { Write-Host "log not saved: $_" } }
    Stop-GameTest
}

python $analyzer $saved --assert --ini $ini --min-scans 30 --save (Join-Path $Out 'scans.jsonl') |
    Tee-Object -Variable table
$code = $LASTEXITCODE
Set-Content -LiteralPath (Join-Path $Out 'table.txt') -Value $table -Encoding utf8
exit $code
