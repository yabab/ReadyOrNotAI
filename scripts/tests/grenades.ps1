# Who gets a grenade. With the chance forced to 1, every suspect from a roster entry named in
# [Grenades] carries one, and nobody else is handed any.
#
#   grenades.ps1                          A New America, 3 Letter Triad, Neon Tomb, Relapse
#   grenades.ps1 -Map RoN_Bank_BarricadedSuspects_Core
param(
    [string[]]$Map = @('RoN_Tower_BarricadedSuspects_Core', 'RoN_Island_BarricadedSuspects_Core',
        'RoN_Club_BarricadedSuspects_Core', 'RoN_Hospital_BarricadedSuspects_Core?game=coop')  # else no AI there
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$ini = Get-Content -LiteralPath (Join-Path $repo 'mod\NeoAI.ini')
$listed = @((@($ini -match '^Who=')[0] -replace '^Who=', '') -split ',' | ForEach-Object { $_.Trim() })

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

foreach ($mission in $Map) {
    Write-Host "---- $mission"
    try {
        Start-GameTest -Settings @{ 'Features/Throwables' = 1; 'Grenades/Chance' = 1 }
        Open-Mission $mission
        [void](Send-Stage 'god on=1')
        Start-Sleep -Seconds 5
        $suspects = @(Get-Characters | Where-Object { $_.role -eq 'suspect' -and $_.down -eq '0' })
        $given = @(Get-SessionLog) -match '\] grenades: \S+ \(\S+\) carries '
        $givenRows = @($given | ForEach-Object { if ($_ -match 'grenades: \S+ \((\S+)\) carries') { $Matches[1] } })

        $due = @($suspects | Where-Object { $_.row -ne '-' -and -not @($_.row -split ',' | Where-Object { $listed -notcontains $_ }) })
        # One of them may have been given a launcher instead: it is one or the other.
        $without = @($due | Where-Object { $_.armed -eq '1' -and $_.carries -notmatch 'Grenade|Launcher' })
        $wrong = @($givenRows | Where-Object { $listed -notcontains $_ })
        Write-Host ("info {0} suspects; {1} from listed entries; {2} handed a grenade by NeoAI" -f
            $suspects.Count, $due.Count, $given.Count)
        $suspects | Group-Object row | ForEach-Object {
            $with = @($_.Group | Where-Object { $_.carries -match 'Grenade' }).Count
            Write-Host "     $($_.Name): $($_.Count), $with with a grenade" }

        Assert-That ($due.Count -gt 0) "the mission has suspects from listed entries ($($due.Count))"
        Assert-That ($without.Count -eq 0) "each of them who is armed has a grenade ($($without.Count) without)"
        Assert-That ($wrong.Count -eq 0) "nobody else was given one ($($wrong.Count))"
        $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception|cannot give')
        Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
        $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
    }
    finally {
        $out = Join-Path $repo ('out\tests\grenades-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
        try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
        Stop-GameTest
    }
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
