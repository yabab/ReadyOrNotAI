# Stock movement and civilian routines

Game v1.6.1, image RVAs. **C** = confirmed by disassembly, asset data or SDK. **I** = inferred. Nothing
here was checked in the running game; the probes at the end say how to check what matters.

## What the player can do (the yardstick)

The player's speed is computed each tick (`4B64B30`, base value from `4B50C60`). C, with
`RunSpeed` 320 from `BasePlayer`:

| Player | cm/s | How |
| --- | --- | --- |
| Jog | 240, 288 at low ready | 320 x 0.75 (the 0.75 is dropped while sprinting); at low ready x 1.2 |
| Walk | 96, 115 at low ready | the same x 0.4, with `bHoldingFastWalk` (+0x29BC) set: the walk key, `ToggleWalk` |
| Sprint | up to 416 | 320 x a ramp to `SpeedModifier_SprintMax` 1.3. `ToggleSprint` has no key as shipped: out of reach |
| Crouched | half | `SpeedModifier_Crouch` 0.5, written to `MaxWalkSpeedCrouched` |

Slowest first: crouched walk 48, at low ready 58, walk 96, 115, crouched jog 120, 144, jog 240, 288.

Multipliers on top (C): escorting somebody x0.6 (NeoAI lifts it, `missions.md`); stunned x0.75 (and
`StunMovementSpeedMultiplier` 0.75 on the base); recently hit `HitSpeedMultiplier` (0.8, recovering);
leg injury `1 - 0.1n`, not below 0.25; the held item's `MovementSpeedMultiplier` (+0x360). With the
weapon at manual low ready (point up or down) the base is `RunSpeed` x1.2 without the item factor.
Firing while sprinting ends the sprint (`4B68E20`, at `4B692C6`). The mouse-wheel speed percent and
the aim modifiers (`SpeedModifier_Aim` 0.85, `_AimFocus` 0.5) were not traced.

Weight and equipment:

- **`MovementSpeedMultiplier` does have a native reader**: `4B50C60`, at `4B50D27` and `4B50D79`. It
  is 1.0 on 128 of 132 weapon entries that have it (G18 1.3; suspect M249 and RPD and the flare
  pistol 0.0). `weapon-handling.md` and `design.md` say none was found.
- **`ItemWeight` changes nobody's speed.**
- SWAT armour: `clamp(1 + coverage x material.MovementSpeedModifier)`; no shipped material sets the
  speed value (default I = 0). Steel sets `MovementAccelerationModifier` -0.18 per coverage step.

## How AI are moved

### Speed: gaits of a move style

`URoNMoveStyleComponent` (character +0x1BE0) plays a style from `/Game/Blueprints/Animation/MoveStyleTable`
(a style name is `row_style`, e.g. `male01_suspect_rifle`). Each style has gaits with a speed and an
acceleration. C, from the table:

| Style (cm/s) | walk | jog | sprint |
| --- | --- | --- | --- |
| suspect and SWAT `rifle` (see probe 8 for SWAT) | 150 | 300 | 450 |
| `pistol` | 150 | 350 | 450 |
| `rifle_strafe`, `pistol_strafe` | 200 | 300 | - |
| unarmed (civilians, `male01_shared_unarmed`) | 170 | **400** | **500** |
| civilian flee (`male01_civilian_cowering`) | 170 | 320 | 450 |
| `rifle_suspicious` | 50 | - | - |
| injured | 70 | - | - |

Gait choice, in the character tick `4B30130` around `4B323F8`-`4B326ED` (C):

1. A debug gait if `bEnableDebugMoveGaitUpdate` (controller +0xA89, name at +0xA80).
2. With a path: `walk` for the first 350 cm travelled along it (constant at `754AFD0`), then `jog`.
   Without a path: `walk`.
3. Then, in this order: `ReasonsToStandStill` non-empty (or arrested and similar states) sets
   `MaxWalkSpeed` 0; `ReasonsToWalk` non-empty (or some states) forces `walk`; `ReasonsToSprint`
   non-empty forces `sprint`. The three are `TArray<FString>` on the character (+0x1F10, +0x1F20,
   +0x1F00), filled by activities.

So **any AI move longer than 3.5 m turns into a jog**, indoors and next to an enemy alike.

The component's tick (`4AFC350`) then writes the interpolated speed to **both** `MaxWalkSpeed` and
`MaxWalkSpeedCrouched` (`4AFC417`, `4AFC41F`), so **a crouched AI moves as fast as a standing one**
(C). The player is halved.

Stock already uses a speed multiplier in two places (C): suspect armour at spawn (`4B0DFD0`:
`FSuspectArmourData.MovementSpeedMultiplier` / `MovementAccelerationMultiplier`; every row of
`SuspectArmourDataTable` has speed 1.0, only `ExplosiveVest` has acceleration 0.85) and
`UCompliantActivity` (`4D135D0`). `UReadyOrNotCharMovementComp` overrides `GetMaxSpeed` (`4BCCBE0`)
only to slow someone escorting somebody.

### Crouch

AI crouch is the game flag `bIsCrouching` (+0x10B8), not the engine's `bIsCrouched`. Writers found in
AI code that were identified belong to `UTakeCoverActivity` (C; not every writer was identified);
no general "duck when shot at" was found (I).

Crouched movement animation: suspect move data names `male01_suspect_rifle_strafe_crouch`,
`..._pistol_strafe_crouch` and `..._rifle_strafe_heavy`, and the SWAT blueprint names
`male02_swt_crouch_strf`; **none of these is in `MoveStyleTable`** (C). The only crouched gait in the
table is `male01_mlo_rifle_crouch_strafe` (120 cm/s, walk only): made for the suspects' blueprint
and skeleton, never picked by the game's AI, and what NeoAI has suspects crouch in. Its assets are in
the `ReadyOrNotDLC4` plugin, inside the base game's pakchunk0. C.

`URoNMoveStyleComponent`: `SetOverrideMoveStyleByName` (`4AFBCC0`) keeps the present style's name at
+0xD0 to go back to, then sets the flag at +0xD8; while it is set the game's own choice of style
(vtable +0x498, `4AFBBD0`) returns at once. A second override keeps the first as what to go back to.
`ClearOverrideMoveStyle` (`4ADFDB0`) goes back. The style worn is a copy (+0xE0) of the table's row;
the animation blueprint takes all of it over when its **name** differs from the one it last saw
(`4AFE770`). The upper-body override (+0xA, +0x10 of the style) is laid from `spine_1` in local
space, over standing, walking and turning alike and below the aim offset. C.

**Settled in game and in the assets** (probe 2, 2026-12-24): suspects and civilians do not get any
lower, standing or walking, with the flag or with `ACharacter::Crouch()`. Their anim blueprint,
`ANIMBP_AI_MoveStyle_Base_V2`, does not mention crouching at all (it plays whatever style it is
given, the crouched one included); the officers'
(`ANIMBP_Player_TP_V4`) has crouch movement sets, and they go down to 90-96 cm with `Crouch()` (not
with the flag alone). What the game has for the others: montages in `AnimationDataTable` - the
civilians' cower (`tp_civ_cower`, played by name with `PlayMontageFromTableByName`) and, for
suspects, only crouched hit and flinch reactions, chosen by the flag.

### Hearing

A noise reaches an AI through the interface on the actor the noise names as its maker
(`IReceiveAISenseUpdates::OnAIHearingSense`): for gunfire the **weapon**
(`ABaseMagazineWeapon`, `499D430`: range from `GunShotHearingRange`, a delay of the listener's
reaction time plus `GunShotReactionTime`), and there are others on grenades, doors and traps.
A staged noise naming a suspect as its maker reached no AI listener (one naming the player does).
NeoAI's hearing hook therefore sees the weapon as the source of a shot until the game names the
character. For a door it sees the door; `LastDoorUser` says who. Walls and floors do not matter to the
game's hearing; NeoAI counts them in the same hook (`docs/design.md`, Hearing).

### Turning and weapon

The controller tick (`4B565E0`) eases actor yaw towards control yaw at 5/s standing and 7/s (suspects)
or 6/s moving (see `attacks-and-noises.md`): about half a second for 90 degrees. Not a fairness
problem. Whether stock AI fire while jogging or sprinting was not established (probe 4).

### Keeping out of each other's way

- `UReadyOrNotAvoidanceManager` ticks over `GameState.AllAICharacters` (+0x608), pairs AI that are
  close and not busy (`ACyberneticCharacter.AvoidingCharacter` +0x2360) and moves one aside with its
  controller's `AvoidanceMoveToActivity` (tick `4EBACE0`). C for the outline; thresholds not decoded.
- The **player** pushes: the player tick calls `4B6A690`, which, for an AI within about 1 m (one
  branch 1.5 m) of the player, gives it a `PushMoveToActivity` away (`4B6A260`: `SetLocation`, then
  add). The list is every AI, SWAT included. C.
- AI use `UReadyOrNotPathFollowingComp`, a plain path follower. `UPredictionPFComponent` (crowd) has
  no native user, and the AI blueprints set no RVO avoidance (C); so there is no crowd or RVO
  avoidance at run time (I).
- Nothing read here keeps anybody out of a doorway, predicts the player's path, or keeps SWAT out of
  a line of fire. I (from the two systems above and no such strings in the exe).

Turning a player push or an avoidance step into a move is therefore **reactive**: it starts once they
are already touching.

### Navmesh and animation limits

- AI walk the navmesh only. Doors are nav links (`bCanOpenDoorThroughNavLink`), wall holes are a
  traversal activity. `UBaseActivity::SetLocation` projects onto the navmesh.
- A sidestep needs free navmesh beside them; many corridors and all doorways have none.
- Locomotion is blendspaces per style with an adjusted play rate. How far a speed can be scaled before
  feet slide is unknown (probe 3).

## Civilians

### Who decides

The same utility system as suspects (`findings.md`): the game-mode tick `4EFD800` updates decisions
(`4B812C0`), each action is scored (`4A9EA50`) after its gates (`4A96DA0`), and the winner runs.
`UCivilianCombatActivity` adds only `CivilianFleeCombatMove`.

Archetypes (`Blueprints/AI/Archetypes/Core`, C; summarise with `scripts/research/actions.py`):

| Archetype | Actions | Movement |
| --- | --- | --- |
| `Civilian_Scared` ("Common Civilian") | Surrender (0.6), Walking Surrender, Hesitate Move Away, Hesitate Stationary, Noncompliant; Startle | Flee, Hide, Hard Cover, Seek Player |
| `Civilian_Unaware` | Non Compliant, Hesitate, Surrender; Startle, Roam | Flee, Hide, Hard Cover, Seek Player |
| `Civilian_Noncompliant` | Non Compliant, Surrender (0.75), Melee SWAT, Hesitate | Run from SWAT, Hide, Run from Noise |
| `Civilian_Threatened` | Surrender, Surrender to Suspects | Flee Suspects, Hide |
| `Civilian_Hostage` | Surrender, Surrender Exit, Surrender to Suspects | Flee, Hide, Hard Cover |
| `Civilian_Prisoner`, `_Training` | Surrender / self-arrest | none |

What opens them (common civilian, C):

- **Flee**: gate `AG_ExposedToAggressiveNoise`; its only consideration is `AC_RecentFriendlyDeath`, so
  without a recent death of their own side it scores nothing (whether 0 passes the threshold of 0 is
  probe 6).
- **Hide**: aggressive noise and `AG_NearbyHidingSpot`: the nearest `AllCoverLandmarks` entry by
  **straight-line distance, through walls**.
- **Hard Cover**: aggressive noise and a valid target (`UTakeCoverActivity`).
- **Surrender**: a valid target and `AG_RecentlyYelledAt` (`WasRecentlyYelledAt`); scored on visible
  SWAT, health, time seeing, distance, stun.
- **Hesitate (move / stationary)** (`AIAction_Hesitate*`): -0.05 morale and +0.05 stress a second;
  moving uses `UBpGameplayHelperLib::FindPositionAwayFromSwat` (`4DF4930`, from
  `RecentlySeenSwat`: sight based, but their current positions) with a shrinking radius.
- **Noncompliant**: montage and bark, gains morale.
- **Startle**: montage towards the noise; may fire a held gun.
- **Seek Player**: only with no target.

So the flight side of a civilian is driven by one bit, "heard an aggressive noise". There is no
freeze or cower state, nothing is decided by seeing a gunman who has not fired (I, from the gates),
civilians of one archetype choose alike, and their gait is faster than the player's (table above).

### Surrender, compliance and player orders

A shout reaches them as `4B5CA20` (heard) -> `4B5E220` (yelled at) -> `4B218E0` (morale); the yell
opens the surrender actions. Surrendered state is `UCompliantActivity` (+ `Surrender()`,
`IsComplying`, `IsSurrendered`); escorting is `UEscortedCharacterActivity`; restrain is a SWAT order.
**Anything NeoAI does has to leave these alone.**

## Levers a mod has

No new native hook is needed. Reflected (callable through the SDK):

| Function | Use |
| --- | --- |
| `URoNMoveStyleComponent::SetCharacterSpeedMultiplier(float)` | scale every gait; persists across gait changes. Native `4AFAA90` stores +0x1B4 and recomputes target +0x1A8 from gait speed +0x1AC |
| `SetCharacterAccelerationMultiplier(float)` | native `4AFA9F0`, +0x1B8 |
| `GetCharacterTargetSpeed()` | returns +0x1A8; check `+0x1AC x +0x1B4 == +0x1A8` before trusting the offsets |
| `SetMovementGaitByName(name, force)` | native `4AFBAE0`; unforced calls are deferred 1 s. The character tick overrides it each frame, so prefer the multiplier |
| `bIsCrouching` (field write) | crouch; the game takes it back unless rewritten each tick (`stage.cpp` does) |
| `ACyberneticController::GetPushMoveToActivity`, `UBaseActivity::SetLocation`, `AddActivity` | the stock step-aside, on demand |
| `AAIController::MoveToLocation`, `StopMovement` | as `placement.cpp` uses |
| `UNavigationSystemV1` project, raycast, random reachable point, `FindPathToLocationSynchronously` | refuges and sidesteps |
| `ACyberneticCharacter::Surrender`, `PlayDead`, `WasRecentlyYelledAt`, `IsHiding` | civilians |
| `ACyberneticController::HasBeenExposedToAggressiveNoise[_Tag]` | what the stock gates read |

Already hooked by NeoAI: `4A96DA0` (returns 0 to veto an action; `FAIActionData.ActionType` and
`CustomActionClass` say which).

Signatures of the natives named here, for check scripts or a later hook:

    4AFAA90  48 8B 01 F3 0F 11 89 B4 01 00 00 F3 0F 10 89 AC 01 00 00
    4AFA9F0  48 8B 01 F3 0F 11 89 B8 01 00 00 F3 0F 10 89 B0 01 00 00
    4AFBAE0  40 57 48 83 EC 20 0F 57 C0 48 8B F9 0F 2F 81 ?? ?? ?? ??
    4AFC350  48 89 5C 24 18 57 48 83 EC 30 48 8B 99 ?? ?? ?? ?? 48 8B F9
    4B30130  40 55 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 88 0E 00 00
    4B50C60  40 53 48 83 EC 30 48 8B 01 48 8B D9 FF 90 ?? ?? ?? ?? 84 C0 74 ??
    4B6A690  40 55 41 54 48 8D AC 24 ?? ?? ?? ?? 48 81 EC B8 02 00 00
    4B6A260  40 55 53 57 41 54 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 10 02 00 00
    4EBACE0  40 55 53 57 41 56 48 8D 6C 24 A8 48 81 EC 58 01 00 00
    4DF4930  48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 48 8D A8 ?? ?? ?? ?? 48 81 EC 30 02 00 00
    4D1BC60  48 89 5C 24 18 48 89 74 24 20 55 41 56 41 57 48 8D 6C 24 B9 48 81 EC D0 00 00 00 F6 81 ?? ?? ?? ?? 02

## Probes: what only the running game can settle

Verbs are those of `mod/src/stage.cpp`; "new" ones have to be added (design, step 1).

1. **Speeds.** For a suspect, a civilian and a SWAT member: `walk who=N min=1500 max=2500`, then
   `status who=N` every 0.25 s for 8 s. Expect walk then jog after 3.5 m (150 to 300; 170 to 400).
   For the player, walk and sprint by hand with `status who=player`: expect 240 and about 416.
2. **Crouched movement.** New `set who=N crouch=1`, and `walk` must no longer drop a held crouch. Read
   `speed=` and `tall=` while moving, take a screenshot. Is the body crouched, and at what speed?
3. **The multiplier.** New `pace who=N mult=0.5` calling `SetCharacterSpeedMultiplier`. Repeat probe 1:
   speeds halved in both gaits? Still there after `stun`, after a surrender, after a weapon change?
   Foot slide at 0.5 and 0.8 in screenshots.
4. **Firing on the move.** In any shooting check, read `speed` in the shot log: any AI round above
   260 cm/s? (With `FireDiscipline=0` for stock.)
5. **Vetoing combat moves.** Log in `GateDetour` the controller and `ActionType` for civilians, then
   `noise who=N tag=Gunshot`. Flee, Hide and HardCover should appear; return 0 and confirm no move.
6. **Sight without noise, and Flee's zero score.** Put a suspect with a gun 5 m in front of a calm
   common civilian (`teleport`, `face`), no shots, `state` for 10 s. Then `noise` a gunshot and record
   where they go and how fast.
7. **Push.** `teleport` a SWAT member into a doorway, walk the player into them: do they move, how far,
   and what when the doorway gives them nowhere sideways?
8. **Style names.** Log each AI's `CurMoveDataBlock` and `ActiveMoveStyle` name in a mission: do the
   SWAT and crouch style names resolve to anything?
