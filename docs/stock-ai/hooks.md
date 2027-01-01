# Stock AI hook points

Game v1.6.1, `ReadyOrNotSteam-Win64-Shipping.exe` sha256 `b1a96b28e6a489e7...`. RVAs are for that build; byte
signatures (`??` = wildcard) were each checked to match exactly one place in the file.

Status: **C** = confirmed by disassembly/decompile or asset bytecode. **I** = inferred, verify at run time.
Function names that are not reflected UFunctions are **my labels**, not symbols from the game.

## 1. Firing (all on `UBaseCombatActivity`; game thread)

| RVA | Label | Prototype | Status |
|---|---|---|---|
| `4D02610` | TryFireWeapon | `bool (UBaseCombatActivity*, AActor* Target, uint8 bInfiniteAmmo)` | C |
| `4CFDB50` | ComputeAimAndTrace | `bool (UBaseCombatActivity*, AActor* Target)` | C |
| `4CFC870` | CanFire (activity vtable +0x338) | `bool (UBaseCombatActivity*)` | C |
| `4CFC7D0` | ShouldReload (vtable +0x340) | `bool (UBaseCombatActivity*)` | I |
| `4D05DE0` | GetFireInterval | `float (UBaseCombatActivity*, ABaseWeapon*)` | C |
| `49D3500` | Weapon FireFromMuzzle | `void (ABaseMagazineWeapon*)` | C |

## 1b. Reloading (game thread)

Each way of putting ammunition in a gun asks `4E9BA30` whether the owner is police and, for an AI
that is, fills it and takes nothing from what they carry. `CanReload` of a magazine weapon only
asks for a second magazine; a shotgun's says yes to any AI. Shotguns: the shells in the gun are
`Shells` (+0x19A0), and `Magazines` holds the carried ones, in slots.

| RVA | Label | Prototype | Status |
|---|---|---|---|
| `49A62E0` | NextMagazine (weapon vtable +0xA48; the taser calls it too) | `void (ABaseMagazineWeapon*)` | C |
| `4A4C4B0` | AShotgun's: one shell | `void (AShotgun*)` | C |
| `4A4C3D0` | APepperballGun's: the next hopper | `void (APepperballGun*)` | C |
| `4E9BA30` | on a police team (not none, suspect or civilian) | `bool (AReadyOrNotCharacter*)` | C |
| `4D15A90` | the reload an AI starts on their own | `void (UBaseCombatActivity*, AActor*)` | C |

```
4D02610  48 8B C4 48 89 58 10 55 56 57 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC B0 01 00 00 48 83 B9 ?? ?? ?? ?? 00
4CFDB50  48 8B C4 55 53 56 57 41 54 41 55 41 56 48 8D A8 ?? ?? ?? ?? 48 81 EC E0 05 00 00
4CFC870  48 89 5C 24 08 57 48 83 EC 20 48 8B F9 48 8B 89 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0
4CFC7D0  48 89 5C 24 08 57 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 75 ?? 48 8B 8B ?? ?? ?? ??
4D05DE0  48 89 5C 24 10 48 89 7C 24 18 55 48 8B EC 48 83 EC 60 48 8B 89 ?? ?? ?? ??
49D3500  40 53 48 81 EC C0 00 00 00 F2 0F 10 05 ?? ?? ?? ??
```

**Where to intervene**

- *Hold fire* (hit-chance gate): detour `4D02610` and return 0 without calling the original. Every aimed combat
  shot from a combat activity goes through it. `+0x200` of the activity = controller, `+0x208` = AI character.
  Static callers: `4CFB010` (suspect/civilian actions), `4D122D0` and `4D154D0` (combat activity virtuals),
  `4D3B250` (`USwatCombatActivity`, so **SWAT fire through it too**).
- *Own accuracy model*: detour `4CFDB50`, call the original (keeps friendly-fire check and aim gate), then
  rewrite `TraceStart`/`TraceEnd` of `ACyberneticCharacter::CachedHitScanResult` (`+0x2638`, `FHitResult`).
  The server fire path (`49A6570`, weapon vtable +0x9C0) builds the bullet direction from
  `TraceEnd - TraceStart` (`char+0x26C0 - char+0x26A8`) and spawns at `TraceStart`. **C**
- The character's `bHitScannedFriendly` (`+0x2620` mask 0x80) blocks the shot when set.

**Fields**

| Owner | Offset | Meaning |
|---|---|---|
| Activity | +0x250 / +0x258 / +0x270 | scripted-fire actor / location / time |
| Activity | +0x274 / +0x278 / +0x280 | override target / accuracy multiplier / infinite ammo |
| Activity | +0x2B0 vs +0x32C | weapon-up time vs required time (no fire while less) |
| Activity | +0x338 | one-shot cone multiplier (reset to 1.0 after use) |
| Character | +0x1329 `bIsStrafing` | must be true to fire |
| Character | +0x1098 / +0x1099 `bLowReadyPointUp/Down` | either blocks fire |
| Character | +0x24FC `TimeSinceLastShot` | zeroed by the server fire path |
| Weapon | +0x15BC | cooldown until next shot (> 0 blocks) |
| Weapon | +0x16E0 / +0x16E8 / +0x16F0 | `Magazines` data / count / `MagIndex`; each magazine 4 bytes, `uint16` ammo first |
| Weapon | +0x1704 bit 0 / +0x1710 | `bInfiniteAmmo` / `AmmoMax` |

**Ammo is real for AI** (C): server fire path calls `RemoveAmmo` (`49A51C0`, weapon vtable +0xA30) when the
weapon has authority. It only skips consumption if `bInfiniteAmmo`. Reflected `GetAmmoInMagazine`, `HasAmmo`.

Reflected alternative for forcing shots at a point (no native hook):
`UBaseCombatActivity::ScriptedFireAtLocation(Location, Time, bOverrideTarget, AccuracyPenaltyMultiplier, bInfiniteAmmo)`,
`ScriptedFireAtActor(...)`, `StopScriptedFire()`. Native `4D1B930`:
```
4D1B930  F2 0F 10 05 ?? ?? ?? ?? 66 0F 2E 02 75 ?? F2 0F 10 05 ?? ?? ?? ?? 66 0F 2E 42 08 75 ?? F2 0F 10 05 ?? ?? ?? ?? 66 0F 2E 42 10 74 ?? 0F 10 02 0F B6 44 24 30
```

## 2. Stress (`ACyberneticCharacter::Stress`, float, `+0x24F4`, reflected)

Simplest intervention: **read/write the property**. Most native stress writes are inlined, so hooking
`IncreaseStress` catches almost nothing. There is **no native stress decay** (`DecreaseStress` is only reachable
from script). `Stress > GetStressUntilWeaponRaise()` is what unlocks "Shoot Gun (Stressed)".

| RVA | Source of stress (label) | Status |
|---|---|---|
| `4B1FB70` | ASuspectController vtable +0x9C0: gunshot / suppressed gunshot heard (adds no stress for explosions) | C |
| `4B5E220` | ACyberneticController vtable +0x928: heard a compliance yell; suspects only, `ComplianceYellStress` (0.1) | C |
| `4B1F410` | ASuspectController vtable +0x960: damage | C |
| `4B2AAC0` | ACyberneticCharacter vtable +0xF00: stun | C |
| `4B5CBF0` | ACyberneticController vtable +0x910: door kick | C |
| `4DCF580` | squad member killed | C |
| `4BF17F0`, `4BF1C80` | ACoopGM: friendly killed | C |
| `4B30130` | ACyberneticCharacter vtable +0xAC0 per-frame: player ADS at me, no weapon equipped | C |

```
4B1FB70  40 55 41 54 41 55 41 56 48 8D 6C 24 C9 48 81 EC A8 00 00 00
4B1F410  48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 50 4C 89 74 24 60
4B2AAC0  4C 8B DC 55 56 41 55 41 56 49 8D AB ?? ?? ?? ?? 48 81 EC E8 01 00 00
4B5CBF0  48 85 D2 0F 84 ?? ?? ?? ?? 55 53 56 41 54 41 57
4DCF580  4D 85 C0 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 56 48 83 EC 40
4BF17F0  48 8B C4 48 81 EC 88 00 00 00 48 89 58 10 48 89 68 18
4BF1C80  48 8B C4 48 89 50 10 55 48 8D 68 88 48 81 EC 70 01 00 00
4B30130  40 55 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 88 0E 00 00
4B18FE0  F3 0F 58 89 ?? ?? ?? ?? F3 0F 11 89 ?? ?? ?? ?? C3                         (IncreaseStress)
4B0BD20  F3 0F 10 91 ?? ?? ?? ?? 0F 57 C0 F3 0F 5C D1 F3 0F 5F D0                  (DecreaseStress)
4B18590  48 83 EC 38 48 8B 81 ?? ?? ?? ?? 48 85 C0 74 ?? 80 B8 ?? ?? ?? ?? 00      (GetStressUntilWeaponRaise)
```

## 3. Action selection

Suspects and civilians are scheduled from the **game mode tick**, not from their own tick. SWAT (team 1, 2, 5)
is skipped by this scheduler.

| RVA | Label | Prototype | Status |
|---|---|---|---|
| `4EFD800` | AReadyOrNotGameMode tick (vtable +0x4F0): round robin, max 10 decisions per frame | `void (GameMode*, float)` | C |
| `4B812C0` | Controller decision update | `bool (ACyberneticController*, float DeltaTime)` | C |
| `4A903D0` / `4A90260` | Pick best of one or two action lists | returns `FAIActionData*` | C |
| `4A9EA50` | Score one action | `void (ACyberneticController*, FAIActionData*, TArray<FAIActionData*>* Out)` | C |
| `4A96DA0` | All gates open? | `bool ({ACyberneticController*, UWorld*}*, FAIActionData*)` | C |
| `4A9E850` | Commit chosen action | `void (FAIActionData*, ACyberneticController*)` | I |
| `4CFB010` | Combat activity performs action | `void (UBaseCombatActivity*, FAIActionData*)` | C |
| `4B467F0` | Re-check the current action (only interrupt-capable ones) | `void (ACyberneticController*, TArray*, FAIActionData**)` | C |

```
4EFD800  40 55 57 41 57 48 8D 6C 24 D0 48 81 EC 30 01 00 00
4B812C0  40 53 55 56 41 56 48 83 EC 68 48 83 B9 ?? ?? ?? ?? 00
4A903D0  48 8B C4 48 89 48 08 57 41 54 41 55 41 56 41 57 48 83 EC 40 4C 63 62 08
4A90260  48 89 4C 24 08 56 57 41 56 48 83 EC 30 4C 63 72 08
4A9EA50  4C 89 44 24 18 55 57 41 56 48 8D 6C 24 B9 48 81 EC E0 00 00 00
4A96DA0  48 89 5C 24 08 55 56 57 41 56 41 57 48 83 EC 40 48 8B BA ?? ?? ?? ??
4A9E850  40 55 56 48 83 EC 48 48 8B F1 0F 29 74 24 30 4C 8B C2
4CFB010  40 55 56 41 54 48 8D 6C 24 80 48 81 EC 80 01 00 00 48 8B 05 ?? ?? ?? ??
4B467F0  40 55 41 55 41 56 41 57 48 83 EC 38 45 33 F6 4C 8B FA
```

Controller fields: `+0x9A0` combat activity, `+0x623` awareness state, `+0x3D8` decision interval (the scheduler
overwrites it every visit: 0.05 alert, 0.1 suspicious, 0.2 unalert) and `+0x3DC` accumulator,
`+0x920` the action it is at, whatever its state of alertness: `4B467F0` puts the next one there. `+0x928` and
`+0x930` keep the first one begun while unalert and while suspicious, not the later ones, for ending it when that
state is left; so neither says what somebody is doing. C (`scripts/research/random_fire.py` checks the first).
`+0x938` combat move, `+0x940` continuous. `aimless.cpp` reads `+0x920` to tell the game's "Fire Randomly".

To veto or replace a choice, detour `4CFB010` (one call per committed action) or `4A9EA50` (per candidate:
don't call the original to remove it). To take over completely, detour `4B812C0`.

Data level:

- `UAIActionConsideration::Score_Implementation` and `UAIActionGate::CanOpen_Implementation` are both virtual
  slot 87 (vtable `+0x2B8`). Most shipped considerations/gates are Blueprint subclasses that override the
  BlueprintNativeEvent, so change them by hooking `ProcessEvent` / the UFunction, or by replacing the asset.
- `UAIArchetypeData` (character `+0x2238`, reflected `Archetype`) holds the per-archetype action lists
  (`AlertActions +0x48`, ... `CombatMoveActions +0xB8`): editable in memory or by asset override.

## 4. Lean (verified)

The player anim instance (`URoNAnimInstance_PlayerTP_V3::NativeUpdateAnimation`, `4AF22F0`) reads, from **any**
`AReadyOrNotCharacter`: `LeanAngleY = FreeLeanX + QuickLeanAmount`, `LeanAngleZ = FreeLeanZ`,
`bLeanLeft/Right` from `+0x10D2/+0x10D3`.

| Character | Anim blueprint | Lean visible? |
|---|---|---|
| `CyberneticsSwat_V2` | `ANIMBP_Player_TP_V3` in game (static analysis had named `..._V4`) | **Yes** (stock SWAT already quick-leans) |
| `CyberneticsSuspect_V2`, `Cybernetics_Civilian_V2` | `ANIMBP_AI_MoveStyle_Base_V2` | **No**: that anim instance never reads the lean fields |

So SWAT free lean only needs the two floats written; suspects additionally need an anim change (swap the mesh
anim class to the player TP blueprint, or rotate spine bones yourself).

| Field | Offset | Range / note |
|---|---|---|
| `QuickLeanAmount` | +0x10BC | -15..15 (left/right); the whole free lean for part of a frame while the player holds the key |
| `FreeLeanX` | +0x10C8 | -40..40 |
| `FreeLeanZ` | +0x10CC | -40 (down) .. 30 (up) |
| `bFreeLeaning` | +0x10D0 | while true, `Lean()` moves FreeLean instead of QuickLean |
| `bIsLeaning` | +0x10D1 | set by `Lean()` |
| `bLeaningLocked` | +0x193A | `Lean*()` do nothing while set |

- Writing `FreeLeanX`/`FreeLeanZ` directly persists for AI: only the player's input path calls
  `LeanRight`/`LeanUp`. **C** for static callers; confirm in game.
- `Lean(float)` (`4E9DC80`) interpolates one frame step per call: call every tick to hold a quick lean.
- `ASWATCharacter` tick `4B2CCA0` calls `Lean()` itself (line traces for a sight line, or a value from its
  controller). NeoAI detours it: it does nothing for an officer whose lean NeoAI has in hand.
- `GetCollisionIgnoredActors` (`4E8E750`) is what that sweep passes through: themselves, what they carry, and
  nothing in the air. NeoAI adds casings and rounds ([leaning.md](../leaning.md)).
- `GetLeanAmount` (`4E92A10`: character, direction, lean, most) sweeps a capsule for the room there is, from
  `spine_3`, or for the player from the camera, whose easing that moves on by a frame ([leaning.md](../leaning.md)).
- `4EC0FB0` (character, always) settles how often a body is posed: update rate optimisation on or off for
  `Mesh` and `FaceMesh`, thresholds 0.0035 / 0.0005 of the screen, `VisibilityBasedAnimTickOption`. Called for
  everyone on every frame, from `AReadyOrNotCharacter`'s tick `4EB9140` or the significance manager
  (`4DDCAE0`). NeoAI detours it: `always` for whoever it keeps posed ([leaning.md](../leaning.md)).
- The muzzle follows the animated mesh and the AI shot starts at the muzzle component, so lean moves the shot.

```
4E9DC80  40 53 48 81 EC B0 00 00 00 80 B9 ?? ?? ?? ?? 00                    Lean
4E92A10  48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC 50 0A 00 00   GetLeanAmount
4E8E750  48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B DA 48 C7 02 00 00 00 00   GetCollisionIgnoredActors
4EC0FB0  40 56 57 48 83 EC 28 48 8B B1 ?? ?? ?? ?? 48 8B F9 84 D2 74 31 80 A6 ?? ?? ?? ?? FD   how often a body is posed
4E9E000  4C 8B DC 53 48 81 EC C0 00 00 00 80 B9 ?? ?? ?? ?? 00              LeanRight
4E9E1D0  48 8B C4 53 48 81 EC B0 00 00 00 80 B9 ?? ?? ?? ?? 00 48 8B D9 0F 29 70 E8   LeanUp
4B2CCA0  40 55 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 98 0E 00 00              ASWATCharacter tick
4AF22F0  40 55 53 57 41 54 41 55 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 10 04 00 00   PlayerTP_V3 anim update
```

## 4a. Lights and lasers (read 2026-12-31)

Units on a gun are `UEmitterAttachment`s in the underbarrel, overbarrel or illuminator place, each with
its `SpawnedEmitters`: `ULightEmitterComponent`, or `ULaserEmitterComponent`, infrared when
`Spec.bRequireNVG` (+0x2C8). On or off is `bRepOn` (+0x2A1).

| RVA | Label | Note |
|---|---|---|
| `4B2E498` | in the officers' tick `4B2CCA0`: counts +0x2968 (float, seconds) down to the next copying of the squad leader's light and laser | drawn again as 1 to 5 s; officers have no order for it. C |
| `49C9670` / `49C89F0` | a weapon's first light / first laser `UEmitterComponent* (ABaseWeapon*)` | the first alone, whichever kind it is: the infrared laser of a PEQ-15 is its second. C |
| `4BDBCF0` | `UEmitterComponent::Toggle` `void (this, bool)` | reflected. C |
| `4BE1270` | a laser's tick | an infrared one is hidden unless the local player's `bNVGOn`. C |
| `4D154D0` | combat activity: light and first laser on | suspects only, not the SWAT teams. C |
| `4D615A0` `4D62240` `4D3C6E0` `4D3D190` | searching a hiding place: light and first laser on, then off | C |

```
4B2E498  F3 0F 10 86 68 29 00 00 F3 41 0F 5C C6 0F 2F C7 F3 0F 11 86 68 29 00 00
```

## 5. Yell, surrender, morale

**The whole yell chain** (C): yell -> noise tag `SWATYellForCompliance` -> AI *hearing* -> controller heard-noise
(`4B5CA20`) -> controller yelled-at (`4B5E220`):

1. line-of-sight check (controller vtable +0x770 = `4B55810`); stops here without it
2. `OnOfficerShouted` on the character (-> `4B218E0`)
3. first time only: immediate `Surrender()` roll, chance = the yeller's "Negotiator" trait (0 without it)
4. morale damage `PlayerYellMorale.Damage` 0.05 / `AIYellMorale.Damage` 0.025
5. suspects only: stress += `ComplianceYellStress` 0.1

| RVA | Label | Note |
|---|---|---|
| `4B5CA20` | ACyberneticController heard-noise (vtable +0x958) `void (this, AActor* Instigator, const FAIStimulus*)` (tag at stimulus +0x40) | routes the yell tag to +0x928. C |
| `4B5E220` | ACyberneticController yelled-at (vtable +0x928) `void (this, AReadyOrNotCharacter* Shouter)` | steps above; detour it to own the reaction. C |
| `4B55810` | can this controller hear that yell (LOS trace, vtable +0x770) | C |
| `4B218E0` | ACyberneticCharacter on-yelled-at (vtable +0x1158) `void (this, AReadyOrNotCharacter* Shouter, bool bLOS)` | sets `bHeardYellFromOfficer` (+0x22D9), zeroes `TimeSinceHeardOfficerYell` (+0x22DC), fires `OnHeardOfficerYell(Shouter, bLOS)`. Reflected entry: `OnOfficerShouted`. C |
| `4B2B740` | `ACyberneticCharacter::Surrender` (vtable +0x1150) | reflected `Surrender()`. C |
| `4BD1D40` | `UMoraleComponent::LowerMoraleOnCharacter` native `void (UMoraleComponent*, ACyberneticCharacter*, float, FName Reason)` | scales by `MoraleDamageRate`; reflected. C (argument order I) |

```
4B5CA20  48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 50 48 8D B1 ?? ?? ?? ??
4B5E220  48 89 5C 24 10 48 89 74 24 20 57 48 81 EC 90 00 00 00 48 83 B9 ?? ?? ?? ?? 00
4B55810  40 55 53 41 54 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC B0 03 00 00
4B218E0  48 8B C4 48 89 58 18 55 57 41 56 48 8D 68 A1 48 81 EC C0 00 00 00 0F 29 70 D8
4B2B740  40 55 41 56 48 8D 6C 24 E8 48 81 EC 18 01 00 00 4C 8B F1
4BD1D40  48 85 C9 0F 84 ?? ?? ?? ?? 4C 89 44 24 18 48 83 EC 58
```

The game's officers yell by themselves (read 2026-12-31, C): `USwatCombatActivity`'s tick (`4D53400`, slot 89) calls
`Server_Yell` (`4EB2630`) every 3 s (its own timer, +0x510; 0.35 s shared by the team) for as long as they have a
tracked target, whether they shoot or not. `UTakeHostageActivity` has a handler for being yelled at
(`4D4CFF0`), which adds to a value of the suspect's at +0x1D7C.

Other reflected entry points: `FakeSurrender(bool bIsMelee)`, `WasRecentlyYelledAt(Seconds)`,
`GetVisibleSWATPercentage()`, `ForceFireGun(float Chance)`;
`UMoraleComponent::ApplyRadialMoraleDamage(...)`, `IncreaseMoraleOnCharacter`, `ResetMoraleOnCharacter`.

## 5a. Giving up, faking it and hiding (read 2026-12-30; hooked, not yet seen in game)

`4B2B740` (`Surrender`) is where every way of giving up ends: a yell (`4B5E220`, by the Negotiator
trait's chance), a less-lethal hit (`4B32DE0`), three combat actions (`4D0CB00`, `4D0CBB0`, `4D0D330`),
the end of a hiding (`4D45A30`) and of `UCommitSuicideActivity` (`4D01760`), a civilian's in the
controller's tick (`4B7D1E0`): any whose morale (`UMoraleComponent` +0xE0) is at 0.001 or less and
who is not stunned, whoever is or is not there. C. It plays table row `tp_surrender`, in which the weapon is let go of
0.1 to 0.5 s in (`UDropWeaponAnimNotify`).

It refuses (C): the SWAT side; in ragdoll (`4E9B3F0`), `bRecoveringFromRagdoll` or while `LastGetUpMontage` plays; while
`tp_surrender`, `tp_fake_surrender`, `tp_fake_surrender_knife`, `tp_surrender_exit`, `tp_surrender_exit_fake` or
`tp_surrender_exit_fake_knife` plays; one who has surrendered; with +0x2748 set (not read what that is); and with
`EscortedByCharacter` set. **It does not ask about stuns.**

| RVA | Label | Note |
|---|---|---|
| `4B10200` | `FakeSurrender(bool bIsMelee)` | rows `tp_fake_surrender`, `tp_fake_surrender_knife`; the second time (+0x2506) it calls the real one. C |
| `4AF7A60` | `UDropWeaponAnimNotify`'s Notify `void (this, mesh, animation, event)` | the mesh's owner (+0x98) drops what is in hand. C |
| `4B9CE80` | a squad trait's chance `float (FName Trait, UWorld*)` | 0 when nobody has it. C |
| `4D5D4F0` | `UTakeCoverAtLandmarkActivity` start `void (this, AController*)` | uses `CoverLandmark` when set; wants their team in `AllowedTeamsForCover`. C |
| `4D4CB90` | ...yelled at `void (this, shouter, bool bLOS)` | may leave: always with a line of sight, else half the time. C |
| `4D64C80` | ...waiting in the spot `void (this, float dt, float waited)` | may leave at once when `bAllowAbruptExit` and an officer has a clear line (`4D4A5D0`). C |

What the gun does in each animation, by the poses at the moment it is let go of (read 2026-12-31;
`scripts/research/surrender_poses.py` checks it, C):

| Animation | Let go of | |
|---|---|---|
| row `tp_surrender`, rifle, 1 / 2 / 3 | 0.28 / 0.48 / 0.45 s | dropped from 1.2 m, thrown, thrown down from a crouch |
| row `tp_surrender`, pistol, 1 / 2 / 3 | 0.36 / 0.28 / 0.49 s | thrown, 3 to 5 m/s |
| `AM_Compliance_Rifle_Drop` | 6.35 s | laid on the ground, hands up from about 8.2 s |
| `AM_Compliance_Pistol_Drop` | 2.55 s | laid down, hands up from about 4.4 s |
| `AM_Compliance_RIfle_Drop_Fake`, `.._Pistol_Drop_Fake` | never | as the two above to 3.2 and 1.9 s (within 9 and 21 cm); the gun is up at the `ComplianceFake` notify, 3.60 and 3.02 s |
| row `tp_surrender_exit_fake`, 1 / 2 / 3 | | on their knees: the hand has moved 10 cm by 0.25 s, pistol in hand 0.70 s (`SpawnWeapon`, `IC_Secondary`: the one they carry, and only without one a random pistol), first shot 1.13 s |

The four `AM_Compliance_..` ones are played by `UCompliantActivity` alone (the `AICompliantAction_..` actions; `4D20720`
picks the real or the fake one), which calls `Surrender` only at its end (`4D01760`). NeoAI refuses those actions as ways
of giving up, and plays the animations itself over `Surrender` (`handover.cpp`).

| RVA | Label | Note |
|---|---|---|
| `4B23B90` | the end of `tp_surrender`'s animation | nothing when `bSurrenderComplete` is set; else broken off: both flags off, they have not surrendered; run out: both on. C |
| `4EB9600` | the character's tick | `TimeSurrendered` (+0x1228) runs while `bSurrendered`. From 1.5 s the hands are `CWT_Surrendered` (`4E8F260`). C |
| `4B2C0F0` | `SurrenderExit(type, at)` | reflected. Clears the flags and `TimeSurrendered`, sets `TimeSinceLastAggressiveForce` to 0, plays the row for the type. Asks nothing of `4B09970`. C |
| `4B09970` | `CanExitSurrender` | no while being arrested, while on the way out already, and while any AI's activity is a `UArrestTargetActivity` for them, the walk there included. C |
| `4B1B900` | `IsUnjustifiedUseOfForce` | a suspect: arrested or being arrested, yes; attacked within 4 s, no; surrendered for 1.5 s or more, yes. C |
| `4EA7910` | `Play3PMontage(montage, from, rate)` | refuses only in a paired interaction or a death. C |

Playing dead (read 2026-12-31, C):

| RVA | Label | Note |
|---|---|---|
| `4D23DF0` | `UBaseCombatActivity`: start `bool (this, bool silent, bool force)` | gives `PlayDeadActivity` (+0x378). Refuses when they cannot act (vtable +0xAC8), hide, or the cooldown all share (`8E43BFC`) runs and it is not forced. NeoAI calls it |
| `4D103D0` | ...hit by a player | over 7 m off, health at 35% or less, 40%; incapacitated by then |
| `4B5B960` | a door blown up | within 5 m, forced |
| `4B265C0` / `4B2B6E0` | the character's fall / getting up | `bIsPlayingDead` (+0x22F8 bit 2) |
| `4D5ECE0` | the activity's end `void (this, bool surrender)` | writes `surrender` straight into `bSurrendered` and `bSurrenderComplete` (+0x1218, +0x1219), not through `4B2B740`, and stands them up. True from the tick (`4D520E0`, aimed at), a yell (`4D4C870`), and damage or a stun (`4D4BF30`, from 2 s on). NeoAI's hook makes it false |
| `4B14F20` / `4B189B0` | standing up out of the ragdoll | `bRecoveringFromRagdoll` (+0x22F8 bit 0) until the animation (`LastGetUpMontage`, +0x22F0) is over. Until then they can neither act (`4B195E0`) nor `Surrender` |

Its flags, +0x275: 1 in the spot, 2 may leave, 4 the way out is playing, 8 gives up when out, 0x10 may
leave at once.

```
4B10200  48 89 5C 24 08 57 48 83 EC 50 48 83 B9 ?? ?? ?? ?? 00 0F B6 DA
4AF7A60  40 53 48 83 EC 20 48 8B 9A ?? ?? ?? ?? 48 85 DB 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38
4D5ECE0  48 89 5C 24 08 57 48 83 EC 70 48 8B 81 ?? ?? ?? ?? 48 8B F9 88 90
4B9CE80  48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 85 D2 74 ?? 48 8D BA ?? ?? ?? ??
4D5D4F0  48 89 54 24 10 48 89 4C 24 08 55 53 57 41 55 41 56 48 8D 6C 24 C9 48 81 EC B0 00 00 00
4D4CB90  48 89 5C 24 10 48 89 74 24 18 55 41 56 41 57 48 8D 6C 24 B9 48 81 EC A0 00 00 00
4D64C80  4C 8B DC 55 56 49 8D AB ?? ?? ?? ?? 48 81 EC 28 03 00 00
```

## 5b. Stuns (read 2026-12-30; hooked, not yet seen in game)

`EStunType`: 1 tased, 2 gassed, 3 flash, 4 stung, 5 beanbag, 6 pepperball, 7 rubberball,
8 pepper spray, 9 toxic gas.

| RVA | Label | Note |
|---|---|---|
| `4B2AAC0` | `ACyberneticCharacter::StartStun` (vtable +0xF00) `void (this, EStunType, AActor* Causer, float Duration)` | keeps the duration at +0x189C, adds 0.1 stress. C |
| `4B2A8C0` | `ACyberneticCharacter::StartPepperSprayed` (vtable +0xF10) `void (this, APepperspray*)` | called again and again while the spray is on them (`4A52A90`). C |
| `4B2A620` | `ACyberneticCharacter::StartBeingTasered` (vtable +0xF20) `void (this, float, ATaser*)` | goes on through the base class's (`4EB7850`) to `StartStun(1)`. C |
| `4B33670` | the damage of a less-lethal hit on a suspect (vtable +0xE98) | takes from a pool of its own at +0x1C88 by stun type; at none it is filled again and the stun animation (`4B273E0`) starts, then a trait may have them surrender. C |
| `4B32DE0` | the same for everyone else | leaves the SWAT side alone (`4E9BA30`). C |

| `4C18780` | `UStunDamage`'s own handler `void (this, character, amount*, event*, controller, causer)` | flinch, then `StartStun` of the type at +0x770; turns away at an `ASWATCharacter`. Stingers. C |
| `4C183A0` | a 9-bang's bang | `StartStun(3)` for the configuration's `AINineBangerStunDuration`, each bang anew; turns away at an `ASWATCharacter` too. C |
| `4C17FA0` | the shotgun's flash round (`UFlashThunderDamageType`), not a flashbang: that goes through `4C18780` | by distance and the angle to it, straight to `StartStun(3)`. C |
| `4C17E10` | CS gas | asks vtable +0xF30 first, then `StartStun(2)`. C |

What officers have of their own (`ASWATCharacter`'s vtable is `74E9290`), all taken away by
`parity.cpp` unless `OfficerStuns=0`. C:

* `StartStun` (+0xF00, slot 480) is an empty function (`B08FD0`) shared with much else, so NeoAI
  changes the slot, not the function. From there it is everyone's `4B2AAC0`.
* "Does this damage do anything to me" (+0xF30, slot 486) is `4B19A20`: no to every
  `CSGasDamageType`. Everyone else's, `4B19960`, looks at the roster row's immunities and at
  `BlockAnyDamageFrom` of what they wear, where a gas mask lists gas and pepper.
* `USwatCombatActivity::CanFire` (`4D39650`, slot 103) never asks whether they are stunned; the
  base's (`4CFC870`) does.

`4C18780` and `4C183A0` turn away before they get that far, so `parity.cpp` follows both and gives
officers the stun they left out: a 9-bang's for as long as it stuns a suspect
(`AINineBangerStunDuration`, 10 s, on HARD 5), a stinger's for the usual time.

Anti-flash goggles block a flash's direct hits only in the game's data; NeoAI has them stop the
stun (`UInventoryComponent::IsWearingAntiFlashGoggles`), a 9-bang's as well.

```
4C18780  48 85 D2 0F 84 ?? ?? ?? ?? 48 89 5C 24 10 57 48 83 EC 50
4C183A0  48 85 D2 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 56 48 83 EC 60
4B19A20  48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B FA 48 8B F1 48 85 D2 74 ?? E8 ?? ?? ?? ??
4B19960  48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B DA 48 8B F1 48 85 D2 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30
4D39650  40 53 48 83 EC 20 48 8B D9 48 8B 89 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B 10
4AFBCC0  40 53 48 83 EC 20 48 8B 81 ?? ?? ?? ?? 48 8B D9 48 89 81 ?? ?? ?? ?? 48 8B 01
4B2A8C0  48 85 D2 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 56 48 83 EC 50 48 89 5C 24 60 48 8B EA
4B2A620  48 89 5C 24 10 57 48 83 EC 30 83 B9 ?? ?? ?? ?? 00
```

## 5c. Who somebody is

* **Suspects.** `ACyberneticCharacter::SpawnedFromSpawner` is the `AAISpawn` they came from. It
  draws one of `SpawnArray` for each and keeps the drawn `FSpawnData` at +0x2B0, not in the SDK:
  `AAISpawn::DoSpawn` (`4A00D90`, `48 89 5C 24 20 55 56 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC B0 01 00 00`)
  reads the roster table at +0x2B8 and the row at +0x2C0. C.
* **Officers' mood** in Commander Mode is `URosterCharacter::StressLevel` (+0x30), off
  `ASWATCharacter::RosterCharacter`. The roster screen (`BP_RosterSelectionFunctionLibrary`,
  `GetStressLevelText`) says Content to 0.2, Anxious to 0.5, Stressed to 0.75, Crisis above. It is
  not copied into the mission's `Stress`. `UBpGameplayHelperLib::IsCommanderMode` is `4E0C440`. C.
* **Who took a door.** `ADoor::KickDoor` (`49CDE50`) writes `LastDoorUser` (+0x810) before its
  effects and before `OnDoorKicked`; `RamDoor` (`49DB5B0`) does so through `49DE8E0`. C.

* **Traps on doors.** `ADoor::AttachedTrap` (+0x820, both leaves), `ATrapActor::TrapStatus` (+0x339:
  0 live, 1 gone off, 2 taken off). Set off by: the door's tick (`49E5350`), the leaf opened the
  trap's way past `IncrementAngle`; the trap's tick (`4A55DE0`), a character in the wire box within 5 m
  on its side, or with the door open, for whom +0x738 (`4A4F7E0`) is true: AI officers are passed
  over before it, suspects only while placing one; and the breaking of the door (`49BF070`). C.
  `496DB90` raises `OnTrapTriggered`, `496DB10` `OnTrapDisarmed`. `49E05E0` puts one on a door by its
  `TypeOfTrap`. C.
* **Who knows.** `SetDoorTrapKnowledge(suspects, known)` is the door's flag byte +0x860 (0x08
  officers, 0x10 suspects). `AttachTrap` (`49BC270`) clears both and no native code sets the
  suspects'. The AI's door opening (`4B32780`) refuses a trapped door only to a side that knows. C.
* **Route rules and traps.** A live trap makes the doorway `NavArea_TrappedDoor`. All the suspects'
  filters bar it but `NavQuery_FlankingSuspect` (`4D06B30`, the flanking combat move). C.

## 5d. Damage

`TakeDamage` (`4EB8630`) is one function for the player, officers, suspects and civilians. Full
health on HARD: officers 200, suspects 190, the player 160; on STANDARD officers 250, suspects 160. C.

AI are given it by name from the AI configuration: `UReadyOrNotAIConfig::GetFloat` (`4E91830`,
vtable +0x2C0, `float (this, FString Key, float Fallback)`, frees the key) of `SwatHealth`,
`SuspectHealth` or `CivilianHealth`. Suspects' differs by map. Officers' is asked for in four places:
`4B2A080` (any AI, by team; a roster row's own health comes before it), `4C1C8B0` (Commander Mode,
times 1 + the Nutritionist's share), `4C1CF40` and `4C68000`. NeoAI answers for `SwatHealth` with
`SuspectHealth`. C.

```
4E91830  4C 8B DC 49 89 5B 08 57 48 83 EC 70 49 8D 43 10
```

## 5e. The end of a mission (read 2026-12-31; hooked, not yet seen in game)

`mission.cpp` detours `HasClearedMission` (`4DC50C0`, `void (bool* Cleared, bool* Soft, bool* Failed)`)
and answers *not cleared* only to the co-op mode's own check (`4BFBE20` to `4BFC160`, told by the
return address), and only while a VIP is lost and nobody has asked to leave. `hunt.cpp` calls
`4E8CBD0` and `B2E5E0` for the level's number of suspects. Details and bytes: `missions.md`. C.

## 5f. A grenade leaving an AI's hand (read 2026-12-31; hooked, not yet seen in game)

`breachthrow.cpp` detours `49A9350`, virtual 228 (+0x720) of `ABaseGrenade` and `ABaseGasGrenade`:
`void (ABaseGrenade* item, FTransform* from, FVector* direction, FVector* through, uint8 steep)`. It acts only when the item is the
one an officer's `ThrowGrenadeThroughDoorActivity` took out (`ThrownItem`, `+0x300`) and `through` is that activity's
doorway (`+0x308`). It passes a direction of its own, and after the call adds points to `Thrown->CompletePath` (`+0x5D0`) in the
room that is there. With other bytes nothing is hooked and grenades land as the game has it. No other table holds the
function and nothing calls it directly, so no launcher's round goes through it
(`scripts/research/check_breach_throw.py`). See `tactics.md`, 4. C.

```
49A9350  40 55 56 41 54 41 55 48 8D 6C 24 98 48 81 EC 68 01 00 00
```

## 5g. The blast of a C2 charge (read 2026-12-31; hooked, not yet seen in game)

`charge.cpp` detours `2F1C480`, `UGameplayStatics::ApplyRadialDamageWithFalloff`: `bool (UObject* world, float base, float min, FVector*
origin, float inner, float outer, float falloff, UClass* type, TArray<AActor*>* ignore, AActor* causer, AController* by, int
channel)`. Grenades (`498AEE0`) and launchers' rounds (`4A7C490`, `4A03520`) come through it too and are passed on untouched: it acts only when `causer`
is an `APlacedC2Explosive` on a door that has not gone off yet. The detour of `TakeDamage` (`4EB8630`, `wounds.cpp`) says whom the
blast reached. NeoAI's own damage goes to that same function, with an `FRadialDamageEvent` built by hand: table `6CA6830` (destructor, kind, is-of-kind,
best hit), type `+0x8`, numbers `+0x10` to `+0x20`, origin `+0x28`, hits `+0x40`. With other bytes nothing is hooked and a charge does
what it does in the game. For the log only, `2F203E0` (`ComponentIsDamageableFrom`: `bool (UPrimitiveComponent*, FVector* origin, AActor*
causer, TArray<AActor*>* ignore, int channel, FHitResult*)`) is asked what was in the way. C (`scripts/research/check_charge.py`).

```
2F1C480  48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC 50 03 00 00
2F203E0  4C 8B DC 55 53 49 8D AB ?? ?? ?? ?? 48 81 EC 68 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4
```

## 6. Senses

| RVA | Label | Note |
|---|---|---|
| `4B601E0` | `ACyberneticController::OnPerceptionUpdated` `void (this, const TArray<AActor*>&)` | every sight/hearing/damage stimulus arrives here. Good place to feed your own memory. C |
| `4B3C440` | `ACyberneticController::AddExposedToStimulusTag` native | records heard noise tags (`ExposedToStimulusTags +0x8C0`). Reflected. C |
| `4B5C4C0` | controller heard-noise base (vtable +0x9C0) | then calls +0x958. ASuspectController overrides +0x9C0 (`4B1FB70`). NeoAI does not call it for a step or a door that does not carry to them. C |
| `4BFAEF0` | `UTargetingComponent::CanCharacterBeSeen` `bool (this, AReadyOrNotCharacter*)` | applies reaction time. Reflected. C |
| `4F2C740` | `UReadyOrNotAISense_Sight` query update worker | C |
| `4E837F0` | `AReadyOrNotCharacter::CanBeSeenFrom` (sight-target interface, `this` = char+0x688) | **head bone only**. Used when the target is a suspect or civilian. C |
| `4B09800` | `ACyberneticCharacter::CanBeSeenFrom` override | SWAT -> `4E83B20`, otherwise -> `4E837F0`. C |
| `4B42F30` | `APlayerCharacter::CanBeSeenFrom` override -> `4E83B20` | C |
| `4E83B20` | multi-point visibility: `head`, `head_end`, `lowerarm_LE`, `lowerarm_RI`, paired traces | first visible point = seen; no visible fraction. C (bones), I (order) |

```
4B601E0  40 55 53 56 41 57 48 8D 6C 24 C1 48 81 EC F8 00 00 00
4B3C440  48 8B C4 55 56 41 57 48 8D 68 D8 48 81 EC 10 01 00 00
4B5C4C0  48 85 D2 0F 84 ?? ?? ?? ?? 55 41 54 41 55 41 56
4BFAEF0  48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B FA 48 8B D9
4F2C740  48 89 5C 24 20 4C 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 A0
4E837F0  4C 8B DC 55 53 49 8D AB ?? ?? ?? ?? 48 81 EC 98 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 40
4B09800  48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 81 EC 90 00 00 00 48 8D B9 ?? ?? ?? ??
4B42F30  48 83 EC 78 48 8B 81 ?? ?? ?? ?? 48 81 C1 78 F9 FF FF
4E83B20  4C 8B DC 55 53 49 8D AB ?? ?? ?? ?? 48 81 EC C8 03 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 49 89 73 E8
```

## 7. Tuning values (ini)

`UReadyOrNotAIConfig::Get()` = `4E8CBD0`; vtable +0x2C0 = `float GetFloat(FString Key, float Default)`
(`4E91830`). Detouring the getter lets you override any tuning key at run time without editing game files. **C**

```
4E8CBD0  48 83 EC 38 48 8D 44 24 40 48 89 44 24 28 48 8D 15 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 8D 4C 24 20 48 89 44 24 20 E8 ?? ?? ?? ?? 83 78 28 00
4E91830  4C 8B DC 49 89 5B 08 57 48 83 EC 70 49 8D 43 10
```

## 8. Weapon fire, spread and handling

Maths and data are in `weapon-handling.md`.

| RVA | Label | Prototype | Status |
|---|---|---|---|
| `499DEF0` | Weapon OnFire (vtable +0x908) | `void (ABaseMagazineWeapon*, FRotator* Direction, FVector* SpawnLoc)` | C (argument order I) |
| `49976D0` | Weapon local fire (vtable +0x998): returns early for an AI owner | `void (Weapon*, FRotator*, FVector*, int32 Seed)` | C (argument order I) |
| `49A6570` | Server_OnFire implementation (vtable +0x9C0) | `void (Weapon*, FRotator*, FVector*, int32 Seed)` | C (argument order I) |
| `49A7F20` | SpawnProjectile: applies all spread, per projectile, every owner | `(Weapon*, UClass* ProjectileClass, FTransform*, uint8 bPredicted, int32 Pellet, int32 Seed)` | C |
| `4999410` | Hitscan trace (vtable +0x980 on the predicted path) | `void (Weapon*, ...)` | I |
| `4987F90` | Recoil and `PendingSpread` for one shot (vtable +0x9A0) | returns `FRotator` kick | C (player only) |
| `49CA080` | Next `RecoilPattern` entry | returns `FRotator` | C |
| `4B5BD60` | APlayerCharacter on-weapon-fired recoil (vtable +0xB78) | `void (APlayerCharacter*, ABaseWeapon*, uint8)` | C |
| `4B3E3B0` | APlayerCharacter apply pending recoil, per tick | `void (APlayerCharacter*, float DeltaTime)` | C |
| `49CB670` / `49DD1F0` | shot counter +1 and arm timer / give recoil back | `void (ABaseWeapon*)` | C |
| `49E9900` | Set first-shot flag after a player shot | `void (ABaseWeapon*)` | C |
| `49AC8E0` | Magazine weapon tick (vtable +0x4F0): counts cooldown +0x15BC down | `void (Weapon*, float)` | C |
| `49E4A30` | ABaseWeapon tick: decays `PendingSpread` | `void (ABaseWeapon*, float)` | C |
| `4D06200` | Fire interval deviation (random) | `float (UBaseCombatActivity*, ABaseWeapon*)` | C |
| `4991670` | GetLowReadyRange (vtable +0x8D0; reflected) | `float (ABaseItem*)` | C |

```
499DEF0  40 55 53 56 41 54 41 55 41 56 48 8D 6C 24 88 48 81 EC 78 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 50
49976D0  48 89 5C 24 18 48 89 6C 24 20 56 57 41 57 48 81 EC 40 01 00 00
49A6570  40 55 53 57 41 54 41 55 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 88 02 00 00
49A7F20  40 55 57 41 55 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 38 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 44 88 4C 24 50
4999410  40 55 53 56 41 57 48 8D AC 24 ?? ?? ?? ?? B8 68 47 00 00
4987F90  48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 41 56 48 81 EC A0 00 00 00 0F 29 70 E8 33 FF
49CA080  48 83 EC 38 8B 81 ?? ?? ?? ?? 4C 8B C1 85 C0 7F ??
4B5BD60  48 89 5C 24 18 55 57 41 56 48 8D 6C 24 B9 48 81 EC B0 00 00 00 41 0F B6 D8
4B3E3B0  40 57 48 81 EC D0 00 00 00 0F 29 B4 24 ?? ?? ?? ??
49CB670  48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D 68 A1 48 81 EC D0 00 00 00 0F 29 70 D8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 27 80 B9 ?? ?? ?? ?? 00
49DD1F0  40 53 48 83 EC 40 66 83 B9 40 12 00 00 00 48 8B D9
49E9900  48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D 68 A1 48 81 EC D0 00 00 00 0F 29 70 D8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 27 0F 57 C0
49AC8E0  48 8B C4 53 55 56 48 81 EC 00 01 00 00 0F 29 70 D8
49E4A30  40 57 48 83 EC 60 0F 29 74 24 50 48 8B F9 0F 28 F1
4D06200  48 89 5C 24 10 48 89 7C 24 18 55 48 8B EC 48 81 EC 80 00 00 00 48 8B 89 ?? ?? ?? ??
4991670  48 8B C4 48 81 EC 98 00 00 00 0F 29 70 E8 48 8D 15 ?? ?? ?? ??
```

**Fields**

| Owner | Offset | Meaning |
|---|---|---|
| Weapon | +0xF30 / +0xF38 | `CurrentFireMode` / `AvailableFireModes` |
| Weapon | +0x1048 / +0x120C | `FireRate` (seconds per round) / `RefireDelay` |
| Weapon | +0x11EC | projectiles per round (set from the ammo type) |
| Weapon | +0x11F4 / +0x11F8 / +0x11FC | `FirstShotSpread` / `FirstShotResetTime` / `VelocitySpreadMultiplier` |
| Weapon | +0x1228 (not reflected) | first-shot flag: multiplies all spread by `FirstShotSpread`; always 1 on AI weapons |
| Weapon | +0x1240 (not reflected) | shots in the current string (player) |
| Weapon | +0x15C0 | seconds since last shot |
| Weapon | +0x15CE | `bHitScan` |

**Burst or automatic fire for AI**: call `TryFireWeapon` once per round and, when it returns true, write
`FireRate + RefireDelay` to weapon +0x15BC (stock writes its own, ini-based, interval there).
