# Installs the loader and NeoAI.dll into the game. Undo with uninstall.ps1.
#   -Dump     also load Dumper-7, which writes an SDK to research\sdk on this launch
#   -Ue4ss    also add the UE4SS developer tools. NeoAI does not need them; they switch the game's
#             console on and bind keys of their own, Insert (NeoAI's on/off) among them
#   -Built    folder with the built DLLs, when not build\neoai\bin\Release
param([switch]$Dump, [switch]$Ue4ss, [string]$Built)

. "$PSScriptRoot\common.ps1"
Assert-GameClosed

$bin = Get-GameBinDir
$mod = Join-Path $bin 'NeoAI'
$built = if ($Built) { $Built } else { Join-Path $RepoRoot 'build\neoai\bin\Release' }
$record = Join-Path $mod 'installed.txt'

# Never overwrite a proxy DLL that some other mod put there.
foreach ($proxy in 'version.dll', 'dwmapi.dll') {
    $target = Join-Path $bin $proxy
    if ((Test-Path $target) -and -not ((Test-Path $record) -and (Get-Content $record) -contains $proxy)) {
        throw "$proxy already exists in $bin and was not installed by NeoAI."
    }
}

New-Item -ItemType Directory -Force $mod | Out-Null
$installed = [System.Collections.Generic.List[string]]::new()

Copy-Item "$built\version.dll" $bin -Force
$installed.Add('version.dll')

$load = [System.Collections.Generic.List[string]]::new()
if (Test-Path "$built\NeoAI.dll") {
    Copy-Item "$built\NeoAI.dll" $mod -Force
    $load.Add('NeoAI.dll')
    # Keep the player's edits: the settings file is only written when there is none.
    if (-not (Test-Path "$mod\NeoAI.ini")) { Copy-Item "$RepoRoot\mod\NeoAI.ini" $mod }
}

if ($Dump) {
    $sdk = Join-Path $RepoRoot 'research\sdk'
    New-Item -ItemType Directory -Force $sdk | Out-Null
    Copy-Item "$RepoRoot\build\dumper7\bin\Dumper-7.dll" $mod -Force
    # SleepTimeout (seconds) gives the engine time to register its classes before dumping.
    @(
        '[Settings]'
        "SDKGenerationPath=$($sdk -replace '\\', '/')"
        'SleepTimeout=45'
        'ShouldAutoUnload=1'
        'ExecuteSDKTestScript=0'
        "LogFilePath=$(($sdk + '\dumper.log') -replace '\\', '/')"
    ) | Set-Content "$mod\Dumper-7.ini" -Encoding ascii
    $load.Add('Dumper-7.dll')
}
if (-not $Dump) { Remove-Item "$mod\Dumper-7.dll", "$mod\Dumper-7.ini" -ErrorAction SilentlyContinue }
$load | Set-Content "$mod\load.txt" -Encoding ascii
$installed.Add('NeoAI')

if ($Ue4ss) {
    $tools = Join-Path $RepoRoot 'tools\ue4ss\extracted'
    Copy-Item "$tools\dwmapi.dll" $bin -Force
    Copy-Item "$tools\ue4ss" $bin -Recurse -Force
    $settings = Join-Path $bin 'ue4ss\UE4SS-settings.ini'
    (Get-Content $settings) `
        -replace '^MajorVersion =.*', 'MajorVersion = 5' `
        -replace '^MinorVersion =.*', 'MinorVersion = 3' `
        -replace '^GuiConsoleVisible =.*', 'GuiConsoleVisible = 0' `
        -replace '^ConsoleEnabled =.*', 'ConsoleEnabled = 0' |
        Set-Content $settings -Encoding ascii
    $installed.Add('dwmapi.dll')
    $installed.Add('ue4ss')
}

# Keep earlier entries (for example UE4SS from a previous run) so uninstall stays complete.
if (Test-Path $record) { Get-Content $record | ForEach-Object { if (-not $installed.Contains($_)) { $installed.Add($_) } } }
$installed | Set-Content $record -Encoding ascii
"Installed into $bin : $($installed -join ', ')"
