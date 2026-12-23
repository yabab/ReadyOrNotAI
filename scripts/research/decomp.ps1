# Decompile functions on demand with the Ghidra project in research/ghidra. Headless only.
#   powershell -File scripts\research\decomp.ps1 -Requests research\disasm\req.tsv [-Label]
# -Label (once) applies Dumper-7 names first. requests.tsv lines: <RVA hex><TAB><name>
# Stock Ghidra opens a wildcard listening socket when it creates a project file; the patch
# compiled here removes it (see ghidra/patch/FileIDFactory.java).
param([string]$Requests, [switch]$Label)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$env:JAVA_HOME = (Get-ChildItem "$root\tools\jdk\x" | Select-Object -First 1).FullName
$env:GHIDRA_HEADLESS_MAXMEM = "24G"
$ghidra = "$root\tools\ghidra\x\ghidra_12.2_PUBLIC"
$headless = "$ghidra\support\analyzeHeadless.bat"
$scripts = "$PSScriptRoot\ghidra"
if (-not (Test-Path "$ghidra\Ghidra\patch\ghidra\framework\store\FileIDFactory.class")) {
    & "$env:JAVA_HOME\bin\javac.exe" -d "$ghidra\Ghidra\patch" "$scripts\patch\FileIDFactory.java"
    if ($LASTEXITCODE) { throw "javac failed" }
}
$common = @("$root\research\ghidra", "RoN", "-process", "ron.exe", "-noanalysis", "-scriptPath", $scripts)
if ($Label) { & $headless @common -postScript Label.java "$root\research\disasm" }
if ($Requests) {
    $req = (Resolve-Path $Requests).Path
    & $headless @common -readOnly -postScript Decompile.java $req "$root\research\disasm\c"
}
