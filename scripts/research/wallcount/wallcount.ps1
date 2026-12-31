# How well the core counts the walls between a sound and a listener, on the game's own levels: reads their
# geometry out of the paks (the game is not started), and casts rays through it with the rule of
# core\include\neoai\walls.h. Exit 1 when the count has got worse.
#   powershell -File scripts\research\wallcount\wallcount.ps1 [-Levels throttle,club] [-Fresh]
# The geometry goes to research\levels (300 to 600 MB a level, never commit it) and is kept until -Fresh.
param([string[]]$Levels = @('throttle', 'hospital', 'club', 'valley', 'lantern', 'campus', 'boat'), [switch]$Fresh)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$maps = @{
    throttle = 'RoN_Throttle_Art', 'RoN_Throttle_Core', 'RoN_Throttle_Design_Gameplay'
    hospital = 'RoN_Hospital_Art', 'RoN_Hospital_Core'
    club     = 'RoN_Club_Art', 'RoN_Club_Core'
    valley   = 'RoN_Valley_Art', 'RoN_Valley_Core'
    lantern  = 'RoN_Lantern_Art', 'RoN_Lantern_Core', 'RoN_Lantern_Art_TopFloor'
    campus   = 'RoN_Campus_Art', 'RoN_Campus_Core'
    boat     = 'RoN_Boat_Art', 'RoN_Boat_Core'
}
$out = "$root\research\levels"
$build = "$root\build\wallcount"
New-Item -ItemType Directory -Force $out, $build | Out-Null

$wanted = $Levels | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToLower() }
foreach ($level in $wanted) {
    if (-not $maps[$level]) { throw "No such level: $level. There are $($maps.Keys -join ', ')" }
    if ((Test-Path "$out\$level.bin") -and -not $Fresh) { continue }
    if (-not (Test-Path "$build\LevelSolids.exe")) {
        dotnet build "$PSScriptRoot\LevelSolids.csproj" -c Release -o $build --nologo -v q
        if ($LASTEXITCODE) { throw 'Build failed' }
    }
    $usmap = (Get-ChildItem "$root\research\sdk\*\Mappings\*.usmap" | Select-Object -First 1).FullName
    & "$build\LevelSolids.exe" 'C:\Program Files (x86)\Steam\steamapps\common\Ready Or Not\ReadyOrNot\Content\Paks' `
        "$root\tools\repak\extracted\oo2core_9_win64.dll" $usmap "$out\$level.bin" @($maps[$level])
    if ($LASTEXITCODE) { throw "Could not read $level" }
}

$vcvars = Get-ChildItem 'C:\Program Files*\Microsoft Visual Studio\18\*\VC\Auxiliary\Build\vcvars64.bat' | Select-Object -First 1
$sources = @("$PSScriptRoot\wallcount.cpp") + ('walls', 'hearing', 'tuning' | ForEach-Object { "$root\core\src\$_.cpp" })
$quoted = ($sources | ForEach-Object { '"' + $_ + '"' }) -join ' '
$command = '@echo off', ('call "' + $vcvars.FullName + '" >nul 2>nul'), ('cd /d "' + $build + '"'),
    ('cl /nologo /O2 /std:c++20 /EHsc /openmp /utf-8 /I"' + $root + '\core\include" ' + $quoted + ' /Fe:wallcount.exe')
Set-Content "$build\build.bat" $command -Encoding ascii
& "$build\build.bat"
if ($LASTEXITCODE) { throw 'Build failed' }
& "$build\wallcount.exe" @($wanted | ForEach-Object { "$out\$_.bin" })
exit $LASTEXITCODE
