# NeoAI decision model

The logic in `core/` (contract: `core/include/neoai/core.h`). Units are cm, seconds and degrees.
Names in `code style` are settings from the ini file at the bottom.

## 1. Tuning
`FormatTuning(Tuning{})` writes the full ini; `ParseTuning` reads it; `SetTuning` applies it at once.
`;` and `#` start comments. Five-value settings are **untrained, amateur, trained, professional, elite**.
Bad lines are reported and skipped, out-of-range values clamped. Parse into a fresh `Tuning`, so a
deleted line returns to its default. To keep these in the same file as the mod's own settings, pass
`skipForeignSections = true`.

## 2. Aim model (`TrueHitChance`, `SolveAim`)
A projectile goes where the shooter points, off by the shooter's own error, the weapon's spread as
the game draws it, and recoil not yet pulled back. Angles are degrees, per axis (yaw and pitch).

### The target
With `body.measured`, seven parts (head, torso, pelvis, two arms, two legs) are each a rectangle of
`[body]` size, shrunk by `sqrt(visible share)` and placed at the visible centroid the mod measured
(else standard anatomy). Overlaps count once; a side-on torso narrows to `side_depth`. `SolveAim`
tries each visible part's middle and the points halfway between parts and takes the best, so a head
over cover is a 19 x 28 cm target aimed at the head. Without `body.measured` the target is one
`target_width` x `target_height_*` rectangle shrunk by `sqrt(visibleFraction)`.

### The shooter's error (normally distributed)
    run      = min(speed / (full_speed × speedScale), 1)
    settled  = max(secondsOnTarget − swingSeconds, 0)
    skill    = the shooter's own, drawn once between aim_error_low and aim_error_high of their level
    hand     = hand_error_degrees × skill × hold(weapon) × (ADS: hand_ads_multiplier / zoom^zoom_exponent)
    adrift   = max(e^(−settled × freeAimRate), turnRate / free_aim_turn_rate)
    floating = FreeAimLimit(or ADS) × free_aim_share × (free_aim_rest + (1 − free_aim_rest) × adrift)
               0 when aiming down the sights from a lean (the game has no free aim then)
    heft     = clamp(mean(weapon sway / sway_degrees, strafe swing / strafe_degrees), 0.9, 1.1)
    moving   = movingDegrees(kind) × heft × run × skill (× sway_ads_multiplier if ADS)
    σ0       = sqrt(hand² + floating² + moving²)
               × crouch × lean × (1 + stress_factor × stress²) × (1 + injury_factor × (1 − health))
               (lean: 1 + (its multiplier − 1) × leanShare, how far into it they are)
               × (1 + suppression_factor × suppression) × (1 + impairment_factor × impairment)
               × (1 + settle_factor × e^(−settled / settleSeconds)) × wall
    lag      = InertiaDragAimRotation × 0.022 s
    tracking = atan(speedAcross × (tracking_lag_seconds + lag) / distance)
    turning  = turnRate × lag
    swinging = acquireDegrees × (1 − secondsOnTarget / swingSeconds)²      while still swinging
    σ        = sqrt(σ0² + tracking² + turning² + swinging²), and more until aim has built (below)

`wall` is 1 unless `clearance < reach + wall_margin`, then `1 + wall_factor × (1 − clearance/(reach + wall_margin))`.
A `bUseLowReady` weapon closer to a wall than `GetLowReadyRange()` cannot be fired: chance 0.
Stress and the other factors shake the hands; they do not widen the barrel's spread.

**The player's own rounds** (`[Features] PlayerPenalties`, on). The game gives the player no
stance, lean, stress or injury term. When on, NeoAI works out the player's stress as it does an
AI's, and turns each round off its line by the part those factors add to the hands: with
m = crouch × lean × stress × injury, an error of hand × √(max(m² − 1, 0)), hand being
hand_error_degrees × hold(weapon), less down the sights. Standing, calm and unhurt (or only
crouched) changes nothing: the rounds are never made steadier than the game has them. The same
turn goes on every pellet of a shell. It is applied where the game spawns the round, the one
place all of a player's fire passes.

**Aim building** (`[aim]`, `core/src/engage.cpp`, `mod/src/duel.cpp`; AI only). What is aimed at
adds error of its own: the torso and pelvis `torso_factor` × the shooter's, the head and limbs
`head_degrees` and `limb_degrees` on top. Having the sights on one person wears it off, from all of
it to none in `build_seconds`. A part moving across at `slow_speed` halves the pace, by the target's
walking, leaning or ducking or the shooter's own. Another person starts it over, another part keeps
`keep`, `forget_seconds` out of sight loses it. What an attack is aimed at is chosen at its start
(`best_shot`, `head_instead`, else a limb) and again after 1 s without a round.

### The weapon's spread (even distribution, per pellet)
    what the game puts on an AI's bullet = ±FirstShotSpread × (SpreadPattern × attachments
                                            + ammo SpreadPattern × attachments
                                            + VelocitySpreadMultiplier × speed)

The game draws the three terms separately; the model keeps the widest as an even distribution and
folds the others into the normal error with the same variance. On top of that the model adds, "under
the same rules as the player": the spread that builds up with firing (`PendingSpread`, which the
game keeps from AI), and on follow-up rounds the factor 1 where the player would get it instead of
`FirstShotSpread`. `ADSSpreadMultiplier` is **not** applied, because the game never applies it to an
AI and an added scatter cannot take spread away; `replacesGameSpread` turns it on for a mod that
removes the game's spread. A hand-made profile without `spreadRead` uses `baseSpreadDegrees`.

### Recoil (the game gives AI none)
    kick(n) = RecoilPattern[n] × attachments × (1 + n × RecoilMultiplier)
              × FirstShotRecoil (first round, or every round if FirstShotResetTime > 0)
              × ADSRecoilMultiplier (if ADS) × clamp(run, 0.5, 1);   no yaw for assault rifles
    held    = control[skill] × (1 − stress_loss × stress) × (1 − impairment) × (0.5 + 0.5 × health)

The kick arrives at `recoil_apply_rate`. `grip_share` of `held` acts at once and the rest builds
with time constant `reaction_seconds`; each round also scatters by `jitter` × the previous kick. Afterwards the game
returns `RecoilReturnPercentage` at `RecoilReturnInterpSpeed`, and the shooter re-lays the sights
after `reaction_seconds`, over about `settleSeconds`. What is left lifts the next shot.

### Heft: size and weight
    heft     = (reach / reference_reach_cm)^length_exponent
             × (InertiaDragAimRotation / reference_drag)^drag_exponent
             × ((reference_free_aim + FreeAimLimit) / (2 × reference_free_aim))^free_aim_exponent
             × (weight / reference_weight_kg)^weight_exponent           only when the weight is known
    swingSeconds(90°) = swing_seconds_per_90 × heft^swing_exponent / ADS_Speed_Multiplier
    settleSeconds     = class settle × heft^settle_exponent / ADS_Speed_Multiplier
    hold              = heft^hold_exponent × (reference_reach / reach)^sight_radius_exponent

No accuracy code in the game reads `ItemWeight`, and many suspect guns leave it unset, so heft
rests on length, inertia drag and free aim. **The weight term is our own addition**; unset weight is
neutral, and `weight_exponent = 0` removes it altogether. A swing of other than 90° takes
`sqrt(degrees / 90)` times as long.

### Hit chance
Each rectangle is integrated exactly (normal error plus even spread). Shotguns take the chance that
at least one pellet lands, integrated over the shooter's error. Nothing visible, beyond `maxRange`
or blocked by a wall: 0. Every lethal firearm checked is hitscan, so there is no drop or lead.

Experience changes the true odds: the error of the hands, how far the sights trail, how fast the gun
comes round, how fast aim builds. By level the odds are in `docs/design-factions.md` section 5.

Odds with weapon values from the game, from before experience counted, so for a shooter whose
factor is 1 and with aim built (whole standing target unless said; muzzle reach is assumed, not yet
measured; computed with the part sizes used before they were measured, so the head-only row is now
higher):

| | 3 m | 7 m | 15 m | 30 m |
| --- | --- | --- | --- | --- |
| SWAT M4A1, aimed, standing | 100% | 100% | 94% | 57% |
| SWAT M4A1, aimed, standing, head only | 100% | 73% | 26% | 7% |
| Ganger Makarov, hip, stress 0.5 | 100% | 75% | 33% | 11% |
| Ganger Makarov, flashbanged | 14% | 3% | 1% | 0% |
| Ganger sawn-off, hip, stress 0.5 | 100% | 84% | 44% | 20% |
| Ganger M4A1, hip, one round | 100% | 82% | 38% | 14% |
| Ganger M4A1, hip, 3 rounds (any hit) | 100% | 90% | 55% | 28% |
| Ganger M4A1, hip, 10 rounds (any hit) | 100% | 93% | 63% | 37% |
| SWAT M4A1, aimed, 10 rounds (any hit) | 100% | 100% | 98% | 81% |

### Moving
One figure per kind of weapon (`[WeaponClass]`, degrees of aim error added at a full run) sets the
order: pistol 1.2, PDW 1.8, submachine gun 2.4, shotgun 3.2, rifle 4.2, battle rifle 5.4, machine
gun 7.0. A gun's own heft and drag move its figure by a tenth at most, so no gun crosses into the
next kind. The game's own spread per cm/s is taken off guns the AI hold (and given back to anyone
else who picks one up): it ran from 0 on most guns to 1.25 degrees per cm/s on the AK104, which
could hit nothing on the move, while the machine guns had none.

A trained shooter down the sights at a whole body 12 m away, real weapon data:

| one round | still | walking (150 cm/s) | jogging (300 cm/s) |
| --- | --- | --- | --- |
| Pistol, G19 | 98% | 96% | 89% |
| PDW, P90 | 98% | 93% | 77% |
| SMG, MP5A3 | 99% | 90% | 64% |
| Shotgun, 870 (8 pellets) | 99% | 80% | 44% |
| Rifle, M4A1 | 98% | 58% | 28% |
| Battle rifle, G3A3 | 99% | 47% | 20% |
| Machine gun, M249 | 99% | 34% | 13% |

### What is confirmed and what is estimated
From static analysis of the game (`docs/stock-ai/weapon-handling.md`): the units and combination of
the spread terms, `FirstShotSpread` on every AI shot, no AI recoil, the recoil pattern, growth,
apply and return rules, the run-speed factor on kick, the turning-lag and strafe formulas (that
they move the bullet is inferred), free aim limits, the low-ready distance, hitscan.

Estimates, all tunable: every human value in `[accuracy]` (hand error, the multipliers, settle,
tracking lag, free aim share, sway and wall factors), everything from `reference_reach_cm` down in
`[handling]`, the moving figures in `[WeaponClass]`, all of `[recoil]` and `[firemode]`. They are the mod's own additions to
the shot (it applies them), so measuring hit rates does not say whether they feel right.

### Measured in game (2026-12-23, `scripts/tests`)
**What this shows:** the prediction matches what happens to the rounds NeoAI fires: the odds as
computed, the added error as applied, the game's own spread and its bodies. It does not show that
the human values above are realistic, since the mod itself puts them on the shot.

Predicted against the game's own verdict, 1,789 rounds from suspects at a staged player, two runs
of `accuracy.ps1` pooled (`lib\shotlog.py log1 log2`), eleven weapons:

| rounds | n | predicted | observed | of which through cover |
| --- | --- | --- | --- | --- |
| all | 1789 | 32.0% | 33.4% | 1.0% |
| under 6 m | 391 | 65.0% | 66.8% | 1.5% |
| 6 to 11 m | 476 | 34.0% | 35.7% | 1.7% |
| 11 to 18 m | 612 | 22.9% | 23.9% | 0.5% |
| 18 m and over | 310 | 5.5% | 6.5% | 0.3% |
| both still | 1410 | 34.8% | 35.9% | 1.1% |
| shooter moving | 197 | 23.4% | 24.4% | 1.5% |
| target moving | 121 | 23.0% | 30.6% | 0 |
| both moving | 61 | 13.7% | 9.8% | 0 |
| target whole | 1357 | 38.4% | 39.4% | 0.3% |
| partly hidden | 238 | 16.6% | 15.5% | 0.4% |
| mostly hidden | 194 | 6.1% | 13.4% | 6.7% |

Before the fixes below, one run of 950 rounds had mostly hidden targets at 9.9% predicted and 22.7%
observed along clear lines.

The game's spread on a moving shooter's rounds: 3.65 degrees rms measured, 3.52 modelled (120
rounds).

Model against traced body shapes, 104 views (`silhouette.ps1`): chance of a hit at 1 / 2 / 4
degrees of error 54.6 / 29.9 / 12.5% from the rectangles, 53.1 / 30.2 / 13.0% from the shapes.

Fixed on the way: a crouching player was read as standing; a chest seen through a narrow gap read
as hidden; the head, arms, crouched legs and side-on width were modelled too small.

**Still disagrees, or not covered:**
* Bullets go through some cover, and the model does not know which: hidden targets are hit more
  often than predicted by about that share.
* Visibility is 27 sampled points; a sliver between them reads as hidden.
* The two moving-target rows rest on few rounds and pull opposite ways (1.9 standard errors at
  most; together 19.9% predicted, 23.6% observed). Worth watching in a larger sample.
* At half a degree of error the rectangles are about 4 points optimistic; no round had under 0.96.
* Not exercised: aiming down the sights, a leaning shooter, an injured or gassed one, SWAT as
  shooters.

`MovementSpeedScale` and `MovementSpeedRotationScalePitchYawRoll` are accepted but ignored (their
effect is unknown; `movement_*_reference = 0`). `MovementSpeedMultiplier` is read by the game for
the player's own walking speed (`4B50C60`, at `4B50D27` and `4B50D79`), not for the gun; here it
only scales what counts as "running".

## 3. Perceived chance (`PerceivedHitChance`)
What a shooter believes lies around the true chance, as often below it as above:

    perceived = true + u x reach,    u drawn evenly from -1..1
    reach     = min( band x (1 + stress_widening x stress), true, 1 - true )

`band` is by experience, in points of chance, and `u` comes from the shooter's own seed
(`BeliefSeed`), so each has their own, the same against every target, and it does not jitter. Stress widens the band both ways.
Near 0 and 1 the band narrows to what fits on both sides, so it stays even there too; 0 and 1
themselves are never misjudged. A true 63% is seen as:

| untrained | amateur | trained | professional | elite |
| --- | --- | --- | --- | --- |
| 33–93% | 43–83% | 53–73% | 58–68% | 60–66% |

For a burst or string the shooter is as many points out as about one round of it, to the same
side, within what fits.

Stress does not tilt the belief. It brings poor shots because the true chance falls, the band
widens, and the odds a shooter will settle for drop (section 6).

## 4. Senses, memory, surprise
`Observe` keeps one contact per source. Uncertainty starts at the radius for that sense or noise (plus
`hearing_distance_error` × distance), then grows by `uncertainty_growth` per second up to
`max_uncertainty`. A vaguer stimulus that agrees with a sharper belief does not move it; one that
cannot be squared with it does. Contacts vanish after `forget_seconds`.

`Receive` takes an ally's `Recall` result: used only if newer than our own knowledge, with
`report_radius` added. It keeps the original observation time, so news cannot circulate forever.

A sound is not placed exactly: `HeardLocation` moves it, horizontally, to a point drawn evenly from
a disc of `radius × hearing_scatter` (the radius being the one above). The seed is the listener,
the source and a 3 s window, so a burst of fire is one place and not a cloud of them.

**What feeds it** (AI only; the players' memory is not used for behaviour):

| | |
| --- | --- |
| Sight | NeoAI's own look, five times a second: the game's sight range and angle for that AI, and at least one body sample in view |
| Gunfire, shouts, footsteps, doors | as they happen, when they are heard plainly (Hearing, below) |
| Grenades | only alarm and stress: where one burst says nothing of where the thrower is |
| Being hit | from past arm's reach, placed only as well as the shot's noise would place it |
| Everything the stock AI is told it heard | `AddExposedToStimulusTag`: gunshots, doors, explosions, traps. Effect noises (bullet impacts, explosions) raise stress or alarm but name no place for anyone. The game can hand a noise over seconds late and then report where its maker is by then: NeoAI puts that back to where the noise was made, for itself and for the stock AI |

### Hearing
How a sound carries is decided in one place, `HowHeard` in `core/src/hearing.cpp` (tests `test_hearing.cpp`,
numbers under `[hearing]`), for suspects, civilians and officers alike. The mod only measures the way
there: `senses::OpenPath` (distance) and `senses::PathOf` (what is in between, counted as below, and whether
one end is indoors and the other out), and what loud music there is round the listener (`music.cpp`, below).

Asked for: "Very important: make sure the ray trace that reduced the reach of sounds through walls, floor and
ceilings counts how many it crosses; multiple should dampen further until it can't be heard."

*It sounds* `distance × background × muffling` *cm off*. With a clear line the muffling is 1. Otherwise, for `n` walls
and floors in between:

* a walk: not heard at all;
* a jog and doors: 2 (`wall`) to the power of `n`, times 1.5 (`floor`) for each floor among them, times 1.5 (`outside`)
  once if only one end is indoors, by the level's own marking of the nearest place;
* a shout or a scream: 2 to the power of `n`;
* a shot, a blast, a door kicked, rammed or blown in: 1.5 (`wall_loud`) to the power of `n`.

A sound of which so many walls leave less than 2 m of reach (`kLeastReachCm`) is not heard at all. How far off
each is heard **plainly / faintly**, in metres:

| walls or floors in between | 0 | 1 | 2 | 3 | 4 | 5 | 6 | lost at | through one floor |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| a crouched walk | 1.5 / 2.3 | - | - | - | - | - | - | **1** | - |
| a crouched walk at low ready | 2 / 3 | - | - | - | - | - | - | **1** | - |
| a walk | 3 / 4.5 | - | - | - | - | - | - | **1** | - |
| a walk at low ready | 3.5 / 5.3 | - | - | - | - | - | - | **1** | - |
| a crouched jog | 4 / 6 | 2 / 3 | - | - | - | - | - | **2** | 1.3 / 2 |
| a crouched jog at low ready | 4.5 / 6.8 | 2.3 / 3.4 | - | - | - | - | - | **2** | 1.5 / 2.3 |
| a jog | 8 / 12 | 4 / 6 | 2 / 3 | - | - | - | - | **3** | 2.7 / 4 |
| a jog at low ready, landing | 12 / 18 | 6 / 9 | 3 / 4.5 | 1.5 / 2.3 | - | - | - | **4** | 4 / 6 |
| a door opened or shut | 10 / 15 | 5 / 7.5 | 2.5 / 3.8 | - | - | - | - | **3** | 3.3 / 5 |
| a shout, a scream | 20 / 30 | 10 / 15 | 5 / 7.5 | 2.5 / 3.8 | - | - | - | **4** | 10 / 15 |
| a door kicked or rammed in | 20 / any | 13 / 20 | 8.9 / 13 | 5.9 / 8.9 | 4 / 5.9 | 2.6 / 4 | 1.8 / 2.6 | **7** | 13 / 20 |
| a shot, a blast | 20 / any | 13 / 40 | 8.9 / 27 | 5.9 / 18 | 4 / 12 | 2.6 / 7.9 | 1.8 / 5.3 | **9** | 13 / 40 |

From outdoors to indoors a jog and doors carry as through one floor. With walls 4 m apart a kicked door is lost
three rooms off and a shot four. With a clear line all but the steps carry as far as they did before walls were
counted, to the centimetre (`test_hearing.cpp`).

**Steps** (`SoundKind`, `StepKind`, `[hearing] steps_cm`) go by how somebody moves. Asked for, of the eight ways:
"Walks should never travel beyond even a single wall. Jogs can travel through walls normally depending on their speed.
Other than that, they should be heard at increasingly longer distances when unobstructued. Walk is the movement speed
the player gets when toggling or holding down the walk button. Jog is the normal speed without that modifier." Which is
faster than which: "Follow the code." (`docs/stock-ai/movement-civilians.md`):

| | crouched walk | same, low ready | walk | same, low ready | crouched jog | same, low ready | jog | same, low ready |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| cm/s | 48 | 58 | 96 | 115 | 120 | 144 | 240 | 288 |
| plain in the open, m | 1.5 | 2 | 3 | 3.5 | 4 | 4.5 | 8 | 12 |

The player's are told by the game's own flags (the walk key, crouched, low ready up or down), so that a limp does not
turn a jog into a walk. The AI have no walk key: up to 205 cm/s is a walk, above 264 as good as at low ready, half of
both crouched. 8 and 12 m are what steps and running had; the others are first values. Nobody is heard below 20 cm/s.

* **Plain**: a contact, and the alarm of hearing the other side. Bracing, a position on the way in, a search,
  cover fire and the rest all start from that.
* **Faint**: no contact, but for a shot, and a door broken in with nothing in between. The stock AI is still told,
  and its own suspicion is what they do about it: they turn, or go and look.
* **Nothing**, beyond that: `HearingDetour` does not hand the noise to the stock AI either
  (`director::Carries`), whatever it is: steps, doors, yells, screams, shots, bullets striking, blasts, doors broken in,
  alarms. Its own hearing knows distance alone, and steps reached suspects at 13 m through anything. One noise is kept
  from suspects however near: the random fire NeoAI adds on some levels, by their own side (`design-tactics.md`, 14).
* **Placed** is plain, and through no more than one wall or shut door, no floor and no outer wall; a shot, a blast
  or a door broken in, which carry far through walls, only with none in between (a door makes no wall of itself).
  Shooting at a sound takes that (`design-tactics.md`, 2, has every shot at something out of view).

**What is counted** (`WallCount`, `core/include/neoai/walls.h`, tests `test_walls.cpp`; the traces are in
`mod/src/walls.cpp`). The line goes from the listener's eyes to the sound, on the channel of sight, one trace after
another, each from a little beyond what the last one met:

* **a wall**: a face that stands upright, of a thing at least 1.8 m high and 1 m long, whatever its thickness.
  A partition of 8 cm and an outer wall of 55 cm are one each. Faces within 75 cm of each other, straight through,
  are one wall: its two sides, the panelling, the house's outer shell. Within 30 cm along the line whichever way they
  face: a corner, a frame;
* **a floor**: a level face of a thing at least 2 m wide both ways, or the ground itself. A ceiling, what is above it and the
  floor on top (130 cm) are one. It counts as a wall, and for steps and doors half as much again; that they are on
  different storeys costs nothing beyond it;
* **a shut door**: as much as `shut_door` walls (1). An open or broken one is not there. A door that makes the noise
  itself, with its frame and other leaf (60 cm round its middle), is not in its own way;
* **nothing else**: furniture, trim, posts, railings, glass, cloth, hedges, cars, people, what they carry, invisible volumes. A
  yell or a scream is heard past them as in the open, over music too, but *frightens* as if from twice as far off
  (`ScareDistance`), as it did when surrender was tuned and approved.

The sizes come from the levels themselves: `scripts/research/wallcount` reads the geometry of seven of them from the
paks and compares the count with nine parallel rays through every face on 6000 lines each. It is right to within one
on 82 to 92% of them and on average 0.4 to 0.7 too many: tall cupboards and stairs pass for walls, and a piece of
wall narrower than a metre does not.

**What it costs.** One trace for a sound with a clear line, and that one is always made, so that nothing is ever
taken for shut away that is not. Counting stops once the sound is lost. In those levels a step takes 1.4 traces, a shot 3 to
4. A count stands for 1.5 s while neither end moves 75 cm, so a walk or a burst is counted once; for shots, a dozen a
second, whether the line is clear stands for 0.25 s too. A shot with 24 listeners who have never heard one from there takes 77 to 113
traces on average and up to 233, against a budget of 200 a frame; eight people firing at once among 25, every line counted anew,
would take some 600 to 900, spread over 1.5 s: about 10 a frame, and up to 20 more to see who has a clear line. **When a frame's
budget is spent** the counting stops, not the clear test: the last count for about that line is taken if there is one
from the last 10 s, or else as many walls as such a line meets on average in the levels (one at 2 m, two at 10 m,
four at 27 m), and at least one floor from another storey. A guess is never good enough to shoot at. `walls:` in the
log says every 30 s how often that was.

**A limit: the line is straight.** Somebody round two corners with every door open counts as behind the walls between.
Measured on the same levels, of two places indoors within 12 m of each other by open doors, somebody running is not heard
plainly from one to the other in 30 to 45% of cases. That is what it was when one wall counted for all
(34 to 49%): the furniture that no longer muffles makes up for the walls that now do. A shot is not heard plainly in 5 to 8%, and was in
all.

`SoundPath::background` is for noise round the listener (2: everything sounds twice as far off). It is 1
but in loud music. Filled in by `OpenPath`, it reaches every one of these, and an ambush's own ranges
(`HearsCommotion`).

**Loud music** (`[Features] LoudMusic`, `mod/src/music.cpp`). Asked for: "In a level like Overdrive or Neon Tomb,
there's very loud music going. The music can be turned off and it being on should have a damping effect on all
AI's hearing. Suspects, civilians and officers."

* **Which music.** Two sounds of the game's, known by their own names and not the level's: the hard rock of
  Overdrive and the big speakers of Neon Tomb. Nothing in the data says how loud a sound is, so all the music
  was measured (`stock-ai/music.md`): these two are 8 dB and more above any other at 10 m and still loud at 40 m,
  where the rest is gone within a room or two.
* **Whether it is on** is asked four times a second of what the player's switch changes: whether the stereo's sound is
  paused, or how far the DJ's mixer is turned up. Not whether the sound is playing: the game stops and starts
  that by where the *player's* camera is. Off, everybody hears as usual at once; on again, less again.
* **How loud it is where they stand**, 0 to 1 (`MusicLoudness`), once a second for each: full to 10 m
  (`music_near_cm`), fading to nothing at 60 m (`music_far_cm`), with walls, floors and outdoors counting as they do
  for a door. An approximation: the lesser speakers about the building, which repeat the same music, are left out. The game shapes the music by hand-placed
  areas, for the player's ears alone; an AI's place cannot be asked of that.
* **What it does**: `background` = 1 + (`music` - 1) x loudness, 2.5 at the speakers. Steps are then heard plainly to
  3.2 m instead of 8, running to 4.8 instead of 12, a door to 4 instead of 10, and half that through a wall.
* **What is loud is heard over it** within 10 m (`over_music_cm`): shots, blasts and doors broken in, and a voice with
  nothing in the way.
  Only the distance beyond is stretched. So gunfire near them and a door broken into their room are what they were, and
  **a yell at somebody close by in the clear does exactly what it does without music**, to their stress too
  (`test_hearing.cpp`, `a_shout_close_by_does_over_music_what_it_does_without`). Beside the speakers it carries
  18 m in the clear at all instead of 30, and 6 m through a wall instead of 15.
* **A shot is lost** where it sounds 60 m off or more, which beside the speakers is 30 m with nothing in between and 22 m
  through a wall. Without music and with a clear line it is known of at any distance, as before.
* **Frights** go by the same distance: gunfire, doors and walls broken in, screams (`director::Breach`,
  `mind::HearScream`, `fire::HearShot`). That is the plain distance with nothing in between.
* **Not touched**: sight; grenades and what else stuns, which is felt more than heard; the player's own stress; and
  orders, which reach the officers through the game's commands and not their ears.

### 4b. What the stock AI is allowed to know (`[Features] Senses`)
The stock AI still chooses targets and drives movement; NeoAI narrows what it chooses from
(research: `stock-ai/targeting.md`). Every tick of a controller's targeting:

* **Withheld targets.** A threat in the game's "seen" list that NeoAI has not seen for
  `LostSightSeconds` is pushed far below the reaction time (the game keeps counting underneath)
  and given back the moment NeoAI sees them, or if the AI was damaged by them in the last second.
  Nothing is withheld until NeoAI has looked since the game first claimed them. A target the game
  never perceived is never created.
* **Believed places.** With nobody tracked, the game's last-known positions are set to NeoAI's
  belief; its "where are they" (used by push and suppression aim) and its head turning are answered
  from the belief or refused for anyone unseen; an investigator has its quarry taken away while it
  cannot see them, so it cannot walk to where they really are.
* **Field of view.** NeoAI looks with the game's own numbers for that AI (these change as the AI
  grows alert: for suspects 80 to 160 degrees either side, 50 to 100 m). One AI was seen with an
  angle of 0 and somebody in view, so `SightHalfAngle` is a floor. If the game claims someone NeoAI's body
  samples do not show, the top of the head and the forearms are tried too.

The window (`LostSightSeconds` = 1 s, five of NeoAI's looks) and the field of view were set from
what was logged in game. A player appearing in front of 14 suspects was seen by NeoAI in 0.04 to
0.24 s and tracked by the game 0.01 to 0.43 s after appearing, so a second rides out missed looks
without the stock AI waiting on NeoAI. Of 145 sightings the game claimed and NeoAI did not have, 104
were of someone with nothing visible and 41 with less than a tenth of them; no run re-hid anyone
within half a second of giving them back.

With these alone, AI that lose sight take cover, hold or go to the believed place about as the stock
AI does after its own loss of sight; NeoAI's own choosing and searching are in §4c.
`Senses=0` or the master switch gives back every withheld target and quarry.

* **Flanking.** The game's flank activity overwrites its copy of the last-known position with the
  true position of the tracked (or last tracked) target, and picks its spot and path from that
  character's true place, facing and head. While NeoAI does not see that character, the two target
  pointers are empty for the length of each of those two calls (`Senses`), so the activity works
  from the believed position. It then also gives up one test it can only make against a real
  character: whether the path crosses their view.

`Surprise` uses only what was known `reaction_seconds` ago, so observing the sighting first is safe:

    recency  = e^(−age of that knowledge / recency_seconds)
    tolerance = min(base_tolerance + angular size of the uncertainty, max_tolerance)
    expected = recency × e^(−(max(bearing error − tolerance, 0) / falloff_degrees)²)
    behind   = 0 within front_degrees of facing, 1 beyond behind_degrees, linear between
    unknown  = unknown_in_front + (1 − unknown_in_front) × behind
    surprise = lerp(unknown, known_behind × behind, expected) × (1 − alert_relief × alertness)

So: stranger in front 0.6, stranger behind 1.0, watched target 0, expected target behind 0.3.
`Alertness` is `e^(−t / alert_seconds)` since the last gunshot, explosion or shout.

**The muster time** (`Memory::Alarm`, `muster_seconds` = 3). A sign of the other side within 20 m
(a kick, ram or charge, a flashbang, shot, shout, footsteps, or the sight of them) starts it.
Whoever appears before it has run is met with no warning, whatever was heard: `surprise = unknown
× (1 − alert_relief × alertness before the alarm)`, so 0.6 in front and 1.0 behind. After it they
are braced: `unknown` becomes `behind` (a stranger in front is 0, one behind still 1). A bang after
only quiet signs (steps, a door used) starts the time again; nothing of it passes while they are
flashed or stunned; `stand_down_seconds` (30) without a sign ends the alarm. Three seconds covers
a breach followed straight in (1–2 s), and is past an amateur's surprised reaction (about 1.1 s)
and short of the surprise hold (4 s).

A flash takes the eyes: a flashed AI makes no sightings (it still hears), and what it saw before
counts as not being watched afterwards. Gas, stingers and the rest leave sight working.

### 4c. Whom to fight, going to look, waiting (`core/src/tactics.cpp`, `[tactics]`)
Each AI on its own, from what it has seen and heard. Nothing is shared between them.

**Whom to fight** (`ThreatScore`, `ThreatChoice`; suspects and SWAT). Among the enemies NeoAI sees
now and the game has seen for long enough to act on:

    near  = near_weight × near_cm / (near_cm + distance)
    aimed = aim_weight × reading[skill] × (1 − stress / 2) × (1 with their weapon within
            aim_on_degrees of us, 0 beyond aim_wide_degrees, linear between)
    score = near + aimed + visible_weight × share in view + armed + firing + hurting us
            + keep_weight × (1 + stress) for the one already being fought

The game's targeting takes the nearest enemy it may see, so to make it take the chosen one every
*nearer* enemy (within 1 m of as near) is withheld from it, the same way an unseen one is. Enemies
further off need nothing. SWAT busy with your order to arrest someone or to use a less-lethal
weapon on them are left to it.

**Going to look** (`Search`; armed suspects only, SWAT go where you send them). 5 s to 30 s after
losing sight of an enemy, a suspect who is standing idle decides once whether to go:
`search_share[skill] × (1 − stress / 2) × morale`, and nobody above 0.75 stress or below 0.3 morale.
Those who go walk to where they believe the enemy is, stand 2 s, then try up to three more places
within `search_radius_cm` of it: doorways (preferred, looked through from this side) and cover
points, weighing how near the belief they are, how far to walk, and the way the enemy was last
moving. Seeing an enemy or being hit ends it; something newer heard or seen redirects it; a move the
game orders meanwhile runs first. It gives up after 45 s. The game's own investigations are not
replaced: they run as before, to the believed place.

**Who stays waits.** Placement (§8) no longer waits for contact (`[Placement] BeforeContact`). An
armed suspect who has heard an enemy, or is on alert, and has stopped for 1.5 s takes up a position
and a lean on a way in: where the noise was if it can be seen from here, else the doorway on the
shortest way from the noise to them (within 15 m). With nothing heard at all, `wait_share[skill]`
of them do the same at the nearest doorway once they have stood 8 s. They stay peeking until a real
threat turns up, and then the ordinary rules take over.

## 5. Stress, morale, suppression, reaction
    reach  = 1 inside full radius, 0 beyond zero radius, linear between
    stress = stress + (1 − stress) × min(gain × reach × susceptibility, 1)
    decay    = stress × 0.5^(seconds / half_life_seconds)

Each event is `gain, full radius, zero radius`. Weapons do not enter into it: an amateur taking a door
breach, two flashbangs, five shouts and four screams ends near 0.9 without a shot fired.

**Grenades.** The fright comes from where the grenade lies, not from where its actor is (see
[tactics.md](stock-ai/tactics.md), 4): until 1.3.0 an officer's grenade frightened whoever was near the map's
origin, and nobody near the grenade. A 9-bang counts at each of its bangs (`nine_bang`), within 5 m only: worse
than a flashbang close by, nothing further off. It costs morale once. Gas does nothing to those the game
says it does nothing to: a mask on, or immune. A launcher's flash, stinger and gas rounds frighten as the grenades of
the same kind do; until 1.3.0 they only stunned.

One bang is one fright: the game reports a kick, ram or blast both as a noise to each listener and
as a door event, and within 2 s only the first counts. One cry is one scream: death,
pain, flash, gas, taser and stun barks, hostage pleas and calls while fleeing count (heard when the
game plays them), again after 4 s; refusals and hesitation do not.

The mod writes its stress into the game (`ShareStress`) and keeps what the game's own value would
have been (the game's later changes applied to it), to give back on the master switch, `Stress=0` or
`ShareStress=0`.

* **Morale** (1 → 0): adds the event's value; losses are scaled by `susceptibility`; recovers toward 1.
* **Suppression**, of everyone, the player too: a round passing within `radius` adds
  `(1 − s) × gain × build × (1 − miss / radius)`; halves every `half_life_seconds`. Radius, build and
  half life are by level; the player counts as `Player=` under `[Skills]`. A round counts as far as it
  travels, through what it can go through, and not at all if fired by their own side from beside them
  (`own_side_ahead_cm`). The same goes for the stress of being shot at, within `notice_cm`.
* **Reaction delay**: a draw between `low_seconds` and `high_seconds` of the level, afresh at each
  sighting, × `difficulty` × (1 + `surprise_factor` × surprise) × (1 + `stress_factor` × stress), ×
  `barely_visible` when little of them shows, × `ready` with the gun on that place already, never
  under `floor_seconds`. Raising the gun (`raise_seconds`) and swinging it round come on top.

The game's own additions to its `Stress` no longer count: NeoAI has events of its own for all of
them, the same for officers and suspects.

### Company (`[Features] Company`, `[company]`)

While a suspect or civilian is in contact with the police (seen or heard them in the last
`contact_seconds`), others of their own side count as company when they are within `near_cm` with
nothing between, or were seen in the last `seen_seconds` within `aware_cm`; at most `most` of them.

    one joins      stress × (1 − arrival_relief), morale + [morale] ally_arrived (NeoAI's and the game's)
    while there    stress × 0.5^(seconds × n / stress_half_life_seconds)
                   lost morale × 0.5^(seconds × n / morale_half_life_seconds)

The extra wearing off is applied after the game's own stress is taken in, so it holds while you aim
at them. A companion counts as joining once until contact has been lost for `forget_seconds`.

## 6. Surrender

**Suspects**: one draw, only with an officer's gun on them and nothing in between, on every
difficulty (`[Features] Defiance`, `core/src/resolve.cpp`, `[resolve]`). The whole of it, hiding
included, is in `docs/design-surrender.md`. The game's difficulty tag picks the level:
`Difficulty.Standard.Casual` (menu CASUAL), `Difficulty.Standard` (STANDARD),
`Difficulty.Standard.Hard` (HARD); any other counts as STANDARD and the log says so. A friend falling
or giving up takes heart from some, leaves some unmoved and rallies others (`_friend_falls`).

**Civilians** (`civilian::MakeUpMind`, `core/src/civilian.cpp`, `[surrender]`): a draw of their own,
only to an officer they have turned to look at, and a moment after. Every surrender of the game's is
refused them too. Section 9 of the same document.

## 7. Who pulls the trigger (`[Features] OwnTrigger`)

NeoAI does, for suspects and officers. The game's own pulls (`TryFireWeapon`) are swallowed and
only say whom its AI would shoot. NeoAI's frame loop (`fire.cpp`, `Wanted`) picks the target and
the moment, readies the gun, runs the discipline and aim below, and fires the weapon itself
(`FireFromMuzzle`), so none of the game's refusals (time on target, its aim cone and timer, its
weapon-up timer, its team checks) stands between the decision and the round. Kept from the game:
whether the body can shoot at all (`CanFire`: loaded, not down, stunned or drawing), its reload,
and its scripted fire.

* **Everyone** opens on one newly seen after their own reaction delay (section 5), and nobody
  sooner: suspects lying in wait and officers alike.
* **Officers** also follow NeoAI's rules of engagement, below.
* A suspect shoots a bystander or hostage only when the game's AI pulls at them: hostage takers'
  executions are part of the mission's script and are still the game's.

### The officers' rules of engagement (`core/include/neoai/roe.h`, `mod/src/roe.cpp`, `[roe]`)

> Check if we can extend this to all of NeoAI. The only exception should be advancing toward an officer with
> the weapon up.

("This" is that nobody is executed before they had the chance to give up: [design-surrender.md](design-surrender.md), 11.)
Judged on what the police can see, and one state for all of them: they tell each other. Deadly force at a suspect who

| Does | When |
|---|---|
| comes at an officer or the player with a weapon up (`advance_speed`, `advance_degrees`; a gun at any distance from the officer who looks and within 15 m of another, a blade within `blade_cm`) | at once |
| fights: has fired or attacked, and not broken it off since | at once |
| holds a hostage, armed | at once, but only a shot with `hostage_chance` (90%, as the officer sees it) |
| has a gun on an officer or a civilian: within `gun_on_degrees`, any distance, nothing solid in between | once they have had the chance to give up |
| draws or picks up a weapon | once they have had the chance to give up |
| is armed and no more | never |

* **The chance to give up**: 1 s after somebody yelled at them, or 2 s with a gun on them (`chance_seconds`; a
  suspect makes up their mind about a gun at 1.5 s, so their answer comes first). An officer sees that they were
  yelled at and that they have not complied, not what they mean to do. It is forgotten after `quiet_seconds`
  without a yell, a gun on them or anybody seeing them.
* **A fight ends** when they are seen for `break_off_seconds` with the gun on nobody, not coming on and not
  reloading, or have not been seen at it for `quiet_seconds`. Suspects can break off an engagement, and one who
  has starts afresh: *"we should support that and reset hostility once an engagement is broken off."*
* **Stunned**, by anything, or not on their feet yet after it ([design-surrender.md](design-surrender.md), 2), or on the
  floor or getting up: nobody shoots, and it starts afresh as well. One who
  fires all the same goes on being a threat for `threat_lasts_seconds`.
* **A hostage taker** gets one round at a time. Neither stress nor being shot at lowers the bar, no burst goes on
  into it, and nobody fires at them through cover. Meanwhile the officers talk: the game has each of them yell
  every 3 s at whomever they have for a target, shooting or not ([hooks.md](stock-ai/hooks.md), 5). When the taker
  kills the hostage, whoever has them in view fires as soon as they can react and without waiting for a better
  shot, unless a friend is in the way. A hostage hit by the police in the half second before does not count as killed by them.
* **Never** at one who has given up, at a civilian, or where the mission score's own `IsUnjustifiedUseOfForce`
  (`4B1B900`) says no. The score has nothing against a suspect with a gun up who is alert or fighting; it does
  protect one who hesitates, hides, plays dead for over 2 s, or has noticed nothing yet.
* **Less-lethal** needs no chance first: at any of the threats above, at a suspect in view 1.5 s who has not
  complied, and at whom the player orders, also on the floor.

What it costs: one who aims and has not fired gets the first shot more often. *"That's the job of a SWAT
officer. It's an acceptable cost."* The game's officers have a rule of their own (RVA 4D38030), which is no
longer asked. With `Log=1`, `RULES` lines say when a suspect fights, has broken it off, is stopped or has had the
chance, and why an officer may shoot. **Not seen in the game.**

## 7a. Fire discipline (`DecideEngagement`; `DecideFire` returns its decision)
1. Empty magazine: Reload, or Hold without spares.
2. Target unseen, out of range or weapon blocked by a wall: Hold; Reload if under
   `tactical_reload_fraction` and not under fire.
3. Friendly in line: Hold (untrained shooters do not check).
4. Choose mode and length (§7b). Hold if even that is likelier than `max_risk` to hit a bystander.
   Past a hostage (`sureOf`) the rest does not apply: one round with that perceived chance or more,
   ImproveAim if waiting would get there, else Hold.
5. Minimum perceived chance:

       ammo    = min(total rounds / (capacity × (1 + comfortable_spares)), 1)
       minimum = (min_chance_lethal or _less_lethal + discipline[skill] + scarcity × (1 − ammo))
                 × (1 − panic[skill] × stress)

   Under fire, with a lethal weapon and `ammo ≥ suppressive_reserve`, at most `suppressive_chance`.
   The chance compared is that of the planned pull (`plan.perceivedChance`).
6. `gain` = how much the true chance would rise if stopped, aimed, settled and recovered.
   Below minimum: ImproveAim if `perceived + gain` would clear it, else Hold.
   Above it but under `patient_chance × (1 − panic[skill] × stress)`, not under fire,
   `gain ≥ patient_gain`: ImproveAim. Stress so lowers both bars: the more shaken, the poorer the
   shot they take.
   Otherwise Fire.

`Ammo` counts magazines like the player's gear: a reload keeps the partial magazine.

In the mod, ImproveAim raises the sights over the weapon's `settleSeconds` (`sightsUp` blends every
effect of aiming down them) and sets the character's aim state. SWAT are never stopped to do it,
and someone fleeing neither stops nor aims; both just hold fire.

## 7b. Burst and automatic fire (`PlanFire`, `FireStringOdds`)
Rounds of a string are **not** independent. `aim_correlation` of the shooter's error is common to
all of them; each has its own remainder, its own draw of the weapon's spread (as in the game), and
the climb and jitter of the recoil before it. `FireStringOdds(N)` gives the chance that at least
one of N lands and the expected number of hits.

Candidates are what the selector and magazine allow: one round, `BurstBulletCount` in burst, and in
auto up to `max_auto_rounds[skill]` (1–6, 8, 10, 12, 15, 20, 25, 30). The shooter picks the best of

    value = perceived(N) − price × (N − 1) − risk_weight × risk(N)
    price = round_price × (1 + scarcity_price × (1 − ammo)) × (1 + (distance / spray_reach)⁴)
            × (1 − panic × stress)

A longer pull is only considered if it gains at least `min_gain` and `risk(N) ≤ max_risk`, where
risk is the chance of hitting one of `bystanders`. `spray_reach` is where each skill level stops
believing in volume of fire.

What that does with default tuning (settled unless said):
* M4A1 from the hip at 5–18 m: amateurs fire 2–5 rounds, trained shooters about 3 at 5–12 m.
* Hurried shots up close (just turned 90°, walking, stressed), M4A1 at 3 m: an amateur 0.4 s in
  goes from 35% with one round to 64% with six.
* Beyond that band, or aimed and already near-certain, trained shooters fire single; the untrained
  still spray at 40 m.
* Semi-only weapons never burst.

`plan.pauseSeconds` (`reaction_seconds` + the weapon's settle time) is how long a deliberate
shooter waits before the next pull.

## 7c. Melee (`TrueMeleeHitChance`, `[Features] Melee`)
Suspects and civilians, with hands or a knife (a gun is swung by hand too). The player's melee has no
roll and no wobble, so theirs has none: the odds come from where both bodies will be.

### How the game decides a hit
One 10 cm ball swept 150 cm forward from the attacker's centre, once, at the animation's notify, then
a facing test (`docs/stock-ai/attacks-and-noises.md`). Stress and injury do not touch it.

### The formula (`core/src/melee.cpp`)
1. What is held picks the swing: knife, pistol, long gun, or nothing. Each has two animations and
   the game takes either, so the chance is the mean of both.
2. Both are played forward to the notify in 12 steps. The target keeps its velocity. A knife swing
   leaves the legs to the attacker, who keeps their own pace; the others are carried by the
   animation's lunge. The two bodies collide. The attacker's eyes stay on the target and its body
   comes round after them at that character's own rate, read from the game
   (`ActorRotationInterpStandingSpeed`, 5 /s).
3. Chance = P(ahead + e <= 150 + `front_cm` x round) x P(|side + e| <= `half_width_cm`), `e`
   normal: `sigma_along_cm` / `sigma_side_cm`, growing with how far a moving target goes
   (`motion_uncertainty` of it, 0.15: it may change course; at 0.25, targets crossing close by
   were called two in three and struck every time). A body is round:
   `round = sqrt(1 - (side / half_width_cm)^2)`.
4. 0 when something else is in the way, the target is more than 85 cm up or down, or more than 90°
   off the attacker's facing.

The target's place is its **pelvis**: the player's body stands about 30 cm behind the position the
game gives, and measured to that position the reach was wrong by as much.

### The decision
The AI believes the odds as it does for a shot (§3), with stress + impairment + half the lost health
as the stress that widens the error. It swings when

    perceived >= (min_chance + discipline[skill]) x (1 - panic[skill] x stress)

It is asked in two places: the AI's decision system (`4A96DA0`, action Melee), so that a poor swing
is **not chosen** and it does something else; and `AI_DoMelee` (`4B1C0B0`), which also covers the
charge: not calling it plays no animation, and the action ends and is scored again.

Left alone: a suspect wearing a bomb vest (their "melee" sets it off), SWAT (their less-lethal melee
is a sure hit), and everything while the master switch is off or when you are a client.

### Thrown grenades: not gated
The game gives suspects and civilians no grenade decision of its own, so there is none to gate, and
SWAT throw only on your orders. NeoAI's own throws are decided with the suspect tactics
(`core/src/tactics.cpp`).

### Measured in game
`melee.ps1`, full run (2026-12-24): 340 staged swings, predicted 53.8%, the sweep struck 57.4%,
all 24 checks passed. That run predates the final simplification of the model (one turning rate
where there were two, for standing and walking); a second full run on the merged build passed too
(written off under 10%: 0.4% predicted, 1.0% struck of 105; between: 51.9% and 58.1% of 117; over
90%: 98.1% and 100% of 116). The table is the first run's.

| | swings | predicted | struck |
|---|---|---|---|
| rifle | 94 | 60% | 59% |
| pistol | 67 | 49% | 55% |
| bare hands | 85 | 51% | 57% |
| knife | 94 | 53% | 59% |
| called under 10% | 96 | 0.2% | 2% |
| called over 90% | 121 | 98% | 100% |

Where both will be at the notify is good to a few cm (rms 1.5-6 cm by animation).

**What nobody can know.** The game takes one of two animations after the decision to swing, and at
the edge of reach they differ: a pistol at 200 cm struck 4 of 4 with one and 0 of 4 with the other.
Scored swing by swing (Brier: 0 is perfect), odds told which one played get 0.031; the odds as the
AI has them get 0.077. The model's own odds for the two animations put the price of not knowing at
0.035, so the check allows 0.08 for the model plus that.

**The judgement** (same run): 30 of 30 good swings taken, 28 of 28 hopeless ones held, nothing held
with the master switch off. A knife left to itself beside the player swung 52 times and struck 92%;
told that no swing can land it did not swing or freeze (it walked 8 m after the player), and swung
again when told otherwise.

**Still off**, on small counts. The edge of reach (173-176 cm to the middle of the body) is sharp,
and there a few cm decide: a fist at 222 cm was called 29% and struck 7 of 8. A knife at someone
75 degrees off was called 22% and struck 5 of 6: the model leaves them 4-6 cm further to the side
than it comes out, right at the edge of the sweep's width. Not modelled: the turn built into the
first bare-handed animation (it leaves the target a little further to the side point-blank), and an
AI that looks elsewhere mid-swing.

## 8. Peeking (`ChoosePeek`)
    score = see × sqrt(targetVisible) × (peek_only if the muzzle is blocked)
          + lean_bonus (leaning, seeing, and selfExposed <= lean_cover)
          − exposure × awareness[skill] × (1 + caution × (stress + suppression + injury)) × selfExposed
          − travel_per_metre × (1 + suppression) × metres
          + crouch_bonus (crouched)

With an empty magazine `see` and `lean_bonus` drop out and exposure costs `exposure × reload_exposure`,
so the actor takes cover. Someone only looking (`lookOnly`, civilians) is paid
`look_see × min(1, targetVisible / look_enough)` in place of `see`, and exposure costs them
`look_exposure` times as much. A move must beat the current pose by `margin`.

## 9. What the mod must do for this to work
* **Scatter AI shots** as the odds assume (see *Integration: aim model v2*), or the odds are fiction.
* Honour `ImproveAim`: set `aimingDownSights`, raise them over time (`sightsUp`), stop moving
  where that is the shooter's to decide. Otherwise the AI waits forever.
* Track ammunition (game count or `Ammo`) and play a reload only when `CanReload()`.
* Latch a civilian's surrender once `WouldSurrender` returns true. Keep the surprise value from first contact
  for a few seconds, since surprise falls once the threat has been taken in.
* Wait `ReactionSeconds` after first noticing a threat before acting on it.
* One `Memory` per actor per level, fed from a clock that never runs backwards.
* Call `Alarm` for signs of the other side (`Startle` for a blast from nobody), after asking
  `Surprise` about an appearance that brought one; `Stun` while flashed or stunned.
* Include the current pose among the peek options (`travelDistance` 0).
* Match no name of the game's by its exact spelling (`core/include/neoai/names.h`). The engine
  ignores the case of a name and keeps whichever spelling reached it first, which differs
  between sessions: in some the door class is `door`, and by exact spelling there is then not
  one door in the level (seen in 2 of 79 logged runs, `0 doors` in the `Rooms:` line). This
  covers class, function, activity, archetype, ammunition row and key names, and the ini's
  per-archetype and per-weapon entries. The SDK's own searches are corrected by the build
  (`mod/CMakeLists.txt`).

## Integration: aim model v2
The current mod still compiles and runs against the new core, but the new parts stay idle until it
does the following. (Its odds shift a little even so: stress and movement now act on the shooter's
error only, not on the weapon's cone.)

### A. Weapon: fill `WeaponData`, then `BuildWeaponProfile(data, WeaponDefaults(kind))`
Rebuild whenever the gun is read (cheap, and tuning reloads then apply). Pass raw game values.

| `WeaponData` | Read |
| --- | --- |
| `itemWeight` | `ItemWeight` (0 is fine) |
| `movementSpeedMultiplier`, `useLowReady` | `MovementSpeedMultiplier`, `bUseLowReady` |
| `inertiaDragAimRotation`, `inertiaDragStrafeRotation` | `InertiaDragAimRotation`, `InertiaDragStrafeRotation` |
| `movementSpeedScale`, `movementRotationScale` | `MovementSpeedScale`, `MovementSpeedRotationScalePitchYawRoll` (ignored for now) |
| `freeAimLimit`, `freeAimLimitAds` | `FreeAimLimit`, `FreeAimLimitADS` |
| `freeAimInterpSpeed` | `FreeAimInterpSpeed × FreeAimInterpHipModifier` |
| `lowReadyCm` | `GetLowReadyRange()` |
| `reachCm` | `GetLowReadyRange() − LowReadyRangeOffset − largest attachment LowReadyOffset` |
| `spreadPattern` | `SpreadPattern` (Yaw → `yawDegrees`, Pitch → `pitchDegrees`) |
| `firstShotSpread`, `firstShotResetTime` | `FirstShotSpread`, `FirstShotResetTime` |
| `velocitySpreadMultiplier`, `adsSpreadMultiplier`, `spreadReturnRate` | the same names |
| `spreadRead` | **true** once the spread fields are read, so that zeros count as zeros |
| `recoilPattern` | `RecoilPattern`, every entry in order (Yaw, Pitch) |
| `recoilYawZeroed` | `ItemClass == IC_AssaultRifle` |
| `firstShotRecoil`, `adsRecoilMultiplier`, `recoilMultiplierPitch`, `recoilMultiplierYaw` | the same names |
| `recoilReturnPercentage`, `recoilReturnInterpSpeed` | the same names |
| `secondsPerShot`, `refireDelay` | `FireRate`, `RefireDelay` |
| `adsZoom` | leave 0 until `ADSZoom`'s meaning is checked (the core expects magnification) |
| `magazineCapacity` | `AmmoMax` (check whether it includes `MagazineAmmoIncrease`) |
| `projectiles` | `SpawnProjectileCount` |
| `ammoSpread`, `ignoreAmmoSpread` | `CurrentAmmoType.SpreadPattern` (X → yaw, Y → pitch), `bIgnoreAmmoTypeSpread` |
| `fireModes` | `AvailableFireModes`: Single → `kSingleFire`, Auto → `kAutoFire`, Burst → `kBurstFire` |
| `burstCount` | `BurstBulletCount` |

Attachments: the eight pointers on the weapon (`Scope`, `Muzzle`, `Underbarrel`, `Overbarrel`,
`Stock`, `Grip`, `Illuminator`, `Ammunition` `…Attachment`). **Add** `AttachmentWeight`;
**multiply** `VerticalRecoilMultiplier`, `HorizontalRecoilMultiplier`, `SpreadMultiplier`,
`DeadzoneMultiplier` and `ADS_Speed_Multiplier` (1 where absent).

`KindOf` defaults stay as the fallback: their settle time and moving multiplier are still used,
their recoil only when no pattern was read, their spread only when `spreadRead` is false. Delete
the `movementSpread` field and its subtraction in `fire.cpp`.

### B. Shooter state, kept up to date
| `ShooterState` | How |
| --- | --- |
| as before | stance, lean and how far into it (`leanShare`), speed, stress, health, `aimingDownSights`, ammunition, skill, suppression, impairment |
| `secondsOnTarget` | since the shooter started bringing the weapon onto this target (best: after the reaction delay) |
| `acquireDegrees` | angle between where the weapon pointed and the target at that moment; keep it until the target changes |
| `turnRate` | how fast the aim direction is turning now, deg/s |
| `recentShots` | rounds fired in this spell of firing. Reset after about 2 s quiet, **not 0.5 s**: the core fades their effect itself |
| `secondsSinceShot` | time since the last round, −1 if none yet |
| `clearanceCm` | line trace from the eyes along the aim against world geometry only (not characters); 0 if nothing within 3 m. If the line to the chest would count the gun as blocked, the parts in view are tried instead, head first: peeking past a corner is not being up against a wall |
| `replacesGameSpread` | false (see E) |

### C. Target view
* `distance` (muzzle to chest, as now), `stance`, `speedAcross`.
* `body.measured = true`. For each `BodyPart`, trace several points (head 3, torso 6, pelvis 3,
  each arm and leg 3, from their bones): `visible` = share that get through; `placed = true`;
  `right`, `up` = mean of the visible points minus the chest point, in cm, with
  `right = dot(offset, (−sin yaw, cos yaw, 0))` for `yaw` the direction shooter → chest, `up = Δz`.
  A part with nothing visible stays at 0.
* `facingDegrees`: angle between the target's facing and the direction to the shooter.
* `visibleFraction = VisibleShare(view)` for anything else that wants one number.

### D. Calls, per trigger pull
1. `TrueHitChance` → `PerceivedHitChance(..., MixSeed(shooter, target))` as now.
2. Fill `FireInput`, adding `bystanders`: everyone `Friendly()` to the shooter within about 30° of
   the line (also behind the target), as yaw/pitch from the line to the target's chest to theirs
   (right and up positive) and distance.
3. `DecideEngagement` instead of `DecideFire`. On `Fire`, take `plan.mode`, `plan.rounds`,
   `plan.aim`. Do this once per pull, not once per frame (it costs up to about 0.6 ms;
   `TrueHitChance` about 0.01 ms).
4. Start a string: **save the `ShooterState`** used for the plan and draw one
   `stringSeed = MixSeed(shooter, ++shotSeed)`.
5. Every round `i = 0 … plan.rounds − 1`, single shots included:
   `offset = SampleAddedError(savedShooter, currentView, i, stringSeed)`; direction = line to the
   chest, turned by `aim.yawDegrees + offset.yawDegrees` and `aim.pitchDegrees + offset.pitchDegrees`
   (`aim = SolveAim(savedShooter, currentView)`). Write the trace, then call `TryFireWeapon` once.
   **This is where AI recoil comes from**: skip it and burst and auto are free hits.
6. Cadence: one call is one round, and the stock cooldown comes from the difficulty ini, not the
   weapon. Between rounds of a string overwrite it with `FireRate + RefireDelay`; after the last,
   wait at least `plan.pauseSeconds`, or "single" turns into automatic fire. Count rounds from the
   magazine, not from the return value.
7. Fire selector: set `CurrentFireMode` to `plan.mode` if the animation should show it. Stock AI
   flips Single/Auto by itself at 20 m (SWAT 10 m); the number of calls is what matters.
8. Stop the string if the target is lost or down, someone friendly gets in the way, or the magazine
   runs out.

### E. The game's own spread
`SampleAddedError` already leaves out what the game will add, `FirstShotSpread` included
(`GameSpreadDegrees` reports it, for logs). Do not subtract anything in the mod.

To give AI the player's `ADSSpreadMultiplier` and tight first shot as well, the game's spread has
to go: zero `FirstShotSpread` on the AI's weapon, build the profile from the values read *before*
that, and set `replacesGameSpread = true`; `SampleAddedError` then returns all of it. Not for
shotguns, whose pellets only the game can scatter. This writes to game objects and is not needed
for anything else.

## 10. Open questions
* The M249 and RPD have no recoil in the game's data, so neither does the player, nor the AI here:
  their automatic fire is very accurate. Add kick from heft anyway?
* `LowReadyRangeOffset` is 200 on the G3A3, which would stop an AI holding it from firing within
  about 2.7 m of a wall: it is left out (`[Features] G3A3LowReady=1` obeys it), and taken off the
  gun an AI holds so that the game does not point it at the floor where they may fire. The player's own
  weapons are set from their length (`LowReadyByLength`, docs/stock-ai/weapon-handling.md).
* Keep the weight term (`weight_exponent`), given that the game ignores weight?
* A shooter who is already certain to hit fires once. Want doubles or bursts for stopping power at
  very close range?

* Thrown grenades have no hit formula (§7c); cover penetration and armour are not considered.
* The in-game checks listed at the end of `weapon-handling.md` are still to be done.

## Ammunition types

`[Features] AmmoTypes`, `[Officers] FollowAmmo`; `mod/src/ammotypes.cpp`, the engine-free part in
`core/include/neoai/ammo.h`.

Every magazine and shell has a type (`FMagazine::AmmoType`, a number in the weapon's own
`AmmunitionTypes`), and damage, penetration and wounds go by the type of the round fired, whoever
fires it. What the game leaves out is an AI's choice of what to load. A reload takes the fullest
magazine of the gun's `DesiredAmmoType`, or of any type when there is none (`498DCB0`), and only
the player ever sets that: an AI's stays 0, the gun's first type, so one with hollow points in the
gun and both types on them reloaded with AP.

* **An AI keeps to what is loaded.** Before a magazine or shell goes in, their gun asks for the
  type already in it. Out of that, they take what there is and keep to that.
* **Officers follow you.** When you change type, each officer changes to the like of it in every gun
  they carry it for: the same row of the game's table, or else the same variety in that gun's
  calibre (AP and slugs; hollow points and buckshot). A beanbag, pepperball or breaching round is
  like nothing but itself. One who carries none of it keeps what they have, and the log says so.
* **When.** 0.4 to 2.5 s after you, a draw for each; not within 3 s of a sign of a threat, with their
  hands at a door, in a clear or arresting; and no more than half of those standing at once. In a
  fight they fire off what is in the gun, and their next reload is the new type. A gun not in their
  hands is changed when it next is. A magazine with rounds left is kept.
* **A round in the chamber** keeps its type, as yours does. A full shotgun takes no shell, as yours
  does not: the new type goes in from the first shot on.

| RVA | what | why |
| --- | --- | --- |
| `4D62D10` | an officer sees to their gun (`USwatCombatActivity`, every tick) | start the change |
| `4D52510` | the reload activity's tick | it gives up on a full gun: for the tick, the gun passes for one round short |
| `49A62E0` `4A4C4B0` `4A4C3D0` | a magazine, shell, hopper goes in (hooked for `OfficerAmmo`) | set the type asked for |

With `OfficerAmmo=0` a change of type still comes from the magazines they carry; every other reload
is the game's free one, which keeps the type.

## SWAT orders

`[Features] Orders`; `mod/src/orders.cpp`, the engine-free parts in `core/src/orders.cpp`. All of
it is inert, and the game's menus are the game's, with `Orders=0`, the master switch off or
`[General] Enabled=0`.

**What changes**

* **TO GENERIC / TO CONTEXTUAL.** While the game has a contextual page (a door, a suspect, an
  officer), the bottom line of the first page reads TO GENERIC, and the game's BACK key shows the
  team page in its place; TO CONTEXTUAL switches back. In a submenu BACK still goes up a level.
  Each opening starts on the contextual page.
* **One menu for a member** (their key, or looking at them): the team menu's commands first, each
  told to them alone, then their own, then `Equip...`. A command the team menu already has is
  listed once; their "Move..." page takes the place of the plain "Move To". Lines past the ninth go
  behind `More...`.
* **A queued order** is each officer's own. One queued from a member's menu, or aimed at an
  officer looked at, waits for that officer alone: the team's waiting order and the other
  officers' are untouched. Their menu then shows Execute and Cancel, for theirs only, and the
  squad display shows it at their place. The execute key and a team's Execute also run the waiting
  orders of that team's officers (gold: everyone's), so several queued one by one go together. A
  door order still has the officer stack up as it is queued, them alone. While the team picked has an order
  waiting, a member without one still gets their own menu by their key, as ever: the door or suspect
  looked at is found, and it stays in the page it is in. The command key shows the team's Execute
  and Cancel even when an officer is looked at, as in the game.
* **Headings.** Every menu about one officer (their key, looking at them, at a door, and the
  TO GENERIC page of those) is headed `Codename: Name`, the name being the one the game puts over
  an officer's own menu. The team's menus have no member's name.
* **A menu about one officer is yellow** (`[Orders] IndividualColour`, not the gold team's): its
  heading, their lines and the two dividers, painted after the game. (The game colours the heading
  only on the pages behind the first, `4CEB360`; the TO GENERIC page of an officer looked at is the
  team's, and its heading has the page's colour.) The game coloured it by the team picked, and
  white whenever an officer, suspect or civilian was looked at, so it changed with the reticle.
  A team's menu keeps the game's colours.
* **A submenu stays up.** While one is open the game's reticle trace passes through people, so one
  entered while looking at an officer no longer saw them and was dropped to the first page at once.
  The builder (`4CE95E0`) is told to hold the page (widget `+0x300`, the game's
  `bHoldPageUntilExecute`) on the pages NeoAI makes. A member's menu also no longer turns into
  another team's when a door with a stacked team is looked at (`4CDF5A0`, ignored from the builder).
* **The flash of an order to one officer** is the same yellow, whatever their
  team: every order from a member's menu, and the officer's own from the menu of an officer looked
  at. The game dresses the flash (`SwatCommandIssued`) in a team's colour, or white, as the order
  is given, and its parts are painted over straight after. A team's order flashes as before.
* **Equip** puts the chosen carried weapon in their hands. It is remembered for the level: whenever
  the game's AI would draw its own choice of weapon or their primary, they draw this one, unless it
  has no ammunition left.
* **Keys.** Four action mappings, `NeoAI_MenuAlpha`..`NeoAI_MenuDelta`, open a member's menu.
  The game's controls screen lists them under Teamwork (the mod adds the four entries as the
  screen is built) and keeps them in `Input.ini` with the other bindings. `[Orders]
  AlphaKey`..`DeltaKey` (F8..F11) are what each starts as, until the game has saved one. The
  keys are watched by virtual-key code, so a gamepad button or the mouse wheel cannot open a
  menu, and nothing opens while the game is paused or a screen with a mouse pointer is up. The
  game's team keys open the menu as well as picking the team. NeoAI's master switch and readout moved to Insert and
  Home, since the game binds F5..F7 to the teams. With F11 as a member key the engine's F11
  fullscreen toggle is held off while NeoAI is on.
* **Codenames.** Where the game writes "Alpha" for the first in a queue (at a door, or in the line
  fallen in) and "Bravo" for the second ("Swap With Alpha", "1. (Alpha)"), the line reads
  "1. Charlie": the number is the place, the name is who holds it now ("Open" if nobody). A
  fallen-in officer's place is their activity's `OverrideSquadPosition`, and those with the same
  team order data are one line. Codenames go by team: red is Alpha and Bravo, blue
  Charlie and Delta, the first of each team first. The game's `ESquadPosition` has names of its
  own (`SP_Alpha`, `SP_Beta`, ...) that are not these: its first two positions are blue.
  An officer keeps their codename for the level. `USWATManager`'s tick drops the dead from
  `SwatAI` and writes the survivors' `SquadPosition` afresh from 0, so a codename worked out
  from the position would move to somebody else (with Alpha dead, Bravo was taken for Alpha,
  and Charlie and Delta changed places). Names are given while the squad is whole, and a row
  of the squad list is matched to its officer by the name written in it.
  The squad list draws blue's box over red's, so the two boxes are shifted past each other
  (`SetRenderTranslation`; the game's widgets stay as it built them) to read Alpha to Delta.
  The squad list at the bottom right of the screen has it before each name, as the menus head an officer: "ALPHA: NAME". The widget keeps what
  it is given in capitals, so the codename already there is matched in either case.

**The codename out loud.** As a member's menu opens, the game has the player say the team's name
(`[CALL]PrefixRedTeam` and the like) when the team picked has changed. That line is held back and
the codename said instead (`[Orders] CodenameVoice`). There is no recording of a codename alone:
it is the last word of the player's "Swap with Alpha" lines (`[CALL]SwapPosition<Codename>`, in
`VO_PC/SWATJudge`). The game plays such a line through an FMOD programmer sound, and as FMOD
creates the sound NeoAI decodes the recording and hands it the end only, from a start time noted
for each of the files. `fmod.dll`'s `createSound` is hooked for this; it does nothing unless a
member's menu has just asked.

**How.** The command menu is native code (`USwatCommandWidget`; the widget blueprint is only its
layout). Addresses are of this build, each checked against its bytes before use:

| RVA | what | why |
| --- | --- | --- |
| `4CDF510` | show this page (widget, commands, context) | rewrite the list: switch, merge, names |
| `4CD8FE0` | the widget's tick | label the BACK line and a member's title |
| `4CD1000` | the menu's key handler | BACK on a first page |
| `4CDAF50` | the menu opens | whose key opened it |
| `4CC81B0` | an entry was chosen | Equip; orders from a member's menu |
| `4CC3820` | DoCommand, also off the queue | keep a member's order to the member |
| `4B746B0` `4B74650` `4B74680` | red, blue, gold team key | open the menu too |
| `4CFFC70` `4CFFA80` | an activity draws a weapon | draw the one chosen with Equip |

`4B186E0` (called, not hooked) gives the officer's name for the heading.

**Waiting orders.** The game keeps one per team, in `USWATManager::QueuedSwatCommandMap`
(`+0xC68`, a `TMap` of `FQueuedSwatCommand` by team). NeoAI keeps such a map for each officer and
puts it in the manager's place around the calls that queue (`4CDCCA0`), Execute or Cancel an order
of theirs, so those are the game's own code working on theirs alone. `4CBA830` builds their
Execute and Cancel page; `4DFFB30`, which the squad display asks per position, answers with theirs.

The game does not carry an order out as it is given: `4CC81B0` sets a timer that calls DoCommand
a moment later, after any squad of one has been undone. What keeps an order to one officer is the
mark on it, so whatever the queue step sends ahead is marked too. The execute key (`4CD2D30`)
reads the teams' map only: it is hooked to run the officers' as well, and after each build of the
menu (`4CE95E0`) the default order is set to Execute while one of the team's officers has one
waiting.

The builder asks first whether the team picked has an order waiting (`4CCFE30`), and told yes makes
Execute and Cancel and returns: it neither works out what is looked at nor keeps the menu in a page
under the first. That is hooked, and answers no while the builder is at one officer's menu. The
execute key asks the same function outside the builder and is answered as ever.

A first page is rebuilt by the game every 0.15 s from `4CE95E0`, which hands it to `4CDF510` with
a context: 0 nothing, 1 queued orders, 2 a character, 3 a door.

**An order to one officer.** The game's orders go to a team: whoever of `USWATManager::SwatAI` is
on it. A command for one officer carries them in its `CommandTarget2`, which the team's commands
leave empty and which travels with it into the queue. For the length of the call the list holds
only that officer.

**What an order is about** (`core/include/neoai/records.h`, `orders.cpp`). The manager keeps it per
team (gold, red and blue): a record of each of four kinds, the team's plain data (`+0xA58`,
`FSharedTeamData`), stack up (`+0x698`), breach and clear (`+0x2D8`) and fall in (`+0x8F0`), and at
`+0xBA8` a pointer to the one the team is on. An order writes there, and the officers' activities
read it there (their `+0x248`) and write there how far they have got: a team's breach is a set of
steps that wait on one another through that one record. The order functions look there too, to decide
what is already done: breach and clear (`4E027E0`) takes those told for stacked only when the stack
up record names its door and is the current one.

* **A team's order is the game's own doing**, on the manager's places and nothing of NeoAI's. For a
  while every order was moved out into records of NeoAI's, the team's too. Teams then stayed stacked
  at the door they had breached. What broke was not found: on paper every pointer was moved. So the
  team's orders were taken out of it again. Played on 2026-12-29, that cured it.
* **An order to one officer has data of its own**, or it would write over what the others work from.
  For its length the team's places are set aside byte for byte (the others' activities read them
  there meanwhile) and filled with what that officer was last told on their own: of each kind their
  record, else the team's, the lists naming only them. Whatever the order changed is moved into a
  record of NeoAI's, noted for them, and their activities are pointed at it, those that read their
  last one of that kind too (the game would have had them read the record just written). Then the
  team's places are put back.
* **Back to the team.** When a team's order takes such an officer, what was noted for them is dropped.
* **Follow-ups** (`officers.cpp`) go the way of the order they follow from: apart when that was one
  officer's, or when they go to some of a team while others still work from its places.
* **A menu about one officer** with data of their own is built with it in the team's places, which
  are then put back. A team's menu is built from the team's places as they are.

A team breach and clear keeps the pointer twice: at its `+0x248`, and again in a block of its own
(`+0x2C8`, filled by `4D85DA0` as the activity starts) that its steps read. Both are moved together.
Records are kept until the level ends. The game does not report a record's object references to its
garbage collector (the class has no hook of its own), so these are no worse off than the game's. The
two lists (`StackUpSortedSwat`, `ClearingSortedSwat`) are the only memory a record owns.

**The log of a breach.** With `[Debug] Log=1` each officer on a team's breach and clear has a line
`Breach: ...` whenever anything about it changes, and every 5 s while nothing does: their stage and
place in the stack, whether they are changing places and how far they have to go, the game's own
answer to "may they clear" (`4D75E70`), and what it goes by. That answer is no while the door is
still being opened or breached (`+0xE0`, `+0xE8` of the record), before the door counts as breached
(flag `0x10` of `+0x11C`), while a scan is wanted (`+0x109`), while anyone under the order is
changing places, and with a shield on the order (`+0xC0`) until they stand first in the stack.

**Faults.** A crash-type error in this code, or in a game function it calls, switches off the
order menus only, until the game is restarted: the hooks then pass straight through, the squad
list is put back whole (in a `__finally`, since a fault skips destructors), the open menu is
closed and the rest of NeoAI runs on. The log says `FAULT in the order menus at step '...'`, and
with `[Debug] Log=1` and `Trace=1` it also lists the steps leading there. An order whose recipient could not
be worked out is dropped rather than given to a whole team.

`4CC1680` closes the menu, `E77DF0` reads a weak pointer (`FWeakObjectPtr::Get`, 8 bytes).
`2EEE940` looks alike but is `FActorInstanceHandle::FetchActor`, which reads a 24-byte handle:
used on `CommandTarget2` it crashed on the first member menu.

**Limits**

* The 9-bang entry orders (commands `0x89`..`0x8F`) are not marked, in case they use
  `CommandTarget2` themselves. From a member's menu they reach that member when given at once,
  but not when queued.
* A place in a queue is named only once the officer it is about has one (stacked up, or fallen in
  and in line): until then the line keeps the game's words.
* The codename's start times are for the English recordings of the game build named above; other
  voices or a changed recording would be cut in the wrong place (`CodenameVoice=0`).
* Only the keyboard was designed for; a gamepad's BACK is recognised the way the game does it, but
  nothing was checked with one.
* BACK is Tab, which is also the game's tablet and scoreboard key.

## SWAT officers

`[Officers]`; `mod/src/officers.cpp`, whom a follow-up is for in `core/include/neoai/following.h`.
Inert with the master switch off or `[General] Enabled=0`.

**Falling in is not securing** (`FallInSecures=0`). This is the game's own behaviour: every so often
it looks for people to restrain and evidence to collect and gives the job to the nearest officer who
is falling in, holding or covering (`4DEEC20`). NeoAI declines the job for one who is falling in.
Officers holding or covering still take it, and reports and call-outs are left alone.

**Follow-ups stay with whoever was ordered** (`FollowUps=1`). The game's follow-ups go to whoever of
`USWATManager::SwatAI` is on the team, so an order given to one officer pulled in the rest:

| RVA | follow-up |
| --- | --- |
| `4E11910` | the search after a room is cleared |
| `4E11D50` | the clear of the next room, after that search |
| `4E06AC0` | disarming a trap found while breaching (`4D95E20`) or at a door (`4B32780`) |

A follow-up goes to whoever got the order it follows from, and has not been told anything else
since: an order to Red does not bring Blue in after it, and an order to one officer is theirs alone.
Their "Focus" lines and "Turn Around" do not count.

**Nobody goes in ahead of the order** (`WaitForTeam=1`). The game's own fault, read in its
check before going in (`4D757B0`), which every officer of a Move and Clear passes on their own.
For an order that counts three or more officers (`FSharedTeamData::NumInTeam`), of breach type
Move, with no breach item and no shield, it has a shortcut ahead of its ordinary test:

* it says yes as soon as the first and the second in line are stacked (or two firsts, one of
  each team), so the third and fourth are not waited for;
* it says no to everyone while any officer it looks at, of any order, is more than 3 m from where
  they are headed, which the first in line is once on the way in. Those still at the door are
  then held there.

The ordinary test wants everyone under the order's number, the dead and the downed aside, at the
"stacked" stage or past it, and it is what one team or one officer gets already. So for the length
of the check an order of three or more counts two, and the shortcut is not taken. "Stacked" is the
game's word for it: the officer is at the place in the stack the game gave them.

**Nobody shares a place in a stack** (`StackBehind=1`). The game's own fault. An order's data
lists whom it was given to (`StackUpSortedSwat`), and its seating of an officer (`4D72CE0`) looks
at only as many of the side's spots as that list is long. When they arrive it re-forms the stack
(`4D8B970`): every spot at the door is freed, whoever holds it, and the list alone is seated again.
An officer sent on their own has a list of one, so took the front spot from whoever had it.

An officer already stacked who is sent across is reseated while the order is still being given,
when the squad list holds only those it is for (below), so who else is at the door is asked of the
level and not of that list.

Where somebody outside an officer's order is stacked at the door, NeoAI picks the spot at that
seating instead (`core/include/neoai/stacking.h`): the front-most free one on the side asked for,
the other side when that one is full, the side with fewer on it for a plain Stack Up. The others'
claims on their spots are put back. It writes what the game's seating writes (the spot, the place
in line, the side), and the game does the walking. A breach's officers are seated by the game,
since its steps wait on whoever is first in its own order; they count as standing there.

The game also remembers an officer's spot after they leave a stack (only a reseating or another
door forgets it), so an order to one who is not stacked forgets it first.

**Move To through a doorway** (`MoveThroughDoorways=1`). A doorway, with a door or without, has
a box across it. The command menu's trace meets that box, and Move To goes half a metre short of
what was met: the near side, where the squad already stands. For Move To (not the other orders) the
trace is carried on through an open doorway to what the player sees beyond it. A shut door stops it,
as before. The game stands them within a metre of the point, so one may end up in the doorway: when
the Movement feature moves them out of it, it goes to the side the order was for, also after they
have arrived.

**Searching** (`SearchPassesOver=1`). This is the game's own fault, the same with NeoAI off. A search
(`4D8EAD0`: Search and Secure, Search Area or Room, the search after a clear) goes to the nearest
thing on the level's list of things to secure, and its next step (`4D9E590`) does something only for
a person, a loose item, a piece of evidence or a hiding place. The list holds other things as well,
reportable scene props mostly: an officer who picked one stood there for good, and the search never
ended, so no next room followed either. NeoAI takes everything else out of the search's own list.
Officers cannot report those props (the game has no search step for it): that stays yours.

**The shield and Equip.** This was NeoAI's fault. With a shield out the game leaves the rifle slung,
but the weapon remembered from `Equip...` was drawn in its place, which put the shield away. The
remembered weapon is now not drawn while a shield is in their hands.

**Your infrared laser** (`OfficerLasers=1`). This is the game's own fault. There is no order for lights
and lasers: every 1 to 5 s an officer looks at the squad leader's gun and sets their own to match
(`4B2CCA0`, from `4B2E498`). For the laser it asks each gun for one, the first (`49C89F0`), and never
looks at which kind it is. The PEQ-15 and the MAWL have two, visible first and infrared second
(`bRequireNVG`), so the leader's infrared one read as "off". The pistol's infrared pointer is a first
laser, so it lit up the visible one on an officer's PEQ-15.

NeoAI does the copying instead, as often as the game does, and holds the game's count so that the two
do not take turns (`mod/src/lights.cpp`). Each kind goes by its own (`core/include/neoai/lights.h`):
light by light, visible laser by visible, infrared by infrared. It only switches what the game has put
on the officer's gun. An officer with a visible laser alone shows none while yours is in infrared, and
a gun of yours without a light, or without any laser, leaves theirs as they are. The beam itself was
never at fault: the game shows every infrared laser, anybody's, while your night vision is on.

## Movement and civilians

The reasons and the evidence are in [design-movement-civilians.md](design-movement-civilians.md) and
[stock-ai/movement-civilians.md](stock-ai/movement-civilians.md). Rules in `core/src/movement.cpp`
and `core/src/civilian.cpp`; the game side in `mod/src/movement.cpp` and `mod/src/civilian.cpp`.
Four switches under `[Features]`, each on by default and each giving back exactly what it took:
`Movement`, `CrouchUnderFire`, `Yield`, `Civilians` (needs `Senses`). The master switch gives all of
it back. `movement.ps1` and `civilians.ps1` pass in the game.

**Speed** (`Movement`). The player's run speed, crouch and sprint factors are read from the player's
character (320, 0.5, 1.3 if absent). An AI's cap: gun up on someone, 0.75 of the run speed (240,
your jog), unless a tactics request says run; otherwise the sprint (416, which the game has for the
player too but binds to no key: their top speed is 288); asked to walk 170, to
hurry 320; a calm civilian 170; crouched, times 0.5; escorting, no slower (`[movement] escort_factor`; the game's is times 0.6). The speed multiplier of
the move style component is `base x min(1, cap / gait speed)`, `base` being what the game had set:
never a raise. No shot is taken above 260 cm/s nor for 0.25 s after (the player cannot fire while
sprinting). `movement::Force` and the stage's `pace` verb set a multiplier by hand.

**Down** (`CrouchUnderFire`). At suppression 0.45 your officers and suspects crouch and a civilian
who is standing still cowers; they are up again when suppression has stayed under 0.2 for 1.5 s,
after at least 1.5 s down. Nobody crouches at a run. **Suspects** share the officers' skeleton but
not their blueprint: theirs (`ANIMBP_AI_MoveStyle_Base_V2`) shows neither the game's `bIsCrouching`
(which only swaps in their crouched hit reactions) nor the engine's `Crouch()`, so they are put into
a crouched move style the game ships and does not use ([leaning.md](leaning.md), "Crouching").
Officers (`ANIMBP_Player_TP_V4`) show the engine's `Crouch()`, not the flag alone, so NeoAI does
both and rewrites the flag each tick. Civilians share the suspects' blueprint: they play the game's
own cower montage (`tp_civ_cower` in `AnimationDataTable`), which is stopped when they are to move
or stand. Flashed, stunned or given up: what NeoAI started is taken back and they are left alone. A
crouch or cower the game started itself is not taken over.

**Room for others** (`Yield`).
* Doorway: standing in one for 1.5 s with no gun up on anyone and no job there (breach, stack,
  open, peek), an AI steps out, to the side it was making for.
* Your way (SWAT, calm civilians): moving, or aiming through a door, with someone within 2.5 m ahead
  and 60 cm either side, they step sideways.
* Line of fire (SWAT): a line is a player's or officer's gun up or fired within a second, to the
  first wall or 15 m. An officer about to walk across one waits up to 1.5 s, then goes behind the
  shooter; one standing in it steps out.
* A wait is a multiplier of 0, a step is a move activity of NeoAI's own that the order under way
  resumes after. Nothing is cancelled. Placement keeps 90 cm from others and out of doorways.
* None of these for an officer stacking up or clearing on your order: the order says where they go.
* No step aside either for one still on the way a Move order sends them: in game the step took the
  order's place and they never arrived.

**Civilians** (`Civilians`). Each has one temperament for the level, from the archetype (non-compliant
ones are mostly defiant) and their seed: complier, freezer, hider, runner, defiant. Inputs come only
from what that civilian has seen or heard: officers in memory and whose gun is on them, a shout at
them, armed suspects they have looked at, shots as far off as hearing places them. The first rule
that applies (a state is held 3 s against a less pressing one):

| | when | they |
| --- | --- | --- |
| 1 | surrendered, arrested, escorted, hostage, down, prisoner or training | are the game's |
| 2 | shouted at, or aimed at within 8 m | **addressed**: the game's compliance; a complier, or anyone very stressed, also gives up through NeoAI's odds; no running off (a runner not aimed at, beyond 5 m, may) |
| 3 | a gunman aims at them or is within 4 m | **freeze** |
| 4 | very stressed with danger within 10 m | **freeze** |
| 5 | shots or a gunman within 10 m | cower (complier, freezer), hide near (hider), flee (runner), defiant: the game's |
| 6 | shots or a gunman farther off | flee (runner), hide (hider), alert: stop and look (freezer), cower behind something (complier) |
| 7 | police seen, no danger | **watch** them |
| 8 | 30 s of nothing | shaken (no strolling) for 60 s, then themselves |

Where a civilian is to get down, this is the cower montage above, and only while they stand still.

A refuge is a point on the navmesh, weighed one path a frame over 16 tries: hidden from where the
danger was sensed (required to hide), farther from it than here, on a way that never comes within
3 m of it, out of doorways and 90 cm from others. None found: they get down where they are. One
stopped by a shut door that is not locked opens it and goes on. While a
state holds, the game's own move actions for them are vetoed (`GateDetour`), except that
surrender and arrest never are.

## Wounds

Rules in `core/src/wounds.cpp`, the game side in `mod/src/wounds.cpp`; numbers under `[Wounds]` in
`NeoAI.ini`. They change the player's rounds as they change everyone's, and Insert gives the game's
back.

**How the game decides.** By health, and by arteries.

* Health: at or under half of full, a suspect or civilian is incapacitated; at none, dead. Full was
  380 for suspects and 200 for civilians on the missions measured. Incapacitated people did not
  bleed out in the time watched (75 s).
* Arteries: a round that passes near one in the neck, an upper arm or a thigh opens it, by a chance
  on the ammunition (1.0 for both 7.62x51 rows), and they die that many seconds later whatever
  their health, with their status unchanged until then: 8 s for an arm, 5 s for a thigh. So a shot
  that left somebody wounded or incapacitated often killed them after all.
* Each round in an arm or a leg also takes one of that limb's 4 "tickets". A limb with none left
  did not kill under rifle fire.
* A round's damage comes off its curve over range, then armour (stopped unless the round's
  penetration reaches the armour's level, which is why hollow points do poorly against it), then
  the ammunition's multiplier for the part hit (one part a hit): head 6, torso 1; arms and legs
  0.3 for AP and 0.7 for JHP with rifles and pistols, 1.0 for buckshot; hands and feet 0.1.
  Measured up close, torso: M14 160 AP and 180 JHP, M4A1 122.5 and 132.5, buckshot 40 a pellet.
  A round through a thigh or hip can strike the pelvis too, which counts as torso.

**What NeoAI changes** (`Wounds`), for suspects and civilians; officers and the player are left
alone:

* The third AP round to hit somebody (`ApRoundsToKill`) kills at once, wherever it strikes, whether
  they stand, lie incapacitated or are cuffed. Rounds are counted over the whole mission; one that
  passes through two parts counts once, and one armour stops (the game lets 5 points or less of it
  through) not at all. Without it an assault rifle needs more than a burst: three M4A1 AP rounds in
  the torso take 367 of a suspect's 380.
* The two before it are the game's own in the torso, head and neck.
* In an arm, leg, hand or foot they are likelier to incapacitate than to kill, and neither is sure.
  A first one puts them down with a chance of `ApFirstLimbDown` (0.3), a second with
  `ApSecondLimbDown` (0.75); one that would have killed leaves them incapacitated instead with a
  chance of `ApLimbSurvives` (0.75); and it keeps only `ApArteryShare` (0.2) of the game's chance
  of an artery. Put down, they have `SparedHealth` of full left.
* A JHP round in the torso that would leave them with `HollowPointKillShare` of full or less kills.
* The third JHP round to get through to flesh kills too (`HollowPointRoundsToKill`), wherever it
  strikes, and AP and JHP rounds count together: JHP is never the harder of the two to kill with.
* Buckshot, slugs, blasts and everything else are the game's. Whom the blast of a C2 charge reaches is another matter:
  [design-doors.md](design-doors.md), "Charges".

The chances of putting down and surviving are for those the game can leave incapacitated.

**Battle rifles** (`BattleRifleLimbs`: 7.62x51 rifles the game files as assault rifles): arms and
legs take the whole round, as buckshot's do, hands and feet a fifth (the game's 0.1 is one pellet's
share; a load lands several). This goes for whoever fires one, at whomever.

**Arrest** (`IncapArrest`). The player's zipcuffs on a body on the floor earn no "Arrest" score, and
the mission's counts have the incapacitated as killed, restrained or not. NeoAI gives the score once
they are restrained (`ArrestNeedsCuffs=0`: as soon as they are down) and moves them from killed to
arrested in the counts; killed afterwards, it is taken back. Somebody the mission starts with tied
up keeps the arrest the game gave them, and gets no other. Penalties for unjustified force are the
game's.

## Ways found: gates and closed doors

`mod/src/routes.cpp`. Two faults seen together at the blue shutter of Greased Palms, where an
officer sent to cuff somebody just behind it walked up to the outside and stayed there.

- The game's breakable gates stop a body but do not affect its navmesh, so the way found ran
  straight through them (stock officers do the same). At the start of a level their blocking
  parts are made to affect navigation; the navmesh is fully dynamic and rebuilds round them.
  A gate that is broken loses its collision and with it its place in the map. The master
  switch takes them out again.
- The officers' route rules (`NavQuery_Swat*`) rule out every closed door. With the gate
  shut in the map, the way left to that civilian was 274 m round the building, past a single
  door beside them. So an officer on a restrain job is given the civilians' route rules, which
  take closed doors but no locked or trapped one, when their own way is missing or more than
  twice that plus 10 m. They open the door as they come to it. Other jobs keep the game's rules.

## Defaults
`mod/NeoAI.ini` as shipped is the list, with what each value does. A test holds it to the built-in
defaults.
