# Does the staging the other checks rely on do what it says? (A stage that quietly leaves the
# player standing still would let the accuracy check pass without testing anything.)
#
# Opens the mission, places a suspect and the player, then asserts that placement, crouch,
# strafing, arming and the silhouette scan each had their effect. Exit 1 otherwise.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}
function Get-Status($Who) { ConvertFrom-StageText (Send-Stage "status who=$Who").Message }

try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0
        'Features/Search' = 0 }
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.armed -eq '1' -and $_.down -eq '0' })
    Assert-That ($suspects.Count -ge 3) "armed suspects to use ($($suspects.Count))"
    $shooter = [int]$suspects[0].id
    [void](Send-Stage "park keep=$shooter")
    $points = Send-Stage 'navsample count=450 radius=7000' -Seconds 120
    Assert-That ($points.Message -match 'points=(\d+)' -and [int]$Matches[1] -ge 200) "navigation points ($($points.Message))"

    $placed = Send-Stage "place shooter=$shooter target=player dist=900 covermin=0.9 seed=3"
    $at = ConvertFrom-StageText $placed.Message
    Assert-That ([math]::Abs([double]$at.dist - 900) -le 90) "placed at the distance asked ($($at.dist) cm)"
    Start-Sleep -Seconds 2
    $standing = Get-Status 'player'
    $standingShooter = Get-Status $shooter

    [void](Send-Stage "place shooter=$shooter target=player dist=900 covermin=0.9 seed=3 tcrouch=1 scrouch=1")
    Start-Sleep -Seconds 3
    $crouched = Get-Status 'player'
    $crouchedShooter = Get-Status $shooter
    # "tall" is head bone over foot bone: the capsule moves with a crouch, so no use.
    Assert-That ($crouched.crouch -eq '1' -and ([double]$standing.tall - [double]$crouched.tall) -ge 20) `
        "the player crouches (head over foot $($standing.tall) -> $($crouched.tall) cm)"
    # The AI's animation does not always follow the flag when it is set from outside, so only
    # the flag (the model's input) is required of it (docs\TESTING.md).
    Assert-That ($crouchedShooter.crouch -eq '1' -and $standingShooter.crouch -eq '0') `
        "the suspect counts as crouched (head over foot $($standingShooter.tall) -> $($crouchedShooter.tall) cm)"
    [void](Send-Stage "place shooter=$shooter target=player dist=900 covermin=0.9 seed=4")
    Start-Sleep -Seconds 2
    Assert-That ((Get-Status 'player').crouch -eq '0') 'the player stands again'

    foreach ($who in 'player', $shooter) {
        [void](Send-Stage "motion who=$who mode=strafe period=1.4")
        $speeds = foreach ($i in 1..12) { Start-Sleep -Milliseconds 350; [double](Get-Status $who).speed }
        $moving = @($speeds | Where-Object { $_ -gt 100 }).Count
        Assert-That ($moving -ge 5) "$who strafes (over 1 m/s in $moving of 12 looks: $($speeds -join ' '))"
        [void](Send-Stage "motion who=$who mode=none")
        Start-Sleep -Seconds 2
        Assert-That ([double](Get-Status $who).speed -lt 60) "$who stops strafing"
    }

    foreach ($weapon in 'Primary_M4A1 folder=revised', 'Primary_M249 folder=suspect', 'Primary_870mcs folder=revised') {
        $armed = Send-Stage "arm who=$shooter weapon=$weapon" -AllowFail
        Assert-That $armed.Ok "arm $weapon ($($armed.Message))"
    }

    # Placed afresh: the strafing above leaves both wherever it took them, a wall between
    # them included.
    [void](Send-Stage "place shooter=$shooter target=player dist=900 covermin=0.9 seed=4")
    Start-Sleep -Seconds 2
    $scan = Send-Stage "scan shooter=$shooter target=player step=3"
    $struck = @($scan.Items | Where-Object { $_ -match '^row \d+ (\S+)' -and $Matches[1] -match '[HTPaAlL]' }).Count
    Assert-That ($struck -ge 20) "a scan strikes the player in $struck rows"
    if ($struck -lt 20) {
        # Enough to tell a blocked line from a broken scan.
        $behind = @($scan.Items | Where-Object { $_ -match '^row \d+ \S*#' }).Count
        Write-Host "info rows with something nearer in the way: $behind"
        Write-Host "info $(@($scan.Items | Where-Object { $_ -match '^view ' })[0])"
    }
}
finally {
    Stop-GameTest
}

if ($failures.Count) { Write-Host "FAIL: $($failures.Count) of the stage's checks"; exit 1 }
Write-Host 'PASS'
