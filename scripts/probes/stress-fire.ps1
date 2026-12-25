# What a trained suspect does in the eight seconds after being given a shot at 25 m, calm
# against badly stressed: whether they see the player, what the game has them doing, whether
# they move or get down, and how many rounds leave. Four suspects in turn, everyone else parked.
# Saves the game's log with decisions traced. About four minutes; reports, passes no verdict.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path (Split-Path -Parent $PSScriptRoot) 'tests\lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\stress-fire-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/ShotLog' = 1; 'Debug/Trace' = 1; 'Features/SurpriseSurrender' = 0
        'Features/Placement' = 0; 'Features/Search' = 0; 'Features/FireDiscipline' = 1 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $suspects = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
            Select-Object -First 4)
    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    foreach ($s in $suspects) {
        [void](Send-Stage "arm who=$($s.id) weapon=Secondary_G19_V2 folder=revised" -AllowFail)
        Set-IniValue -Path (Get-TestPaths).Ini -Section 'Skills' -Key $s.archetype -Value 'Trained'
    }
    Start-Sleep -Seconds 3
    # Once: whoever is parked is gone from the stage for good.
    [void](Send-Stage "park keep=$(($suspects | ForEach-Object { $_.id }) -join ',')")
    $turn = 0; $seed = 40
    foreach ($s in $suspects) {
        $turn++
        $id = [int]$s.id
        $order = if ($turn % 2) { 0.0, 0.95 } else { 0.95, 0.0 }
        foreach ($stress in $order) {
            [void](Send-Stage "set who=$id stress=$stress")
            [void](Send-Stage "refill who=$id" -AllowFail)
            $seed++
            $placed = Send-Stage "place shooter=$id target=player dist=2500 tol=0.15 covermin=0.9 seed=$seed" -AllowFail -Seconds 120
            if (-not $placed.Ok) { Write-Host "suspect $id stress $stress : not placed ($($placed.Message))"; continue }
            $first = $null; $start = $null
            foreach ($second in 1..8) {
                Start-Sleep -Seconds 1
                $b = Send-Stage "beliefs who=$id about=player" -AllowFail
                if (-not $b.Ok) { Write-Host "suspect $id stress $stress second $second : $($b.Message)"; continue }
                $now = ConvertFrom-StageText $b.Message
                $st = ConvertFrom-StageText (Send-Stage "status who=$id" -AllowFail).Message
                $at = @($now.pos -split ',' | ForEach-Object { [double]$_ })
                if ($null -eq $first) { $first = $at; $start = [int]$now.fired }
                $moved = [math]::Sqrt([math]::Pow($at[0] - $first[0], 2) + [math]::Pow($at[1] - $first[1], 2))
                Write-Host ('suspect {0} stress {1:0.00} second {2}: sees={3} fired={4} moved={5:0} crouch={6} tall={7} doing={8}' -f
                    $id, $stress, $second, $now.canSee, ([int]$now.fired - $start), $moved, $st.crouch, $st.tall, $now.activity)
            }
        }
    }
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host "log: $out"
