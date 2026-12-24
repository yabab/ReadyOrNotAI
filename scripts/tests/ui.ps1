# NeoAI in the game's own screens:
#   - the controls screen lists a key for each member's command menu (Alpha to Delta), beside
#     the team keys, starting as NeoAI.ini has them;
#   - a key changed there is what opens the menu, is saved with the game's other bindings, and
#     is still there after a restart;
#   - the squad list at the bottom right names each officer with their codename, and no
#     longer while the mod is off.
# The screen is opened and its rows are driven by the stage. Input.ini is put back as it was.
# Exit 1 on any failure. About six minutes (two launches).
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
. (Join-Path $PSScriptRoot 'lib\Cast.ps1')
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$inputIni = Join-Path $env:LOCALAPPDATA 'ReadyOrNot\Saved\Config\Windows\Input.ini'

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

function Get-Screen([string]$Do, [string]$With = '') {
    $answer = Send-Stage "screens do=$Do $With" -AllowFail
    $keys = @{}
    $entries = @()
    $rows = @()
    foreach ($item in $answer.Items) {
        if ($item -match '^member=(\d) keys=(\S+)(?: row0=(\S+) row1=(\S+)(?: title=(.*))?)?$') {
            $keys[[int]$Matches[1]] = [pscustomobject]@{ keys = $Matches[2]; row0 = $Matches[3]; row1 = $Matches[4]
                title = $Matches[5] }
        }
        elseif ($item -match '^entry=(\d+) name=(.*)$') { $entries += $Matches[2] }
        elseif ($item -match '^row=(\d+) position=(\d+) y=(-?\d+) text=(.*)$') {
            $rows += [pscustomobject]@{ row = [int]$Matches[1]; position = [int]$Matches[2]; y = [int]$Matches[3]
                text = $Matches[4] }
        }
    }
    [pscustomobject]@{ Ok = $answer.Ok; Keys = $keys; Entries = $entries; Rows = $rows }
}
function Get-Bound($Screen) { (0..3 | ForEach-Object { "$($Screen.Keys[$_].keys)" }) -join ' ' }

$original = Join-Path $repo 'backups\Input.ini.before-ui-test'
$rebound = Join-Path $repo 'backups\Input.ini.rebound'
New-Item -ItemType Directory -Force (Split-Path $original) | Out-Null
if (Test-Path -LiteralPath $original) { throw "$original is left from an earlier run: check Input.ini first." }
Copy-Item -LiteralPath $inputIni $original
$out = Join-Path $repo ('out\tests\ui-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
try {
    try {
        Start-GameTest -Settings @{ 'Debug/Trace' = 1 }
        Open-Mission
        [void](Send-Stage 'god on=1')
        Start-Sleep -Seconds 5

        # ---- the keys -------------------------------------------------------------------
        $now = Get-Screen 'keys'
        Assert-That ((Get-Bound $now) -eq 'F8 F9 F10 F11') "the member keys start as NeoAI.ini has them ($(Get-Bound $now))"

        $screen = Get-Screen 'controls'
        Assert-That $screen.Ok 'the controls screen opens'
        Start-Sleep -Seconds 1
        $screen = Get-Screen 'controls'
        $shown = (0..3 | ForEach-Object { "$($screen.Keys[$_].row0)" }) -join ' '
        Assert-That ($shown -eq 'F8 F9 F10 F11') "each has a row on it, showing its key ($shown)"
        $titles = (0..3 | ForEach-Object { "$($screen.Keys[$_].title)" }) -join '; '
        Assert-That ($titles -match 'Alpha.*Bravo.*Charlie.*Delta') "under its own name ($titles)"
        $at = [array]::IndexOf($screen.Entries, 'NeoAI_MenuAlpha')
        Write-Host "info around them: $($screen.Entries[[math]::Max(0, $at - 3)..($at + 4)] -join ', ')"
        Assert-That ($at -gt 0 -and $screen.Entries[$at - 1] -like 'SelectElement*') 'listed with the team keys'
        Assert-That (@($screen.Entries -like 'NeoAI_Menu*').Count -eq 4) 'and once each'

        $bound = Get-Screen 'bind' 'member=0 key=F7'
        Assert-That ($bound.Keys[0].keys -eq 'F7' -and $bound.Keys[0].row0 -eq 'F7') `
            "a key changed on the screen is what the menu opens on ($($bound.Keys[0].keys), row $($bound.Keys[0].row0))"
        [void](Get-Screen 'shut')
        Start-Sleep -Seconds 1
        $saved = @(Get-Content -LiteralPath $inputIni) -match 'ActionName="NeoAI_Menu'
        $saved | ForEach-Object { Write-Host "     $_" }
        Assert-That (@($saved -match 'NeoAI_MenuAlpha.*Key=F7\)').Count -eq 1) 'and is saved with the other bindings'
        Copy-Item -LiteralPath $inputIni $rebound -Force

        # ---- the squad list --------------------------------------------------------------
        $members = @((Send-Stage 'squad').Items | ForEach-Object {
                if ($_ -match 'codename=(\S+) team=(\d+) ') {
                    [pscustomobject]@{ Codename = $Matches[1].ToUpper(); Team = [int]$Matches[2] } } })
        $squad = @($members | ForEach-Object { $_.Codename })
        $list = Get-Screen 'hud'
        $list.Rows | ForEach-Object { Write-Host "     row $($_.row) position $($_.position): $($_.text)" }
        Assert-That ($list.Rows.Count -ge 4) "the squad list has its rows ($($list.Rows.Count))"
        $named = @($list.Rows | Where-Object { $_.text -match '\((ALPHA|BRAVO|CHARLIE|DELTA)\)$' })
        $codes = @($named | ForEach-Object { [void]($_.text -match '\((\w+)\)$'); $Matches[1] } | Sort-Object -Unique)
        Assert-That (@($squad | Where-Object { $codes -notcontains $_ }).Count -eq 0 -and $squad.Count -gt 0) `
            "every officer is named with their codename (squad $($squad -join ' '); list $($codes -join ' '))"
        # Team 1 is red, 2 blue; the game gives blue the first two squad positions.
        $wrong = @($members | Where-Object { ($_.Codename -in 'ALPHA', 'BRAVO') -ne ($_.Team -eq 1) })
        Assert-That ($wrong.Count -eq 0) `
            "red is Alpha and Bravo, blue Charlie and Delta ($(($members | ForEach-Object { "$($_.Codename)=$($_.Team)" }) -join ' '))"
        $order = 'CHARLIE', 'DELTA', 'ALPHA', 'BRAVO'
        Assert-That (@($named | Where-Object { $_.text -notmatch "\($($order[$_.position])\)$" }).Count -eq 0) `
            "each row by the codename of its own officer"
        # One of the two lists (mouse or gamepad) is on screen: that one's rows have places.
        $drawn = @($list.Rows | Where-Object { $_.row -lt 4 -and $_.y -gt 0 })
        if ($drawn.Count -lt 4) { $drawn = @($list.Rows | Where-Object { $_.row -ge 4 -and $_.y -gt 0 }) }
        $reads = @($drawn | Sort-Object y | ForEach-Object { if ($_.text -match '\((\w+)\)$') { $Matches[1] } })
        Assert-That (($reads -join ' ') -eq 'ALPHA BRAVO CHARLIE DELTA') "top to bottom the list reads Alpha to Delta ($($reads -join ' '))"
        Assert-That (@($named | Where-Object { $_.text -match '\)\s*\((ALPHA|BRAVO|CHARLIE|DELTA)\)$' }).Count -eq 0) `
            'and only once'

        [void](Send-Stage 'master on=0')
        Start-Sleep -Seconds 1
        $stock = Get-Screen 'hud'
        Assert-That (@($stock.Rows | Where-Object { $_.text -match '\((ALPHA|BRAVO|CHARLIE|DELTA)\)$' }).Count -eq 0) `
            'with the mod switched off the list is as the game writes it'
        [void](Send-Stage 'master on=1')
        Start-Sleep -Seconds 1
        $again = Get-Screen 'hud'
        Assert-That (@($again.Rows | Where-Object { $_.text -match '\((ALPHA|BRAVO|CHARLIE|DELTA)\)$' }).Count -eq
            $named.Count) 'and named again when it is on'

        $faults = @(@(Get-SessionLog) -cmatch 'FAULT|NeoAI disabled|C\+\+ exception')
        Assert-That ($faults.Count -eq 0) "no faults ($($faults.Count))"
        $faults | Select-Object -First 3 | ForEach-Object { Write-Host "     $_" }
    }
    finally {
        try { [void](Save-SessionLog $out) } catch { Write-Host "log not saved: $_" }
        Stop-GameTest
    }

    # ---- after a restart ----------------------------------------------------------------
    if (Test-Path -LiteralPath $rebound) {
        Copy-Item -LiteralPath $rebound $inputIni -Force
        try {
            Start-GameTest
            Open-Mission
            Start-Sleep -Seconds 3
            $later = Get-Screen 'keys'
            Assert-That ((Get-Bound $later) -eq 'F7 F9 F10 F11') "after a restart the changed key holds ($(Get-Bound $later))"
        }
        finally {
            try { [void](Save-SessionLog "$out-restart") } catch { Write-Host "log not saved: $_" }
            Stop-GameTest
        }
    }
}
finally {
    Copy-Item -LiteralPath $original $inputIni -Force
    Remove-Item -LiteralPath $original, $rebound -Force -ErrorAction SilentlyContinue
    Write-Host 'Input.ini put back'
}
Write-Host $(if ($failures.Count) { "$($failures.Count) failed" } else { 'all passed' })
exit $(if ($failures.Count) { 1 } else { 0 })
