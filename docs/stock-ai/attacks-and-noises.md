# Melee, throws, screams, breaches and noises

Same build as hooks.md (v1.6.1, shipping exe `b1a96b28e6a489e7...`); RVAs are for it. **C** = confirmed by
disassembly/decompile or asset data. **I** = inferred, verify at run time. Function names that are not
reflected UFunctions are **my labels**. Static research, except where marked as measured in game.

## Re-running the checks

All in `scripts/research/`, run with `tools/pyvenv/Scripts/python.exe -I <script>`; each has a usage header.

| Script | What it backs |
|---|---|
| `check_claims_attacks.py` | constants, vtable slots, callers, RPC names, field writers, aggressive tag list (exit 1 on any change) |
| `check_signatures_attacks.py` | the signature table at the end (exactly one match, at the listed RVA) |
| `attack_assets.py` | who has melee actions, who carries knives/grenades, grenade radii |
| `montage_notifies.py <emptyDir>` | hit, release and breach times of the montages |
| `noise_tags.py --check` | every native noise source with tag, loudness, range; the noise funnel |
| `voice_lines.py [--check KEY=RVA]` | voice line keys each native function says |
| `name_users.py <Name>...` | who calls an RPC thunk or binds a delegate by name |
| `check_charge.py` | the blast of a C2 charge: its one call, its numbers, who deals the damage, the event's layout (exit 1 on any change) |
| `vt_own.py`, `nativefunc.py` | vtable overrides; native registration of a UFunction |

Blueprint noise sources: `tools/cue4parse/out-pakscan/PakScan.exe <paks> tools/repak/extracted/oo2core_9_win64.dll ReportNoiseEvent MakeNoise`
(only alarm traps, the Tower fire alarm and IR trap, and an Island falling object; **C**).

## 1. Melee

### Who (C, `attack_assets.py`)

- `Melee Target` (`EAIAction::Melee`, inline or preset): all Core suspect archetypes except Noncompliant and
  Hostage (`Suspect_Twitchy` only by preset), plus the ActiveShooter game-mode and gas variants.
- `Melee SWAT` (same ActionType): `Civilian_Noncompliant`, `Suspect_Noncompliant`.
- Knives: some suspect rows of Meth, Meth_Apartments, Dorms, Bank and Tower data tables. Everyone else hits
  with the gun or fist.
- `Melee Surrender Exit` trait action only calls `SurrenderExit`; SWAT's less-lethal activity has its own path.

### Chain (C)

| RVA | Label | What it does |
|---|---|---|
| `4CFB010` | combat activity "perform action" | case ActionType 2 calls `4B1C0B0`; char = activity `+0x208` |
| `4B1C0B0` | AI_DoMelee `void(ACyberneticCharacter*, AActor* Target)` | gates, then plays the montage. Only other caller: charge move `4D15E60` (action Rush) |
| `4B09D80` | CanMelee (vtable `+0xBF8`) | AI override |
| `4AF6010` | `UAnimNotify_ApplyMeleeDamage::Notify` | owner vtable `+0xC18`, then RPC `Server_DoMelee` |
| `4B0D650` | DoMeleeDamage (`+0xC18`) | sphere sweep, then `+0xC10` HandleMeleeHit (`4B21290`, stores `RecentMeleeVictim`) |
| `4B29720` | `Server_DoMelee_Implementation` | if facing dot > -0.1, calls `OnMelee` on the victim |
| `4872540` | Execute_OnMelee | **ProcessEvent `OnMelee` on the victim** `{Attacker, Hit}` |
| `4B21520` / `4B5F9F0` | OnMelee, AI / player victim | damage |

`4B1C0B0` gates: target non-null, `CanMelee`, `GetDotProductTo(target) >= 0`, montage not already playing. It
zeroes `TimeSinceLastAggressiveForce` (`+0x22E0`). Montage: suspect with vest `tp_spct_detonatevest`; knife
(`AMeleeWeapon` equipped) `tp_spct_knife`; else `tp_melee`.

### How a hit is decided (C)

- **No random roll.** A sphere of radius 10 cm is swept from the attacker's location **150 cm** forward on the
  Visibility channel, once, at the notify. Then the facing test (dot > -0.1).
- `PendingMeleeTarget` (`+0x2118`) non-null skips the sweep: sure hit. Only native writer besides the clear is
  SWAT's less-lethal activity `4D13FB0` (dot > 0.9). Suspects and civilians always sweep.
- Player melee for comparison: from the camera, `MeleeRange` (`+0x1158`, default 85), same 10 cm sphere.
- Damage to a player: 25 without a melee weapon; knife = its `MeleeDamage` (`+0x140C`, 50) plus bleed;
  ballistic shield multiplies (config `PlayerShieldedMeleeDamageMultiplier`, 0.7 per comment in data: **I**).
- Damage to an AI: health only if the attacker holds an `AMeleeWeapon`; otherwise stagger, voice, morale.

### Timing (C, `montage_notifies.py`; measured in game 2026-12-23)

| Held | Montage (a, b) | Notify, game seconds | Root motion at the notify |
|---|---|---|---|
| long gun | `tp_spct_rif_melee_a`, `_b` | 0.442, 0.497 | forward 60, 46 cm |
| pistol | `tp_spct_wp_melee_a`, `_b` | 0.458, 0.618 | forward 44, 75 cm |
| nothing | `tp_spct_melee_a`, `_b` | 0.448, 0.604 | forward 72, 81 cm; `a` also 21-24 cm left |
| knife | `tp_spct_knife_attack_1`, `_2` | 0.379, 0.281 | none (upper body; the legs keep their pace) |
| bomb vest | `tp_spct_detonatevest` | ≈0.6 (vest explodes; asset only) | |

`scripts/tests/melee.ps1 -Plan measure` re-measures the first four rows. Also seen there:

- The attacker's body turns after its eyes during the windup (and not after its own side step).
  Its tick (`4B565E0`) eases the actor's yaw toward the control yaw at
  `ActorRotationInterpStandingSpeed` (`+0x2820`), or `...MovingSpeed` (`+0x2824`) while following
  a path at more than 100 cm/s; the two constructors set 5/7 and 5/6 per second (C), an archetype
  may override them. In game (tick by tick, 2026-12-24) the eyes sit on the target's place (0.0
  deg) and the body closes at 5.0-5.4 /s through a swing, lunging or not.
- Two bodies do not get closer than 75 cm between centres.
- The player's body (pelvis) stands about 30 cm behind the actor location; an AI's is on it. The
  sweep meets the middle of a body from about 173 cm ahead (150 + 23) and up to 30 cm to the side.
- The montage does not reach its notify when something else takes over (a weapon switch, say), and a
  crouched attacker with a knife plays none at all.
- A blow with gun or fist from about a metre or closer costs the attacker a few percent of health.

### Mod hooks and formula

- **Built**: `AI_DoMelee` `4B1C0B0` (veto: return without calling it; also covers the charge) and the
  decision gate `4A96DA0` (hooks.md) for `ActionType` Melee, so that a poor swing is not chosen at all.
  The formula is design.md §7c.
- A vetoed swing does not leave the AI stuck: told that no swing could land, a knife suspect kept
  walking after the player, and swung again as soon as it could (`melee.ps1`, the `natural` checks).
- Fallback without a native hook: skip ProcessEvent `Server_DoMelee` or `OnMelee` (whiff after the swing).

## 2. Throws

- **Suspects and civilians have no grenade action** (C, `attack_assets.py`: the only throw action is
  `Throw Empty Weapon`, and `EAIAction` has no grenade entry). Two Tower rows carry a flashbang; nothing found
  makes them use it (**I**).
- SWAT AI throws (`UThrowGrenadeThroughDoorActivity`, `UDeployGrenadeAtLocationActivity`,
  `UBreachAndClearActivity::ShouldThrowGrenade`). Release is a notify: `UAnimNotify_AIThrowGrenade` `4AF5370`
  (`tp_throw_grenade`, 1.18 s) or `UAnimNotify_AIThrowPendingItem` `4AF5490` (throws char `+0x2178` toward
  `+0x2180`, ≈6.5 s). Skipping the notify is the veto; what the activity does then is untested.
- Hit = detonation `498AEE0` (grenade vtable `+0x980`): for each `DetonationDamage` (`+0x11E8`, 0x28 bytes:
  max `+8`, min `+0xC`, inner `+0x10`, outer `+0x14`) `UGameplayStatics::ApplyRadialDamageWithFalloff`
  (`2F1C480`, blocked by Visibility) or the second-trace variant. An AI thrower is ignored (C). Flashbang
  2.0 – 10 m, stinger 1 – 2 m hard and 2 – 12 m light, CS 7 m, frag 5 / 15 m.
- The less-lethal ones side by side (data and code, C; read 2026-12-31). Stuns are for STANDARD / HARD:

  | | Goes off | Reach | Stun | Spares |
  |---|---|---|---|---|
  | Flashbang | once, after 1.3 s | 2 – 10 m | flash, 8 / 4 s | who does not face it |
  | 9-bang | 9 times, 0.225 s apart, after 1.0 s | 1 – 5 m | flash, 10 / 5 s, anew each bang | |
  | Stinger | once, after 2.0 s | 1 – 2 m hard, to 12 m light | stung, 8 / 4 s, and it hurts | |
  | CS gas | every 0.2 s for about 20 s, after 3.5 s, and a cloud | 7 m | gassed, 8 / 4 s, anew while in it, once they have breathed enough | who wears a gas mask, or is immune by the roster |

  Suspects flee gas after a second in it (`AP_FleeGas`, which NeoAI leaves alone). Civilians have no such action:
  NeoAI gives them one of its own ([design-movement-civilians.md](../design-movement-civilians.md)).

  A 9-bang stuns nobody on the SWAT side, which `parity.cpp` puts right for officers without goggles
  ([hooks.md](hooks.md), 5b). The rounds of a launcher: [tactics.md](tactics.md), 4.
- **Where gas is** (C). `UCSGasManager` (a world subsystem) holds what gives it off (`GasSources`) and fills the room
  round each with boxes, 67.5 x 67.5 x 125 cm to each side, by an environment query (`4DDD3D0`, `4DCD310`):
  `GasSourceToGasVolumesMap`. Whoever overlaps one is gassed (`4DC7100`). `GasPoints` and `SafePoints` beside it: no
  native code found that fills them.
- **How long somebody has been in it** (C). `ACyberneticCharacter::GetStunExposureTime(type, &seconds)` (`4B18620`), for
  civilians too: since the first of it, forgotten after `StunExposureResetTime` (2 s) without. Nothing is counted for one
  whom it does nothing to.
- **Each breath of gas ends what they are at** (C). Once they have breathed enough, `StartStun(2)` comes with every one,
  and for gas and toxic gas alone (`4E0DA00`) it aborts the controller's current activity by force (`4B4A680`), all but
  two kinds. A walk given as an activity goes with it.
- `Throw Empty Weapon` calls `InventoryComponent::ThrowEquippedItem` after `tp_empty_check`; no damage path was
  found (**I**: it is not an attack).

## 3. Screams and door breaches

### Why NeoAI's two listeners never fired (C)

- `Multicast_PlayInjuredScream` is declared on `APlayerCharacter` (PvP) and **no native code calls it**.
- `Multicast_ExplodeDoor` is real but only for a `PlacedC2Explosive` or `GrenadeProjectile` damaging a door
  (`ADoor::TakeDamage` `49E2430`). Kicks and rams never call it.

### What runs instead

| Event | Observe | Status |
|---|---|---|
| Death | noise tag `DeathScream`; `Multicast_OnKilled_Implementation` `4B1D1A0` also says `[BARK]Death`/`Pain` | C (skipped when char byte `+0x2748` is set: I) |
| Other death/down path | `4B265C0` (vtable `+0x1178`): `DeathScream` + `[BARK]Death`, if its flag argument is set | C (when it runs: I) |
| Any shout or scream | native `PlayRawVO` `4EA9DD0` `bool(AReadyOrNotCharacter*, FString* Key, FString* Speaker, bool)` | C |
| Same, no native hook | ProcessEvent `Multicast_PlayRawVO` (FString file name at params `+0`) | C fires; **I** that the name contains the key |
| Kick (AI, player, success or fail) | ProcessEvent `Multicast_PlayDoorKickEffects(bBreakLock, bInFront)` on the door | C |
| Ram (AI `URamDoorActivity`, `ADoorRam`) | ProcessEvent `Multicast_PlayDoorDamageSound(DoorDamage = 3 Ramming)` (4 = kick) | C |
| C2 / grenade launcher breach | ProcessEvent `Multicast_ExplodeDoor(Breacher, Causer, bKeepHinges)` | C |
| C2 charge itself | noise `ExplosionClose` / `Medium` / `Far` | C |
| Shotgun breach | noise `Gunshot`, then the AI montage kicks the door (3.2 s shot, 4.6 s kick) | C montage; I no other door event |

`PlayRawVO` is where Blueprint and native speech meet (148 native calling functions, among them `PlayBarkOrStartConversation`,
`PlayActionVoiceline`, `PlayRawVOWithCooldown`). Keys that mean fear or distress (`voice_lines.py`, asset
grep): `[BARK]Pain`, `Death`, `Hostage`, `NonCompliant`, `Hesitating`, `Flashed`, `Gassed`, `Tased`, `Stunned`,
`ToxicGas`, and `[TELL]Fleeing`. I found no voice line for plain fright at gunfire.

Door noises also come from the same actions (`KickDoor`, `RamDoor`, `ExplodeDoor`), so section 4 covers them
without any of the RPCs.

### The blast of a charge (read 2026-12-31)

**Order** (C). The detonator, yours or an officer's, comes to `APlacedC2Explosive::Server_DetonateC2_Implementation`
(`4A1BED0`) and from there to `Multicast_OnC2Detonated_Implementation` (`4A11C00`). That runs twice for a charge; `bDetonated`
(`+0x30C`), set at its end, stops the second. In it, first the blast, then the noises and the push. After it the door takes
its damage and flies apart, and then everybody within 5 m who can still act is made to play dead (`4B5B960`): the
knockdown. Nothing else in the shipped game blows a door up: `49E2430` would also do it for a launcher's round that does no
stun, and there is none.

**The blast** is one call (`4A11E22`) of `UGameplayStatics::ApplyRadialDamageWithFalloff` (`2F1C480`): 100, in full within 100 cm,
none beyond 300 cm, falloff 1, damage type `ExplosionDamageType_C` (health damage, no stun), by whoever set the charge, ignoring
the charge and nothing else. C.

**Where from** (C). The place for the mirror gun under the door, on the side the charge is not on: `BackMirrorPoint` (`+0x510`) when
the charge lies before the leaf, else `FrontMirrorPoint` (`+0x508`). The constructor (`49B3770`) has both in the middle of a leaf
(60 cm from the hinge), 10 cm off it and **5 cm above its lower edge**.

**Whom it reaches** (C). `2F203E0` traces one line from there to the middle of each part (component) of whatever is within 300 cm, on
channel 14 (projectiles). Anything on the line that is not that part shields it: the door, a box, a desk, another body, and
invisible volumes too, which answer to that channel and not to the one sight goes by.

**What they take** (C). Anybody reached takes all 100, however far off: `TakeDamage` (`4EB8630`) goes by the base damage. No
armour counts. Nobody on the side the charge faces takes any (the charge's own right side), and with `FriendlyFireEnabled` off nobody
of its maker's team. Civilians have 100 health, and so die of it; officers and the player behind the door are hit like
anybody.

**Who is missed, and why.**

* From the levels' own solid things (floors, walls, furniture; doors from six levels, 200 places to stand on each side), the line from the floor
  misses 4 to 11% of the places within 3 m. 0.5 to 8% of them are in plain view of the middle of the door at chest height: behind
  desks, counters, trolleys, boxes, barrels. On four door sides of the house on Valley of the Dolls it starts inside
  the doorstep or a wall, and misses everybody. C for the geometry; I that the game's collision is the same.
* Nine rows of `DoorDataTable` put a charge set from the front on or behind the middle of the leaf: `Farm_Metal_01`, `Farm_Wood_02`,
  `Farm_Wood_03`, `Generic_Wood_Old_02`, `Rig_Metal_02_R`, `Valley_Wood_02`, `Toilet_Stall_Door_01`, and `Port_ShippingDoor_Right` with its
  `Spider` twin, where a charge set from behind is wrong as well. The blast asks only on which side of the leaf the charge lies
  (`49CD8D0`), takes it to be on the other, and starts on the side of the team. C. The leaf then shields everybody behind the door, so
  it hurts nobody at all. I.
* Overdrive (Throttle), 2026-12-31, `Door_21`, charge set by an officer: a suspect 1.4 m off was knocked down, got up 2.4 s after being found out, and gave
  up. With the 100 taken from 190 they would have been incapacitated (at or under half), and the knockdown is only for those who
  can still act, so the damage did not reach them. I, strongly: the log had no health in it. **What shielded them is not known.** Of 517
  places to stand at that distance, the level's fixed things shield three. That leaves something that can be moved, another body or an
  invisible volume. The `C2:` lines of the log name it from now on.

NeoAI makes good for it: [design-doors.md](../design-doors.md), "Charges".

## 4. Noises

### Where to observe

1. **Per listener (what the stock AI hears): `ACyberneticController::AddExposedToStimulusTag` `4B3C440`**
   `void(controller, FName* Tag, FVector* Location, bool bFriendly, AReadyOrNotCharacter* Instigator, float Expiry)`.
   Callers: heard-noise handler `4B5C4C0` (vtable `+0x9C0`, run from the controller tick after a reaction
   delay), suspect/SWAT extras. Already range-filtered. **C** Also a door that has been used (`DoorUse`,
   `49D2B90`) and a trap (`Trap`, `4A436E0`): both are the actor's `OnAIPerceptionSense`, the slot after
   `OnAIHearingSense` in its vtable, so they are seen and not heard (**C** the slots, **I** the names).
   Records also sit in `ExposedToStimulusTags` (controller `+0x8C0`, `FExposedToNoise`: instigator, tag,
   distance, location, `bAggressive`), readable by polling.
   For a character's noise the handler `4B5C4C0` `void(controller, AActor*, FName* Tag, FAIStimulus*, float Expiry)`
   passes the character's location **at hand-over**, not the stimulus's: seen 5-12 s after the noise. The suspect
   override of the next slot then reports the stimulus location, but also writes the current location to
   `LastKnownTargetPosition`. NeoAI detours the handler and puts both back to the stimulus location. **C**
   The handler knows distance only, not what is in between. It raises awareness to suspicious and records the
   noise, and the actions that ask for one (`AG_ExposedToNoise`, 1500 cm) follow. **C** In test logs steps reached
   suspects at up to 1284 cm (mean 723, 242 steps), doors at 1246, whatever stood between. So NeoAI does not
   run it for any noise that would not carry through the walls and floors in between (`director::Carries`;
   `design.md`, Hearing). Slot 299, which writes the target's place, is called only from here. **C**
   `MoveDoor` is made at the door's floor or at its handle (92 cm below or 24 above the user's middle in the logs).
2. **World level: `FAINoiseEvent::Compile` `4759D10`** `void(FAINoiseEvent*)`, the one function every noise
   passes (native `ReportNoiseEvent`, Blueprint, both MakeNoise paths). Call the original, then read
   location `+0x08` (3 doubles), loudness `+0x20`, max range `+0x24`, instigator `+0x28`, tag `+0x30`. **C**
   Hearing radius is loudness × min(listener range, max range if > 0) (stock engine rule, **I**).

Use 1 for NeoAI memory (one hook, same ears as stock, includes DoorUse); use 2 only if NeoAI wants its own
hearing model.

### Tags (C, `noise_tags.py`; loudness / max range, 0 = none)

| Tag | Source |
|---|---|
| `Gunshot`, `SuppressedGunshot` | weapon fire 2.5 / 2000, suppressed 2.5 / 1500 (weapon byte `+0xEFC`); bullet `Gunshot` 0.25 |
| `BulletHitSurface` | impact 1.5 |
| `ExplosionClose` / `Medium` / `Far` | C2 4/200, 3/500, 2/2000 |
| `KickDoor` | kick 1–2; kick door sound 1 (range from config `DoorKickHearingRange`) |
| `RamDoor` / `RammedDoor` | ram door sound 1/1300, ram item 2/1200 |
| `ExplodeDoor` | 2/1500 |
| `MoveDoor` | door sound open 1/1250, close 1/500; door movement (open, close, peek, push) 1/500 |
| `DoorUse` | stimulus only, not a noise event |
| `Footstep`, `Falling` | `Footstep` (player, `4B512C0`): loudness 0.3 + speed x 0.0029, x 0.75 crouched or at +0x10B8; range that x 250 with the walk key held, x 1000 without. `Falling` 0.25 |
| `DeathScream` | 2 |
| `SWATYellForCompliance` | officer shout 1 |
| `Trap`, `AlarmTrap` | 2/1500, 1 (Blueprint alarm traps too) |
| (grenade `DetonationTag`, `ThrownTag`, `BounceTag`) | **None** on every shipped grenade: match them by instigator class |

The stock "aggressive" list (controller `+0x948`): Gunshot, SuppressedGunshot, RamDoor, Explosion*,
BulletHitSurface, AlarmTrap, GrenadeBounce, GrenadeExplosion, TrapAlert, KickDoor, ExplodeDoor,
SWATYellForCompliance, DeathScream. **Reloading and surrendering make no noise event**: they are voice lines
only (`[BARK]Reloading`, `[CALL]Reload`, `[BARK]Compliant`), so only a `PlayRawVO` listener hears them (**C**
for the voice keys; **I** that nothing else reports them).

## 5. Signatures

| RVA | Label | Pattern |
|---|---|---|
| `4B1C0B0` | AI_DoMelee | `48 85 D2 0F 84 ?? ?? ?? ?? 48 89 5C 24 08 57 48 83 EC 30 48 8B 01` |
| `4B0D650` | DoMeleeDamage (AI) | `4C 8B DC 49 89 5B 18 49 89 73 20 55 57 41 56 49 8D AB ?? ?? ?? ?? 48 81 EC 20 04 00 00` |
| `4AF6010` | ApplyMeleeDamage notify | `40 53 48 83 EC 20 48 8B DA E8 ?? ?? ?? ?? 48 8B 9B 98 00 00 00 48 85 DB 74 ?? E8 ?? ?? ?? ?? 48 8B 4B 10 4C 8D 40 30 48 63 40 38 3B 41 38 7F ?? 48 8B D0 48 8B 41 30 4C 39 04 D0 75 ?? 48 8B 03 B2 01 48 8B CB FF 90 18 0C 00 00` |
| `4759D10` | FAINoiseEvent::Compile | `40 53 48 83 EC 50 48 8B 51 28 48 8B D9 48 8D 4C 24 60` |
| `4B3C440` | AddExposedToStimulusTag | `48 8B C4 55 56 41 57 48 8D 68 D8 48 81 EC 10 01 00 00` |
| `4B5C4C0` | heard-noise handler | `48 85 D2 0F 84 ?? ?? ?? ?? 55 41 54 41 55 41 56` |
| `4EA9DD0` | PlayRawVO | `48 89 5C 24 08 44 88 4C 24 20 4C 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 D9 48 81 EC B0 00 00 00` |
| `4AF5370` | AIThrowGrenade notify | `40 53 48 83 EC 20 48 8B DA E8 ?? ?? ?? ?? 48 8B 9B ?? ?? ?? ?? 48 85 DB 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 75 ?? 48 83 BB ?? ?? ?? ?? 00` |
| `4AF5490` | AIThrowPendingItem notify | `40 55 53 56 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 88 01 00 00` |
