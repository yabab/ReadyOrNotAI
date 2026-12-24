# Everything that can be checked, in order: build, unit tests, install, then every in-game
# check. Exit code 0 only when all pass.
#
#   run-all.ps1                 build + unit tests + in-game checks
#   run-all.ps1 -Offline        build + unit tests only
#   run-all.ps1 -Only accuracy  just the in-game checks whose name matches
#
# An in-game check is any other *.ps1 in this folder: it takes no required parameters,
# launches and restores the game through lib\GameTest.psm1 and exits non-zero on failure.
# Do not use the computer while they run (they need the game window to keep running), and
# they refuse to start if the game is already open.
param(
    [switch]$Offline,
    [string]$Only
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$results = [ordered]@{}

function Invoke-Step {
    param([string]$Name, [string]$Script, [string[]]$Arguments = @())
    Write-Host "=== $Name"
    & powershell -NoProfile -ExecutionPolicy Bypass -File $Script @Arguments | Out-Host
    $results[$Name] = $LASTEXITCODE
    return $LASTEXITCODE -eq 0
}

$built = Invoke-Step 'build and unit tests' (Join-Path $repo 'scripts\build.ps1')
[void](Invoke-Step 'launch guards' (Join-Path $repo 'scripts\test-guards.ps1'))

if ($built -and -not $Offline) {
    if (Get-Process -Name 'ReadyOrNot*' -ErrorAction SilentlyContinue) {
        Write-Host 'Ready or Not is running: in-game checks not run.'
        $results['in-game checks'] = 'not run, the game is open'
    }
    elseif (Invoke-Step 'install' (Join-Path $repo 'scripts\install.ps1')) {
        # The stage check first: the others depend on the staging doing what it says.
        $checks = Get-ChildItem -LiteralPath $PSScriptRoot -Filter '*.ps1' | Where-Object { $_.Name -ne 'run-all.ps1' } |
            Sort-Object { $_.Name -ne 'stage.ps1' }, Name
        if ($Only) { $checks = $checks | Where-Object { $_.BaseName -match $Only } }
        foreach ($check in $checks) { [void](Invoke-Step $check.BaseName $check.FullName) }
    }
}

Write-Host "`n=== results"
$failed = 0
foreach ($name in $results.Keys) {
    $code = $results[$name]
    $passed = "$code" -eq '0'
    if (-not $passed) { $failed++ }
    Write-Host ('{0,-6} {1}' -f $(if ($passed) { 'PASS' } else { 'FAIL' }), $name)
}
exit $failed
