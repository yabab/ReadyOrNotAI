# Stock tactics: doors, entries, throwables, cover fire, moving and grouping

What the game already has for the suspect tactics in `docs/PLAN.md`, and how a mod can use it.
Game build 5.3.2; addresses are RVAs in `ReadyOrNot-Win64-Shipping.exe`. Nothing here was run in
game. Marks: **(C)** read from code, **(D)** read from extracted assets or config, **(I)** inferred,
**Pn** needs the probe of that number (section 8). Design built on this: `docs/design-tactics.md`.

## 1. Who can do what today (D)

| Capability | Archetypes that have it | Notes |
|---|---|---|
| Kick a door to reach a target | `Suspect_Tactical` only | action "Kick Door" = `AIAction_KickDoorToTarget` |
| Walk up to a door, open it, look (calm) | `Suspect_ActiveShooter`, `_RoamingShooter`, `_Disguised` (unalerted) | `AIAction_CheckDoors`, gate: random |
| Fire at nothing, knowing of nobody (calm) | `Suspect_ActiveShooter`, sent out on Elephant (Campus), No Good Deed (Pier) and Overdrive (Throttle) only | `AIAction_FireRandomly` (section 5) |
| Fire at a door just kicked | Common, Tactical, Professional, Terrorist, Sentry, ActiveShooter, RoamingShooter, Irrational, Twitchy, Gerard | `AIAction_FireAtDoor` |
| Breach and clear (with flashbang) | squad actions on `Suspect_Tactical`, `_Terrorist` (follower only) | needs squad rules `MLO_SquadRules` (**P1**) |
| Carry grenades | rows `sp_m_mlo`, `sp_m_mlo_guard` (Tower) | 3 x `Grenade_Flashbang_V2` per loadout. No other suspect row. |
| Carry a launcher or breaching tool | none | M320, M32A1 exist; no suspect row has a `TacticalItem` |
| Advance on the enemy | Common, ActiveShooter, Professional, Sentry, Terrorist, Tactical and Irrational (inline), Bomber | combat move `AdvanceToEnemyPosition` |
| Flank | Common, ActiveShooter, RoamingShooter, Sneaky, Professional, Terrorist, Disguised, Twitchy | gates need a target in view |
| Zone advance / fall back | Common, Tactical, Professional, Sneaky, Terrorist, Twitchy | level-defined zones |
| Avoid danger | `Suspect_Tactical` | |
| Suppressing fire at a last-seen spot | Common, Tactical, Professional, Terrorist, Irrational, Twitchy, Sentry | only while that spot is in sight |
| Squad: Rally, Regroup, Call for help | all armed suspect archetypes | share knowledge (section 6) |

Data tables give 303 AI rows; only `sp_m_mlo` allows the `Squads.BreachAndClear.*` roles.
The only other place that wires up `MLO_SquadRules` is the mission builder
(`DefaultGame.ini`, `SuspectArchetypes["Tactical"]`). Squad rules are per spawn
(`FSpawnData::SquadRules`, `+0x20`), so a campaign level sets them; maps were not extracted (**P1**).

## 2. Doors

### Opening while walking (C)
* The path follower is `UReadyOrNotPathFollowingComp` (keeps `LastUsedDoorLinkComp`, `+0x308`).
  Its segment update `4BE4C70` opens a closed door ahead through a character virtual (slot 545,
  `ACyberneticCharacter` `4B32780`: checks jammed / doorway only, plays the animation), skipped in
  that branch when `AwarenessState` (`+0x623`) is `Alerted`. A second caller, `4BD2DA0`, uses the
  same virtual when a door link finishes. So calm suspects open doors on their own; whether alerted
  ones get through every door by another route is **P3**.
* Controller flag `bCanOpenDoorThroughNavLink` (`+0x4B8`, reflected) is set in the controller.
* Reflected on the door: `OpenDoor`, `CloseDoor`, `PeekDoor`, `PushDoor`, `KickDoor`, `LockDoor`,
  `IsOpen`, `IsClosed`, `IsLocked`, `IsJammed`, `GetDoorMidLocation`, `IsActorInFrontOfDoorway`;
  data `FrontThreat`/`BackThreat` (`+0x3A0/+0x3A8`), stack-up points, `bKickAlwaysFails`,
  `DoorKickSuccessChance`, `NumSuccessfulKicksToBreakDown`, `bSuspectKnowsLockState`.
* `ACyberneticController::DoesPathGoThroughDoor(Door)` is reflected.

### Kicking (C)
`UKickDoorAction` (native base of `AIAction_KickDoor`): begin `4A976E0` asks the Blueprint
`GetTargetDoor`, creates a `UKickDoorActivity` with `NewObject` and sets:
`Door` (`+0x240`), `CommandLocation` (`+0x248`, the threat actor of the door on the kicker's side),
`OriginalLocation` (`+0x260`), no return (`+0x278` bit 0 = 0), player interaction allowed
(bit 1 = 0), binds `OnBreachFinished`, then starts it on the character (`4DC3580`). Its tick
`4AA14D0` re-adds the activity if something else became current.

`AIAction_KickDoorToTarget::GetTargetDoor` (D): threat actors within 600 cm of the target position,
their nearest exit door that is closed. Its gates: a squadmate has a target, none of its own, the
door to the target is not open. **The target position can be a squadmate's** (shared knowledge).

### Breach and clear, with flashbang (D)
`BP_Squad_BreachandClear` (squad activity; leader + up to 3 support; cooldown 10 s, max 25 s):
* door: the leader's last heard gunshot, explosion, alarm or SWAT yell (5000 cm, 4 s) -> threat
  actors there -> an exit that the leader's nearest-threat actor also uses;
* grenade: used if a SWAT actor exists near the door (a true position, not a sensed one) and the
  leader sees no SWAT or at least two squadmates;
* method: kick; peeks and "slices" first when the leader is nearly alone or only suspicious.
`UBreachAndClearActivity` runs stack-up, breach, throw, scan and clear stages and needs its
`SquadsActivity`. A member joins through `AIAction_BreachandClear`, which does exactly this (all
reflected): `SpawnObject(BP_BreachAndClearActivity, controller)` then
`ActivityManager::GiveActivityTo(activity, character, true, true)`.

### Door activities a mod can give (C for the fields, I that a lone suspect can run them)
| Activity | Fields to set | Needs |
|---|---|---|
| `UKickDoorActivity` | `Door`, `CommandLocation` | nothing carried |
| `UToggleDoorActivity` | `Door`, `CommandLocation` | nothing |
| `UThrowGrenadeThroughDoorActivity` | also `ThrowItemClass` (`+0x2D0`) | the item in inventory |
| `UShotgunDoorActivity`, `URamDoorActivity`, `UC2DoorActivity` | | `BreachItem`: no suspect has one |
| `ULaunchGrenadeThroughDoorActivity` | | a launcher: no suspect has one |

`UDoorInteractionActivity` moves to `CommandLocation`, so a mod can compute it itself (door mid
+ about 100 cm along the door's forward vector, on its own side). Whether every suspect skeleton
has the kick montage is **P4**.

## 3. Giving a suspect something to do (C: reflected, in `research/disasm/execs.tsv`)
* `UActivityManager::CreateActivity(Context, Class, Name, StartDelay)` `4772C60`,
  `GiveActivityTo(Activity, Character, bOverride, bClearList)` `47735D0`;
  or `UGameplayStatics::SpawnObject` as the Blueprints do.
* `UBaseActivity::SetLocation(Location, bRequestMove, Extent)` (native `4D1BC60`); `UMoveToActivity`
  is the plain "go there".
* `ACyberneticController::AddActivity`, `FinishActivity`, `RemoveActivitiesOfType`, `GetActivity`.
* Combat moves instead run inside the combat activity (controller `+0x9A0`):
  `StartRunningCombatMove(Move)`, `GetCombatMoveActivity`, `CombatMoveActivity` (`+0x2D0`);
  `UBaseCombatMoveActivity::FinishCombatMove(bSuccess)`.
* `RequestMoveAsync` (`4B72FE0`) returns -1 while the controller has a `CurrentActivity`
  (`+0x888`), so a given activity owns the movement. That firing carries on meanwhile is **I** (**P4**).

## 4. Throwables and launchers

### Grenade release (C)
* Item pointer `PendingThrownItem` (char `+0x2178`), aim `PendingThrowFocalPoint` (`+0x2180`), both
  reflected.
* `UAnimNotify_AIThrowGrenade` `4AF5370` (montage `tp_throw_grenade`, 1.18 s): if the item is
  valid, calls `4985B10`, which throws it from `hand_LE` toward the character's `Rep_FocalPoint`
  (`+0x22A0`), sets `ThrownBy` and fires `OnGrenadeThrown`. `UAnimNotify_AIThrowPendingItem`
  `4AF5490` is the variant using the pending focal point (door throws).
* `UThrowItemThroughDoorActivity` slot 150 (`4D7CB50`) sets a door throw up: item of `ThrowItemClass` from
  inventory (`4BCBD10`), pending item and focal point, montage.
* Reflected pieces for a throw anywhere:
  `UInventoryComponent::GetInventoryItemOfClass` / `EquipItemOfClass(Class, bInstant)`;
  `ACyberneticCharacter::PlayMontageFromTableWithFocalPoint("tp_throw_grenade", Point)` `48043A0`
  (sets the focus and plays); or `ABaseGrenade::Throw(bLocalOnly, bOverarm, Direction, Start)`
  `47942A0`, `Server_ThrowGrenade`, with our own direction.
* **Where a grenade is** (read 2026-12-31): its `ItemMesh` (`+0x428`), which is what is thrown, and where
  the detonation does its damage. Do not ask the actor. While one thrown by you or a suspect flies, its tick
  (`49AA720`) moves the actor to the mesh. An officer's goes another way (`49A9350`, vtable +0x720): an
  `AThrownGrenade` (`Thrown`, `+0xD28`) is made to fly, and the actor is let go of with its relative place
  kept, which leaves it at the map's origin. That way does not set `ThrownBy` either; the `AThrownGrenade` has the
  thrower as its `Instigator`.
* `Multicast_DetonationEffects` comes once for each grenade, but for each of the nine bangs of a 9-bang
  (`bTriggerSFXOnRedetonate`). `bDetonationEffectsPlayed` is set only after the first.
* Arc and accuracy of the stock release, and whether non-MLO animation sets have the montage: **P5**.
* Flashbang: radius 2 to 10 m, detonation `498AEE0`, no AI noise tag. It does not spare the
  thrower or their side as far as the code read shows (**P6**).

### Breach grenades (read 2026-12-31; C unless it says otherwise)
Where an officer's grenade lands when an order has it thrown before going in. `scripts/research/check_breach_throw.py`
checks what NeoAI rests on.

* **Which orders.** All: `UTeamBreachAndClearActivity::PerformBreachStage` (`4D90DB0`) does it for both teams and for one
  officer. Whoever is at `+0xB0` of the order's data uses the item (class at `+0xD0`): a launcher through
  `ULaunchGrenadeThroughDoorActivity` (controller `+0xB08`), anything else through `UThrowGrenadeThroughDoorActivity`
  (`+0xB00`). How the door is opened (`EDoorBreachType` at `+0x108`) is another officer's activity and has no say in
  where the grenade goes.
* **When they go in.** `CanPerformClear` (`4D75E70`) says no while the thrower's activity is at `+0xE8` of the data. That
  ends when the grenade has gone off (item `+0x111C`; the first bang of a 9-bang), wherever it lies.
* **Where to.** The activity sets the middle of the doorway (`+0x308`, `4D93E10`; for a doorway without a leaf `4D784E0` works
  one out) and hands it to the character as `PendingThrowFocalPoint` (`4D7CB50`). The animation's notify (`4AF5490`) calls
  the item's virtual 228 (`49A9350`, +0x720) with it: `void (item, FTransform* from, FVector* direction, FVector* through, uint8)`.
  That spawns the `AThrownGrenade` and starts the fuse (`DetonationTime`, 2.0 s unless the asset says otherwise: CS gas 3.5).
* **The flight** (`4A384C0`, `AThrownItem`): room for 30 points is made in `CompletePath` (`+0x5D0`), and 11 or 12 are filled:
  a bend from the hand to the doorway. Nothing is foretold and nothing is swept. The tick (`4A55D50`, `4A57F10`) moves the
  mesh from point to point without collisions, at 1500 cm/s gaining to 2500, a frame each at least.
* **The end** (`4A38080`): physics is switched on and the mesh gets a push of 5000 along the path's last leg, level. So it
  goes on from the doorway along the line from the thrower through it, which from beside a door runs along the wall (I: where it
  then lies was not measured). A last leg without length gives no push.
* **An order to throw at a place** (`UDeployGrenadeAtLocationActivity`) flies to the place that was ordered. Not a door throw.
* **A mirror** (`UMirrorUnderDoorActivity`): `+0x2C8` is set while it is under the door; the activity then traces from just
  beyond the door, 50 cm up, to every AI, whatever way they are (`4D948A0`), if it was sent to look for people
  (`MirrorContactType` 0 or 3).

### Launchers (C/I)
`AGrenadeLauncher` is an `ABaseMagazineWeapon` that overrides virtual 342 (the fire/spawn step) and
shares the rest, so `TryFireWeapon` should fire it (**I**, **P8**). Projectiles:
`LauncherProjectile_Flash_V2`, `Gas_V2`, `Stinger_V2`. Ammo `40MM_Flash`, `40MM_Gas`.

A round (`AGrenadeProjectile`) is no `ABaseGrenade`: it has no `Type` and sends no `Multicast_DetonationEffects`. C:

* It goes off (`OnDetonate`, `4A7C490`) when it hits something or 3 s after it was fired; a gas round then every 0.2 s for
  about 15 s. Each time it counts (`DetonationCount`, first of all), does its damage from where its `BulletMesh` is, and
  calls the Blueprint event `OnDetonate_Blueprint` through `ProcessEvent`. NeoAI listens to that.
* What it is, its damage types say (`GrenadeDamage`): the stun type (+0x770) of a flash is 3, of a stinger 4, of gas 2.
* Who fired it: `FiredFromPlayer` for you, else the owner of `FiredFromWeapon`.

## 5. Shooting through cover

AI bullets go through the same code as the player's: `SpawnProjectile` `49A7F20` calls the hitscan
`4999410` (weapon virtual 304) (C).

### The trace (C)
* Channel 14 (`ECC_GameTraceChannel1` "Projectile", an object channel), every response overlap, so
  all hits come back; traced forward and backward for exit points. Length 1 km.
* Capacity `C = ammo PenetrationDistance x 0.1` (no ammo: weapon `PenetrationDistance x 2`).
* For each solid: stops if the material is not penetrable, or ammo `PenetrationLevel` < its
  `ArmourLevel`, or it is a ballistic shield; armour on a character has its own test. Otherwise
  `P += 0.5 x (density_in + density_out) x thickness_cm`. Flesh is density 3, so bodies shield.
* Ricochet (surface allows it, at most 2) is a separate branch.

### Damage behind cover (C, `4986340`; `Server_HitscanHit` is weapon virtual 303, `49A5E10`)
```
D  = ammo Damage (or weapon Damage), from the damage-over-range curve at that distance if it has one
C' = max(PenetrationDistance x 0.1, 1)
f  = clamp(C' - P, 0, C') / C';   f < 0.1 -> 0
if the target is a character, the shooter is a SUSPECT (or unknown) and f <= 0.9:
      D = min(D, 5)
damage = D x f                    (then body part, armour and the rest as usual)
```
**A suspect's round through more than 10 % of its capacity does at most 4.5 damage.** Thin cover
costs it almost nothing; anything heavier turns it into harassment. SWAT and player rounds have no
cap. (`4E9CFD0` = `IsSuspect`, team type 3.)

### Ammo (D, `AmmoDataTable`): level / PenetrationDistance, so C
9x19 FMJ 2/250 (25) - 9x19 JHP 0/100 (10) - 45 FMJ 2/300 (30) - 9x18 FMJ 3/225 (22) -
12ga buck 1/150 (15) - slug 3/750 (75) - 545x39 4/550 (55) - 556 FMJ 4/700 (70) - 556 JHP 2/175
(17) - 300 BLK 4/550 (55) - 762x39 FMJ 4/700 (70) - 762x51 FMJ 4/1250 (125) - 792x57 4/400 (40) -
57x28 3/250 (25) - 4.6x30 3/350 (35) - default 2/400 (40) - 40 mm 1/150 - beanbag 0/25.

### Materials (D, `/Game/Blueprints/Info/PenetrationData`): density, armour level
Paper 0.25 - Cardboard, thin fabric, carpet 0.5 - Drywall, plate glass 0.6 - Leaves, wallpaper 0.7 -
Plaster 0.8 - Plastic 0.85 - wood (pine, plywood, mahogany, tree), windshield, rubber, ceramic,
tin, water, vehicle, default 1 - Rock 1.5 - Brick 1.95 - Galvanised 2 (lvl 3) - Aluminium 2.5
(lvl 1) - Flesh 3 - Concrete soft 4.25 (lvl 2) - Concrete strong 5.5 (lvl 3) - Marble coated 8
(lvl 4) - Marble thick 8.5 (lvl 5) - Steel 8 (lvl 4) - not penetrable: dirt, grass, lava, mud,
powder, sand, snow.

Worked (P from nominal thicknesses): 2.5 cm of drywall = 1.5 -> 556 f 0.98, 9 mm 0.94 (full
damage). 4.5 cm wooden door = 4.5 -> 556 0.94 (full), 9 mm 0.82 (capped), buck 0.70 (capped).
15 cm soft concrete = 64 -> nothing for any pistol or rifle calibre except 762x51 (0.49, capped).

### What a mod can call (C: all reflected)
`UBpGameplayHelperLib::GetPenetrationData()` -> `UPenetrationData::GetPenetrationData(Surface)`
(`FMaterialPenetration`: `bIsPenetrable` +0, `PenetrationDensity` +4, `PenetrationMultiplier` +8,
`ArmourLevel` +0xC); `UGameplayStatics::GetSurfaceType(Hit)`;
`UKismetSystemLibrary::LineTraceMultiForObjects` (object queries return every component, as the
game's overlap query does). The kismet trace does not use the Projectile channel's ignore rules,
and whether its hits carry physical materials is **I** (**P2**). The mod's current traces are on
Visibility, which is not what stops bullets.

### How stock AI shoots at what it cannot see
* `AIAction_FireRandomly` ("Fire Randomly"), in the **unalerted** list of `Suspect_ActiveShooter` only, with
  the highest weight there (4) and a cooldown of 5 s: `ScriptedFireAtLocation(own location +
  RandomUnitVector x (1, 1, 0) x 500, 1 to 2 s, penalty 5, infinite ammunition)`. That is a random point up to
  5 m off at hip height, so walls, furniture and the floor. **C**
  Its gates: `AG_TimeSinceGameStart` with no time set (always open, **I**) and `AG_CMB_ActiveShooter`
  (`4F602E0`), which is open in every ordinary mission (mission builder byte `+0x231` is 0) and in a custom
  one only when it forces an active shooter. **C**
  It needs no noise and no enemy, and ends once they are alerted. So it is heard while the team is still
  outside, and looks like an answer to their steps. **I**
  Seen in a test log on Pier: the action begins at 71.02 s and the round hits a mesh 187 cm away at 71.64 s,
  with nobody sensed. In play on Throttle the first rounds of three starts out of five came from such a suspect
  with no contact at all, 19 to 36 s after loading; that it was this action is by elimination (**I**). Everyone
  else then hears gunfire.
  **Who has it.** No other archetype, preset or map holds the action: the name tables of all 179,344 packages were
  searched. **C** The archetype is in three levels' tables, checked by `scripts/research/random_fire.py`: **D**
  Campus (`sp_m_shooter_a`, `_b`; `_c` is `Suspect_RoamingShooter`, which lacks the action), Pier (all three rows) and
  Throttle (`sp_throttle_president`, `_gunman`). This page and `TESTING.md` once named 4U Gas, Hospital and Fast Food
  as well, wrongly: Gas has a *row* called `Suspect_ActiveShooter` whose archetype is `Suspect_Common`, Hospital has
  `Default_Suspect_ActiveShooter` for two of the custom game modes, without the action, and Fast Food has nothing of
  the kind. The mission builder can put the archetype on any map (`DefaultGame.ini`, `SuspectArchetypes`).
  **How long.** 1 to 2 s on Casual and Standard and 1 s on Hard, turning to the point included. **D** At its end, or
  when another action takes over, `StopScriptedFire`. **C**
  **Whom it hits.** It asks nothing about who is there. The rounds are real but for the magazine, which stays as it
  is. What holds one back is the check every AI round goes through (`4D02610`): a friend in the line of the gun
  (character `+0x2620`, bit 0x80). **C** Nobody else in the way does.
  **What it does to the others.** A shot is two `Gunshot` noises, one at the gun and one where it strikes (2000 cm;
  1500 suppressed), and `4B5C4C0` puts *any* listener who is not alerted on their guard for it, a friend of the shooter
  too. **C** The shooter does not hear their own. Down again takes 180 s without an aggressive noise (`4B7D1E0`). **C**
  Until then they do not fire at random themselves and may go and look (`Investigate`). So on Elephant one shooter
  puts whoever is within 20 m on their guard. **I** (put together from the code)
  **Afterwards** `bHasEverShot` is set, which closes some of the game's actions to them (`AG_HasEverShot`): starting
  at somebody, taking cover, fleeing or pretending to give up before a fight, going back to where they came from. **D**
  NeoAI decides by level (`design-tactics.md`, 14).
* `AIAction_FireAtDoor` (D): after **hearing** a kick (`LastHeardDoorKick`), if it can see a point 50 cm on
  its side of the door, it fires at the door's middle (about 111 cm up) for 1 to 2 s
  (`TimeToFireAtDoorAfterKick`, which is how long and not how long after), penalty 5, infinite
  ammunition. **C** This is the through-cover fire seen in the stock game. The sight test
  (`HasLineOfSightTo`, `4E98BF0`) is one trace from 70 cm above the character's own location. **C**
  Its gates: no valid target, magazines left, and `AG_ExposedToAggressiveNoise` within 1500 cm, which
  any gunfire near by opens (**I** which noises count).
  `LastHeardDoorKick` (`+0xA48`) is set by `4B5CBF0` (slot 290), which the heard-noise handler `4B5C4C0`
  calls when the noise's source is a door, for the `KickDoor` tag only, and cleared by a timer (`4B43CA0`) after a time read from the hearing sense's settings, or never
  (`FLT_MAX`) if that is 0. **C** the code, **I** that it is `MaxAge`; its value was not found.
  NeoAI: `design-tactics.md`, 2.
* `UBaseCombatActivity::ScriptedFireAtLocation(Location, Time, bOverride, AccuracyPenalty,
  bInfiniteAmmo)` `4793970` -> `4D1B930` (reflected) stores the point; `ComputeAimAndTrace` aims
  there; `ScriptedFireAtActor`, `StopScriptedFire`. NeoAI's `TryFireWeapon` hook leaves calls with
  no target alone, so these are stock aim today. The combat activity's tick (`4D154D0`) does fire with no
  target for a location (`4D02610(activity, null, infinite)`): **C**, and seen in the log above (**P7**).
* `AP_SuppressingFire` (`AIAction_FireAtLastSeenPos`) fires for 1 s at `LastKnownTargetPositionInLOS`
  (targeting `+0x2D0`), penalty 8, real ammunition. The targeting tick writes that where the last tracked target
  stood when a trace to them was clear. **C** The gate asks whether *another* place is visible,
  `LastKnownEnemyPosition` or the nearest one a squadmate has. **C**
* That is all of it: `TryFireWeapon` has four callers (`targeting.md`), and a place instead of a target comes
  only from `ScriptedFireAtLocation`, called by these actions, by Gerard's own on Ridgeline
  (`AIAction_Gerard_ScriptedFireAtSWAT`, penalty 50) and by `UTargetNextCivilianActivity` (`4D53D60`), which puts a
  civilian to death by it. **C**

## 6. Moving, advancing, grouping

* Decisions: weighted actions per archetype (`findings.md`); combat moves are `CombatMoveActions`.
* `AdvanceToEnemyPosition` (D): goal = own `TargetingComponent.LastKnownEnemyPosition`; if it has
  none, **a squadmate's**. `AIAction_KickDoorToTarget` does the same. These, `Rally`, `Regroup`,
  `Call for help` and `AwarenessStateShareMap` are stock knowledge sharing.
* Squads (`ASquadManager`: `SquadMembers` `+0x2A8`, `SquadActionRules` `+0x308`,
  `ActiveSquadActivity` `+0x320`): default rules Rally, Execute hostages, Regroup; MLO rules Rally,
  Group investigate, Breach and clear, Regroup. Membership comes from the level's spawns.
* Rooms (C): `UThreatAwarenessSubsystem.AllThreatActors`; each `AThreatAwarenessActor` has
  `OwningRoom`, `UniqueExits` (doors), `PathableThreatAwarenessActors`, `bIsOutside`. A room graph
  can be built from this once per level, all reflected. Also `GetThreatsForLocation(...)`, and on
  the door `GetFrontThreatOwningRoom` / `GetBackThreatOwningRoom`.

## 7. New addresses (signatures from `pe.py sig`)
```
4999410 hitscan            40 55 53 56 41 57 48 8D AC 24 ?? ?? ?? ?? B8 68 47 00 00
4986340 damage             48 8B C4 57 41 56 48 81 EC 68 01 00 00 80 B9 ?? ?? ?? ?? 03
4B32780 AI opens door      48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 54 41 55 41 56 41 57 48 8D 6C 24 D1 48 81 EC C0 00 00 00 45 0F B6 F9
4A976E0 KickDoorAction     40 55 53 57 48 8D 6C 24 F0 48 81 EC 10 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 00
4985B10 grenade release    48 89 7C 24 20 55 48 8D 6C 24 A9 48 81 EC B0 00 00 00 48 8B F9 E8 ?? ?? ?? ?? 48 85 C0
4D7CB50 door-throw stage   40 53 48 83 EC 70 48 8B 01 48 8B D9 FF 90 ?? ?? ?? ?? 84 C0
4C04060 material by surface (strict) 41 FF C8 41 83 F8 33 0F 87 ?? ?? ?? ?? 49 63 C0 4C 8D 0D ?? ?? ?? ?? 45 8B 84 81 D4 45 C0 04
```
The design needs no new hook from this list.

## 8. Probes (each a stage command plus a log line)
| | Question | Probe |
|---|---|---|
| P1 | Which squads have breach rules? | On Tower and two other maps log every `ASquadManager`: `SquadName`, members' archetypes, `SquadActionRules` name, `SquadActivities` classes; watch 3 min for `ActiveSquadActivity` |
| P2 | Is the cover model right? | Multi-trace player-to-suspect through drywall, a door, concrete: log component, surface, thickness, predicted damage. Then `god off`, fire one AI round, compare the health lost |
| P3 | Do alerted AI open doors? | Give an alerted suspect `UMoveToActivity` through a closed door; log `IsOpen`, `AwarenessState` for 10 s |
| P4 | Can any suspect run a given activity? | Give `Suspect_Common` and `_Cowardly` a `UKickDoorActivity` at a closed door; log `CurrentActivity` every 0.5 s, door state, montage, and whether it still shoots when shown the player |
| P5 | Does the stock throw work, and where does it land? | Put a flashbang in a non-MLO suspect's inventory, equip, set `PendingThrownItem`, call `PlayMontageFromTableWithFocalPoint` at 5, 10, 15 m; log montage (null?), detonation point - aim point |
| P6 | Who does a flashbang stun? | Detonate at 3 m from thrower, friend, player: log `GetStun` on each |
| P7 | Does scripted fire work through cover? | `ScriptedFireAtLocation` behind a wall from 0.5 m, 3 m, 10 m: count rounds, note a lowered weapon |
| P8 | Can AI fire a launcher? | Equip a suspect with an M320, `TryFireWeapon`: does a projectile spawn? |
