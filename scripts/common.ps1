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

# While this file exists nothing may launch the game (test-game.ps1 refuses).
$PauseFile = Join-Path $RepoRoot 'backups\game-testing-paused'
$GameSaved = "$env:LOCALAPPDATA\ReadyOrNot\Saved"

# Signs of GPU or game trouble since a moment: display driver timeouts (event 4101), desktop
# compositor crashes, and crash reports written by the game.
function Get-GpuTrouble {
    param([Parameter(Mandatory)][datetime]$Since, [string]$CrashDir = "$GameSaved\Crashes")
    Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 4101; StartTime = $Since } -ErrorAction SilentlyContinue |
        ForEach-Object { "the display driver stopped responding at $($_.TimeCreated.ToString('HH:mm:ss'))" }
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = $Since } -ErrorAction SilentlyContinue |
        Where-Object { $_.Properties.Count -and $_.Properties[0].Value -eq 'dwm.exe' } |
        Select-Object -First 1 |
        ForEach-Object { "the desktop compositor crashed at $($_.TimeCreated.ToString('HH:mm:ss'))" }
    if (Test-Path -LiteralPath $CrashDir) {
        Get-ChildItem -LiteralPath $CrashDir -Directory | Where-Object { $_.LastWriteTime -gt $Since } |
            ForEach-Object { "the game wrote a crash report ($($_.Name))" }
    }
}

# Keeps a test run light on the GPU: 60 frames a second at the lowest quality. The caller
# backs the settings file up first and puts it back afterwards.
function Set-LowGraphics {
    param([Parameter(Mandatory)][string]$Path)
    $groups = 'ViewDistance', 'AntiAliasing', 'Shadow', 'GlobalIllumination', 'Reflection',
        'PostProcess', 'Texture', 'Effects', 'Foliage', 'Shading'
    $lines = [System.Collections.Generic.List[string]]([System.IO.File]::ReadAllLines($Path))
    $lines = [System.Collections.Generic.List[string]]@($lines | Where-Object { $_ -notmatch '^sg\.(?!Resolution)\w+Quality=' })
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match '^FrameRateLimit=') { $lines[$i] = 'FrameRateLimit=60.000000' }
    }
    $at = $lines.IndexOf('[ScalabilityGroups]')
    if ($at -lt 0) { $lines.Insert(0, '[ScalabilityGroups]'); $at = 0 }
    foreach ($group in $groups) { $lines.Insert($at + 1, "sg.${group}Quality=0") }
    [System.IO.File]::WriteAllLines($Path, $lines, (New-Object System.Text.UTF8Encoding $false))
}
