# Makes the file to upload to Nexus Mods, out\nexus\NeoAI-<version>.zip, to be extracted into the
# game's own folder (Ready Or Not): it holds the path from there to ReadyOrNot\Binaries\Win64.
# Exits 1 if it is not fit to publish.
#   -Version    goes into the zip's name and the readme
#   -SkipBuild  package what is already in build\neoai\bin\Release
param([string]$Version = '1.2.1', [switch]$SkipBuild)

. "$PSScriptRoot\common.ps1"
if (-not $SkipBuild) { & "$PSScriptRoot\build.ps1" }

$built = Join-Path $RepoRoot 'build\neoai\bin\Release'
$iniPath = Join-Path $RepoRoot 'mod\NeoAI.ini'
$problems = @()

# Nothing for debugging is on.
$ini = Get-Content -LiteralPath $iniPath
foreach ($key in 'Overlay', 'Log', 'Trace', 'Survey', 'ShotLog', 'Stage', 'SensesLog') {
    if (-not ($ini -match "^$key=0\b")) { $problems += "mod\NeoAI.ini: $key is not 0" }
}
foreach ($key in 'LeanTest', 'LeanTestRole') {
    if (-not ($ini -match "^$key=\s*(;|$)")) { $problems += "mod\NeoAI.ini: $key is not empty" }
}

# The binaries say nothing about the PC that built them.
foreach ($name in 'version.dll', 'NeoAI.dll') {
    $bytes = [IO.File]::ReadAllBytes("$built\$name")
    $texts = [Text.Encoding]::GetEncoding(28591).GetString($bytes), [Text.Encoding]::Unicode.GetString($bytes),
        [Text.Encoding]::Unicode.GetString($bytes, 1, $bytes.Length - 1)
    foreach ($private in $RepoRoot, $env:USERPROFILE) {
        if ($texts | Where-Object { $_.IndexOf($private, [StringComparison]::OrdinalIgnoreCase) -ge 0 }) {
            $problems += "$name holds a folder path from this PC"
            break
        }
    }
}

if ($problems) {
    $problems | ForEach-Object { Write-Host "FAIL $_" }
    exit 1
}

$utf8 = [Text.UTF8Encoding]::new($false)
$readme = [IO.File]::ReadAllText("$RepoRoot\packaging\README.txt").Replace('{version}', $Version)
$licenses = [IO.File]::ReadAllText("$RepoRoot\packaging\LICENSES.txt") +
    [IO.File]::ReadAllText("$RepoRoot\third_party\MinHook\LICENSE.txt")
$win64 = 'ReadyOrNot/Binaries/Win64'  # from the game's folder to its exe
$files = [ordered]@{
    "$win64/version.dll"        = [IO.File]::ReadAllBytes("$built\version.dll")
    "$win64/NeoAI/NeoAI.dll"    = [IO.File]::ReadAllBytes("$built\NeoAI.dll")
    "$win64/NeoAI/NeoAI.ini"    = [IO.File]::ReadAllBytes($iniPath)
    "$win64/NeoAI/load.txt"     = $utf8.GetBytes("NeoAI.dll`r`n")
    "$win64/NeoAI/README.txt"   = $utf8.GetBytes($readme)
    "$win64/NeoAI/LICENSES.txt" = $utf8.GetBytes($licenses)
}

$out = Join-Path $RepoRoot 'out\nexus'
New-Item -ItemType Directory -Force $out | Out-Null
$zip = Join-Path $out "NeoAI-$Version.zip"

# Entry by entry: Compress-Archive of this PowerShell writes backslashes into the names.
Add-Type -AssemblyName System.IO.Compression
$stream = [IO.File]::Open($zip, [IO.FileMode]::Create)
try {
    $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create)
    foreach ($name in $files.Keys) {
        $writer = $archive.CreateEntry($name, [IO.Compression.CompressionLevel]::Optimal).Open()
        $writer.Write($files[$name], 0, $files[$name].Length)
        $writer.Dispose()
    }
    $archive.Dispose()
}
finally { $stream.Dispose() }

# Read back: these files and no others, whole.
$stream = [IO.File]::OpenRead($zip)
try {
    $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read)
    $held = @{}
    foreach ($entry in $archive.Entries) { $held[$entry.FullName] = $entry.Length }
    $archive.Dispose()
}
finally { $stream.Dispose() }
if ($held.Count -ne $files.Count -or ($files.Keys | Where-Object { $held[$_] -ne $files[$_].Length })) {
    Write-Host 'FAIL the zip does not hold what was put into it'
    Remove-Item -LiteralPath $zip -Force
    exit 1
}

$files.Keys | ForEach-Object { '{0,9:N0}  {1}' -f $files[$_].Length, $_ }
"$zip"
'{0:N0} bytes, SHA256 {1}' -f (Get-Item -LiteralPath $zip).Length, (Get-FileHash -LiteralPath $zip).Hash
