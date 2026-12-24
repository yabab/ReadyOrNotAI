# What one [Features] switch costs a frame: the same mission played twice by the game's own
# AI (SWAT told to search and secure, the player out of harm and doing nothing), the switch
# off and then on. Prints NeoAI's own "cost over" lines for both. The two missions are not
# the same fight, so read it as a size, not as a difference of a few hundredths.
#
#   measure-cost.ps1                        [Features] Senses, two minutes each
#   measure-cost.ps1 -Feature Placement -Seconds 300
param(
    [string]$Feature = 'Senses',
    [int]$Seconds = 120
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'tests\lib\GameTest.psm1') -Force

foreach ($on in 0, 1) {
    try {
        Start-GameTest -Settings @{ "Features/$Feature" = $on }
        Open-Mission
        [void](Send-Stage 'god on=1')
        $target = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' })[0].id
        [void](Send-Stage "order kind=search target=$target")
        Start-Sleep -Seconds $Seconds
        $log = Get-SessionLog
        $lines = @($log | Where-Object { $_ -match 'cost over \d+ frames' })
        Write-Host "[Features] $Feature=$on"
        # The first two windows are the menu and the level coming in.
        $lines | Select-Object -Skip 2 | ForEach-Object { Write-Host "  $($_ -replace '^\[[ \d.]+\] ')" }
    }
    finally {
        Stop-GameTest
    }
}
