# Design: movement and civilian routines

Research and evidence: [stock-ai/movement-civilians.md](stock-ai/movement-civilians.md). Built as
below and summarised in [design.md](design.md), "Movement and civilians"; `movement.ps1` and
`civilians.ps1` pass in the game. A civilian's walk needs the move asked for beside the move
activity, which alone does not set them walking, and the cower pose has to be left first. The
differences: a step aside is a move activity of NeoAI's own (nothing of the game's push
activity is finished or reused); a civilian refuge is weighed over `refuge_tries` paths, one a frame;
**only civilians cower**, and suspects did not crouch at first (section 2).

## What is wrong, and what the user will see instead

| Stock | After |
| --- | --- |
| Any move over 3.5 m becomes a jog: suspects 300 cm/s with rifles, civilians 400, sprint 500. The player jogs at 240, 288 at low ready; the sprint of 416 is bound to no key | Nobody outruns what the player can do. With a gun up and a target, AI move at walking pace; they run only to get somewhere, and do not shoot while running |
| A crouched AI moves as fast as a standing one | Crouched is half speed, as for the player |
| Rounds hitting around an AI do not make it get down | Under fire they duck, stay low for a while, and move low |
| AI step aside only once the player is already bumping into them; they stop in doorways; SWAT walk across your muzzle | SWAT clear your path before you reach them, nobody loiters in a doorway, and a SWAT member waits or goes behind rather than crossing a line of fire |
| Civilians: one trigger for running or hiding (heard something violent), no freezing, a hiding spot counts as near through a wall, all of a kind alike | Civilians differ. Some freeze and cower, some run, some hide, some do as told at once, a few argue. They run from where they heard or saw the danger, not past it |

Left alone because they are not faults: turning (about 0.5 s for 90 degrees), how stack-ups and door
orders move, stock surrender, restraint and escort.

No weapon or armour weight is invented. In this game weight changes nobody's speed, the player's
included, so it changes no AI's.

## Rules

All numbers are defaults in `NeoAI.ini` (`[Movement]`, `[Civilians]`), except the yardstick speeds,
which are read from the player's character where a property exists (`RunSpeed`,
`SpeedModifier_Crouch`, `SpeedModifier_SprintMax`) with these as fall-backs.

### 1. Speed (all AI)

Cap = the fastest the player could go doing the same thing:

| Situation | cm/s |
| --- | --- |
| weapon up with a target (engaged, or aiming) | 240 |
| crouched | x0.5 |
| otherwise | 416 |
| civilian, calm | 170 |
| civilian, hurrying / running | 320 / 416 |
| escorting somebody | x1 since 2026-12-31 (x0.6 before; [design-vip.md](design-vip.md)) |

`multiplier = base x min(1, cap / gait speed)`, where `base` is what the game had set (armour,
compliance). Never raise a speed. Compliant, arrested, escorted and injured-style characters are left
alone.

**Running and shooting**: a shot is held while the shooter moves faster than 260 cm/s, and for 0.25 s
after (the gun has to come back up). The player cannot fire while sprinting at all. Joins the
existing `TryFireWeapon` fire discipline.

### 2. Getting down (officers and civilians)

Found in game: suspects and civilians use an animation blueprint with no crouch state, so neither
the game's crouch flag nor the engine's `Crouch()` shows on them. Officers crouch (`Crouch()`), a
civilian standing still plays the game's cower montage (`tp_civ_cower`). Suspects have since been
put into a crouched move style the game ships and does not use ([leaning.md](leaning.md)).
The rule for when:

- Crouch when suppression reaches 0.45 (rounds passing within 2.5 m, the player's too, which the mod
  already counts in `fire.cpp`); stand again when it has been under 0.2 for 1.5 s. Never toggle faster than that.
- A flashed, stunned or compliant character is left to the game's animations.
- It applies while holding a cover spot too.

### 3. Room for others

- **Doorway**: standing (under 20 cm/s) within a door opening for 1.5 s, and not acting on that door
  (breach, stack, open, peek order): step out, to the side nearer to where they were going. A Hold
  given while they stood there moves with them, or it would walk them straight back. An
  officer sent beyond the door who has stopped at its frame, short of getting through, counts as in
  it: the next one cannot get by them. (The game's own make-way task does that to them, and ends
  their Move with it.)
- **A walk that stopped** (SWAT): a team Move that still stands, with nobody walking it, short of its
  end for 3 s: asked for again. The game drops the walk when two officers run into each other. Its
  own make-way (a short `MoveToActivity` that no order asked for, with the team Move queued behind
  it or already gone) can end the whole order short of a door: an officer it moved aside, left with
  no order, is walked on to where they were sent (four times an order at most). Any order given to them
  forgets where they were sent before.
- **No place given** (SWAT): the game's team Move sometimes finds one officer no place at the point
  (their order carries 0,0,0, mostly when two are overlapping). Still so after 6 s, they walk up to
  the point the order was given at, once.
- **Player's way** (SWAT; calm civilians too): the player is moving, or aiming through a doorway, and
  somebody is within 250 cm ahead in a corridor 60 cm each side of the player's heading: step
  sideways; where there is no room, keep going ahead until there is.
- **Line of fire** (SWAT): a shooting line is from a player or SWAT member who is aiming, or fired in
  the last second, to what they aim at (or 15 m). A moving SWAT member whose next 150 cm crosses one
  (within 45 cm) waits, at most 1.5 s, then goes behind the shooter. One standing in it steps out.
- Spots NeoAI chooses itself keep 90 cm from others and never lie in a doorway.
- Suspects give way to nobody hostile to them; nobody compliant or down is moved.

A wait is a speed multiplier of 0 and a step is a short move activity over the one under way, so an
order in progress resumes by itself. Neither cancels anything.

### 4. Civilians

**Temperament**, fixed per civilian, drawn from the archetype's weights and the character's seed:

| Temperament | Common | Hostile |
| --- | --- | --- |
| Complier: does as told, stays put, faces the danger | 35 | 10 |
| Freezer: stops, cowers | 25 | 10 |
| Hider: gets out of sight and stays | 20 | 15 |
| Runner: leaves, away from the danger | 15 | 10 |
| Defiant: argues, stays on their feet, may strike | 5 | 55 |

**Inputs**, only from what that civilian has sensed (NeoAI's memory), plus their own state: police
and gunmen seen or heard (how long ago, how far, aiming at them or not); gunfire (age, distance, how
much); a shout at them; stress; health; whether any refuge exists.

**Decision**, first that applies (a state is held at least 3 s):

1. Surrendered, arrested, escorted, held hostage, down, playing dead, or a prisoner or training
   archetype: **stock, untouched**.
   - Breathing tear gas for longer than they stand it, whatever else goes on: **Flee**, out of it (rule 10
     in the code; see "Out of the gas" below). Only a gunman's gun on them comes before it.
2. Police shouted at them in the last 6 s, or aim at them within 8 m: **Addressed**. They stop, turn to
   the officer and make up their mind ([design-surrender.md](design-surrender.md), section 9); stock
   non-compliance stays open, stock surrender does not. Running off is vetoed (except a Runner, not
   aimed at, more than 5 m away).
3. A gunman aims at them or is within 4 m: **Freeze** (stock surrender-to-suspects where the
   archetype has it).
4. Stress above 0.85 with danger near: **Freeze**, whatever the temperament.
5. Gunfire or a gunman within 10 m: Freezer and Complier **Cower** where they are; Hider **Hide** if a
   refuge is within 6 m of walking, else cower; Runner **Flee**; Defiant stock.
6. Gunfire or a gunman farther off: Runner **Flee**; Hider **Hide**; Freezer **Alert** (stop, look);
   Complier **Cower** behind something.
7. Police seen, no danger: stay, face them.
8. Nothing for 30 s: **Shaken** (stays or walks; no carefree roaming for 60 s more), then stock.

**A refuge** is a navmesh point 6 to 25 m of walking away that: is farther from the danger than here;
is reached by a path that keeps `refuge_keep_off_cm` (5 m) from the danger, or, starting nearer than
that, comes no more than 1 m nearer, and never within 3 m; cannot be seen from where the danger was
(preferred, required for Hide); is 90 cm from others and not in a doorway. "The danger" is where
they last sensed it, not where it is. `refuge_tries` spots are weighed, one a frame, and three times
as many while none will do. No refuge: cower.

The way may go towards the danger because the way out of a room often starts that way. The rule used
to allow no more than 1 m of that however far off the danger was, which left nowhere to go from a
room on the Valley's upper floor (of 150 spots: 0 or 1 to run to). A way that goes towards the danger
still scores lower than one that does not.

**Out of the gas** (2026-12-31; *"Civilians don't flee gas;" "Add this in."*). The game's own civilians stay in tear
gas, suspects run from it. NeoAI's go once they have breathed it for 0.5 to 2 s (`gas_seconds`, drawn each time), all
temperaments alike, by the game's own count, so that one with a mask or an immunity stays. Where to: any place on foot
that lies 2 m clear of the cloud (`gas_clear_cm`), the one with the least gas on the way, then the shortest walk. The way
may lead through the gas, as the only door may be on the far side. It is sought anew if the gas gets there too. They run,
at what the stun leaves them of it. With nowhere to go they get no further than where they are.

The officers' yells reach them meanwhile, and they may give up on the way, if they are looking at one. If they will not,
they do nothing else about it until they are out. Then the officer has their attention as ever, and having been gassed
still counts towards giving up ([design-surrender.md](design-surrender.md)).

The walk has no activity of the game's around it, as others have: each breath of gas ends that, and the walk with it.
They are told to go on whenever it has stopped them.

A door opened on the way can take the move off them. They are told to walk on each time they have
got somewhere, and once from any one place before the spot is given up.

**Given up** (your orders: "Move To Exit", "Move To", "Stop", "Turn Around"):

- NeoAI's surrender is the game's `Surrender()` called from outside its decision system. Whatever of
  that system held them just then (their hesitation at your shout, usually) was never ended: walk
  speed 0, and no order moved them, with NeoAI on or off. So once their hands are up, the game's
  actions that set a gait are asked to give way.
- From then on they are yours. The game stops counting them as surrendered once they are on an
  order; NeoAI does not, and its civilian states, movement (stepping aside, crouching, speed) and
  peeking leave them alone for the rest of the mission.
- The game itself, with NeoAI or without: an order given while their hands are still going up is
  ignored; an officer may restrain them before you can order them; and one on their way stands
  still while you are far from them (the game puts them to sleep), then walks on as you come near.

**Carrying it out** (NeoAI decides, the game animates):

- *Flee / Hide*: veto the stock Flee, Hide, Hard Cover and Hesitate actions in `GateDetour`, then move
  with `MoveToLocation` to the refuge at a capped speed; crouch at the end of a Hide.
- *Freeze / Cower*: veto the movement actions, speed 0, `StopMovement`, crouch.
- *Addressed, stock*: no veto but the movement ones; the yell path is the game's.
- Hide and watch (a peek from the refuge) is `placement`'s existing civilian `lookOnly`.
- Differences the user will hear: the existing screams; stock barks follow the stock actions.

## Core (unit-tested, no game types)

`core/include/neoai/movement.h`, `core/src/movement.cpp`:

- `SpeedCap(situation)`, `SpeedMultiplier(base, cap, gaitSpeed)`
- `MayFireAtSpeed(speed, secondsSinceRunning)`
- `CrouchUnderFire(suppression, crouched, secondsHeld, secondsLow)`
- geometry: `InDoorway`, `AheadInCorridor`, `CrossesLine` (segment against a shooting line),
  `SidestepCandidates`

`core/include/neoai/civilian.h`, `core/src/civilian.cpp`:

- `PickTemperament(weights, seed)`
- `DecideCivilian(inputs, state, secondsInState)`
- `RefugeScore(candidate, danger)` (negative: not allowed)
- `WayOutScore(candidate, cloud)`, the same for gas, with `InGas` and `ThroughGas`

Tests (`tests/test_movement.cpp`, `tests/test_civilian.cpp`): the caps never exceed the player's table
and never raise a speed; hysteresis does not flap on a noisy input; each geometry case at and beyond
its edge; rule order (compliance beats everything but one who has been told, will not, and bolts:
[design-surrender.md](design-surrender.md), section 9); same seed gives the same temperament; a refuge behind the danger or past it is refused; no
input of `DecideCivilian` carries a position that was not sensed.

## Files to change

| File | Change |
| --- | --- |
| `core/.../movement.h/.cpp`, `civilian.h/.cpp`, `tests/*` | new |
| `mod/src/movement.cpp/.h` | new: speed multiplier and its restore, crouch, doorway, yield, line of fire |
| `mod/src/civilian.cpp/.h` | new: inputs from `Agent` memory, state, refuge search (one path query a frame), moves |
| `mod/src/natives.cpp` | `GateDetour` also asks `civilian` before letting a movement action open |
| `mod/src/director.cpp`, `agents.h` | call both; civilian state and movement bookkeeping on `Agent` |
| `mod/src/mind.cpp` | civilian surrender through `neoai::SurrenderChance` |
| `mod/src/placement.cpp` (another agent's) | one test in `Able()`: skip civilians whose state is not Hide or watching |
| `mod/src/config.*`, `overlay.cpp`, `mod/CMakeLists.txt` | `[Features] Movement, Yield, CrouchUnderFire, Civilians`; labels (pace, civilian state and temperament) |
| `mod/src/stage.cpp` | verbs `pace`, `set crouch=`, `civ` (report); `walk` keeps a held crouch |
| `scripts/tests/movement.ps1`, `civilians.ps1` | new |
| `docs/design.md`, `TESTING.md`, `stock-ai/weapon-handling.md` | record; correct the "no reader of `MovementSpeedMultiplier`" statement |

F7 and each feature switch must give back exactly what was taken: the previous multipliers, the
crouch flag NeoAI set (only that), no vetoes.

## Scripted checks

`movement.ps1`:

1. A suspect walks 15 m with no target: speed never above 416; with a target: never above 240.
2. A calm civilian ordered to walk: never above 170. Master off: stock speeds return.
3. `set suppression=0.8`: an officer is lower within 0.5 s and no faster than a crouch, standing again
   1.5 s after; a civilian cowers; a suspect is not marked as down.
4. SWAT standing in a doorway: out of it within 3 s; while breaching it: stays.
5. Player strafes or walks at a SWAT member in the arena: they are gone from the path before contact.
6. SWAT ordered across the aiming player's line: does not enter the 45 cm band while the player aims.
7. A compliant character is never moved, crouched or slowed by any of the above.
8. No AI shot in the shot log with shooter speed above 260.

`civilians.ps1`:

1. Each temperament (forced by a staging option): gunshot 15 m off behind a wall; check state, that a
   flee ends farther from the noise than it began and never passes within 3 m of it.
2. Gunshot at 5 m: Freezer's position unchanged and cowering; Runner moving.
3. Gunman 3 m ahead aiming: no movement.
4. A civilian who has sensed nothing, with a suspect behind a wall: stays calm (no omniscience).
5. Player yells at each temperament in turn, repeatedly: all but Defiant surrender; then restrain and
   escort work as before.
6. `Civilians=0`: behaviour as stock (the veto trace is silent).

## Order of work

1. Staging verbs, then probes 1 to 8 of the research note. Probes 2, 3, 5 and 8 can change the design:
   settle them before writing rules.
2. Core movement and tests.
3. Speed caps and fire-on-the-move; `movement.ps1` 1, 2, 8.
4. Crouch under fire; check 3.
5. Doorways, yielding, line of fire; checks 4 to 7.
6. Core civilian and tests.
7. Civilian module, veto, surrender, the placement line; `civilians.ps1`.
8. Docs.

Steps 2 to 5 and 6 to 7 are independent once step 1 is done.

## Risks

- **The game overrides the multiplier** (compliant activity, armour at spawn). Rewrite on change only,
  keep the game's value as `base`, leave compliant characters alone.
- **Feet slide** at low multipliers. If probe 3 shows it, switch style or gait
  (`SetMovementGaitByName walk`) for the large reductions and keep the multiplier for small ones.
- **No crouch animation** for suspects or civilians (settled: see section 2). Giving suspects one
  would take a new animation blueprint or montage, which a code mod does not add.
- **A stock activity re-issues its move** after `StopMovement`. The speed multiplier of 0 holds
  regardless; vetoing the action is what stops the source.
- **Mission logic**: hostages, VIPs and scripted civilians moved away from where an objective expects
  them. Rule 1's list, plus any character in a scripted activity; check the hostage and VIP missions.
- **Cost**: refuge path queries. One a frame, cached until the danger moves 3 m.
- **SWAT AI and the player's orders** get in each other's way if yielding is eager. Separate switch,
  and only waits and single steps.
- Merge: `director`, `natives`, `config`, `stage` and `CMakeLists` are edited by others too; start
  after their work is in.

## Where this touches other work

- **Suspect tactics** (`design-tactics.md`, which hands this design `{goal, posture, urgency}`):
  tactics moves the suspect with its own activities; `movement` takes
  `Want(agent, urgency, posture)` and applies it until the move ends. Urgency `walk` = stock walking
  gait, `hurry` = stock jog capped at 320, `run` = `SetMovementGaitByName("sprint", true)`, refreshed
  inside its 1 s hold, capped at 416. No request: the rules above. Door actions must be declared to
  the doorway rule. Civilian moves use its `mod/src/activities` if that is merged, else
  `MoveToLocation`. Suspects scaring or ordering civilians would be a new input to `DecideCivilian`.
- **Search, targets, placement**: civilian movement moves from `placement` to the civilian module
  (placement keeps the peek). The doorway test and the 90 cm spacing are worth sharing with
  `placement`'s `Claimed`.
- **SWAT order menus**: orders are untouched; yielding and waiting never cancel one. SWAT commands on
  civilians (restrain, move and clear) need no change.

## Open

- Should SWAT also be held to walking pace while following the player, so they stay behind? Stock jog
  (300) is faster than the player's jog (240, 288 at low ready; the sprint is bound to no key).
- Temperament weights and the 0.85 / 0.6 stress thresholds are guesses until played.
