# Weapon handling: what the game's data does to accuracy

Game v1.6.1, static analysis of `ReadyOrNotSteam-Win64-Shipping.exe` (same build as `hooks.md`) plus the cooked weapon blueprints, attachment blueprints, ammo table and difficulty ini files. RVAs are relative to the image base.
Status marks: **C** confirmed in code or data, **I** inferred, **?** open. Nothing here has been measured in a running game.

## Read this first

1. **The game adds almost no spread to most suspect weapons, moving or not** (C from code and data). Spread is multiplied by the weapon's `FirstShotSpread` (FSS) on every shot an AI fires, and FSS is 0 on 21 of 33 rifle assets, 12 of 16 SMGs and 20 of 27 pistols. Of the non-shotgun weapons named in AI loadout tables (481 references), 55 % get no spread at all, another 33 % at most 0.25 deg while walking at 150 cm/s. **The exceptions are large:** AKS74U and suspect AK103 (6 %) get up to 19 deg walking, M4A1 up to 3 deg. For the rest, all inaccuracy has to come from the aim model; the only other stock movement penalty is the AI cone's `0.04 deg per m/s` (see `findings.md`). This is why most suspects shoot as well on the move as standing.
2. The game gives an AI **no recoil** (C). Burst and automatic fire are free hits unless the model adds recoil itself.
3. Stock AI **already switches to full auto** inside 20 m (suspects) with any non-pistol that has an Auto mode (C). It never uses Burst.
4. `ItemWeight` and the inertia values are **unset on many suspect weapons** (AKM, AKS74U, Makarov, Uzi, Tec9, sawn-off, ...). Weight needs a fallback keyed on `ItemClass`; size can still be measured from the mesh (see "Size").

## Bug in the current mod (found while reading it, not changed)

`mod/src/agents.cpp` sets `movementSpread = VelocitySpreadMultiplier`, and `mod/src/fire.cpp` (~line 251) removes `movementSpread x speed / sqrt(3)` from the model's error so as not to count it twice. It leaves out `FirstShotSpread`, which the game multiplies in:

- FSS 0 with VSM > 0 (Kimber, M2011, M45A1, P90, AK103, G18 suspect): error is removed for spread that does not exist.
- AKS74U, AK104, suspect AK103 (VSM 1.25, FSS 0.1) at 150 cm/s: the mod believes the game adds 108 deg RMS and removes **all** of its own error; the game really adds 11 deg RMS.

Use `theirs = FirstShotSpread x VelocitySpreadMultiplier x speed / sqrt(3)` (and, for completeness, add the static terms in quadrature; see input 3 below).

## Model inputs and units

Degrees are degrees of bullet direction. "±a" is a flat random offset in [-a, +a], drawn separately for yaw and pitch (a rectangle, not a cone or bell curve).

| Input | Where (`ABaseWeapon`/`ABaseItem` unless said) | Unit | In the game it applies to |
|---|---|---|---|
| `SpreadPattern` | FRotator +0x1198 (Yaw +0x11A0, Pitch +0x1198; doubles) | ± degrees | every shooter (C) |
| Ammo `SpreadPattern` | `CurrentAmmoType` +0xCD8, struct +0x100, FVector2D (X yaw, Y pitch) | ± degrees | every shooter (C); skipped if `bIgnoreAmmoTypeSpread` +0x1190 |
| Attachment `SpreadMultiplier` | `UWeaponAttachment` +0x10DC | factor | every shooter (C) |
| `VelocitySpreadMultiplier` (VSM) | +0x11FC, native default 0.01 | ± degrees per cm/s of horizontal speed | every shooter (C) |
| `FirstShotSpread` (FSS) | +0x11F4, native default 0.1 | factor on the whole spread | every AI shot (C), see "First shot" |
| `FirstShotResetTime` | +0x11F8, default 0.2 | seconds; only its sign matters for spread | player |
| `ADSSpreadMultiplier` | +0x1188, default 1 | factor | player only, while aiming (C) |
| `SpreadReturnRate` | +0x11B4, default 10 | 1/s decay of `PendingSpread` +0x11B8 | player only in effect (C) |
| `RecoilPattern` | TArray&lt;FRotator&gt; +0x1168 | degrees of kick per shot | player only (C) |
| `FirstShotRecoil` | +0x11F0, default 0.7 | factor | player only |
| `RecoilMultiplierPitch` / `Yaw` | +0x1204 / +0x1208, default 0 | kick growth per shot of a string | player only (C) |
| Attachment `Vertical/HorizontalRecoilMultiplier` | `UWeaponAttachment` +0x10D4 / +0x10D8 | factor | player only (C) |
| `ADSRecoilMultiplier` | +0x1184, default 1 | factor | player only (C) |
| `RecoilReturnPercentage` / `RecoilReturnInterpSpeed` | +0x1210 / +0x1214, defaults 0.9 / 2.5 | fraction / 1/s | player only (C) |
| `FireRate` | +0x1048 | **seconds per round**, not rounds per time | weapon cooldown (C) |
| `RefireDelay` | +0x120C, default 0 | seconds added to cooldown | player and server fire (C) |
| `CurrentFireMode` / `AvailableFireModes` | +0xF30 / +0xF38 (TArray) | Single=0, Auto=1, Burst=2, Continuous=3, Safe=4 | |
| `BurstBulletCount` | +0xF48 (float), default 3 | rounds | player fire loop (C) |
| `SpawnProjectileCount` | +0x11EC; copied from the ammo type's `ProjectileCount` when ammo is selected (`49DDB40`) | projectiles per round | every shooter (C) |
| `ProjectileMovementSpeed` | +0x1050 | cm/s | see "Hitscan" |

No reader found in game code: `BulletsFiredUntilFullyAccurate` (+0x104C), `RecoilReturnRate` (+0x118C, only the constructor writes it). Do not model them.

## Per-shot bullet direction (C)

`SpawnProjectile` (RVA 49A7F20) runs once per projectile for every owner, AI and player. The offsets are added to the fire rotator:

```
spread.yaw   = U(SpreadPattern.Yaw   + |PendingSpread.Yaw|)
spread.pitch = U(SpreadPattern.Pitch + |PendingSpread.Pitch|)
if not bIgnoreAmmoTypeSpread and ammo type valid:
    spread.yaw   += U(|ammo.SpreadPattern.X|)
    spread.pitch += U(|ammo.SpreadPattern.Y|)
spread *= product of every attachment's SpreadMultiplier
if owner exists:
    spread.yaw   += U(VSM * horizontalSpeed)      # cm/s
    spread.pitch += U(VSM * horizontalSpeed)
if owner is APlayerCharacter and bAiming:
    spread *= ADSSpreadMultiplier
if first-shot flag (byte, weapon +0x1228):
    spread *= FirstShotSpread
```

`U(a)` is uniform in [-a, +a]. Attachment multipliers do not touch the velocity term; the last two factors do.

### First shot (C)

The flag is not reflected. Writers: the constructor sets 1; `49E9900`, called only on the player's local fire path, sets it to `FirstShotResetTime > 0` and starts a timer that sets 1 again. Nothing else writes it. So:

- **AI shots: always 1.** `FirstShotSpread` multiplies every AI shot.
- Player, `FirstShotResetTime > 0`: also 1 on every shot.
- Player, `FirstShotResetTime == 0` (M4A1, MK18, SCAR, G19, P229, HK416, ...): 0 after the weapon's first shot.

### What this means for an AI (C)

Game spread half-width per axis for an AI, before attachments:

```
half = FSS * (SpreadPattern + ammoSpread + VSM * speed)
```

- FSS 0 (most weapons): exactly zero. Bullets go where the aim point is.
- Makarov, Uzi, Tec9: 0.1° standing, 0.25° walking. AKM, CAR: 0.2°, speed ignored (VSM 0).
- M4A1 (FSS 1, VSM 0.02): 0° standing, **±3° at 150 cm/s**.
- AKS74U, AK104, suspect AK103 (VSM 1.25): 0.05° standing, **±19° at 150 cm/s**.
- Shotguns: pellet spread is `FSS × ammo spread`. The sawn-off, Trenchgun and M37 pellets fan only ±0.1-0.2°.

## Player recoil (C)

Per shot, weapon virtual +0x9A0 (RVA 4987F90) returns, with `n` = shots already in this string (capped at `AmmoMax`), `R` = next `RecoilPattern` entry (assault rifles: yaw zeroed), `F` = `FirstShotRecoil` if the flag is set else 1, `H`/`V` = attachment recoil products:

```
pitch = R.pitch * F * V * (1 + n * RecoilMultiplierPitch)
yaw   = R.yaw   * F * H * (1 + n * RecoilMultiplierYaw)
PendingSpread += (flag ? FSS : 1) * attachmentSpread * U(SpreadPattern)
```

The handler (RVA 4B5BD60, `APlayerCharacter` only) adds `kick × (aiming ? ADSRecoilMultiplier : 1) × clamp(run speed percent, 0.5, 1)` to `PendingRecoil` (+0x2A80). The tick (RVA 4B3E3B0) moves `min(1, 7·dt)` of what is pending into the control rotation each frame (time constant 0.14 s). `2 × FireRate` (+0.05 s unless Single) after the last shot, `RecoilReturnPercentage` of the accumulated kick is given back, `min(1, RecoilReturnInterpSpeed·dt)` per frame (0.4 s at the default; never if 0, as on the M4A1), and `n` resets. Mouse input against the kick reduces what is given back.

AI: the local fire virtual (RVA 49976D0) returns early for `ACyberneticCharacter` owners: no kick, no `PendingSpread` growth, no shot counter. **That is why `PendingSpread` reads zero on AI weapons.** (The reflected `SpreadPattern` itself reads zero because most assets leave it at zero.)

## Fire modes, burst and automatic fire

### What stock AI does (C, `TryFireWeapon` 4D02610)

One call that passes its gates fires **one round** (`SpawnProjectileCount` projectiles) through the normal server path (ammo, sound, replication), then writes the weapon cooldown (+0x15BC), which the weapon tick counts down.

1. If the target exists and the weapon's `ItemClass` is not Pistol: within `SuspectSemiAutoDistanceStart` (2000 cm; SWAT 1000) a weapon in Single with Auto in `AvailableFireModes` is set to Auto; beyond it an Auto weapon goes back to Single. It writes `CurrentFireMode` directly and plays the selector animation.
2. Cooldown = `interval × (1 + d)`, where `interval` and the random `d` come from the difficulty ini (`SuspectRifleFireRate` 0.09 with deviation 0.05-0.15 on Standard, SMG 0.08 / 0-0.1, pistol 0.2 / 0-0.5, shotgun 1.0), **not from the weapon's `FireRate`**.
3. In Single mode only, that is further stretched by the semi-auto multipliers between the Start and End distances (1.0 for suspects on Standard).

So stock suspects already fire near cyclic rate when close. A Burst-mode weapon is left in Burst.

### Driving burst or auto from the mod

- Read `AvailableFireModes`. Auto: most rifles and SMGs, Tec9, G18, Uzi (Auto only). Burst: M16A4 (Single/Burst, **no auto**), Calico, KRISS, MP5A2, MP5/10, UMP45, UMP9.
- The weapon has no burst logic of its own: the player's input loop fires up to `BurstBulletCount` single rounds, one per cooldown (C). An AI burst is the same thing: call `TryFireWeapon` N times.
- After a call returns true, overwrite +0x15BC with `FireRate + RefireDelay` to get the weapon's cyclic rate. Shots are quantised to frames.
- Setting `CurrentFireMode` to Auto yourself only matters for the selector state and for step 3 above; step 1 will undo it beyond 20 m. Burst is never overridden. Stock writes the field directly; a reflected `NextFireMode()` also exists (its effect on an AI weapon was not checked). No AI shot gets recoil in any mode.
- `TryFireWeapon` can return true without firing (two early exits). Count rounds from the magazine, not the return value (C).

## Hitscan, muzzle velocity, drag (C)

`bHitScan` (magazine weapon +0x15CE) is true on every lethal firearm asset checked. Such a round is traced at once, straight along the spread direction, out to 100 000 cm (`4999410`). No travel time, no drop, so an AI needs no lead, and `ProjectileMovementSpeed`, `BulletDrag` and `MuzzleVelocityMultiplier` do not change where it goes. Without the flag (beanbag, pepperball, flare) a projectile actor is spawned with `ProjectileMovementSpeed` in cm/s. TAC700, VKS_V2 (classed as rifles) and TCR (classed as SMG) are pepperball launchers.

## Handling: size, weight, inertia, free aim

### What the player's gun does

The player's round leaves along the world rotation of the weapon's `BulletSpawn` component (`FireFromMuzzle` 49D3500, C). The first-person weapon is offset by the values below, computed in the character tick (`4B40800`), so they move where rounds go and not just the picture (I: that the offsets carry through to `BulletSpawn` was not traced through the animation graph).

| Effect | Formula | Status |
|---|---|---|
| Turning lag | rotation offset = `0.022 x view turn rate (deg/s) x InertiaDragAimRotation`, degrees, on yaw and pitch. At 90 deg/s and 1.0: 2 deg. `InertiaDragAimLocation` gives the matching position offset in cm | C |
| Strafing | yaw offset toward `-20 x InertiaDragStrafeRotation x strafe input x f` degrees, `f = clamp((speed - 90) / 360, 0, 1)`, speed in cm/s. `InertiaDragStrafeLocation` likewise for position | C (that +0x2E20 is strafe input: I) |
| Smoothing of the above | interp speed `8 x 0.8 x product of attachment ADS_Speed_Multiplier` per second (6.4/s, time constant 0.16 s) | C |
| Free aim (dead zone) | the gun may point up to `FreeAimLimit` degrees off the view centre, `FreeAimLimitADS` when aiming (0 while aiming and leaning), times every attachment's `DeadzoneMultiplier`. Applied share = `lerp(FreeAimSlowMoveModifier, 1, speed / FreeAimSlowMoveTolerance)`; interp speed = `FreeAimInterpSpeed x (aiming ? FreeAimInterpADSModifier : FreeAimInterpHipModifier)` | C |
| Muzzle near a wall (player only) | low ready, which blocks firing, and the gun sliding back; see "The low-ready and pushback offsets". Actors tagged `DoNotRaiseGun` are ignored, `ForceLowReady` always triggers | C |

### Weight

`GetWeight` returns `ItemWeight` (kg), plus carried rounds on magazine weapons. No accuracy, sway or recoil code reads it. `MovementSpeedMultiplier` (+0x360) scales the player's walking speed (read at `4B50D27` and `4B50D79` in `4B50C60`; [movement-civilians.md](movement-civilians.md)), not the handling. In this game heft is expressed only through the authored inertia, free aim, recoil and ADS-speed values. An AI that should handle a heavy gun differently has to use `ItemWeight` itself.

### Size

The best size input is the distance from the weapon mesh origin to its `tag_muzzle` bone, plus the largest attachment `LowReadyOffset`. It works on suspect weapons that have no `ItemWeight`. The reflected `GetLowReadyRange()` adds authored offsets on top and is **not** a length (next but one section). `TryFireWeapon` refuses to fire while the character's `bLowReadyPointUp/Down` (+0x1098/+0x1099) are set, but the trace that sets them is in `APlayerCharacter` code, so stock AI shoots through this (I).

### Stance, lean, injury, stress

- Player spread has no stance, lean, injury or stress term (C). Crouching helps only by lowering speed.
- Player kick is scaled by `clamp(run speed percent, 0.5, 1)`: slow walking halves it (C).
- Ninebang and pepper spray damage add a camera kick to `PendingRecoil` (`4C183A0`, `4C18780`) (C).
- `FearLevel` and `ExhaustionLevel` only drive the breathing sound (C, native code).
- Arm injury flags on the player state have no native reader besides their own writers (I: no effect on aim, unless a blueprint does it).
- For AI, injury and stress enter through the aim cone in `ComputeAimAndTrace` (see `findings.md`), not through weapon data.

## The low-ready and pushback offsets (why a G3A3 reads 2.7 m)

`LowReadyRangeOffset` (+0x378) and `PushbackRangeOffset` (+0x374) are **not lengths**. They are hand-authored margins for the first-person weapon near walls. The player-class G3A3 carries **200 cm in both**, which looks like a mistake in an unfinished asset.

### What computes and reads them (C)

`GetLowReadyRange` = `reach + LowReadyRangeOffset + largest attachment LowReadyOffset`. `reach` starts as the straight-line distance from the `ItemMesh` origin (the grip) to the **bone** `tag_muzzle`, plus 5; no axis is involved, so it cannot go negative. If the mesh has no such bone, it starts at 0. Then, for each attachment, if the weapon-mesh socket it sits on (`SocketAttachment`) is farther than `reach`, `reach` becomes that distance plus 10.

| Reader | What it does |
|---|---|
| Player low ready, `4B472A0` (on a timer from the player tick) | sphere trace (radius 9 or 11 cm) from 5 cm in front of the first-person camera along the view, 10 000 cm long (`LowReadyTraceDistance`, unchanged by `BasePlayer`). A hit within `GetLowReadyRange` triggers low ready (weapons with `bUseLowReady`, on by default). Distances to characters are multiplied by 1.75 first (more in some states) |
| Player pushback, `4B40800` | if the hit is closer than `GetPushbackRange + GetLowReadyRange + 30` cm, the first-person gun slides back by the fraction `(limit - distance) / limit` |
| Reflected functions | no blueprint calls either getter or names either field (scanned all 179 344 packages in the base-game paks) |

Nothing else reads them, and none of it runs for AI. So on the player-class G3A3, low ready should start about **2.7 m** from a wall and pushback about **5 m** (M4A1: 0.5 m and 0.8 m).

### Mesh check (C)

Reference pose, cm from the mesh origin (`scripts/research/muzzle_check.py`).

| Weapon | `tag_muzzle` | mesh front | offsets (low ready / pushback) |
|---|---|---|---|
| G3A3, player class | 63.6 | 63.5 | 200 / 200 |
| G3A3, suspect class (same mesh) | 63.6 | 63.5 | 0 / 0 |
| Superbnova | **no bone** | 62.9 | 70 / 70 |
| G36C | 40.7 | 40.7 | 5 / 5 |
| Sawn-off | **no bone** | 34.4 | 0 / 0 |
| Flare gun | **no bone** | 11.8 | 0 / 0 |

Across all weapon assets, non-zero offsets sit on player-class weapons (plus 2 on the suspect RTWC). Low ready and pushback are usually equal (MP5s, MP7 and MP9 have slightly negative pushback), 2-23 cm, pistols 15-18. The only outliers are the Superbnova (70) and the G3A3 (200).

### Who carries which G3A3 (C)

- `Primary_G3A3` (200): the fallback primary in `GM_ArrestAndRescue`; **suspects** on Dealer (`sp_m_dealer_salesman_lead`), Boat (`sp_m_securityheavy`) and Pier (three active-shooter rows). Officers and the player draw on this player-class set, so any G3A3 they hold is this one (I).
- `Primary_S_G3A3` (0): suspects on Farm and Hospital.
- Whether the co-op armory offers the G3A3 cannot be told from data. `bShowInLoadout` defaults to true and the asset does not override it; it is not in `ItemData`'s default loadouts.

**The player-class asset is half-converted from the G36C.** Its display name is "G36C", its cartridge text "5.56mm x 45mm", it shows 750 RPM and holds 30 rounds, while it fires 7.62x51 at 0.11 s per round. The G36C has offsets 5 / 5.

### Explanations weighed

| Explanation | Verdict |
|---|---|
| Makes up for a wrong mesh measurement | **True for the Superbnova** (70 is about the 68 its missing bone would have given). Ruled out for the G3A3: the bone is at the muzzle, and the suspect copy uses the same mesh with 0 |
| Long barrel and suppressor | No. Length is already measured, suppressors carry their own `LowReadyOffset` (up to 33), and the blueprint adds no attachment |
| First-person clearance margin | Fits the 2-23 cm values (I). The G3A3 is posed 9 cm further forward at the hip than the M14, which could justify 10-20 cm, not 200 |
| Wrong field | Unlikely: both range fields were set, as on every other weapon |
| Deliberate design | Unlikely: it lowers a rifle within 2.7 m of anything |
| Placeholder, test value or typo for 20, left in an unfinished asset | Best fit (I). Not provable from data |

### What the mod should do

- **Do not use `GetLowReadyRange` as a length.** 163 of 519 AI loadout references (31 %) point at a weapon with a non-zero offset.
- **Drop the 200 where it is used as a wall distance.** `handling.cpp` copies `GetLowReadyRange` into `blockedCm`, and `WeaponBlocked` then stops the shot. For a suspect with the player G3A3 that is any obstruction within 2.7 m on the line to the target, a limit stock AI does not have.
- Subtracting both `LowReadyRangeOffset` and the largest `LowReadyOffset` works (`mod/src/weapons.cpp` does this) and leaves the bone distance plus 5 or 10. It leaves 0 for meshes without the bone, where the mod falls back to a class default.
- Or measure directly: distance from `ItemMesh`'s world location to `ItemMesh->GetSocketLocation("tag_muzzle")` (reflected; check `DoesSocketExist` first), plus the largest attachment `LowReadyOffset`. Without the bone, use the mesh front above (Superbnova 63, sawn-off 34, flare gun 12).

### The player's distances from the guns themselves (`mod/src/lowready.cpp`)

The mod writes `LowReadyRangeOffset` on the weapons the player carries so that
`GetLowReadyRange` comes to what really sticks out: the bone distance plus the game's own 5 cm,
further by the foremost point of any muzzle, over-barrel, under-barrel or illuminator part along
the gun's +Y; a part whose mesh is a barrel replaces the bone's figure instead. A pistol gets
20 cm for the arm, which is what the game's typed margins of 15-17 cm on the player's pistols
amount to. `PushbackRangeOffset` above 0 is taken off long guns. Restored when the mod is off.

Measured from vertices (C): the muzzle bone of every weapon mesh lies along +Y. Skeletal mesh
boxes are true for most meshes and **exactly twice the mesh** (across and along) for 23 of 104
attachment meshes and 29 of 103 weapon meshes, so those the mod reads a box of are listed in
`lowready.cpp` (among them `Pistol_SuppressorSmall`, the mesh of `Rifle_Suppressor`, and the
M320). The silencers' typed `LowReadyOffset` bears no relation to their size: none on five of
them, 33 cm on the 20 cm GM9.

### Only the game can settle

- Log per AI weapon: class name, `GetLowReadyRange()`, both offsets, muzzle bone distance. Expect about 269 on `Primary_G3A3_C`, 69 on `Primary_S_G3A3_C`, 70 on the Superbnova, 0 on the sawn-off.
- Holding the player G3A3 (if the armory offers it) 2.5 m from a wall should give low ready; an M4A1 should not.

## Per-weapon values

From the cooked blueprints with inheritance and native defaults resolved (`scripts/research/weapon_table.py ... --md`). "AI loadouts" counts references in the AI data tables, DLC included (0: player weapon, or only spawned by other means). Attachments are **not** applied. `SP` = weapon `SpreadPattern` half-width. "AI ±" columns are `FSS x (SP + VSM x speed)`; add the pellet column for shotguns. `kick P/Y` = largest pattern entry x `FirstShotRecoil` where that applies to every shot, degrees. `m/s` only matters for non-hitscan weapons.

### Spread, recoil, fire

| weapon | class | AI loadouts | modes | s/shot | mag | SP | FSS | VSM | FSRT>0 | AI ± still | AI ± at 150 cm/s | AI pellets ± (yaw/pitch x n) | ADS x | kick P/Y | kick growth | m/s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Secondary_Makarov | pistol | 66 | S | 0.1 | 12 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.05 | 0.7 / 0.28 | 0 | 762 |
| Secondary_FiveSeven_V2 | pistol | 37 | S | 0.075 | 20 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.05 / 0.025 | 0 | 716.28 |
| Secondary_P250 | pistol | 32 | S | 0.045 | 13 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2 / 0.5 | 0.15 | 374.9 |
| Secondary_G19_V2 | pistol | 27 | S | 0.1 | 15 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| Secondary_Python_V2 | pistol | 19 | S | 0.2 | 6 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 6 / 0.2 | 0.15 | 457.2 |
| Secondary_S_G19 | pistol | 16 | S | 0.1 | 15 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| Secondary_USP | pistol | 15 | S | 0.075 | 12 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.1 / 0.175 | 0.15 | 374.9 |
| Secondary_Tec9 | pistol | 11 | S/A | 0.1 | 32 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.05 | 0.7 / 0.28 | 0 | 762 |
| Secondary_P229 | pistol | 7 | S | 0.1 | 15 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| Secondary_M1911_V2 | pistol | 5 | S | 0.02 | 7 | 0.1 | 0.2 | 0.01 | yes | 0.02 | 0.32 | - | 0 | 1 / 0.04 | 0 | 374.9 |
| Secondary_M45A1 | pistol | 3 | S | 0.1 | 7 | 0 | 0 | 0.02 | yes | 0 | 0 | - | 0 | 1.13 / 0.175 | 0.15 | 253 |
| Secondary_S_M1911 | pistol | 3 | S | 0.02 | 7 | 0.1 | 0.2 | 0.01 | yes | 0.02 | 0.32 | - | 0 | 1 / 0.04 | 0 | 374.9 |
| Secondary_Kimber1911 | pistol | 2 | S | 0.1 | 7 | 0 | 0 | 0.02 | yes | 0 | 0 | - | 0 | 1.13 / 0.175 | 0.15 | 253 |
| Secondary_S_G18 | pistol | 2 | S/A | 0.06 | 19 | 0.5 | 0 | 0.01 | yes | 0 | 0 | - | 0 | 0.4 / 0 | 0 | 374.9 |
| Secondary_S_Python | pistol | 2 | S | 0.3 | 6 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 6 / 0.2 | 0.15 | 457.2 |
| Secondary_Makarov_2Handed | pistol | 1 | S | 0.1 | 12 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.05 | 0.7 / 0.28 | 0 | 762 |
| BP_Pis_Secondary_S2011 | pistol | 0 | S | 0.1 | 21 | 0 | 0 | 0.02 | yes | 0 | 0 | - | 0 | 0.7 / 0.175 | 0.15 | 253 |
| BP_Secondary_G18C | pistol | 0 | S/A | 0.05 | 24 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| BP_Secondary_LARGrizzly | pistol | 0 | S | 0.295 | 7 | 0.1 | 0.2 | 0.01 | yes | 0.02 | 0.32 | - | 0 | 8.69 / 0.5 | 0.15 | 374.9 |
| BP_Secondary_TRP | pistol | 0 | S | 0.075 | 6 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.48 / 0.1 | -0.04 | 200 |
| Secondary_Flaregun | pistol | 0 | S | 5 | 1 | 0 | 0 | 0 | no | 0 | 0 | - | 0 | 0 / 0 | 0 | 5 |
| Secondary_G19_Blue | pistol | 0 | S | 0.1 | 15 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| Secondary_M2011 | pistol | 0 | S | 0.1 | 7 | 0 | 0 | 0.02 | yes | 0 | 0 | - | 0 | 1.13 / 0.175 | 0.15 | 253 |
| Secondary_M92A3 | pistol | 0 | S | 0.09 | 15 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1.5 / 0.125 | 0.15 | 374.9 |
| Secondary_M92FS_V2 | pistol | 0 | S | 0.09 | 15 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1.5 / 0.125 | 0.15 | 374.9 |
| Secondary_P99 | pistol | 0 | S | 0.05 | 15 | 0 | 0.05 | 0 | yes | 0 | 0 | - | 0 | 0.56 / 0.16 | 0 | 374.9 |
| Secondary_PFC9 | pistol | 0 | S | 0.1 | 15 | 0 | 0 | 0 | no | 0 | 0 | - | 0.1 | 2 / 0.5 | 0 | 374.9 |
| Primary_Uzi | smg | 35 | A | 0.075 | 30 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.1 | 0.75 / 0.3 | 0 | 400 |
| Primary_P90 | smg | 8 | S/A | 0.067 | 50 | 0 | 0 | 0.01 | yes | 0 | 0 | - | 0.01 | 0.8 / 0.8 | 0 | 650 |
| Primary_Calico | smg | 7 | S/B/A | 0.25 | 80 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.1 | 0.75 / 0.3 | 0 | 400 |
| Primary_M76 | smg | 5 | S/A | 0.083 | 30 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | - | 0.1 | 0.75 / 0.3 | 0 | 730 |
| Primary_MP9 | smg | 5 | S/A | 0.067 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.08 | 0 | 300 |
| Primary_MPX | smg | 4 | S/A | 0.071 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1.25 / 0 | -0 | 300 |
| Primary_MP510 | smg | 3 | S/B/A | 0.075 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.5 | 0 | 400 |
| Primary_UMP45_v2 | smg | 3 | S/B/A | 0.1 | 25 | 5 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.5 / 0.04 | 0.1 | 285 |
| Primary_UMP9 | smg | 3 | S/B/A | 0.092 | 30 | 5 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.2 / 0 | 0.1 | 285 |
| Primary_MP5A2 | smg | 2 | S/B/A | 0.075 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.5 | -0.05 | 400 |
| Primary_MP7 | smg | 2 | S/A | 0.063 | 40 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.08 | 0 | 300 |
| Primary_SPC9 | smg | 2 | S/A | 0.056 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.08 | 0 | 300 |
| Primary_MP5A3 | smg | 1 | S/A | 0.075 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0.5 | -0.05 | 400 |
| Primary_MPL | smg | 1 | S/A | 0.1 | 30 | 0 | 0.1 | 0.01 | yes | 0 | 0.15 | - | 0.1 | 0.3 / 0.3 | 0 | 395.935 |
| Primary_KRISSVector | smg | 0 | S/B/A | 0.05 | 30 | 5 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.11 / 0 | 0.1 | 285 |
| Secondary_TCR | smg | 0 | S | 0.1 | 12 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.48 / 0.1 | -0.04 | 200 |
| Primary_AKM | rifle | 25 | S/A | 0.08 | 30 | 2 | 0.1 | 0 | yes | 0.2 | 0.2 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_AKS74U | rifle | 25 | S/A | 0.1 | 30 | 0.5 | 0.1 | 1.25 | yes | 0.05 | 18.8 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_M4A1 | rifle | 16 | S/A | 0.08 | 30 | 0 | 1 | 0.02 | no | 0 | 3 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_FAL | rifle | 10 | S/A | 0.1 | 20 | 5 | 0 | 0 | yes | 0 | 0 | - | 0.5 | 3.8 / 0 | 0 | 840 |
| Primary_M16A4 | rifle | 9 | S/B | 0.08 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.27 / 0 | 0 | 905.256 |
| Primary_CAR | rifle | 8 | S/A | 0.08 | 30 | 2 | 0.1 | 0 | yes | 0.2 | 0.2 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_M14 | rifle | 6 | S | 0.1 | 15 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 5 / 0 | 0.55 | 850 |
| Primary_S_AK103 | rifle | 6 | S/A | 0.1 | 30 | 0.5 | 0.1 | 1.25 | yes | 0.05 | 18.8 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_G3A3 | rifle | 5 | S/A | 0.11 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 3.25 / 0 | -0.03 | 870 |
| Primary_MK18 | rifle | 5 | S/A | 0.075 | 30 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_SBR | rifle | 5 | S/A | 0.075 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.25 / 0 | 0 | 905.256 |
| Primary_SLR47 | rifle | 4 | S/A | 0.092 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.75 / 0 | -0.03 | 905.256 |
| Primary_S_MK18_VAR2 | rifle | 4 | S/A | 0.08 | 30 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_AK102 | rifle | 3 | S/A | 0.1 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.75 / 0 | -0.03 | 905.256 |
| Primary_BCM_MK1 | rifle | 3 | S/A | 0.071 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2 / 0 | 0 | 920 |
| Primary_S_G3A3 | rifle | 3 | S/A | 0.11 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 3.25 / 0 | -0.03 | 870 |
| Primary_G36C | rifle | 2 | S/A | 0.08 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1.5 / 0 | -0.04 | 920 |
| Primary_AR18 | rifle | 1 | S/A | 0.08 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 2.1 / 0 | -0.03 | 991 |
| Primary_LVAW | rifle | 1 | S/A | 0.071 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 2.1 / 0 | -0.03 | 991 |
| Primary_SCARL_v2 | rifle | 1 | S/A | 0.092 | 30 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_AK103 | rifle | 0 | S/A | 0.1 | 30 | 0.2 | 0 | 0.01 | yes | 0 | 0 | - | 0.1 | 0.92 / 0 | 0 | 905.256 |
| Primary_AK104 | rifle | 0 | S/A | 0.1 | 30 | 0.5 | 0.1 | 1.25 | yes | 0.05 | 18.8 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_BRN180 | rifle | 0 | S/A | 0.075 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 2.1 / 0 | -0.03 | 991 |
| Primary_F90 | rifle | 0 | S/A | 0.081 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 2.1 / 0 | -0.03 | 991 |
| Primary_FAL_OSW | rifle | 0 | S/A | 0.092 | 20 | 5 | 0 | 0 | yes | 0 | 0 | - | 0.5 | 3.8 / 0 | 0 | 840 |
| Primary_HK416 | rifle | 0 | S/A | 0.071 | 30 | 0 | 0 | 0 | no | 0 | 0 | - | 0 | 2.5 / 0 | 0 | 870 |
| Primary_MCX | rifle | 0 | S/A | 0.071 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0.1 | 2.1 / 0 | -0.03 | 991 |
| Primary_MK18_Blue | rifle | 0 | S/A | 0.08 | 30 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_QBZ | rifle | 0 | S/A | 0.1 | 30 | 0 | 0.1 | 0.01 | yes | 0 | 0.15 | - | 0.1 | 0.45 / 0 | 0 | 991 |
| Primary_RTWC | rifle | 0 | S | 0.077 | 20 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.25 / 0 | -0.03 | 905.256 |
| Primary_SR16 | rifle | 0 | S/A | 0.077 | 30 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 1 / 0 | 0 | 905.256 |
| Primary_S_MK18_VAR1 | rifle | 0 | S/A | 0.08 | 30 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0 | 0 | 905.256 |
| Primary_TAC700 | rifle | 0 | S | 0.1 | 200 | 2 | 0.1 | 0 | yes | 0.2 | 0.2 | - | 0.1 | 0 / 0 | 0 | 100 |
| Primary_VKS_V2 | rifle | 0 | S | 0.1 | 25 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 0.48 / 0 | -0.04 | 200 |
| Primary_M249 | lmg | 3 | S/A | 0.025 | 100 | 0 | 0 | 0 | no | 0 | 0 | - | 0 | 0 / 0 | 0 | 250 |
| Primary_RPD | lmg | 3 | S/A | 0.1 | 100 | 0 | 0 | 0 | no | 0 | 0 | - | 0 | 0 / 0 | 0 | 250 |
| Primary_S_MK18_VAR3_CMAG | lmg | 2 | S/A | 0.025 | 100 | 0 | 1 | 0 | no | 0 | 0 | - | 0 | 1.5 / 0.4 | 0 | 905.256 |
| Primary_SawnOff | shotgun | 14 | S | 0.35 | 2 | 0.75 | 0.1 | 0 | yes | 0.075 | 0.075 | 0.1/0.2 x8 | 1 | 4.5 / 0 | 0 | 100 |
| Primary_Trenchgun | shotgun | 9 | S/A | 0.4 | 8 | 0.35 | 0.1 | 0 | yes | 0.035 | 0.035 | 0.1/0.2 x8 | 1 | 4.5 / 0 | 0 | 100 |
| Primary_Superbnova | shotgun | 5 | S | 0.04 | 8 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 7 / 0.5 | 0 | 253 |
| Primary_870mcs | shotgun | 4 | S | 0.04 | 8 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 7 / 0.5 | 0 | 253 |
| Primary_M37 | shotgun | 3 | S/A | 0.4 | 8 | 0.35 | 0.1 | 0 | yes | 0.035 | 0.035 | 0.1/0.2 x8 | 1 | 4.5 / 0 | 0 | 100 |
| Primary_S590_Assault_v2 | shotgun | 2 | S | 0.25 | 7 | 0.75 | 1 | 0 | yes | 0.75 | 0.75 | 0.75/0.75 x8 | 1 | 7 / 0.5 | 0.55 | 253 |
| Primary_Saiga12 | shotgun | 2 | S/A | 0.15 | 10 | 1 | 0.1 | 0.01 | yes | 0.1 | 0.25 | 0.075/0.075 x8 | 0.1 | 2.4 / 0.4 | 0 | 905.256 |
| Primary_S_870mcs | shotgun | 1 | S | 0.04 | 8 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 7 / 0.5 | 0 | 253 |
| BP_Primary_GA12_SBS | shotgun | 0 | S/A | 0.1 | 5 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 2.25 / 0.6 | 1 | 905.256 |
| BP_Primary_GA12_SBSLL | shotgun | 0 | S/A | 0.1 | 5 | 0 | 1 | 0 | yes | 0 | 0 | - | 0.7 | 3.2 / 0 | 1 | 120 |
| BP_Primary_Mossberg590Mv2 | shotgun | 0 | S | 0.75 | 10 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 4.3 / 0.5 | 0 | 905.256 |
| Device_SuperShorty | shotgun | 0 | S | 0.5 | 3 | 0.3 | 0.1 | 0.01 | yes | 0.03 | 0.18 | 0.075/0.075 x8 | 0.5 | 1.4 / 0.7 | 0 | 221 |
| Primary_B1301 | shotgun | 0 | S | 0.12 | 9 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 4.9 / 0.35 | 0.3 | 221 |
| Primary_B1301_Entryman | shotgun | 0 | S | 0.12 | 9 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 4.9 / 0.35 | 0.3 | 221 |
| Primary_Benelli_M4 | shotgun | 0 | S | 0.12 | 8 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 7 / 0.5 | 0.3 | 221 |
| Primary_W870LL | shotgun | 0 | S | 0.25 | 7 | 0 | 1 | 0 | yes | 0 | 0 | - | 1 | 7 / 0.2 | 0.55 | 120 |
| Primary_WCQB | shotgun | 0 | S | 0.04 | 8 | 0 | 1 | 0 | yes | 0 | 0 | 0.75/0.75 x8 | 0.7 | 7 / 0.5 | 0 | 253 |
| Sniper_M24 | sniper | 0 | S | 0 | 5 | 0 | 0 | 0 | no | 0 | 0 | - | 0 | 7 / 0.3 | 0.05 | 780 |
| Primary_Pepperball_MLO | less | 0 | S/A | 0.1 | 200 | 2 | 0.1 | 0.01 | yes | 0.2 | 0.35 | - | 0.1 | 0 / 0 | 0 | 100 |
| Primary_S590_Beanbag_V2 | less | 0 | S | 2 | 7 | 0.3 | 0.1 | 0 | yes | 0.03 | 0.03 | - | 1 | 0.1 / 0 | 0 | 80 |
| Primary_VKS | less | 0 | S | 0.1 | 200 | 2 | 0.1 | 0 | yes | 0.2 | 0.2 | - | 0.1 | 0 / 0 | 0 | 100 |
| Primary_W870LL_FlashThunder | tactical | 0 | S | 0.25 | 7 | 0 | 1 | 0 | yes | 0 | 0 | - | 1 | 7 / 0.2 | 0.55 | 120 |
| Primary_S_RTWC | ? | 0 | S | 2 | 20 | 0 | 0 | 0 | yes | 0 | 0 | - | 0 | 2.25 / 0.6 | -0.03 | 905.256 |

### Handling

"unset" weight: the asset leaves `ItemWeight` at 0. A row of `1/1/1/1` drag and `4 / 4` free aim is an asset that never set them (native defaults).

| weapon | class | kg | drag aimRot/aimLoc/strafeRot/strafeLoc | free aim hip / ADS | free aim interp | move speed scale | low-ready offset |
|---|---|---|---|---|---|---|---|
| Secondary_Makarov | pistol | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Secondary_FiveSeven_V2 | pistol | 0.61 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 15 |
| Secondary_P250 | pistol | 0.6 | 1/1/1/1 | 1 / 0.5 | 20 | 5/10/15 | 0 |
| Secondary_G19_V2 | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 15 |
| Secondary_Python_V2 | pistol | 1.4 | 0.6/0.875/0.5/0.05 | 1 / 1.25 | 20 | 10/10/5 | 15 |
| Secondary_S_G19 | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 0 |
| Secondary_USP | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 5/10/15 | 15 |
| Secondary_Tec9 | pistol | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Secondary_P229 | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 15 |
| Secondary_M1911_V2 | pistol | 0.6 | 0.6/0.875/0.5/0.05 | 3 / 1.5 | 10 | 0/0/0 | 0 |
| Secondary_M45A1 | pistol | 1.2 | 0.6/0.4/0.4/0.2 | 0 / 0 | 0 | 10/10/6 | 17 |
| Secondary_S_M1911 | pistol | 0.6 | 0.6/0.875/0.5/0.05 | 3 / 1.5 | 10 | 0/0/0 | 0 |
| Secondary_Kimber1911 | pistol | 1.2 | 0.6/0.4/0.4/0.2 | 0 / 0 | 0 | 10/10/6 | 17 |
| Secondary_S_G18 | pistol | 0.6 | 0.6/0.875/0.5/0.05 | 4 / 2 | 20 | 0/0/0 | 0 |
| Secondary_S_Python | pistol | 1.4 | 0.6/0.875/0.5/0.05 | 1 / 1.25 | 20 | 10/10/5 | 0 |
| Secondary_Makarov_2Handed | pistol | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| BP_Pis_Secondary_S2011 | pistol | 1.2 | 0.6/0.4/0.4/0.2 | 0 / 0 | 0 | 10/10/6 | 0 |
| BP_Secondary_G18C | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 15 |
| BP_Secondary_LARGrizzly | pistol | 1.9 | 0.6/0.4/0.4/0.2 | 0 / 0 | 0 | 10/10/6 | 18 |
| BP_Secondary_TRP | pistol | 0.86 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 15 |
| Secondary_Flaregun | pistol | unset | 1/1/1/1 | 0 / 0 | 20 | 0/0/0 | 0 |
| Secondary_G19_Blue | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 0 |
| Secondary_M2011 | pistol | 1.2 | 0.6/0.4/0.4/0.2 | 0 / 0 | 0 | 10/10/6 | 0 |
| Secondary_M92A3 | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 1 / 1.5 | 20 | 10/10/7 | 15 |
| Secondary_M92FS_V2 | pistol | 0.6 | 0.6/0.875/0.5/0.05 | 1 / 1.5 | 20 | 10/10/7 | 0 |
| Secondary_P99 | pistol | 0.6 | 0.6/0.875/0.5/0.05 | 5 / 2 | 20 | 10/10/8 | 0 |
| Secondary_PFC9 | pistol | 0.6 | 0.6/0.4/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_Uzi | smg | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Primary_P90 | smg | 2.5 | 0.8/0.15/0.4/0.2 | 1.5 / 1 | 20 | 10/10/5 | 3 |
| Primary_Calico | smg | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Primary_M76 | smg | 3.29 | 1/1/1/1 | 2 / 1.5 | 20 | 5/10/10 | 0 |
| Primary_MP9 | smg | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 19 |
| Primary_MPX | smg | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_MP510 | smg | 2.55 | 0.8/0.15/0.4/0.2 | 1.5 / 1 | 20 | 10/5/5 | 3 |
| Primary_UMP45_v2 | smg | 2.4 | 0.8/0.15/0.4/0.2 | 1.25 / 1 | 20 | 10/10/5 | 0 |
| Primary_UMP9 | smg | 2.4 | 0.8/0.15/0.4/0.2 | 1.25 / 1 | 20 | 10/10/5 | 0 |
| Primary_MP5A2 | smg | 2.55 | 0.8/0.15/0.4/0.2 | 1.5 / 1 | 20 | 10/5/5 | 3 |
| Primary_MP7 | smg | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 7 |
| Primary_SPC9 | smg | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 20 | 10/10/5 | 9 |
| Primary_MP5A3 | smg | 2.55 | 0.8/0.15/0.4/0.2 | 1.5 / 1 | 20 | 10/5/5 | 3 |
| Primary_MPL | smg | 1.8 | 1/1/1/1 | 4 / 2 | 20 | 10/10/5 | 0 |
| Primary_KRISSVector | smg | 2.4 | 0.8/0.15/0.4/0.2 | 1.25 / 1 | 20 | 10/10/5 | 0 |
| Secondary_TCR | smg | 2.82 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 6 |
| Primary_AKM | rifle | unset | 1/1/1/1 | 2 / 0 | 20 | 0/0/0 | 0 |
| Primary_AKS74U | rifle | unset | 1/1/1/1 | 1 / 1.5 | 20 | 10/10/7 | 0 |
| Primary_M4A1 | rifle | 2.8 | 1.6/0.3/0.8/0.4 | 5 / 3 | 3 | 10/10/5 | 0 |
| Primary_FAL | rifle | 4.15 | 1/0.45/0.6/0.3 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_M16A4 | rifle | 3 | 1/1/1/1 | 5 / 2 | 20 | 0/0/0 | 0 |
| Primary_CAR | rifle | unset | 1/1/1/1 | 2 / 0 | 20 | 0/0/0 | 0 |
| Primary_M14 | rifle | 5.1 | 0.8/0.15/0.4/0.2 | 2 / 1.5 | 20 | 10/5/2 | 10 |
| Primary_S_AK103 | rifle | unset | 1/1/1/1 | 1 / 1.5 | 20 | 10/10/7 | 0 |
| Primary_G3A3 | rifle | 3 | 1/1/1/1 | 2 / 1.5 | 20 | 10/10/5 | 200 |
| Primary_MK18 | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 23 |
| Primary_SBR | rifle | 3 | 0.15/0.4/0.4/0.2 | 0 / 0 | 1 | 10/10/5 | 10 |
| Primary_SLR47 | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_S_MK18_VAR2 | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_AK102 | rifle | 2.8 | 1/1/1/1 | 2 / 1.5 | 20 | 10/10/5 | 0 |
| Primary_BCM_MK1 | rifle | 2.82 | 1/0.8/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_S_G3A3 | rifle | 3 | 1/1/1/1 | 2 / 1.5 | 20 | 10/10/5 | 0 |
| Primary_G36C | rifle | 2.82 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 5 |
| Primary_AR18 | rifle | 2.9 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_LVAW | rifle | 2.9 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 7 |
| Primary_SCARL_v2 | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 7 |
| Primary_AK103 | rifle | 2.8 | 1/1/1/1 | 4 / 4.5 | 20 | 0/0/0 | 0 |
| Primary_AK104 | rifle | unset | 1/1/1/1 | 1 / 1.5 | 20 | 10/10/7 | 0 |
| Primary_BRN180 | rifle | 2.9 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 10 |
| Primary_F90 | rifle | 2.9 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 7 |
| Primary_FAL_OSW | rifle | 4.15 | 1/0.45/0.6/0.3 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_HK416 | rifle | 3.04 | 0.8/0.5/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 7 |
| Primary_MCX | rifle | 2.9 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 7 |
| Primary_MK18_Blue | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_QBZ | rifle | unset | 1/1/1/1 | 1 / 1.5 | 20 | 10/10/7 | 0 |
| Primary_RTWC | rifle | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 3 | 10/10/5 | 2 |
| Primary_SR16 | rifle | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 3 | 10/10/5 | 2 |
| Primary_S_MK18_VAR1 | rifle | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_TAC700 | rifle | 1.8 | 0.8/0.15/0.4/0.2 | 2 / 1.5 | 20 | 0/0/0 | 0 |
| Primary_VKS_V2 | rifle | 2.82 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 4 |
| Primary_M249 | lmg | unset | 1/1/1/1 | 0 / 0 | 20 | 0/0/0 | 0 |
| Primary_RPD | lmg | unset | 1/1/1/1 | 0 / 0 | 20 | 0/0/0 | 0 |
| Primary_S_MK18_VAR3_CMAG | lmg | 2.8 | 0.8/0.15/0.4/0.2 | 1 / 1 | 3 | 10/10/5 | 0 |
| Primary_SawnOff | shotgun | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Primary_Trenchgun | shotgun | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Primary_Superbnova | shotgun | 2.38 | 0.8/0.15/0.4/0.125 | 0 / 0 | 0 | 5/0/3 | 70 |
| Primary_870mcs | shotgun | 2.38 | 0.8/0.15/0.4/0.125 | 0 / 0 | 0 | 5/0/3 | 0 |
| Primary_M37 | shotgun | unset | 1/1/1/1 | 4 / 4 | 20 | 0/0/0 | 0 |
| Primary_S590_Assault_v2 | shotgun | 2.38 | 1/1/1/1 | 1.75 / 1.2 | 20 | 5/0/3 | 0 |
| Primary_Saiga12 | shotgun | 2.8 | 1/1/1/1 | 4 / 4 | 20 | 10/10/5 | 0 |
| Primary_S_870mcs | shotgun | 2.38 | 0.8/0.15/0.4/0.125 | 0 / 0 | 0 | 5/0/3 | 0 |
| BP_Primary_GA12_SBS | shotgun | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 3 | 10/10/5 | 2 |
| BP_Primary_GA12_SBSLL | shotgun | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 3 | 10/10/5 | 2 |
| BP_Primary_Mossberg590Mv2 | shotgun | 2.95 | 0.8/0.15/0.5/0.15 | 0 / 0 | 0 | 10/10/5 | 0 |
| Device_SuperShorty | shotgun | 3.3 | 1/1/1/1 | 2.5 / 0 | 20 | 0/0/0 | 0 |
| Primary_B1301 | shotgun | 3.82 | 0.8/0.15/0.4/0.125 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_B1301_Entryman | shotgun | 3.82 | 0.8/0.15/0.4/0.125 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_Benelli_M4 | shotgun | 3.82 | 0.8/0.15/0.4/0.125 | 0 / 0 | 20 | 10/10/5 | 0 |
| Primary_W870LL | shotgun | 4 | 0.5/0.2/0.5/0.15 | 1 / 0.5 | 20 | 5/0/3 | 0 |
| Primary_WCQB | shotgun | 2.38 | 0.8/0.15/0.4/0.125 | 0 / 0 | 0 | 5/0/3 | 0 |
| Sniper_M24 | sniper | unset | 1/1/1/1 | 2 / 1.25 | 20 | 0/0/0 | 0 |
| Primary_Pepperball_MLO | less | 1.8 | 1/1/1/1 | 4 / 1.5 | 20 | 0/0/0 | 0 |
| Primary_S590_Beanbag_V2 | less | 3.28 | 1/1/0.5/0.5 | 1.5 / 4 | 0 | 0/0/0 | 0 |
| Primary_VKS | less | 1.8 | 0.8/0.15/0.4/0.2 | 2 / 1.5 | 20 | 0/0/0 | 0 |
| Primary_W870LL_FlashThunder | tactical | 4 | 0.5/0.2/0.5/0.15 | 1 / 0.5 | 20 | 5/0/3 | 0 |
| Primary_S_RTWC | ? | 3 | 0.8/0.15/0.4/0.2 | 0 / 0 | 3 | 10/10/5 | 2 |

### Attachments (read them at runtime)

Weapon fields: scope +0xEB8, muzzle +0xEC0, underbarrel +0xEC8, overbarrel +0xED0, stock +0xED8, grip +0xEE0, illuminator +0xEE8, ammunition +0xEF0. Which attachments suspect weapons spawn with was not checked.

`SpreadMultiplier` scales pattern and ammo spread only, never the movement term.

| Kind | `SpreadMultiplier` | vertical / horizontal kick | dead zone | `ADS_Speed_Multiplier` |
|---|---|---|---|---|
| Rifle suppressor, Harvester, Tundra | **0** | 0.65 - 0.9 / 1 | 1 - 1.25 | 0.95 - 1 |
| Other long-gun and shotgun suppressors | **0.1** | 0.9 / 1 | 1 | 1 |
| Pistol suppressors | 0.9 (small: 1) | 1.2 (small: 0.7) / 1 (small: 1.2) | 1.8 (small: 1.05) | 1 (small: 0.7) |
| Compensators, brake, flash hider | 1 | 0.5 - 1.1 / 0.5 - 1.1 | 0.7 - 1.15 | 1 |
| Grips (vertical, angled, handstop, RK1, combat) | 1 (combat: 0.7) | 0.5 - 1 / 0.2 - 1 | 0.4 - 1.2 | 1 - 1.35 |
| Stock removed | 1 - 1.1 | 1.35 - 1.4 / 1.25 - 1.35 | 0.5 | 1.35 - 1.5 |
| Short barrel | 1.05 - 1.25 | 1.2 / 1.2 - 1.8 | 0.5 | 1 |
| Shotgun choke | 0.45 | 1 / 1.4 | 1 | 1 |
| Lasers | 0.8 | 1 / 1 | 1.3 | 1 |
| Sights and scopes | 1 | 0.4 - 1 / 1 - 1.25 | 1 - 1.25 | 0.4 - 1.3 |

## Recommended model inputs

Ordered by how much they should move an AI's hit chance. "Game" means the running game already applies it to AI shots; everything else must be in the model or it does not happen.

1. **Distance and visible silhouette** (not weapon data). A torso 40 cm wide is ±2.3 deg at 5 m, ±1.1 at 10 m, ±0.46 at 25 m. Every angle below is judged against this.
2. **Movement and turning of the shooter** (model). The game adds nothing for most weapons. Scale the penalty by the weapon: `InertiaDragStrafeRotation` (strafing), `InertiaDragAimRotation x 0.022 x turn rate` (swinging onto a target), muzzle-bone length (see "Size"), `ItemWeight` where set, else a class default.
3. **The game's own spread** (game; subtract it, do not add it twice). Variance per axis is the sum of `(FSS x a)^2 / 3` over its uniform terms: `a` = SpreadPattern x attachments, ammo spread x attachments, `VSM x speed`. **`FSS` must be in this**: without it the velocity term is counted for weapons where the game applies none (FSS 0) and ten times too large where FSS is 0.1. With M4A1 or AKS74U-type weapons this term is large while moving, so stopping to shoot pays.
4. **Recoil on rounds after the first** (model). Kick per round = pattern entry (0.1 - 8.7 deg), times `FirstShotRecoil` when `FirstShotResetTime > 0`, times attachment multipliers, times `1 + n x RecoilMultiplier`. For rifles the game drops yaw. A 1.5 deg kick is more than a torso half-width at 10 m, so burst length should depend on distance. The player's kick arrives with a 0.14 s time constant and is mostly not given back before the next round.
5. **Pellets** (game). Eight independent draws of `FSS x ammo spread` (0.75 deg buckshot, 1 x 2 deg sawn-off load, both before FSS).
6. **Fire mode and cyclic rate** (model drives it): `AvailableFireModes`, `FireRate`, `BurstBulletCount`, rounds left.
7. **Time to settle** (model): about 0.16 s time constant, divided by attachment `ADS_Speed_Multiplier`; slower for long or heavy weapons.
8. **Attachments** (model for kick and handling; game for spread): grips and compensators cut follow-up error by 10 - 80 %.

Not worth modelling: muzzle velocity and drag (hitscan), `BulletsFiredUntilFullyAccurate`, `RecoilReturnRate`, fear and exhaustion values, player ADS multipliers (an AI never gets `ADSSpreadMultiplier`).

## Open questions and in-game checks

| Question | How to check |
|---|---|
| AI spread is exactly `FSS x ...` | Log `Server_OnFire` direction against `Multicast_OnFire` or the impact for an AI with a G19 (expect 0 deg) and an M4A1 walking (expect up to 3 deg per axis) |
| First-shot flag stays set for the player when `FirstShotResetTime > 0` | Spray an AKM from the hip and compare the fan of rounds 2+ with round 1 |
| Inertia offsets move the muzzle | Read `BulletSpawn` world rotation against control rotation while turning |
| Muzzle-bone length per weapon, and `GetLowReadyRange` | Log both on each spawned weapon |
| Which attachments suspect weapons carry | Log the eight attachment fields at spawn |
| Selector animation and replication when the mod writes `CurrentFireMode` | Watch a suspect in co-op |
