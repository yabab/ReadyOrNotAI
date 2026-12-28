# The game's breakable gates, on Greased Palms: they stop a body, and the game leaves them out
# of its walking map. While NeoAI is on they are in it:
#   - the way between two spots 150 cm apart, one each side of a shutter, goes round by a door;
#   - an officer ordered to cuff a civilian just behind the shutter, from outside, goes by the
#     door beside it, opening it if it is closed, not the long way round the building, and
#     the civilian is arrested;
#   - with the mod off the walking map is as the game has it, and on again it is not.
# Exit 1 on any failure. One launch, about four minutes.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The shutter stands at x=888, outside to the west of it.
$across = 'path from=861,6300,-890 to=1010,6300,-890'
function Get-WayAcross {
    $answer = Send-Stage $across
    if ($answer.Message -match 'found=1 partial=0 length=(\d+)') { return [int]$Matches[1] }
    return -1
}

$out = Join-Path $repo ('out\tests\gates-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    Start-GameTest -Settings @{ 'Debug/Trace' = 1 }
    Open-Mission 'RoN_Importer_BarricadedSuspects_Core'
    [void](Send-Stage 'god on=1')

    $length = Get-WayAcross
    Assert-That ($length -gt 1000) "the way across the shutter goes round ($length cm)"
    Assert-That ([bool](Wait-Log -Pattern 'Restrain jobs take closed doors by the rules of NavQuery_' -Seconds 5 -FromStart)) `
        'route rules that take a closed door are found'

    $officers = @()
    $civilian = $null
    foreach ($item in (Send-Stage 'list').Items) {
        if ($item -match '^id=(\d+) role=swat ') { $officers += $Matches[1] }
        elseif (-not $civilian -and $item -match '^id=(\d+) role=civilian ') { $civilian = $Matches[1] }
        # A gunfight on the way takes the officer off the job, so there is to be none.
        elseif ($item -match '^id=(\d+) role=suspect ') { [void](Send-Stage "surrender who=$($Matches[1])" -AllowFail) }
    }
    if ($officers.Count -ne 4 -or -not $civilian) { throw "found $($officers.Count) officers, civilian '$civilian'" }

    $spots = '500,6150,-890', '450,6300,-890', '600,6300,-890', '500,6200,-890'
    [void](Send-Stage "teleport who=$civilian pos=930,6300,-890 nav=1")
    # A civilian lets their hands drop again with nobody in front of them.
    [void](Send-Stage 'teleport who=player pos=1200,6300,-890 nav=1')
    [void](Send-Stage 'face who=player pos=960,6300,-900')
    $up = $false
    foreach ($try in 1..4) {
        if (-not $up) { [void](Send-Stage "surrender who=$civilian"); Start-Sleep -Seconds 6 }
        $up = (Send-Stage "doing who=$civilian").Message -match 'surr=1 complete=1'
    }
    Assert-That $up 'the civilian has their hands up'
    [void](Send-Stage 'teleport who=player pos=250,6100,-890 nav=1')
    foreach ($i in 0..3) { [void](Send-Stage "teleport who=$($officers[$i]) pos=$($spots[$i]) nav=1") }
    Start-Sleep -Seconds 3
    [void](Send-Stage "order kind=restrain target=$civilian")

    $arrested = $false
    $southmost = 99999
    $seen = 0
    $until = (Get-Date).AddSeconds(90)
    while (-not $arrested -and (Get-Date) -lt $until) {
        foreach ($officer in $officers) {
            if ((Send-Stage "doing who=$officer").Message -match 'activity=ArrestTargetActivity.* pos=(-?\d+),(-?\d+),') {
                $seen++
                $southmost = [Math]::Min($southmost, [int]$Matches[2])
            }
        }
        $arrested = (Send-Stage "sheet who=$civilian").Message -match 'arrested=1 complete=1'
        Start-Sleep -Milliseconds 500
    }
    Assert-That $arrested 'the civilian behind the shutter is arrested'
    # The long way round runs south past y=2000; the door beside the shutter is at y=5900.
    Assert-That ($seen -gt 0 -and $southmost -gt 5000) "by way of the door beside it (no farther south than y=$southmost)"

    [void](Send-Stage 'master on=0')
    Start-Sleep -Seconds 4
    $length = Get-WayAcross
    Assert-That ($length -ge 0 -and $length -lt 300) "with the mod off the game's walking map is back ($length cm)"
    [void](Send-Stage 'master on=1')
    Start-Sleep -Seconds 4
    $length = Get-WayAcross
    Assert-That ($length -gt 1000) "on again the way goes round ($length cm)"
}
finally {
    try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
    Stop-GameTest
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
