# How the stock AI works

Game v1.6.1 (UE 5.3.2). Hook addresses and byte signatures are in [hooks.md](hooks.md).
**C** = confirmed from disassembly, decompile or asset bytecode (static only, nothing was run in game).
**I** = inferred. Values come from `Config/AILevelData.ini` `[Global]` unless a difficulty file is named; which
file wins when both set a key is **not known**.

## The seven complaints

| # | Complaint | Verdict | Evidence |
|---|---|---|---|
| 1 | No ammo count | **Right for SWAT, wrong for suspects** (C) | AI weapons hold real magazines and each shot takes a round, but a police AI's reload fills the gun from nowhere and takes nothing from what they carry ([hooks.md](hooks.md) 1b). Suspects use theirs up. |
| 2 | No "will this shot land?" | **Right** (C) | No estimate anywhere on the fire path. |
| 3 | So they always fire | **Mostly right** (C) | Once a fire action wins, they shoot whenever the gates pass: ammo, weapon up long enough, time on target, roughly aimed, not a friendly in line, strafing flag, cooldown. None looks at odds. |
| 4 | No free lean | **Partly right** (C) | SWAT already quick-lean and use the player anim blueprint. Suspects and civilians use an anim blueprint that ignores lean. No AI uses free lean. |
| 5 | Stress depends only on weapon type | **Wrong as stated, but badly limited** (C) | Yells, stuns and door kicks do add stress, in tiny amounts; screams and grenade detonations add none; nothing decays. |
| 6 | Surprise should cause surrender | **Right** (C for action data) | Surrender needs a recent yell (or unarmed and facing the target). No surprise or from-behind input exists. |
| 7 | Perfect aim on the move | **Right in effect** (C) | A running suspect's cone grows by about 0.1 degree. |

## 1. Choosing an action

A utility system, scheduled by the **game mode tick**, not by the controllers (C).

1. Round robin over AI characters, at most 10 decisions per frame. SWAT are skipped here.
2. Interval by awareness: 0.05 s alert, 0.1 s suspicious, 0.2 s unalert.
3. Lists evaluated: combat moves, then the awareness state's actions plus squad actions, continuous actions
   (alert), trait actions. The lists live on the character's `UAIArchetypeData`.
4. Per action: skip on zero weight, cooldown or use limit; all gates must pass (each may be negated and
   has its own cooldown). Then each consideration: score -> response curve -> clamp 0..1 -> x weight, combined
   by add, subtract or multiply (multiplication has the usual compensation factor). Result x action weight;
   it must exceed the action's threshold. Highest wins.

**Blueprint logic** (assets that contain functions): Actions 37/42, CombatMoves 5/5, Considerations 44/50,
Gates 68/74, Squads 2/9, FactionManagers 4/19, Archetypes 1/38, ActionPresets 0/91. So replacing behaviour
in C++ means either bypassing the whole selector (`4B812C0`) or dealing with BlueprintNativeEvent overrides.
Native-only: considerations Health, IncapacitationHealth, Morale, Stress, NumberofNearbySuspects,
TargetHealth; gates HasEquippedItem, HasEquippedWeapon, HasSecondaryRangedItem, IsSurrendered, NumActiveAI,
ValidTarget.

SWAT are driven by activities (`USwatCombatActivity` calls the same fire function). What picks SWAT
targets and behaviour was **not** analysed.

## 2. Firing and accuracy

Chain (C): fire action -> `TryFireWeapon` (`4D02610`) -> `ComputeAimAndTrace` (`4CFDB50`) -> weapon
`FireFromMuzzle` -> server fire (`49A6570`) -> projectile spawn (`49A7F20`, shared with the player).
Reload: when it cannot fire and the magazine is not full, a reload is started (needs spare ammo).

### The AI cone (C)

- Aim gate first: muzzle within about 18 degrees of the target (dot >= 0.95; skipped under 2 m), plus a timer.
- `base` = `SuspectAccuracy` 3.5 deg (Casual 3.8, Hard 2.5) or `SwatAccuracy` 3.2-3.5; the archetype's
  `Accuracy` or the level data table can override it.
- Only above 1 m/s: `+ speed (m/s) x AccuracyLostPerMeterSecond` (suspects 0.04, SWAT 0.1).
- `+ distance x AccuracyLostPerTenMetersToTarget` (0 in shipped config).
- If `distance/10m x ShrinkAccuracyConeAtRangeScale (1.1) > 1`, the cone is divided by it.
- Multipliers: per-weapon-class offset, activity penalty; non-SWAT also pepper spray, recovery penalty,
  cover/blind fire (x5). Plus gas visibility penalty; +3 deg for a first shot after a 1.5 s pause on two
  weapon classes. SWAT base and movement penalty are scaled by a "Veteran" curve.
- Yaw and pitch each get a **uniform** random offset within +-cone. The traced result is stored in
  `CachedHitScanResult`, which the fire path then uses for the bullet direction.

Consequence: past about 9 m the cone shrinks exactly as fast as distance grows, so the error at the target
stops growing at about **+-0.55 m per axis** (3.5 deg base). Stress, target visibility, posture and lean are
not inputs.

### Shared with the player, and not

| | AI | Player |
|---|---|---|
| Magazines and reloads | yes (C) | yes |
| Projectile spread: `SpreadPattern` + ammo spread + movement term (`VelocitySpreadMultiplier` x horizontal speed), **all multiplied by `FirstShotSpread`** (0 on most suspect weapons) | yes (C) | yes |
| AI cone above | yes | no |
| Recoil, sway, `PendingSpread` growth | no (C) | yes |

Weapon facts for a hit formula: `FireRate` (+0x1048) is **seconds per round** (C). `ABaseWeapon::GetSpread`
returns a uniform random rotator within +-`SpreadPattern` (C). The full maths, per-weapon values, stock
full-auto switching and player handling are in `weapon-handling.md`.

## 3. Stress, morale, surrender

`Stress` is a float on the character. Sources (C):

| Event | Amount | Who |
|---|---|---|
| Heard gunshot / suppressed | 0.1 / 0.05 | suspects |
| Took damage | 0.5 | suspects |
| Stunned | 0.1 | all AI |
| Door kicked | 0.1 | AI near it |
| Heard a compliance yell (line of sight needed) | 0.1 | suspects |
| Friendly killed / squad member killed | 0.25 / 0 (Standard 0.75) | AI |
| Player aims at me / I am unarmed while tracking | 0.15 per s / 1.0 per s | AI |

Nothing adds stress for explosions heard, screams, or other people being flashed; there is **no decay**.
Its main effect: above `StressUntilWeaponRaise` (0.25 global, 1.5 in Standard) the "Shoot Gun (Stressed)"
action unlocks. The level data table can override the threshold.

**Morale** is separate and already richer: radial damage from gunfire, kills, grenades, breaching and
less-lethal hits, plus per-yell damage, scaled by `MoraleDamageRate`. Start values 0.6-0.9.

**Surrender** (C for data). "Surrender" needs a valid target and a recent yell, then scores ammo, tension,
stun time, suppression and morale. "Surrender Precombat" also needs: not in cover, never fired. The unarmed
variant needs the target facing the AI. Separately, the yell handler rolls an immediate surrender from the
player's Negotiator trait. A "Startle" reaction exists but only toward a target in front, and does not lead
to surrender by itself. Other native callers of `Surrender()` were not all analysed.

**The yell** reaches AI through hearing, not a direct call: see hooks.md section 5.

## 4. Senses and memory

- Custom sight sense plus UE hearing and damage; everything lands in
  `ACyberneticController::OnPerceptionUpdated` (C).
- **Sight is binary** (C). Against suspects and civilians only the **head** bone is traced. Against SWAT and
  the player up to four points are tried (head, head end, both lower arms), each with a pair of traces that
  must both be clear. No "fraction of the target visible" is computed: a mod must trace for it.
  `SightDetectionAccuracy` blends those points toward the body root (shipped 1.0 = the bones themselves),
  so legs or torso showing with head and arms hidden means unseen (I).
- Ranges 50 / 60 / 70 m (unalert / suspicious / alert). Reaction times for suspects 0.2 s sight, 0.05 s sound,
  0.025 s damage, halved when alert, +0.1 per 20 m for sight.
- Memory (C, reflected): the targeting component keeps seen characters with times, known friendlies /
  neutrals / enemies, heard noises and the current target's last known position. The controller keeps sense
  maps (sight, sound, damage) and `ExposedToStimulusTags` (tag, instigator, distance, location, age).
  There is no per-enemy position estimate with uncertainty, and nothing that says "this surprised me".
- `VisibleSwatPercentage` feeds the compliance morale consideration, but **no native write to it was found**.
  Check in game whether it ever leaves 0.

## 5. Lean

`AReadyOrNotCharacter` owns the state, so AI characters have it too (C). Values, fields and functions are in
hooks.md section 4. Summary: writing `FreeLeanX` [-40, 40] and `FreeLeanZ` [-40, 30] leans SWAT visibly.
Suspects and civilians need another anim blueprint or manual bone rotation. Stock SWAT tick calls `Lean()`
itself and must be handled.

## 6. Where to change each behaviour

| Behaviour | Best point | Kind |
|---|---|---|
| Hold fire by hit chance | `4D02610`, return 0 | native detour |
| Own scatter / accuracy | `4CFDB50`, then rewrite `CachedHitScanResult` | native detour |
| Ammo discipline, reload | read `Magazines`/`MagIndex`; decide inside the `4D02610` detour | memory + detour |
| Stress, decay, new sources | write `Stress` (+0x24F4) each tick | reflected property |
| Yell reaction | `4B5E220` | native detour |
| Surprise surrender | call reflected `Surrender()` | reflected function |
| Morale | `LowerMoraleOnCharacter` / `IncreaseMoraleOnCharacter` | reflected function |
| Senses and memory | observe `4B601E0`; own traces for visible fraction | native detour |
| Lean | write FreeLean fields after the SWAT tick (`4B2CCA0`) | memory + detour |
| Which action is taken | `4CFB010` or `4A9EA50` to veto; `4B812C0` to replace | native detour |
| Numbers only | `AILevelData.ini` keys, or detour the config getter `4E91830` | data / detour |

## Not known, check in game

1. Everything here is static; detours and field writes are untested at run time.
2. Precedence between `AILevelData.ini`, difficulty files and the level data table.
3. Whether `VisibleSwatPercentage` is ever non-zero.
4. SWAT decision making and target selection.
5. All routes into `Surrender()`, and a few stress writes in `ACyberneticController`/player code.
6. Player recoil and sway maths, and typical per-weapon spread values (weapon blueprints not extracted).
7. Which two weapon classes get the first-shot penalty; order of the four sight points.

Raw evidence (not tracked): `research/disasm/c/` (decompiles named `<label>_<RVA>.c`), `research/extracted/`
(assets and readable bytecode), `research/disasm/Suspect_Common_actions.txt`. Tools: `scripts/research/`.
