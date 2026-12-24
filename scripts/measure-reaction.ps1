# How fast AI who see the player act on it, with a [Features] switch on and off: each armed
# suspect in turn has the player appear in front of them, once, the switch alternating. Over
# -Missions missions, so that each setting gets a couple of dozen. Suspects hesitate, give
# up or take cover by the game's own dice, so only counts over many mean anything.
#
#   measure-reaction.ps1                       [Features] Senses, two missions, about 8 min
#   measure-reaction.ps1 -Feature Placement -Missions 3
param(
    [string]$Feature = 'Senses',
    [int]$Missions = 2,
    [double]$Seconds = 6.0
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'tests\lib\GameTest.psm1') -Force

function Get-Median([double[]]$Values) {
    if (-not $Values) { return -1 }
    $sorted = @($Values | Sort-Object)
    $sorted[[int][math]::Floor(($sorted.Count - 1) / 2)]
}

$trials = [System.Collections.Generic.List[object]]::new()
try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0
        'Features/Search' = 0 }
    foreach ($mission in 1..$Missions) {
        if ($mission -gt 1) {
            [void](Send-Stage 'open map=MainMenu_V2')
            Start-Sleep -Seconds 40
        }
        Open-Mission
        [void](Send-Stage 'god on=1')
        $pool = [System.Collections.Generic.List[int]]@(Get-Characters |
                Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' } |
                ForEach-Object { [int]$_.id })
        [void](Send-Stage "park keep=$($pool -join ',')")
        [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
        $n = 0
        foreach ($id in @($pool)) {
            $on = ($n++ + $mission) % 2
            Set-IniValue -Path (Get-TestPaths).Ini -Section 'Features' -Key $Feature -Value $on
            Start-Sleep -Seconds 2.5
            $placed = Send-Stage "place shooter=$id target=player dist=700 covermin=0.95 seed=$n apart=1" -AllowFail -Seconds 120
            if ($placed.Ok) {
                $at = (ConvertFrom-StageText $placed.Message).at
                Start-Sleep -Seconds 2
                $reacted = Send-Stage "react who=$id target=player at=$at timeout=$Seconds" -Seconds 30 -AllowFail
                if ($reacted.Ok) {
                    $r = ConvertFrom-StageText $reacted.Message
                    $trials.Add([pscustomobject]@{ on = $on; tracked = [double]$r.tracked; fired = [double]$r.fired
                            gaveUp = [int]($r.compliant -eq '1') })
                    Write-Host "  mission $mission $Feature=$on suspect ${id}: tracked $($r.tracked) fired $($r.fired)"
                }
            }
            [void]$pool.Remove($id)
            [void](Send-Stage "park keep=$(if ($pool.Count) { $pool -join ',' } else { '0' })")
        }
    }
}
finally {
    Stop-GameTest
}

foreach ($on in 1, 0) {
    $these = @($trials | Where-Object { $_.on -eq $on })
    $tracked = @($these | Where-Object { $_.tracked -ge 0 } | ForEach-Object { $_.tracked })
    $fired = @($these | Where-Object { $_.fired -ge 0 } | ForEach-Object { $_.fired })
    Write-Host ("$Feature=${on}: $($these.Count) appearances; tracked $($tracked.Count), median $(Get-Median $tracked) s; " +
        "fired within $Seconds s $($fired.Count), median $(Get-Median $fired) s; " +
        "gave up $(@($these | Where-Object { $_.gaveUp }).Count)")
}
