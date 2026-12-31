# Leaning and placement: how it works, and what was measured

Game version 1.6.1. Code: `mod/src/lean.cpp`, `mod/src/placement.cpp`; the scoring is
`ChoosePeek` in `core/`.

## Two kinds of body

| Who | Animation blueprint (seen in game) | How the lean is made |
| --- | --- | --- |
| SWAT | `ANIMBP_Player_TP_V3` (parent `URoNAnimInstance_PlayerTP_V2`) | the game's own: `FreeLeanX`/`FreeLeanZ` and the flags are written |
| Suspects, civilians | `ANIMBP_AI_MoveStyle_Base_V2` (never reads the lean fields) | the evaluated pose is bent |

[stock-ai/hooks.md](stock-ai/hooks.md) names `..._TP_V4` for SWAT from static analysis; the game
used `TP_V3`.

The bend runs from `BlueprintPostEvaluateAnimation`, which `PostAnimEvaluation` raises after the
pose is evaluated and before the hitboxes (physics bodies) are moved to it, so eyes (the `head`
socket), muzzle (the weapon hangs from the arm) and hitboxes all follow. It rewrites the
component-space bone buffer (mesh `+0x608`, index at `+0x64C`): hips shifted and lowered, the
foot on that side stepped out (two-bone IK keeps the other planted), spine rolled about the aim
line, neck counter-rolled; a low lean drops and curls, an up lean rises onto the toes. Rigs are
checked per skeletal mesh against the engine's own head socket and refused if they disagree.

**Crouching** is the game's own animation for suspects too (`mod/src/crouch.cpp`): the move style
`male01_mlo_rifle_crouch_strafe`, put on as an override. Changed on the copy the character wears:

* its turns on the spot are standing ones, so the officers' `tp_swt_crouch_rif_turn_*` replace them;
* with a pistol, the officers' `tp_swt_crouch_pis_up_pose` is the idle and the upper-body override,
  and the pistol's aim offset stays. The blueprint lays that upper body on the legs turned with the
  hips, 17 to 33 degrees round in the crouched walk, so the torso is turned back about `spine_1`
  after evaluation (`Square` in `lean.cpp`). Worked out on the poses in the game's files, that points
  the hands exactly as the pistol pose does.

A lean goes on top by the usual bending. `bIsCrouching` is set with it, for the game's own code. An
override of the game's own (holding a hostage) is left alone, and takes ours off first.

With empty hands, or without the style, the crouch is the same bend as a lean: hips down
`CrouchDrop`, the back curled `CrouchHunch`, both feet kept where the animation has them.

Not yet seen in game. `scripts/research/animpose` prints the skeleton's pose in any of the game's
animations without running it: hips 40 cm up in the kneel and about 70 in the walk, against 91
standing; head 101 and 118 against 151.

The game stops posing skeletons that are far off or unseen (tick disabled, `bNoSkeletonUpdate`).
A character that is leaning, or choosing where to, has its skeleton kept running.

## Measured

Eye movement in cm (right, up), standing:

| Lean | SWAT (player animation) | Suspect (bent) |
| --- | --- | --- |
| left | -54, -15 | -39 to -50, -9 |
| right | +46, -23 | +27 to +38, -10 |
| up | 0, +9 | 0, +8 to +10 |
| down | 0, -24 | 0, -19 |
| down-left | -55, -39 | about -45, -31 |
| down-right | +46, -47 | about +40, -31 |

SWAT crouched: left -76, right +51, up +16, down -18.

Checked for SWAT, suspects and civilians: the body visibly moves (engine screenshots), the muzzle
component moves (SWAT and suspects), and a trace at the upright head position misses the mesh while
one at the new position hits bone `Head`. A suspect was also seen ducked behind a cabinet, showing
head and shoulders, firing.

## Placement

A character that has seen or heard a threat in the last 10 s, not further than `[Placement] Range`,
takes turns at a search. Only the believed position is used unless the threat is in view.

1. Spots: where it stands; the edge found by sliding sideways each way until the line to the threat
   opens or closes (binary search, about 9 traces a side); up to two of the game's cover points; both
   sides of the nearest door frame. Each must be on the navmesh and reachable in a straight line.
2. Screen: all seven poses at each spot with head and chest traced each way, hips and knees once.
   What we would see counts only if the line is clear in both directions: a lean can put the eyes
   inside something, or behind a one-sided surface, where a one-way trace says they see out unseen.
3. Measure: the current pose and the best two closely (all of the threat from eyes and muzzle when
   in view).
4. `ChoosePeek` decides. A move needs a spot that hides well and still sees (or an empty gun).
   A lean that neither hides nor shows 20 points more than standing is not taken, and nobody who
   has just moved moves again for 8 s unless the threat has shifted 2 m.

These poses are all full leans: they settle where to stand, which way to look out and how to hide.
How far to go is the next section.

Body points for a pose are not measured by posing anyone. For suspects and civilians the same
bending that will be applied is run on their own upright skeleton; SWAT use a table measured from
the player animation. In play the eyes ended up 1 to 30 cm from where expected (median 9; one
case of 47 before stopped skeletons were woken first). The log says how far for each held lean.

Deviations from a fuller design: edges are searched sideways only (low cover is covered by the
low and up leans and the cover points); only the nearest door frame is tried; a sight trace treats
a thin door like a brick wall.

## How far

A lean is an amount, anywhere from upright to the player's limits, not one of six poses
(`lean::Amount`). `Adjust` in `placement.cpp` works it out for every look:

1. **What it takes.** Between the pose that hides them and the full lean that was chosen, the least
   that gives eyes and muzzle a clear line to the threat's chest (else the head, else the waist;
   without a gun, or where the gun gets to none, for the eyes alone). Six halvings, about 18 traces.
   As it runs from the hiding pose, it is a partial lean round a corner, but also a partial rise
   from behind something low.
2. **How well they judge that**, drawn afresh for every look (`DrawLean`, `[peek]`):

   | | Untrained | Amateur | Trained | Professional | Elite |
   | --- | --- | --- | --- | --- | --- |
   | Judges what it takes | 10% | 40% | 75% | 95% | 100% |
   | ...and goes past it by, cm of the head's way | -15 to 30 | -10 to 20 | -4 to 12 | 0 to 6 | 0 to 2 |
   | Sees that it no longer does after (20% either way) | 2.5 s | 1.5 s | 0.8 s | 0.45 s | 0.25 s |

   Whoever does not judge it leans anything from 30% of a full lean to all of it. If that shows them
   anything they leave it at that; if not, they try again after the time in the last row.
   Where hiding is no better than looking they only watch, and the amount runs from upright instead.
   Now and then leaning is itself what covers them, and a full lean shows less than one just far
   enough: then those who judge it go all the way.
3. **Keeping it up.** After that same time the skilled work it out again, so the lean follows a
   threat that moves. Less than 3 cm is not worth moving for, and when nobody has moved it is looked
   at once a second at most.

Getting back behind it, one who judges goes all the way, which shows least. One who does not may
leave something sticking out.

The body never ends up quite where leaning was expected to put it, which matters more to somebody
going 2 cm past an edge than it did to a full lean. So once a lean has come to rest the difference is
measured, eyes and muzzle apart, and goes into the next working out.

A dodge's lean goes 50 to 100% of the way (`[dodge] lean_low`), and at cover whoever judges it takes
none that shows more of them than they show already.

The aim penalty for leaning goes by how far too, for the player's own free lean as well.

One adjustment is made a frame, about 25 traces (39 at most), out of `TraceBudget` and on top of
`[Placement] Traces`.

## Core additions

`ShooterState::lookOnly`, `PeekOption::muzzleBlocked`, `ScorePeek`, and in `[peek]`:

| Key | Default | |
| --- | --- | --- |
| `lean_cover` | 0.7 | `lean_bonus` only when no more than this shows |
| `peek_only` | 0.4 | × see when the eyes clear but the muzzle does not |
| `look_see` | 0.5 | what a look is worth to a civilian |
| `look_enough` | 0.3 | share of the threat that satisfies a look |
| `look_exposure` | 2 | × exposure cost for someone only looking |

## The game's own lean

Read from its code; the sizes are worked out by `scripts/research/lean_model.py`. The user
confirmed in play on 2026-12-30 that neither their own view nor the AI does it any more.

**The player's view shook at a full free lean with the key to the side still held.** Every frame of a
free lean the game sweeps for the room there is (`GetLeanAmount`, `4E92A10`), from the camera. It gets
the camera by running the player's whole camera function (`4B40800`), which moves the camera's easing
(8/s) on by a frame each time. While left or right is held, `LeanRight` also writes the lean into
`QuickLeanAmount`; `Lean` takes it out again, but sweeps first. A quick lean lowers the camera by half
of itself, so in that one sweep the camera eases towards 20 cm lower, and in the others back up. The
first-person animation copies the eased values in between. What is drawn sits 7 to 9 cm low while the
key is held and moves with every difference in frame time: about 0.2 cm a frame at 60 fps, up to 0.7.
With the key let go there is no quick lean, and nothing moves. `PlayerLeanFix` hides the quick lean
from the sweep.

**Firing put the player's free lean back to nothing, on some shots.** The same sweep, a capsule from the
camera out to the side, passes through whoever leans and what they carry (`4E8E750`), and through nothing
else. An empty case flying out of the gun beside their head stops it as a wall would. The lean is cut to
the room up to there, and as a free lean is what it was last set to, it stays cut. When the sweep comes
back short, `PlayerLeanFix` now asks again with the casings and rounds within 3 m passed over; what stops
it then is a wall. That casings stop it is worked out from the code and their collision profile (`Item`);
it was not watched happening. With `Log=1` a line `lean: ... passed over` says when it was needed.

*The AI:* a lean NeoAI holds never goes through that sweep, and NeoAI's own checks trace Visibility,
which casings do not block. An officer in a free lean of the game's own does, and is covered by the same fix.

**An officer's lean jumped near walls.** The officers' tick (`4B2CCA0`) calls `Lean` itself, on the
frames its asynchronous trace has come back. With NeoAI's lean in the fields, that cuts it to the room
beside the chest, which is out there already: within about a metre of a wall, 4 to 6 cm back and forth
a frame. The game's `Lean` now does nothing for an officer whose lean NeoAI has in hand, which it has
for as long as they hold a spot. A lean of the game's own that they were in is carried on from, where
it used to snap upright, and is no longer taken for how they stand upright (`Look`).

**A suspect or civilian further off stood upright again on every other frame.** The game has the engine
pose bodies less often the smaller they are on screen (`4EC0FB0`, thresholds 0.0035 and 0.0005): every
frame to about 17 m at 90 degrees of view, every second to about 45 m, then every third; twice that and
more through a sight. The frames between are worked out from the poses either side
(`PostAnimEvaluation`, `2E06750`). That starts from the bones as the animation left them, and raises no
`BlueprintPostEvaluateAnimation`, so there is no bend in it. `pose::Keep` turned this off, from
NeoAI's own frame, which is not every frame of the game's; but every character's tick (`4EB9140`), or the
significance manager's (`4DDCAE0`), turns it on again on each frame. Now that function is told to have
them posed always while NeoAI needs them so, body and face alike. The log's `leaning:` line every 30 s
tells, with `Log=1`, how often a body was "shown without" its bend, which should be 0.

Played with 1.2.3 on 2026-12-30: bent 7417 times, shown without it 0. About 18% of frames had no new pose for a
leaning body; the last one stayed up on those, bend and all. Why there was none is not known.

**The foot that steps out with a bent lean** is the outer one. With both about level that could change
with the least turn of the gun, 28 cm at once. It now stays until the other is 10 cm further out.

**Any AI** gave a lean up at 45 degrees off the threat or 40 cm/s and took it up again at the same.
Now they give it up at 65 degrees or 80 cm/s.

What was ruled out: the lean animations running into their end and wrapping round (they are 4.6 to
5.5 s long, and a full lean is 1.1 to 1.5 s in).

## Limits

* Host only: in co-op, clients are not sent the bend of suspects and civilians.
* The lean is checked for room at head and chest; hips and a stepped-out foot can clip furniture.
* A lean set before the character turns away is dropped once they face more than 65 degrees off.
* Which way to lean, and from where, is still chosen by what full leans show. Someone very frightened
  may stay down where a small lean would have been worth it to them.
* Officers do not always lean straight to the side of the way they face: the line has been up to 40
  degrees off, and neither the gun nor the body says by how much. Their first sideways lean at a spot
  can so end up some 20 cm from where it was worked out to be, until that has been measured there.
* The officers' animation does not lean evenly: nothing for the first quarter to a side, then most of
  it by three quarters (`kLeftShare`, `kRightShare`, `kUpShare` in `lean.cpp`, measured standing with
  `lean.ps1 -Measure`; crouched is taken to be the same).
* Cost: line traces stay within `[Mod] TraceBudget`, at most `[Placement] Traces` of it a frame
  (soft: a step under way finishes).
