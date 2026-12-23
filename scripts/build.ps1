# Builds everything and runs the unit tests.
. "$PSScriptRoot\common.ps1"

$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * `
    -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1

if (-not (Test-Path "$RepoRoot\build\dumper7\bin\Dumper-7.dll")) {
    # Built from its Visual Studio project: its CMake file asks for too old a C++ standard.
    & $msbuild "$RepoRoot\third_party\Dumper-7\Dumper\Dumper.vcxproj" /m /nologo /v:quiet `
        /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v145 `
        "/p:OutDir=$RepoRoot\build\dumper7\bin\\" "/p:IntDir=$RepoRoot\build\dumper7\obj\\"
    if ($LASTEXITCODE) { throw 'Dumper-7 build failed' }
}

cmake -S $RepoRoot -B "$RepoRoot\build\neoai" -G 'Visual Studio 18 2026' -A x64 -DNEOAI_BUILD_TESTS=ON -DNEOAI_BUILD_MOD=ON
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build "$RepoRoot\build\neoai" --config Release -- -m
if ($LASTEXITCODE) { throw 'Build failed' }
ctest --test-dir "$RepoRoot\build\neoai" -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed' }
