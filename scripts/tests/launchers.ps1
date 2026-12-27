# Grenade launchers for soldiers ([Launchers]). With the chance forced to 1 and grenades off,
# each mission gives one soldier (Max) a launcher and a pistol, takes their long guns, and
# that soldier can fire it.
#
#   launchers.ps1                          A New America and 3 Letter Triad
#   launchers.ps1 -Map RoN_Bank_BarricadedSuspects_Core
param(
    [string[]]$Map = @('RoN_Tower_BarricadedSuspects_Core', 'RoN_Island_BarricadedSuspects_Core')
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$ini = Get-Content -LiteralPath (Join-Path $repo 'mod\NeoAI.ini')
# The list under [Launchers]: the second Who= of the file.
$listed = @((@($ini -match '^Who=')[1] -replace '^Who=', '') -split ',' | ForEach-Object { $_.Trim() })

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

foreach ($mission in $Map) {
    Write-Host "---- $mission"
    try {
        Start-GameTest -Settings @{ 'Debug/Trace' = 1; 'Features/Throwables' = 1; 'Launchers/Chance' = 1
            'Grenades/Chance' = 0 }
        Open-Mission $mission
        [void](Send-Stage 'god on=1')
        Start-Sleep -Seconds 5

        $given = @(@(Get-SessionLog) -match '\] launchers: ')
        $given | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
        $pattern = 'launchers: (\S+) \((\S+)\) carries (\S+) with (\S+) to fall back on, long guns taken (\d+) of (\d+)'
        $lines = @($given | Where-Object { $_ -match $pattern })
        Assert-That ($lines.Count -eq 1) "one soldier is given a launcher ($($lines.Count))"
        if ($lines.Count -lt 1) { continue }
        [void]($lines[0] -match $pattern)
        $name = $Matches[1]; $row = $Matches[2]; $taken = [int]$Matches[5]; $had = [int]$Matches[6]
        Assert-That (-not @($row -split ',' | Where-Object { $listed -notcontains $_ })) "a listed soldier ($row)"
        Assert-That ($taken -eq $had -and $had -ge 1) "the long guns give way ($taken of $had)"

        $holders = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.carries -match 'Launcher' })
        Assert-That ($holders.Count -eq 1) "one suspect carries a launcher ($($holders.Count))"
        if ($holders.Count -lt 1) { continue }
        $who = $holders[0].id
        Write-Host "info $name holds $($holders[0].weapon); carries $($holders[0].carries)"
        Assert-That ($holders[0].armed -eq '1' -and $holders[0].weapon -notmatch 'Launcher') 'with a sidearm in hand'

        # Fired as in a fight, from some rooms off and out of their sight: at the far end of the
        # mission they are not posed, and the game never brings the gun round to fire.
        [void](Send-Stage "pose who=$who")
        $hidden = Send-Stage "hide who=player from=$who min=900 max=3000" -AllowFail
        Write-Host "info the player waits out of their sight ($($hidden.Message))"
        Start-Sleep -Seconds 2
        # Some of them have flashbangs of their own, which they would throw before this.
        $shot = Send-Stage "throwat who=$who at=player with=launcher" -AllowFail
        Assert-That $shot.Ok "they can be told to fire it ($($shot.Message))"
        Start-Sleep -Seconds 12
        $log = @(Get-SessionLog)
        $log -match 'TACTICS .*(fires a launcher|the launcher fired|does not get it away)|went off at' |
            Select-Object -First 6 | ForEach-Object { Write-Host "     $($_ -replace '^.*?\] ', '')" }
        # The round itself: a suspect whom their own flashbang catches is never noted as done.
        Assert-That (@($log -match 'TACTICS .*the launcher fired|through cover .*: aimed, 1 of 1 rounds').Count -ge 1) 'the launcher fires'
        Assert-That (@($log -match 'TACTICS .*does not get it away').Count -eq 0) 'and nothing stops it'
        $after = @(Get-Characters | Where-Object { $_.id -eq $who })
        Write-Host "info afterwards they hold $($after[0].weapon)"
        Assert-That ($after[0].weapon -notmatch 'Launcher') 'the sidearm comes back up'
    }
    finally {
        $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception|cannot give')
        Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
        $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
        $out = Join-Path $repo ('out\tests\launchers-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
        try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
        Stop-GameTest
    }
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
