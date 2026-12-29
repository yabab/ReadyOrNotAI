# Stacking up one officer at a time (docs\design.md, "SWAT officers"): do two ever share a
# place, also when somebody already stacked is told to change sides?
#
# One mission with everyone but the officers parked. At a door that offers Stack Up, officers are
# sent left and right from their own menus, one after another, and after each order the places
# and positions of all who have been sent are compared. -Map picks another level
# (RoN_<Name>_BarricadedSuspects_Core). Exit 1 on any failure.
param([string]$Map)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $repo ('out\tests\stacking-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

$failures = [System.Collections.Generic.List[string]]::new()
function Assert-That([bool]$Condition, [string]$What) {
    Write-Host ('{0} {1}' -f $(if ($Condition) { 'ok  ' } else { 'FAIL' }), $What)
    if (-not $Condition) { $failures.Add($What) }
}

# The menu and the squad, as the stage tells them.
function Get-Menu {
    $items = @((Send-Stage 'menu do=show').Items)
    $menu = [pscustomobject]@{ Open = $false; BottomText = ''; Lines = @() }
    if ($items.Count -eq 0 -or $items[0] -notmatch '^open=1 .* bottomtext=(.*?) title=') { return $menu }
    $menu.Open = $true; $menu.BottomText = $Matches[1]
    $menu.Lines = @($items | Select-Object -Skip 1 | ForEach-Object {
            if ($_ -match '^line=([\d.]+) type=(\d+) subs=(\d+) ') {
                [pscustomobject]@{ Path = $Matches[1]; Type = [int]$Matches[2]; Subs = [int]$Matches[3] }
            }
        })
    return $menu
}
function Invoke-Menu([string]$Do, [string]$With = '') {
    [void](Send-Stage "menu do=$Do $With" -AllowFail)
    Start-Sleep -Milliseconds 700
    return Get-Menu
}
function Close-Menu { [void](Invoke-Menu 'close') }
function Find-Order($Menu, [int]$Type) { @($Menu.Lines | Where-Object { $_.Subs -eq 0 -and $_.Type -eq $Type })[0] }
function Get-Squad {
    @((Send-Stage 'squad').Items | ForEach-Object {
            if ($_ -match '^name=(\S+) codename=(\S+) team=(\d+) area=(\d+) place=(-?\d+) line=(-?\d+) activity=(\S+) pos=(\S+) ') {
                [pscustomobject]@{ Codename = $Matches[2]; Team = [int]$Matches[3]; Area = [int]$Matches[4]
                    Place = [int]$Matches[5]; Activity = $Matches[7]
                    At = @($Matches[8] -split ',' | ForEach-Object { [double]$_ }) }
            }
        })
}
function Get-Apart($A, $B) { [math]::Sqrt([math]::Pow($A.At[0] - $B.At[0], 2) + [math]::Pow($A.At[1] - $B.At[1], 2)) }
function Format-Squad($Squad) {
    ($Squad | ForEach-Object { "$($_.Codename) $($_.Area):$($_.Place) at $([int]$_.At[0]),$([int]$_.At[1])" }) -join '; '
}

$types = @{ StackUp = 19; Left = 21; Right = 22 }
$positions = @{ Alpha = 0; Bravo = 1; Charlie = 2; Delta = 3 }
# Who is told which way, in turn. The third and the fifth orders move somebody across.
$orders = @(
    @('Bravo', 'Right'), @('Delta', 'Left'), @('Bravo', 'Left'), @('Charlie', 'Right'), @('Delta', 'Right'),
    @('Alpha', 'Left'), @('Bravo', 'Right'), @('Alpha', 'Right'), @('Delta', 'Left'))

Hide-MemberKeys
try {
    Start-GameTest -Settings @{ 'Features/SurpriseSurrender' = 0; 'Features/Placement' = 0; 'Debug/Trace' = 1 }
    if ($Map) { Open-Mission -Map $(if ($Map -match '\?game=') { $Map } else { "$($Map)?game=coop" }) }
    else { Open-Mission }
    [void](Send-Stage 'god on=1')
    $officers = @(Get-Characters | Where-Object { $_.role -eq 'swat' -and $_.down -eq '0' })
    [void](Send-Stage "park keep=$(($officers | ForEach-Object { $_.id }) -join ',')")
    Start-Sleep -Seconds 2
    $names = @(Get-Squad | ForEach-Object { $_.Codename })
    Assert-That ($names.Count -ge 4) "four officers ($($names -join ', '))"

    # A door that offers Stack Up and where all of them can be stood on the player's side.
    $doors = @((Send-Stage 'doors near=player range=20000').Items | ForEach-Object { [pscustomobject](ConvertFrom-StageText $_) } |
            Where-Object { $_.open -eq '0' -and $_.locked -eq '0' } | Sort-Object { [double]$_.dist } | Select-Object -First 30)
    $door = $null
    foreach ($candidate in $doors) {
        foreach ($side in 1, -1) {
            if (-not (Send-Stage "atdoor who=player id=$($candidate.id) side=$side dist=200 nav=1" -AllowFail).Ok) { continue }
            Start-Sleep -Milliseconds 800
            $menu = Invoke-Menu 'team' 'team=5'
            $offered = $menu.BottomText -eq 'TO GENERIC' -and (Find-Order $menu $types.StackUp)
            Close-Menu
            if (-not $offered) { continue }
            $placed = 0; $dist = 300
            foreach ($officer in $officers) {
                while ($dist -le 900) {
                    $reply = Send-Stage "atdoor who=$($officer.id) id=$($candidate.id) side=$side dist=$dist nav=1" -AllowFail
                    $dist += 90
                    if ($reply.Ok) { $placed++; break }
                }
            }
            if ($placed -eq $officers.Count) { $door = [pscustomobject]@{ Id = $candidate.id; Side = $side }; break }
        }
        if ($door) { break }
    }
    Assert-That ($null -ne $door) "a door to stack at ($($doors.Count) listed)"
    if (-not $door) { throw 'no door' }
    Write-Host "     door $($door.Id), side $($door.Side)"

    $sent = @()
    $sides = @{}   # the area each word has led to
    foreach ($order in $orders) {
        $who, $way = $order
        [void](Send-Stage "atdoor who=player id=$($door.Id) side=$($door.Side) dist=200")
        Start-Sleep -Seconds 1
        $menu = Invoke-Menu 'member' "pos=$($positions[$who])"
        $line = Find-Order $menu $types[$way]
        if (-not $line) { Assert-That $false "$who's menu has Stack Up $way"; Close-Menu; continue }
        foreach ($part in ($line.Path -split '\.')) { [void](Invoke-Menu 'line' "line=$part") }
        Start-Sleep -Seconds 14
        Close-Menu
        if ($sent -notcontains $who) { $sent += $who }
        $there = @(Get-Squad | Where-Object { $sent -contains $_.Codename })
        $mine = @($there | Where-Object { $_.Codename -eq $who })[0]
        Write-Host "     after $who $way : $(Format-Squad $there)"
        if (-not $sides[$way] -and $mine.Area -ne 0) { $sides[$way] = $mine.Area }
        Assert-That ($mine.Area -ne 0 -and $mine.Area -eq $sides[$way]) "$who stands on the $way (area $($mine.Area), $way is $($sides[$way]))"
        $shared = @()
        for ($i = 0; $i -lt $there.Count; $i++) {
            for ($j = $i + 1; $j -lt $there.Count; $j++) {
                $a = $there[$i]; $b = $there[$j]
                $same = $a.Area -ne 0 -and $a.Area -eq $b.Area -and $a.Place -eq $b.Place
                if ($same -or (Get-Apart $a $b) -lt 40) { $shared += "$($a.Codename) and $($b.Codename), $([int](Get-Apart $a $b)) cm" }
            }
        }
        Assert-That ($shared.Count -eq 0) "nobody shares a place $($shared -join '; ')"
    }

    Assert-That (Test-GameAlive) 'the game is still running'
    $faults = @((Get-SessionLog) | Where-Object { $_ -cmatch 'FAULT|NeoAI disabled|C\+\+ exception' })
    Assert-That ($faults.Count -eq 0) "no faults in the log $($faults | Select-Object -First 3)"
}
finally {
    try { Write-Host "log: $(Save-SessionLog -Directory $out)" } catch { Write-Host "no log: $_" }
    Stop-GameTest
    Restore-InputIni
}
if ($failures.Count) { Write-Host "$($failures.Count) failed"; exit 1 }
Write-Host 'all passed'
