# NeoAI decision model

The logic in `core/` (contract: `core/include/neoai/core.h`). Units are cm, seconds and degrees.
Names in `code style` are settings from the ini file at the bottom.

## 1. Tuning
`FormatTuning(Tuning{})` writes the full ini; `ParseTuning` reads it; `SetTuning` applies it at once.
`;` and `#` start comments. Five-value settings are **untrained, amateur, trained, professional, elite**.
Bad lines are reported and skipped, out-of-range values clamped. Parse into a fresh `Tuning`, so a
deleted line returns to its default. To keep these in the same file as the mod's own settings, pass
`skipForeignSections = true`.

## 2. Hit chance (`TrueHitChance`)
The shot's direction is off by a normally distributed angle, `σ` degrees in yaw and in pitch.

    cone   = baseSpread × (ADS ? adsMultiplier : 1) + recoil × min(recentShots, recoil_shot_cap)
    σ0     = sqrt( (cone × spread_to_sigma)² + (hand_error_degrees × (ADS ? hand_ads_multiplier : 1))² )
    σ1     = σ0 × (1 + (movingMultiplier − 1) × min(speed / full_speed, 1))     weapon-dependent
                × crouch_multiplier (if crouched) × lean multiplier (if leaning)
                × (1 + stress_factor × stress²)
                × (1 + injury_factor × (1 − health))
                × (1 + suppression_factor × suppression)
                × (1 + impairment_factor × impairment)                          flash, gas, sting
                × (1 + settle_factor × e^(−secondsOnTarget / weapon.settleSeconds))
    lag    = atan(target speedAcross × tracking_lag_seconds / distance)
    σ      = sqrt(σ1² + lag²)                                                    = AimErrorDegrees

The target is a rectangle `target_width` × `target_height_*` shrunk by `sqrt(visibleFraction)` on each
side. With half-angles `a = atan(half width / distance)` and `b` likewise for height:

    P(hit) = erf(a / (σ√2)) × erf(b / (σ√2))

Shotguns (`pelletsPerShot` > 1) scatter each pellet by a second normal error (`pelletSpreadDegrees`,
else `pellet_spread_degrees`, × `spread_to_sigma`). The result is the chance that at least one pellet
lands, integrated numerically over the aim error. Nothing visible, or beyond `maxRange`: 0.

Experience does not change the true odds (`skill_aim_multiplier` is all ones); it changes what the
shooter *thinks* them to be, and indirectly stress.

Defaults give (standing target, fully visible):

| | 3 m | 7 m | 15 m | 30 m |
| --- | --- | --- | --- | --- |
| SWAT rifle, aimed, standing | 100% | 100% | 86% | 53% |
| SWAT rifle, aimed, running | 100% | 88% | 53% | 24% |
| Ganger pistol, hip, stress 0.5 | 83% | 43% | 15% | 4% |
| Ganger pistol, running | 50% | 17% | 4% | 1% |
| Ganger pistol, flashbanged | 5% | 1% | 0% | 0% |
| Ganger shotgun, hip, stress 0.5 | 95% | 76% | 49% | 23% |

## 3. Perceived chance (`PerceivedHitChance`)
The misjudgement is added in log-odds, so the result stays in 0..1 and still rises with the truth:

    perceived = logistic( logit(true) ± size × (1 + stress_widening × stress) )

`size` is drawn between `misjudge_min` and `misjudge_max`; the sign is positive with probability
`overconfidence`. Both come from the seed (`MixSeed(shooter, target)`), so they do not jitter.
0 and 1 are never misjudged. A true 63% is seen as:

| untrained | amateur | trained | professional | elite |
| --- | --- | --- | --- | --- |
| 20–92% (never near 63) | 39–82% | 52–73% | 58–68% | 61–65% |

## 4. Senses, memory, surprise
`Observe` keeps one contact per source. Uncertainty starts at the radius for that sense or noise (plus
`hearing_distance_error` × distance), then grows by `uncertainty_growth` per second up to
`max_uncertainty`. A vaguer stimulus that agrees with a sharper belief does not move it; one that
cannot be squared with it does. Contacts vanish after `forget_seconds`.

`Receive` takes an ally's `Recall` result: used only if newer than our own knowledge, with
`report_radius` added. It keeps the original observation time, so news cannot circulate forever.

`Surprise` uses only what was known `reaction_seconds` ago, so observing the sighting first is safe:

    recency  = e^(−age of that knowledge / recency_seconds)
    tolerance = min(base_tolerance + angular size of the uncertainty, max_tolerance)
    expected = recency × e^(−(max(bearing error − tolerance, 0) / falloff_degrees)²)
    behind   = 0 within front_degrees of facing, 1 beyond behind_degrees, linear between
    unknown  = unknown_in_front + (1 − unknown_in_front) × behind
    surprise = lerp(unknown, known_behind × behind, expected) × (1 − alert_relief × alertness)

So: stranger in front 0.6, stranger behind 1.0, watched target 0, expected target behind 0.3.
`Alertness` is `e^(−t / alert_seconds)` since the last gunshot, explosion or shout.

## 5. Stress, morale, suppression, reaction
    reach  = 1 inside full radius, 0 beyond zero radius, linear between
    stress = stress + (1 − stress) × min(gain × reach × susceptibility, 1)
    decay    = stress × 0.5^(seconds / half_life_seconds)

Each event is `gain, full radius, zero radius`. Weapons do not enter into it: an amateur taking a door
breach, two flashbangs, five shouts and four screams ends near 0.9 without a shot fired.

* **Morale** (1 → 0): adds the event's value; losses are scaled by `susceptibility`; recovers toward 1.
* **Suppression**: a round passing within `radius` adds `(1 − s) × gain × (1 − miss / radius)`;
  halves every `half_life_seconds`.
* **Reaction delay**: `base_seconds × (1 + surprise_factor × surprise) × (1 + stress_factor × stress)`.

## 6. Surrender
    chance = logistic( base + surprise·S + stress·σ + injury·(1−health) + lost_morale·(1−morale)
                       + per_threat·min(threats,4) − per_ally·min(allies,4)
                       + aimed_at + behind + out_of_ammo )

`base` is `suspect_base[skill]` or `civilian_base`. SWAT and players: 0. No visible threat, not aimed
at, none behind: 0. `WouldSurrender` compares the chance with a fixed per-actor nerve, so calling it
every tick does not add up to a certainty.

| amateur is… | 2 allies | alone | stress 0.8 | ambushed from behind |
| --- | --- | --- | --- | --- |
| aimed at by one | 6% | 18% | 43% | 96% |

Ambushed by skill: 97 / 96 / 92 / 84 / 66%.

## 7. Fire discipline (`DecideFire`)
1. Empty magazine: Reload, or Hold without spares.
2. Target unseen or out of range: Hold; Reload if under `tactical_reload_fraction` and not under fire.
3. Friendly in line: Hold (untrained shooters do not check).
4. Minimum perceived chance:

       ammo    = min(total rounds / (capacity × (1 + comfortable_spares)), 1)
       minimum = (min_chance_lethal or _less_lethal + discipline[skill] + scarcity × (1 − ammo))
                 × (1 − panic[skill] × stress)

   Under fire, with a lethal weapon and `ammo ≥ suppressive_reserve`, at most `suppressive_chance`.
5. `gain` = how much the true chance would rise if stopped, aimed, settled and recovered.
   Below minimum: ImproveAim if `perceived + gain` would clear it, else Hold.
   Above it but under `patient_chance`, not under fire, `gain ≥ patient_gain`: ImproveAim.
   Otherwise Fire.

`Ammo` counts magazines like the player's gear: a reload keeps the partial magazine.

## 8. Peeking (`ChoosePeek`)
    score = see × sqrt(targetVisible) + lean_bonus (leaning and seeing)
          − exposure × awareness[skill] × (1 + caution × (stress + suppression + injury)) × selfExposed
          − travel_per_metre × (1 + suppression) × metres
          + crouch_bonus (crouched)

With an empty magazine `see` and `lean_bonus` drop out and exposure costs `exposure × reload_exposure`,
so the actor takes cover. A move must beat the current pose by `margin`.

## 9. What the mod must do for this to work
* **Scatter AI shots** with `SampleAimError(AimErrorDegrees(...), newSeedEachShot)`, or the odds are
  fiction. If the game already applies weapon spread to AI shots, subtract it (see the header).
* Keep `secondsOnTarget` and `recentShots` current (reset shots after ~0.5 s without firing).
* Honour `ImproveAim`: set `aimingDownSights`, stop moving. Otherwise the AI waits forever.
* Track ammunition (game count or `Ammo`) and play a reload only when `CanReload()`.
* Latch surrender once `WouldSurrender` returns true. Keep the surprise value from first contact
  for a few seconds, since surprise falls once the threat has been taken in.
* Wait `ReactionSeconds` after first noticing a threat before acting on it.
* One `Memory` per actor per level, fed from a clock that never runs backwards.
* Include the current pose among the peek options (`travelDistance` 0).

### Weapon values (units unverified in game)
| `WeaponProfile` | Source on `ABaseWeapon` |
| --- | --- |
| `baseSpreadDegrees` | `FirstShotSpread` or `SpreadPattern`, as a cone half-angle in degrees |
| `adsSpreadMultiplier` | `ADSSpreadMultiplier` |
| `movingSpreadMultiplier` | total factor at full speed, derived from `VelocitySpreadMultiplier` |
| `recoilDegrees` | typical magnitude of one `RecoilPattern` step, scaled down for partial control |
| `roundsPerMinute` | `FireRate` (check whether it is seconds per shot) |
| `pelletsPerShot` | `FAmmoTypeData.ProjectileCount` or `SpawnProjectileCount` |
| `pelletSpreadDegrees` | `FAmmoTypeData.SpreadPattern` |

`roundsPerMinute` is carried for the mod; no core formula uses it.

## 10. Open questions
* Should experience also tighten true aim (`skill_aim_multiplier`), or only perception as now?
* How does the player's spread actually combine these weapon fields? Matching it needs in-game
  measurement; `BulletsFiredUntilFullyAccurate` is unused until its meaning is known.
* Melee and thrown grenades have no hit formula.
* Cover penetration and armour are not considered.

## Default ini
```ini
[accuracy]
target_width = 40
target_height_standing = 150
target_height_crouched = 100
spread_to_sigma = 0.5
hand_error_degrees = 1
hand_ads_multiplier = 0.45
full_speed = 400
crouch_multiplier = 0.85
side_lean_multiplier = 1.1
vertical_lean_multiplier = 1.05
diagonal_lean_multiplier = 1.15
stress_factor = 1.5
injury_factor = 0.75
suppression_factor = 1
impairment_factor = 8
settle_factor = 1.5
recoil_shot_cap = 8
tracking_lag_seconds = 0.1
pellet_spread_degrees = 2.5
skill_aim_multiplier = 1, 1, 1, 1, 1

[perception]
misjudge_min = 0.6, 0.35, 0.15, 0, 0
misjudge_max = 1.9, 1, 0.45, 0.2, 0.1
overconfidence = 0.5, 0.5, 0.5, 0.5, 0.5
stress_widening = 0.5

[memory]
sight_radius = 25
damage_radius = 300
footstep_radius = 150
voice_radius = 150
shout_radius = 200
door_radius = 100
gunshot_radius = 300
explosion_radius = 500
other_noise_radius = 200
hearing_distance_error = 0.1
report_radius = 200
uncertainty_growth = 100
max_uncertainty = 2000
forget_seconds = 120

[surprise]
reaction_seconds = 0.6
recency_seconds = 10
base_tolerance_degrees = 30
max_tolerance_degrees = 75
falloff_degrees = 45
front_degrees = 60
behind_degrees = 150
unknown_in_front = 0.6
known_behind = 0.3
alert_seconds = 20
alert_relief = 0.25

[stress]
shouted_at = 0.1, 300, 1500
scream_nearby = 0.08, 300, 1500
gunshot_nearby = 0.08, 500, 3000
shot_at = 0.18, 3000, 8000
wounded = 0.35, 100000, 100000
flashbang_nearby = 0.45, 300, 1200
stinger_or_gas = 0.4, 200, 900
door_breached = 0.2, 300, 1500
ally_down = 0.25, 500, 2000
surprised = 0.3, 100000, 100000
susceptibility = 1.3, 1.1, 0.85, 0.65, 0.5
half_life_seconds = 45, 35, 25, 18, 12

[morale]
ally_down = -0.25
ally_surrendered = -0.2
wounded = -0.2
flashed = -0.1
out_of_ammo = -0.15
enemy_down = 0.2
ally_arrived = 0.1
recovery_half_life_seconds = 120

[suppression]
radius = 250
gain = 0.3
half_life_seconds = 2

[reaction]
base_seconds = 0.7, 0.55, 0.45, 0.35, 0.28
surprise_factor = 1.5
stress_factor = 0.5

[surrender]
suspect_base = -2, -2.5, -3.2, -4, -5
civilian_base = 0.5
surprise = 3
behind = 1.2
stress = 1.5
injury = 2
per_threat = 0.3
per_ally = 0.6
aimed_at = 0.7
out_of_ammo = 2.5
lost_morale = 1.5

[fire]
min_chance_lethal = 0.35
min_chance_less_lethal = 0.45
discipline = -0.15, -0.07, 0, 0.05, 0.08
panic = 0.5, 0.35, 0.2, 0.08, 0
scarcity = 0.3
comfortable_spares = 2
suppressive_chance = 0.1
suppressive_reserve = 0.35
patient_chance = 0.65
patient_gain = 0.2
min_gain = 0.05
tactical_reload_fraction = 0.35

[peek]
see = 1
exposure = 0.8
awareness = 0.5, 0.7, 1, 1.2, 1.3
caution = 0.6
reload_exposure = 2.5
travel_per_metre = 0.08
lean_bonus = 0.1
crouch_bonus = 0.03
margin = 0.08
```
