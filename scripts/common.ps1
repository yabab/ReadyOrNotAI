$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path -Parent $PSScriptRoot

function Get-GameBinDir {
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam').SteamPath
    $libraries = Select-String -Path "$steam\steamapps\libraryfolders.vdf" -Pattern '"path"\s+"([^"]+)"' |
        ForEach-Object { $_.Matches[0].Groups[1].Value -replace '\\\\', '\' }
    foreach ($library in $libraries) {
        $bin = Join-Path $library 'steamapps\common\Ready Or Not\ReadyOrNot\Binaries\Win64'
        if (Test-Path $bin) { return $bin }
    }
    throw 'Ready or Not was not found in any Steam library.'
}

function Assert-GameClosed {
    if (Get-Process -Name 'ReadyOrNot*' -ErrorAction SilentlyContinue) {
        throw 'Ready or Not is running. Close it first.'
    }
}
