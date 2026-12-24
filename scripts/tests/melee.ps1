# Are the predicted odds of a melee hit the hit rates the game produces, and does the AI
# swing when (and only when) it should? The full run takes about a quarter of an hour.
#
#   melee.ps1                        stage swings in game, then judge (exit 1 on failure)
#   melee.ps1 -Plan smoke            a few swings: does the machinery work
#   melee.ps1 -Plan measure          measure the game's swing: notify timing, lunge, reach
#   melee.ps1 -Analyze a.log,b.log   judge saved logs again, without the game
#
# Each swing places an attacker and its target on open floor (stage verbs `arena` and
# `swing`) and calls the game's own AI_DoMelee; [Debug] ShotLog records what was predicted,
# where both were at the anim notify and what the game's sweep struck. The full run has:
#   cal-*      swings taken whatever the odds: predicted against observed
#   good-*     the AI decides, on swings that should be taken
#   bad-*      ...and on hopeless ones, which should be held
#   off-bad-*  the same with the master switch off (F7): the stock AI swings regardless
#   natural    a knife left to itself beside the player: as shipped, then told no swing can
#              land (it must not freeze), then as shipped again, then switched off
param(
    [ValidateSet('full', 'smoke', 'measure')]
    [string]$Plan = 'full',
    [string[]]$Analyze,
    [string]$Out,
    [switch]$TraceLog,
    [string]$Only            # run only the scenarios whose name matches
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$analyzer = Join-Path $PSScriptRoot 'lib\meleelog.py'
$checks = @(if ($Plan -eq 'measure') { '--measure' } else { '--assert', '--plan', $Plan })

if ($Analyze) {
    python $analyzer @Analyze @checks
    exit $LASTEXITCODE
}

Import-Module (Join-Path $PSScriptRoot 'lib\GameTest.psm1') -Force

# who: the attacker, by what it holds ('rifle', 'pistol', 'bare', 'knife'); swing: the stage
# verb's arguments; target: the player, or another AI; blocked: someone stands in between;
# off: with the master switch off.
function New-Scenario {
    param($Name, $Who, $Swing, $Count = 8, $Target = 'player', [switch]$Blocked, [switch]$Off)
    @{ name = $Name; who = $Who; swing = $Swing; count = $Count; target = $Target; blocked = [bool]$Blocked
       off = [bool]$Off }
}

$scenarios = @()
$probes = @()
switch ($Plan) {
    'measure' {
        # The lunge of each animation: nothing within reach.
        foreach ($who in 'rifle', 'pistol', 'bare', 'knife') {
            $scenarios += New-Scenario "$who-free" $who 'dist=330' 24
        }
        # Where the reach ends.
        foreach ($d in 80, 130, 160, 180, 200, 215, 230, 250) {
            foreach ($who in 'rifle', 'pistol', 'bare') { $scenarios += New-Scenario "$who-d$d" $who "dist=$d" 6 }
        }
        foreach ($d in 80, 130, 140, 145, 150, 155, 170) {
            $scenarios += New-Scenario "knife-d$d" 'knife' "dist=$d" 6
        }
        foreach ($d in 130, 150, 165, 175, 190) {
            $scenarios += New-Scenario "knife-ai-d$d" 'knife' "dist=$d" 6 -Target 'ai'
        }
        # Turning after a target off to one side, and after one that moves.
        foreach ($who in 'rifle', 'bare', 'knife') {
            foreach ($b in 20, 40, 70) { $scenarios += New-Scenario "$who-b$b" $who "dist=120 bearing=$b" 6 }
            $scenarios += New-Scenario "$who-away" $who 'dist=150 speed=250 angle=0' 8
            $scenarios += New-Scenario "$who-across" $who 'dist=140 speed=250 angle=90' 8
            $scenarios += New-Scenario "$who-closing" $who 'dist=250 speed=250 angle=180' 8
        }
        # The attacker's own pace, a crouched attacker, someone in the way.
        foreach ($who in 'rifle', 'knife') {
            $scenarios += New-Scenario "$who-charge" $who 'dist=210 aspeed=250 aangle=0' 8
            $scenarios += New-Scenario "$who-acrouch" $who 'dist=110 acrouch=1' 6
            $scenarios += New-Scenario "$who-tcrouch" $who 'dist=110 tcrouch=1' 6
            $scenarios += New-Scenario "$who-blocked" $who 'dist=150 at=0.5' 6 -Blocked
        }
        # The target's width and depth as the sweep sees it, standing and crouched, from
        # the front, the side and behind.
        foreach ($target in 'player', 'ai') {
            foreach ($crouch in 0, 1) {
                foreach ($turn in 0, 90, 180) {
                    $probes += @{ name = "probe-$target-c$crouch-t$turn"; target = $target
                                  swing = "dist=110 tcrouch=$crouch turn=$turn" }
                }
            }
        }
    }
    'smoke' {
        $scenarios += New-Scenario 'cal-rifle-d100' 'rifle' 'dist=100' 3
        $scenarios += New-Scenario 'cal-bare-d100' 'bare' 'dist=100' 3
        $scenarios += New-Scenario 'good-knife-d100' 'knife' 'dist=100 force=0' 3
        $scenarios += New-Scenario 'bad-knife-d220' 'knife' 'dist=220 force=0' 3
    }
    'full' {
        # Distances run from certain, across each animation's end of reach, to hopeless.
        $distances = @{ rifle = 100, 150, 185, 198, 215, 250; pistol = 100, 170, 200, 215, 232, 260
                        bare = 100, 190, 212, 222, 235, 260; knife = 90, 125, 137, 144, 152, 175 }
        $kinds = 'rifle', 'pistol', 'bare', 'knife'
        foreach ($k in $kinds) {
            foreach ($d in $distances[$k]) { $scenarios += New-Scenario "cal-$k-d$d" $k "dist=$d" }
        }
        foreach ($k in $kinds) {
            $near = if ($k -eq 'knife') { 110 } else { 150 }
            $far = if ($k -eq 'knife') { 220 } else { 260 }
            $scenarios += New-Scenario "cal-$k-away" $k "dist=$near speed=200 angle=0" 6
            $scenarios += New-Scenario "cal-$k-across" $k "dist=$near speed=200 angle=90" 6
            $scenarios += New-Scenario "cal-$k-closing" $k "dist=$far speed=200 angle=180" 6
        }
        foreach ($k in 'rifle', 'bare', 'knife') {
            $scenarios += New-Scenario "cal-$k-b40" $k 'dist=125 bearing=40' 6
            $scenarios += New-Scenario "cal-$k-b75" $k 'dist=125 bearing=75' 6
            $scenarios += New-Scenario "cal-$k-tcrouch" $k 'dist=120 tcrouch=1' 4
            # Far enough that the one in between does not stand inside the attacker.
            $blocked = if ($k -eq 'knife') { 'dist=140 at=0.55' } else { 'dist=165 at=0.5' }
            $scenarios += New-Scenario "cal-$k-blocked" $k $blocked 4 -Blocked
        }
        $scenarios += New-Scenario 'cal-knife-charge' 'knife' 'dist=200 aspeed=250 aangle=0'
        $scenarios += New-Scenario 'cal-rifle-charge' 'rifle' 'dist=200 aspeed=250 aangle=0'
        # The AI decides: swings it should take, and ones it should hold.
        foreach ($k in $kinds) { $scenarios += New-Scenario "good-$k-d100" $k 'dist=100 force=0' 6 }
        $scenarios += New-Scenario 'good-rifle-d150' 'rifle' 'dist=150 force=0' 6
        $scenarios += New-Scenario 'bad-rifle-d280' 'rifle' 'dist=280 force=0' 6
        $scenarios += New-Scenario 'bad-pistol-d290' 'pistol' 'dist=290 force=0' 6
        $scenarios += New-Scenario 'bad-bare-d290' 'bare' 'dist=290 force=0' 6
        $scenarios += New-Scenario 'bad-knife-d220' 'knife' 'dist=220 force=0' 6
        $scenarios += New-Scenario 'bad-knife-blocked' 'knife' 'dist=140 at=0.55 force=0' 4 -Blocked
        $scenarios += New-Scenario 'off-bad-rifle-d280' 'rifle' 'dist=280 force=0' 4 -Off
        $scenarios += New-Scenario 'off-bad-knife-d220' 'knife' 'dist=220 force=0' 4 -Off
    }
}
if ($Only) {
    $scenarios = @($scenarios | Where-Object { $_.name -match $Only })
    $probes = @($probes | Where-Object { $_.name -match $Only })
}

if (-not $Out) { $Out = Join-Path $repo ('out\tests\melee-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }

# One swing; returns its record (or $null when none came).
function Invoke-Swing {
    param([int]$Who, [string]$Target, [string]$Label, [string]$Arguments)
    $r = Send-Stage "swing who=$Who target=$Target label=$Label $Arguments"
    $tag = (ConvertFrom-StageText $r.Message)['tag']
    try {
        $line = Wait-Log -Pattern ('melee-record \{.*"tag":"' + [regex]::Escape($tag) + '"') -Seconds 6 -FromStart
    }
    catch {
        if (-not (Test-GameAlive)) { throw }
        return $null
    }
    return ($line -replace '^.*?melee-record ', '') | ConvertFrom-Json
}

$saved = $null
$missing = 0
$total = 0
try {
    $settings = @{
        'Debug/ShotLog'              = 1
        'Debug/Trace'                = [int][bool]$TraceLog
        'Features/SurpriseSurrender' = 0
        'Features/Placement'         = 0
        'Features/Search'            = 0
    }
    Start-GameTest -Settings $settings
    Open-Mission
    [void](Send-Stage 'god on=1')
    $characters = @(Get-Characters)
    $suspects = @($characters | Where-Object { $_.role -eq 'suspect' -and $_.ai -eq '1' -and $_.down -eq '0' })
    if ($suspects.Count -lt 5) { throw 'Not enough suspects in this mission.' }
    # One suspect per kind of swing, one to be swung at and to stand in the way.
    $attackers = [ordered]@{ rifle = $suspects[0]; pistol = $suspects[1]; knife = $suspects[2]
                             bare = $suspects[3]; other = $suspects[4] }
    $who = @{}
    foreach ($name in $attackers.Keys) { $who[$name] = [int]$attackers[$name].id }
    Write-Host ("$($characters.Count) characters; " + (($who.Keys | ForEach-Object { "$_=$($who[$_])" }) -join ' '))
    [void](Send-Stage "park keep=$($who.Values -join ',')")
    # Held from the start, or they pick fights while the arena is being looked for.
    foreach ($id in $who.Values) { [void](Send-Stage "hold who=$id on=1") }
    # The suspects' own guns come from the mission; give each of them what its name says, and
    # nothing else, or they swing with whatever they draw instead.
    foreach ($arm in @(@('rifle', 'Primary_M4A1', 'revised'), @('pistol', 'Secondary_G19_V2', 'revised'),
                       @('knife', 'Melee_Knife', 'suspect'))) {
        [void](Send-Stage "disarm who=$($who[$arm[0]])")
        $armed = Send-Stage "arm who=$($who[$arm[0]]) weapon=$($arm[1]) folder=$($arm[2])"
        Write-Host "$($arm[0]): $($armed.Message)"
    }
    [void](Send-Stage 'navsample count=600 radius=7000' -Seconds 120)
    $arena = Send-Stage 'arena radius=350' -Seconds 120
    Write-Host "arena: $($arena.Message)"
    Start-Sleep -Seconds 3

    # Everyone not in the swing waits far off, so that they cannot get into the sweep.
    function Move-Aside([string[]]$Needed) {
        foreach ($name in $who.Keys) {
            if ($name -in $Needed) { continue }
            [void](Send-Stage "teleport who=$($who[$name]) pos=$($attackers[$name].pos)" -AllowFail)
            [void](Send-Stage "hold who=$($who[$name]) on=1" -AllowFail)
        }
    }
    $playerAt = ($characters | Where-Object { $_.role -eq 'player' }).pos
    function Get-Target($s) {
        if ($s.target -eq 'player') { return 'player' }
        # The player must not stand where the last swing left them.
        [void](Send-Stage "teleport who=player pos=$playerAt")
        return "$($who.other)"
    }
    foreach ($s in $scenarios) {
        Move-Aside (@($s.who) + $(if ($s.target -eq 'ai' -or $s.blocked) { 'other' }))
        [void](Send-Stage "master on=$([int](-not $s.off))")
        $arguments = $s.swing
        if ($s.blocked) { $arguments += " blocker=$($who.other)" }
        $target = Get-Target $s
        $got = 0
        $hits = 0
        for ($i = 0; $i -lt $s.count; $i++) {
            # Empty hands: the gun put away again each time, since its owner draws it back.
            if ($s.who -eq 'bare') { [void](Send-Stage "holster who=$($who.bare)") }
            $record = Invoke-Swing $who[$s.who] $target $s.name $arguments
            $total++
            if ($null -eq $record) { $missing++; continue }
            $got++
            if ($record.hit) { $hits++ }
        }
        Write-Host "$($s.name): $hits hits of $got swings"
    }
    foreach ($p in $probes) {
        Move-Aside (@('knife') + $(if ($p.target -eq 'ai') { 'other' }))
        $target = Get-Target $p
        # A knife swing places the two without moving the attacker; then look from there.
        [void](Send-Stage "swing who=$($who.knife) target=$target label=$($p.name) $($p.swing)")
        Start-Sleep -Seconds 2
        [void](Send-Stage "swing who=$($who.knife) target=$target label=$($p.name) $($p.swing)")
        $seen = Send-Stage "probe who=$($who.knife) target=$target step=4 wide=64"
        Write-Host "$($p.name): $($seen.Message)"
    }
    if ($Plan -eq 'full' -and -not $Only) {
        # A knife left to itself, put three metres from the player time and again: as shipped,
        # then believing no swing can land (no reach), then as shipped again, then switched off.
        $x, $y, $z = ((ConvertFrom-StageText $arena.Message)['pos'] -split ',') | ForEach-Object { [int]$_ }
        Move-Aside @('knife')
        $ini = (Get-TestPaths).Ini
        $reach = @{ 'reach_cm' = 150; 'front_cm' = 23 }
        foreach ($phase in @(@('on', 1, $false, 4), @('veto', 1, $true, 4), @('again', 1, $false, 2),
                             @('off', 0, $false, 3))) {
            $name, $master, $noReach, $rounds = $phase
            [void](Send-Stage 'mark label=between')  # what comes next belongs to no phase
            foreach ($key in $reach.Keys) {
                Set-IniValue -Path $ini -Section 'melee' -Key $key -Value $(if ($noReach) { 0 } else { $reach[$key] })
            }
            Start-Sleep -Seconds 2
            [void](Send-Stage "master on=$master")
            for ($round = 0; $round -lt $rounds; $round++) {
                [void](Send-Stage 'mark label=between')
                [void](Send-Stage "teleport who=player pos=$x,$y,$($z + 92)")
                [void](Send-Stage "hold who=$($who.knife) on=0")
                [void](Send-Stage "teleport who=$($who.knife) pos=$($x + 300),$y,$($z + 92)")
                [void](Send-Stage "mark label=natural-$name")
                for ($second = 0; $second -lt 8; $second++) {
                    # A swing at someone out of the player's sight does not play out.
                    [void](Send-Stage "face who=player at=$($who.knife)" -AllowFail)
                    [void](Send-Stage "status who=$($who.knife)")
                    Start-Sleep -Milliseconds 900
                }
            }
            Write-Host "natural, $($name): done"
        }
        [void](Send-Stage 'master on=1')
    }
    $saved = Save-SessionLog $Out
}
finally {
    if (-not $saved) { try { $saved = Save-SessionLog $Out } catch { Write-Host "log not saved: $_" } }
    Stop-GameTest
}

Write-Host "$total swings ($missing without a record); log in $saved"
python $analyzer $saved @checks --json (Join-Path $Out 'records.jsonl') | Tee-Object -Variable table
$code = $LASTEXITCODE
Set-Content -LiteralPath (Join-Path $Out 'table.txt') -Value $table -Encoding utf8
exit $code
