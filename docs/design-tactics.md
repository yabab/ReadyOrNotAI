# Suspect tactics, throwables and fire through cover

Implementation design for the "Added 2026-12-24" requests in `docs/PLAN.md`. Stock facts, offsets
and probes (**P1**..**P8**) are in `docs/stock-ai/tactics.md`. All numbers below are first values,
to be kept in the ini and tuned by play.

Not here: speed, posture, crowding in doorways and civilians (`docs/design-movement-civilians.md`),
SWAT orders, and any sharing of knowledge between AI.

## 0. Rules

* **Own senses only.** Every position a decision uses comes from that AI's `neoai::Memory`
  (believed location, uncertainty, age) or from what it can see now. Never `target->location`.
* **Stock first.** NeoAI takes a suspect over only when it has a specific move; "Stock" is a normal
  answer. A surrendered, compliant, stunned, hostage-taking or playing-dead suspect is left alone.
* **Core decides, mod acts.** Inputs are plain structs, randomness is a seed, so every rule has a
  unit test.
* Switches: `[Features] CoverFire`, `Tactics`, `Throwables`. Off = stock behaviour.

## 1. Experience

`neoai::Skill`, from `[Skills]` as today (MLO `Suspect_Tactical` = Professional).

| | Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|---|
| base drive | 0.35 | 0.40 | 0.50 | 0.55 | 0.60 |
| personality jitter (+/-) | 0.25 | 0.20 | 0.12 | 0.08 | 0.05 |
| oldest contact acted on, s | 3 | 6 | 12 | 20 | 20 |
| commit to a choice, s | 3 | 4 | 6 | 8 | 8 |
| flanks | no | no | yes | yes | yes |
| moves with others | no | no | yes | yes | yes |
| door | kick | kick or open | open, kick, flash | flash, peek, open | as Pro |
| fire through cover, s after losing sight | 1 (panic) | 1.5 | 3 | 4 | 4 |
| reads cover material | no | no | yes | yes | yes |
| checks friends before a throw | no | no | yes | yes | yes |

## 2. Fire through cover

### Model (`core/src/penetration.cpp`)
As the game computes it (`tactics.md` 5):
```
for each solid on the line:  stopped if not penetrable, or ammoLevel < armourLevel
                             depth += 0.5 (densityIn + densityOut) x thicknessCm
capacity = max(0.1 x ammoPenetrationDistance, 1)
f        = clamp(capacity - depth, 0, capacity) / capacity;  f < 0.1 -> 0
damage   = (suspect shooter and f <= 0.9 ? min(D, 5) : D) x f
```

### When (`DecideCoverFire`)
A suspect with a loaded firearm, a hostile contact, **not** visible now, and:
* seen within the table's window (all skills); or
* (Trained+) heard within it by a sound that is **placed** (`design.md`, Hearing: plain, through one wall at
  most, no floor), with `uncertaintyRadius <= 150 cm`.

A sound may since have moved the believed place from where they were seen (`Contact::byEar`). They follow it
only if it is placed, on their own storey and within 225 cm (`follow_uncertainty_cm`). Otherwise the sound is
left out of it and the shot goes where they last had them in view, while that is within the window
(`WhereToFire`): somebody who has just stepped behind a wall is shot at there, whatever is heard upstairs.
A kicked door, a blast or gunfire with a wall in between is never placed, so it never draws fire. As the
shooter may have moved, what is between them and the aim point is counted before firing: a floor or a
ceiling, or more than one wall for a sound or in a panic, and they hold (`MayFireThroughWalls`). It is counted again
every 0.25 s until the string is over (`CheckCoverFire`): on Overdrive a burst decided on at a fresh sighting left
the gun two seconds later, through three walls.

The aim point is that place, moved by a seeded offset inside the uncertainty disc, one per string, at chest
height (`CoverAimHeight`): 20 cm above the middle of whoever was seen, and for a sound 115 cm above the
floor there. The game reports steps 33 cm above somebody's middle, shots 55, and a kick at the middle of
whoever kicks, to which 90 cm were added as if it were the door's foot: rounds at a kicked door went 2 m high.
The mod measures the cover from muzzle to that point.

* **The cover probe ignores every character and what they carry.** A trace that hits the real
  target would tell the shooter someone is there.
* Depth 0 and not visible: the believed spot is in the open and empty: no shot.
* A sensed friend or civilian within 1 m plus the spread of the line: Trained+ hold.
* Untrained and Amateur do not read materials: they decide as if `f = 1` (and waste rounds on
  concrete). Untrained fire this way only with stress above 0.6, up to 8 rounds.
* Trained+ compute `chance` (below) and `e = chance x damage / D`. `e >= 0.02`: **Kill** string of
  up to 3 rounds. Otherwise, contact at most 2 s old, `f > 0`, two or more magazines:
  **Suppress**, one string per 4 s. They keep 40 % of the magazine back.

`chance` reuses the aim model: a new `ShooterState::extraErrorDegrees = atan(R / (2 x distance))`
(R = uncertainty radius), added in quadrature, against a standing silhouette.

Most cover-heavy shots end as suppression, since the game caps a suspect at 4.5 damage a round
once cover takes more than 10 % of the capacity. Thin walls and doors are lethal.

### Execution
1. `UBaseCombatActivity::ScriptedFireAtLocation(point, rounds x cycle, true, 1.0, false)`; real
   ammunition.
2. `natives.cpp`, `AimDetour` and `TryFireDetour`, new branch while `agent.blind` is active,
   whatever target the game passes (normally none): write the trace (believed point plus sampled
   spread) as for aimed shots, count the round. Today both leave a call with no target alone.
3. `StopScriptedFire` when the string ends, the target shows, or a friend is sensed in the way.
   A string that ends before its first round is counted with the reason in the 30 s log line
   (`through cover ... never fired (running 2, they show 1)`).
4. If **P7** shows no round is fired: call `TryFireWeapon(activity, nullptr, false)` once per round
   from `DueRounds` after step 1.

Two of the game's own actions fire at a place, and are only allowed when (`unseen::Allows`, in the gate hook):
* "Fire At Kicked Door" (`AIAction_FireAtDoor`): that kick was heard as placed, no longer than
  `kicked_door_seconds` (4) ago. So it is the door of the room they are in, or one they have before them. The
  game remembers the door for much longer, perhaps for good, and any gunfire near by could set it off again
  later. Only the noise the door itself makes counts, as for the game: whoever kicks makes others.
* "Suppressing Fire" (`AIAction_FireAtLastSeenPos`): the place where their enemy was last in the open is in
  view now.

Every shot at something out of view, NeoAI's or the game's, gets one line in the log for the string (`out of
view:`, `unseen::Fired`), when its first round leaves the gun: who, how far off and how high, which storey, what
is between, which rule it was, what set it off and how long ago. What there is of them:

| Path | Set off by | Reach before | Now |
|---|---|---|---|
| cover fire, somebody seen | losing sight of them, within `window` | where they were seen, or where any sound within 225 cm then put them: a kick 12.5 m off through any walls | where they were seen, or a sound that is placed: steps and voices 7.5 m in the open and 3.7 through one wall, a door 10 and 5, a kick only with no wall between |
| cover fire, somebody only heard (Trained+) | a door: nothing else is sure enough | a kick 5 m off through any walls | a door 5 m off, 2.5 through one wall; a kick 5 m, no wall |
| drugged, at the way in | hearing a jog at low ready (`[brace]`) | 12 m, 6 through a wall; at whichever opening they would come by | the same, if that opening leads straight to where the steps are |
| drugged, at the way in | a door broken in | any door within 6 m as the crow flies, on any storey, heard or not; at whichever opening leads there | the door of their own room, heard with no wall between |
| a launcher | a contact, and a clear arc to the place | as now | unchanged: nothing is in between |
| the game's "Fire At Kicked Door" | a kick it heard, then any aggressive noise within 15 m | a door in view, however long ago | heard as placed, 4 s |
| the game's "Suppressing Fire" | an enemy lately seen | the place they were in the open, in view or not | in view |
| the game's trigger at whom it tracks | an enemy in view up to 0.5 s ago | held by `FireDiscipline` when nothing of them shows | unchanged |
| random fire, the game's or NeoAI's | nothing at all | - | by level (14); named in the log for what it is |
| Gerard's scripted fire out of the house (Ridgeline); a hostage put to death | the level's script; the game's action | - | unchanged |

Random fire is no answer to anything, and has a section of its own (14).

### When it is weighed
Every half second while the contact is fresh, wherever they are. Somebody who has just lost their
enemy is nearly always on their way somewhere, so one who walks, or waits at a door, may stop for
it: `break_off` by skill (0.2 to 0.65), drawn once for each time they lose someone, half that when
giving ground. The walk is dropped, the gun comes round, and after the string the way is worked out
anew. One at work on a door (peeking, opening, kicking) sees that through first.

### Officers (`[Officers] CoverFire`)
The same decision with `officer` set, by `OfficerCoverFire`, from where they stand: their feet are
the orders'. Only Trained+; only at a suspect they saw themselves, no longer ago than `window`, and
were allowed to shoot at that moment (`MayFireThrough`); never where the score forbids it or the
suspect has given up; only a string worth a hit, never to keep heads down. `officer_margin_cm` from
the line to every officer, civilian and the player, by where they really are: that can only hold
a round back. Nobody behind the muzzle counts, or a squad abreast would never fire; the margin
grows to its full width over the first two metres.

## 3. Posture: hide, hold, advance, flank, fall back

Run `DecidePosture` per suspect about twice a second, spread over frames.

```
drive = base + jitter(seed) + 0.3 (morale - 0.5) - 0.3 stress - 0.4 suppression
        - 0.5 (1 - health) + 0.08 min(friendsSeen, 3)
        - 0.15 max(0, threats - 1 - friendsSeen)
        - (ammoFraction < 0.25 ? 0.25 : 0) - (no firearm and target over 4 m ? 0.4 : 0)
```
`threats` = hostile contacts no older than 10 s; `friendsSeen` = armed friends seen in 10 s.

| Condition, in order | Result |
|---|---|
| no hostile contact, or older than the table's age | Trained+ with a buddy: **Follow**; else **Stock** |
| drive >= 0.55 | **Flank** if allowed, a second door leads to the enemy's room at no more than 2 x the direct path, and (suppression > 0.3, or an enemy was last seen facing the direct door, or seeded 30 %); else **Advance** |
| drive >= 0.30 | Trained+: buddy -> **Follow**, else **Hold**; others **Stock** |
| lower | **FallBack** if a room farther from the enemy exists, else **Stock** |

A choice stands for the commit time. It is dropped at once by: an enemy newly seen within 5 m, a
hit, a flash or sting, the destination proving unreachable, surrender. Hit through cover with no
enemy in view (Trained+): replan and leave that spot.

"Advance on SWAT instead of hiding" is drive against the thresholds: confident, fresh and
numerous suspects come out; hurt, shaken or outnumbered ones stay with the stock hide and cover
actions or back off.

### Destinations (`mod/src/rooms.cpp`)
Once per level, from `UThreatAwarenessSubsystem.AllThreatActors`: rooms (`OwningRoom`) with their
points, joined by doors (`UniqueExits`). Agent room = nearest point; enemy room = nearest point
to the **believed** location.

* Advance: the room's points on the way; the last leg stops at the door into the enemy room, where
  entry rules (section 5) take over; same room: a point 3 to 6 m short of the believed spot, then
  placement.
* Flank: as Advance, through the other door.
* FallBack: the reachable room with most doors between it and the enemy, fewest exits preferred.
* Hold: stay; face the door the enemy would come through. Placement does the rest.
* No room data (outdoors): straight nav points along the line to the believed spot.

### Execution
`UActivityManager::CreateActivity(UMoveToActivity)`, `SetLocation`, `GiveActivityTo(.., true,
false)`; finish it on arrival, interrupt or surrender, and keep a pointer plus object index to
know it is still ours. While it moves, placement is idle for that agent; on arrival placement
resumes. The movement design chooses gait and stance; hand it `{goal, posture, urgency}`, and use
its movement request instead of `UMoveToActivity` if it defines one.

The stock moves that borrow a squadmate's knowledge (`AdvanceToEnemyPosition`,
`KickDoorToTarget`): when `Tactics` is on and the suspect has no contact of its own, finish them
(`FinishCombatMove(false)` / `FinishActivity`).

## 4. Grouping

Trained+ only; **no sharing is needed**, because following uses nothing but the sight of a friend.

* Buddy: an armed, active friendly suspect seen within 10 s and 15 m. Of two, the lower actor id
  leads and the higher follows, so two never chase each other. A leader takes two followers (a
  follower counts the friends it sees within 3 m of the leader).
* Follow: a point 1.5 m behind the leader as last seen, offset left or right by follower number;
  updated only while the leader is seen or from where it was last seen.
* Ends: leader down, not seen for 10 s, or own contact calls for something else (own drive).
* Untrained and Amateur never follow: they fight alone.

The follower does not know why the leader moves. That is the intended limit. Stock Rally and
Regroup do share; they are left alone.

## 5. Doors and entry

`DecideEntry`, when the chosen path goes through a closed door (`DoesPathGoThroughDoor`):

| Condition, in order | Choice |
|---|---|
| has a grenade, throw rules (section 6) pass for a point behind the door | **FlashThenEnter** |
| locked: drive >= 0.5 | **Shoot** the lock or **Kick**, else **Hold** at the door (section 13) |
| Untrained/Amateur, drive >= 0.6, may kick | **Kick** |
| Professional+, contact older than 5 s | **Peek**, then open |
| otherwise | **Open** (stock path following) |

* A Peek or an Open is a push away from them or, by a chance that goes by skill, a pull towards
  them. A door somebody holds shut is pulled or kicked. Both are in
  [design-doors.md](design-doors.md), "AI".
* A door with a trap of their own side's on it is gone round, left, or rid of the trap first
  (`TrapToll`, [design-doors.md](design-doors.md), "Their own traps"). This comes before the table.
* A breaching tool or launcher, if carried (none in the game's data), ranks before Kick.
* Entry follows the kick or the bang at once (within 0.3 s of detonation): the surprise is spent
  after a few seconds, for them as for the player.
* Kick: `UKickDoorActivity` with `Door`, `CommandLocation` (door mid + 1 m on own side). Flash:
  open the door, throw from where they stand, then walk in after the bang. (The game's
  `UThrowGrenadeThroughDoorActivity` takes a suspect but never lets go.)
* Two or more together: the one first at the door does the entry, others that see it wait 2 m
  back and go in on the bang or the open door.
* The stock squad breach stays for squads that have it (it picks its grenade use from a true SWAT
  position; with `Tactics` on, set `SetUseGrenade(false)` unless the leader has a contact behind
  that door).

## 6. Throwables and launchers

Any suspect with one in inventory (`GetInventoryItemsOfType`). In the stock data that is the two
Tower MLO rows with three flashbangs; nobody else, and no launchers.

`DecideThrow`, on each posture tick:
* requires: not thrown in 8 s; hostile contact aged at most 2 / 4 / 8 / 8 / 8 s by skill;
  uncertainty at most 2.5 m (5 m ahead of going through a door: a flash fills the room); distance
  to the point 6 to 20 m (Untrained from 3 m); arc clear.
* reason needed: the enemy is out of sight, or two contacts within 5 m of each other, or own ammo
  under 25 % (Untrained may also throw at someone in view).
* Trained+: no friend or civilian sensed within 5 m of the point.
* seeded chance per evaluation: 0.25 / 0.35 / 0.6 / 0.8 / 0.8.
* point = believed floor position plus a seeded scatter of half the uncertainty.

Execution: `EquipItemOfClass` -> wait for the equip to end -> write `PendingThrownItem` ->
`PlayMontageFromTableWithFocalPoint("tp_throw_grenade", point)`; the anim notify releases it.
Verify the item left within 2 s, else clear the pending item and re-equip the gun. Arc clear:
three segments, hand -> apex -> point, traced by the mod. There is no direct throw to fall back
on: `ABaseGrenade::Throw` sends the grenade but never starts its fuse (**P5**), so without the
montage nothing is thrown.

The game freezes the skeleton of a character nobody is drawing, and the notify then never comes:
for as long as a throw or a string through cover lasts, the character is kept posed (`pose.h`,
shared with leaning). So is a suspect lying in ambush within 20 m of the player, who would
otherwise be seen raising the gun only once the door is open.

Launchers: same decision with range 8 to 40 m and a straighter arc; equip, one `TryFireWeapon` at
the point (**P8**). Never put a launcher through the ballistic aim model. Build only if a carrier
appears.

## 7. The rest of the package

In this design: reading cover, leaving a spot that is shot through, falling back when hurt,
holding a door, flashing and entering together.

Cheap additions, in order of worth: (1) lock the door behind when falling back (`LockDoor`,
Trained+); (2) give `AvoidDanger`-style stepping out of a grenade's way to all Trained+ (today only
`Suspect_Tactical`); (3) reload only out of the last known enemy's sight; (4) choose cover whose
material stops rifle rounds (Professional+, one probe per candidate in placement).

## 8. Code

### Core
`core/include/neoai/tactics.h`, `core/src/tactics.cpp`, `core/src/penetration.cpp`:
```cpp
struct Solid { float thicknessCm, densityIn, densityOut; int armourLevel; bool penetrable; };
struct CoverPath { float depth = 0; bool stopped = false; };
CoverPath MeasureCover(const Solid*, int count, int ammoLevel);
float CoverFactor(float ammoPenetrationDistance, const CoverPath&);
float CoverDamage(float damage, float factor, bool suspectShooter, bool characterTarget);

enum class Posture { Stock, Hold, Advance, Flank, FallBack, Follow };
enum class Entry { Open, Peek, Kick, FlashThenEnter, Hold };
CoverFireDecision DecideCoverFire(const CoverFireInput&);
PostureDecision   DecidePosture(const PostureInput&, PostureState&, double now);
ThrowDecision     DecideThrow(const ThrowInput&);
Entry             DecideEntry(const EntryInput&);
ActorId           PickBuddy(const BuddyInput&);
```
Each decision returns a short reason string for the overlay and log. Tuning keys `[tactics]`,
`[penetration]` in `tuning.cpp`; `ShooterState::extraErrorDegrees` in `accuracy.cpp`.

### Unit tests (`tests/test_penetration.cpp`, `tests/test_tactics.cpp`)
* 2.5 cm drywall gives 556 about 0.98; 15 cm soft concrete gives 0; armour level blocks (strong
  concrete, level 3, against 9 mm, level 2); `f < 0.1` is 0; solids add up; the cap of 5 applies to
  suspects with `f <= 0.9` only.
* Cover fire: no contact or stale contact never fires; depth 0 never fires; friend near the line
  holds (Trained); concrete: Trained holds, stressed Untrained sprays; 40 % reserve.
* Posture: Untrained never flanks or follows; hurt falls back; old contact is Stock; commit stops
  flip-flopping; a hit breaks it; same seed, same answer.
* Throw: none carried, too close, friend at the point, visible and far (Trained): no.
* Entry: the table row by row. Buddy: no cycles.

### Mod
| File | Change |
|---|---|
| `mod/src/tactics.{h,cpp}` (new) | gather inputs, run decisions, carry out, release on surrender or level change |
| `mod/src/cover.{h,cpp}` (new) | multi-traces both ways, surface -> `FMaterialPenetration` (cached), friends-on-line |
| `mod/src/rooms.{h,cpp}` (new) | room graph, door queries |
| `mod/src/activities.{h,cpp}` (new) | create, give, check ours, finish |
| `agents.h`, `agents.cpp` | `TacticState`, `BlindString`; ammo type values of the weapon; inventory grenades |
| `senses.cpp` | keep sightings of friends and civilians in memory (buddy, safety) |
| `natives.cpp`, `fire.cpp` | the no-target aim branch and its rounds |
| `director.cpp`, `placement.cpp` | tick `tactics::Update` before placement; placement skips moving agents |
| `config.{h,cpp}`, `NeoAI.ini` | three features, `[tactics]` |
| `stage.cpp`, `overlay.cpp` | commands below; one readout line |

### Scripted checks
Stage commands: `cover who= at=` (solids, depth, f, damage), `tactics who=` (posture, reason,
goal), `give who= item=` (spawn and `AddInventoryItem`), `rooms who=`, `squads`.

* `scripts/tests/coverfire.ps1`: suspect and player either side of a closed door; show the player,
  hide, expect rounds through it within the window; predicted damage against health lost (**P2**);
  behind concrete a Trained suspect holds; a friend on the line: holds.
* `scripts/tests/tactics.ps1`: same noise to an Untrained and a Professional suspect, compare
  postures; wound one: falls back; two Trained: one follows; after contact, move the player
  silently: the goal does not move with them.
* `scripts/tests/throwables.ps1`: give a flashbang, contact behind a door: thrown, bang within
  3 m of the believed point, then entry; friend beside the point: no throw; no item: nothing.

## 9. Order and risks

| Step | Work | Main risk |
|---|---|---|
| 1 | penetration core and tests, `cover` command, **P2** | kismet traces give no physical material, or differ from the Projectile channel -> fall back to calling `LineTraceMultiByChannel` (`2D6CB60`) natively |
| 2 | cover fire | scripted fire does not shoot or lowers the weapon near the wall (**P7**) |
| 3 | activities, rooms, Advance / Hold / FallBack | stock decisions override or fight the given activity (**P4**): then also veto combat-move picks for that agent while it runs |
| 4 | entry: kick, open | missing montages on some skeletons; locked doors; alerted AI not opening (**P3**) |
| 5 | grenades | equip and notify sequence, arc accuracy (**P5**); flashing themselves (**P6**) |
| 6 | grouping, flank | crowding in doorways (movement design) |
| 7 | launchers | no carrier; skip until one exists |

Other risks: cost (cover probes are two multi-traces; at most 4 a frame, counted in the trace
budget); stock activity pointers going stale (check object index); `Senses=0` makes the stock AI
omniscient again, so `Tactics` and `CoverFire` should require `Senses=1`.

## 10. For the user to decide
* Only MLO carry grenades and nobody a launcher. Give them to other suspects (which, how many)?
* Stock Rally, Regroup and "a squadmate's last known position" share knowledge. Leave them (this
  design removes only the two borrowed-position moves), or remove all of it?
* Suspects' rounds through more than token cover do at most 4.5 damage in the stock game. Keep, or
  raise it for realism?

## 11. As built

Decided: throwables and launchers are used by whoever carries one. Soldiers and terrorists the game
arms without a grenade get a flashbang now and then (`[Grenades]`, 15%, `mod/src/kit.cpp`; who is
named by mission roster entry, read at run time from the suspect's spawn point). A soldier now
and then carries a grenade launcher (`[Launchers]`, 5%, one a mission) with a flashbang round, a
pistol and no long gun. Sharing stays as it is but for the two borrowed-position moves; the 4.5 cap is lifted
(`[Suspects] SuspectCoverCap=1` restores it).

Differences from the above:

* Core: `penetration.cpp`, `maneuver.cpp` and `rooms.cpp`; tests `test_penetration.cpp` and
  `test_maneuver.cpp`.
* Cover is measured by repeated single traces from both ends, not by multi-traces: a list returned
  by the engine is memory the mod cannot give back. At most 2 measurements a frame.
* Cover fire has the mod call the trigger for each round while the scripted fire is set.
* Rooms come from the level's threat awareness actors and each door's two sides; an opening without
  a door joins rooms whose points lead straight to each other.
* Every stock piece has a way round it in `[Suspects]`: a plain move order instead of the move
  activity, the door's own functions instead of the kick and throw activities.
* Movement: `tactics::RequestOf` hands out goal, posture and urgency; nothing uses it yet, and gait
  is the game's.
* Not built: the cheap additions of section 7, and a tool or launcher ranking before a kick.
* A fault stays in its part (`mod/src/parts.{h,cpp}`): tactics, rooms, throwing and cover fire are
  each run under their own handler, which logs the step it was at, switches that part off and lets
  the rest of NeoAI go on. What the part had under way is put down as far as the game still
  allows; anything the game had half done when it faulted stays so.

## 12. Ambushes

Suspects who hear a fight break out somewhere else may go and lie in wait for whoever comes
(`[Features] Ambush`, numbers under `[ambush]`). Decisions are in `core/src/ambush.cpp` (tests
`test_ambush.cpp`), the doing in `mod/src/ambush.cpp`. The stock game has nothing like it: it has
cover and hiding actions and a shot through a door after its own kick.

"On a way in" (`[Placement] BeforeContact`, above) is the smaller thing that was there before: a
suspect already standing still watches the nearest doorway on the way from a noise the game's
hearing carries to them (about 20 m), leans there if a spot is within 4 m, and forgets in a minute.

**What sets it off.** Gunfire (less far if suppressed), explosions, a door kicked or blown,
officers shouting, screams. Each carries its own distance, and 1.5 times less far (`wall_divisor`) for
every wall and floor in the way, counted as for any other sound (`design.md`, Hearing), until it is not heard at
all: a shot 60 m in the open, 40 through a wall, 27 through two, 12 through four. Furniture in the way counts once.
Where it came from is placed only as well as hearing places it. The first such noise starts an episode; two quiet
minutes end it.

**Who goes.** Once an episode, a suspect who heard it rolls a chance by skill (0.3 for the
untrained to 0.7 for the elite). Only those who are not already in the fight: more than 8 m from the
noise and not in the same room, armed, unhurt, and not having seen an enemy or been shot at lately.

**Where.** A doorway or open passageway between the noise and them, or one of their own room or the
rooms next to it; the ones on the way in first, and not all on the same one. Then a place off it:
2 to 12 m back, reachable in 18 m of walking, clear line to the way, room for the gun, and at most
three quarters of them visible to someone stepping through. Nowhere like that, and they try the next
way, then give up. Room for the gun is two tests, and a place has to pass both: no wall within 90 cm
before the gun where it would be held (or the game lowers it or turns it aside), and the trigger's
own question, asked the trigger's way (`body::Clearance` from their eyes toward the way, against
their weapon's low-ready range). Without the second, a place could be picked that the trigger then
held every shot from.

**There.** The gun stays up on the way (leaning and crouching as placement does), their eyes are
held on it (the focal point, and the game's own scripted look, dropped as they spring), and neither
the game's combat moves nor the mod's tactics or search march them off. It ends when:

* someone comes into sight: they fight from where they are for 8 s, unless the enemy is behind them or
  on top of them, and then the game and the tactics have them again;
* they are hit, or shot at from somewhere else;
* four quiet minutes have passed;
* they surrender, are stunned, or are otherwise out of it.

**Dithering.** A threshold is a place where sight comes and goes, so a sprung ambush keeps its full
8 s. How long they may dither once you are first in view is the reaction delay everybody has
(`[reaction]`, `docs/design.md` §5), three quarters of it with their gun already on the way in.
After it the game's two hesitate actions are refused and NeoAI's own trigger fires. The first round
then does not wait on aim or odds, only on seeing them with no wall, friend or bystander in the way.
The log says how long each took.
With `OwnTrigger=0` the pull is asked of the game instead, which may still refuse it.

**Running close by** (`[Features] Brace`, numbers under `[brace]`). A suspect who hears the other
side at the fastest there is, an upright jog at low ready (288 cm/s for the player; the AI from 264),
plainly, within 12 m in the open, 6 m through a wall, 3 m through two or 4 m from outside or another storey
(`design.md`, Hearing), may stop where they are and make ready: the gun
up, turned to the doorway those steps would come in by (or to the sound, in the same room), for 8 s
after the last step. (Up to 1.3.0 it took 295 cm/s, for a sprint the game binds to no key, so in play it
never happened: "0 heard running" in every log.) It is decided once each time the running starts, by difficulty: 15% on CASUAL,
50% on STANDARD, 95% on HARD. Not by those who have seen an enemy or been shot at in the last 5 s,
and not with nothing to draw. Bracing sets the game's awareness to alerted, which footsteps alone do
not, and with it how the gun is carried. From there it is an ambush without the walk: the same look, stance,
spring and allowance for dithering. The game does not turn a calm suspect who is standing still, so
NeoAI turns their body.

**Far from the player.** From about 19 m the game stops running a suspect (its significance
manager): the mesh stops, movement ticks once a second, and neither a move activity nor a plain
move order took them anywhere when tried, even with the ticks started again. With `move_unseen` (on) such a suspect's walk is counted off at 1.5 m/s and they are put at
their place at the end of it, only while neither the player nor an officer is within 10 m of, or has
a line to, where they were or where they go. If someone comes near enough to wake them first, they
walk the rest. With `move_unseen = 0` they wait until woken. Their gun is not raised until the game
poses them again.

The log gets `ambush <name>:` lines (the first 300, or all with `Trace=1`) and an `ambush:` count.

## 13. Forcing locked doors

The stock game lets one kind of suspect kick a locked door (`Suspect_Tactical`), and squads breach.
`[Breach]` says who else does, by archetype:

* **Kick** (all armed suspect kinds): the game's kick activity, or the door's own kick if the game
  will not take it. Up to three tries.
* **Shotgun** (`Tactical`, `Terrorist`, `Professional`, `Common`, `Irrational`): holding a shotgun,
  they shoot the lock out with the game's shotgun door activity. If that cannot be given they kick,
  if they may.
* **Civilians** (`Civilian_Noncompliant`, the one kind whose temper makes it plausible): only to get
  away. They must be frightened by shots or a gunman, be one who runs or fights back rather than
  freezing, and have no way out of the room that is neither locked nor toward the danger. The game's
  kick activity plays nothing for a civilian, so they are given the protester's kick animation
  (empty-handed) and the door's own kick as the boot lands. Up to three tries.

No suspect carries a charge or a ram in the game's data, so neither is used. Anyone not listed holds
at a locked door.

## 14. Random fire by level

Asked for, of the game's "Fire Randomly" (`stock-ai/tactics.md`, 5): "This random fire has a place in the levels
"Elephant", "Neon Tomb", "Relapse", "Mirage At Sea" (after the order to kill civilians is given by the Sheik), "No Good
Deed" (the Pier terror attack level) and "No Reservations". Although hostage execution behavior should remain
unchanged." And: "add random fire to those four levels but watch the trigger in "Mirage At Sea"; only after the trigger
the behavior can be engaged in".

| Level | Random fire |
|---|---|
| Elephant, No Good Deed | the game's own action, as it is |
| Neon Tomb, Relapse, No Reservations | added by NeoAI |
| Mirage at Sea | added by NeoAI, only once `Events.ActiveShooter` has been fired (`stock-ai/missions.md`) |
| every other, Overdrive among them | none: the game's own action is refused in the gate hook |

The list is `[RandomFire] Levels`, by the names in the game's menus (file names do too; `ReadLevels`). Rule and
draws: `core/src/aimless.cpp`, tests `test_aimless.cpp`, numbers `[random_fire]`. Carried out by `mod/src/aimless.cpp`.
If the event cannot be read, nobody fires there.

**Why not the game's action.** It would have to be written into archetypes that all levels share, for as long as the
game runs. So NeoAI makes the same call: `ScriptedFireAtLocation(point, 1 to 2 s, false, penalty 5, endless
ammunition)`. The stance, the turn, the aim and the rate of fire are therefore the game's, and the magazine stays full,
so nobody meets the police with an empty gun.

**Who.** A suspect of a fighting kind (`MayBeOne`: not a VIP, bomber, coward, hanger-on, hostage, and none who lie low
or pass for somebody else), nobody with an explosive vest on, each with a chance by skill: 0.6, 0.55, 0.5, 0.4, 0.3.
On the four levels that leaves `Suspect_Common`, `_Irrational`, `_Tactical` and `_Professional`.

**When.** Unalerted to the game, no contact in their own memory, no target; not frightened, shot at or yelled at for
10 s; standing, with nothing to do (no activity, combat move, ambush, search, hunt, hostage or tactics) and a loaded gun
in hand, for 3 s. The usual pause is drawn for each (15 to 60 s) and every pause again (half to one and a half times
that). The same is looked at every frame of a burst, and the first thing against it stops the fire at once. It stops
only its own: once the game has the gun at somebody, as when it puts a civilian to death, that is left alone.

**Where to.** 2.5 to 5 m off at the height of their own middle, as the game's (0 to 5 m), any way round, with 1.5 m
clear before the gun. The direction is drawn without asking who is there: they do not know of the police, and using
that would be knowing. Friends and civilians they have seen within the last minute are spared (1.5 m beside the line,
25 degrees), which the game's does not do. Anybody else in the way is hit, as on Elephant; a friend in the line holds
the round, as everywhere.

**Who takes note.** Civilians, officers and you hear gunfire. The suspects' own side:

| | the stock game on Elephant | the game's own, with NeoAI | added by NeoAI |
|---|---|---|---|
| put on their guard | within 20 m, through anything | as the walls let it carry (`design.md`, Hearing) | not at all |
| go and look | they may, for 3 minutes | the same | no |
| NeoAI's own alarm: ambushes, stress | - | no longer (it reached up to 60 m) | no |

Added fire is kept from the suspects' ears (`director::Carries`) because they know their own for what they are, because
one shooter would otherwise silence the rest for three minutes, and because the game picks what a suspect does next,
killing civilians included, from another list once they are on their guard. Near misses and hits count as always.

**Left as it is**: the killing of civilians and hostages, on every level. No action, gate, weight or activity of it is
touched.
