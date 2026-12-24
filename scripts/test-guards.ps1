# Checks the safeguards around automated game launches without ever launching the game:
# a pause file refuses, a crash report pauses, a clean state is allowed, and test runs get
# light graphics. Exit code = failed checks.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\common.ps1"

$dir = Join-Path ([System.IO.Path]::GetTempPath()) "neoai-guards-$PID"
$crashes = Join-Path $dir 'Crashes'
New-Item -ItemType Directory -Force $crashes | Out-Null
$failed = 0

function Assert-That {
    param([bool]$Ok, [string]$What)
    Write-Host ("{0}  {1}" -f $(if ($Ok) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Ok) { $script:failed++ }
}

# -Check never launches, so a broken guard fails the check instead of starting the game.
function Test-Launch {
    try {
        $text = & "$PSScriptRoot\test-game.ps1" -Check -GuardDir $dir -CrashDir $crashes
        return "$text"
    }
    catch { return "$_" }
}

# A clean state: looked at a moment ago, no crash since.
function Reset-Guard {
    Remove-Item "$dir\game-testing-paused" -ErrorAction SilentlyContinue
    Get-ChildItem $crashes | Remove-Item -Recurse -Force
    @{ checkedUntil = (Get-Date).ToString('o'); stopped = $null } | ConvertTo-Json | Set-Content "$dir\last-run.json"
}

try {
    Reset-Guard
    Assert-That ((Test-Launch) -eq 'a launch would be allowed') 'a clean state allows a launch'

    Set-Content "$dir\game-testing-paused" 'paused by hand.'
    Assert-That ((Test-Launch) -match 'paused: paused by hand') 'the pause file refuses a launch'

    Reset-Guard
    Start-Sleep -Milliseconds 50
    New-Item -ItemType Directory "$crashes\UECC-test" | Out-Null
    Assert-That ((Test-Launch) -match 'crash report \(UECC-test\)') 'a new crash report refuses a launch'
    Assert-That (Test-Path "$dir\game-testing-paused") '...and pauses further ones'
    Assert-That ((Test-Launch) -match 'paused') '...which stay refused on the next try'

    $ini = Join-Path $dir 'GameUserSettings.ini'
    Set-Content $ini '[ScalabilityGroups]', 'sg.ResolutionQuality=100', 'sg.ShadingQuality=3', '[/Script/x]', 'FrameRateLimit=0.000000'
    Set-LowGraphics $ini
    $lines = Get-Content $ini
    Assert-That (($lines -contains 'FrameRateLimit=60.000000') -and ($lines -contains 'sg.ShadingQuality=0') -and
        ($lines -contains 'sg.ShadowQuality=0') -and ($lines -notcontains 'sg.ShadingQuality=3') -and
        ($lines -contains 'sg.ResolutionQuality=100')) 'test runs get 60 frames a second at the lowest quality'
}
finally {
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
}
exit $failed
