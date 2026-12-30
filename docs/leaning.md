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

Body points for a pose are not measured by posing anyone. For suspects and civilians the same
bending that will be applied is run on their own upright skeleton; SWAT use a table measured from
the player animation. In play the eyes ended up 1 to 30 cm from where expected (median 9; one
case of 47 before stopped skeletons were woken first). The log says how far for each held lean.

Deviations from a fuller design: edges are searched sideways only (low cover is covered by the
low and up leans and the cover points); only the nearest door frame is tried; a sight trace treats
a thin door like a brick wall.

## Core additions

`ShooterState::lookOnly`, `PeekOption::muzzleBlocked`, `ScorePeek`, and in `[peek]`:

| Key | Default | |
| --- | --- | --- |
| `lean_cover` | 0.7 | `lean_bonus` only when no more than this shows |
| `peek_only` | 0.4 | × see when the eyes clear but the muzzle does not |
| `look_see` | 0.5 | what a look is worth to a civilian |
| `look_enough` | 0.3 | share of the threat that satisfies a look |
| `look_exposure` | 2 | × exposure cost for someone only looking |

## Limits

* Host only: in co-op, clients are not sent the bend of suspects and civilians.
* The lean is checked for room at head and chest; hips and a stepped-out foot can clip furniture.
* A lean set before the character turns away is dropped once they face more than 45 degrees off.
* Cost: line traces stay within `[Mod] TraceBudget`, at most `[Placement] Traces` of it a frame
  (soft: a step under way finishes).
