# Stock AI targeting, movement, and what it knows without perceiving it

Game v1.6.1 (same exe as hooks.md). Static research only: nothing here has been run in the game.

Status: **C** = confirmed by disassembly/decompile. **I** = inferred, verify at run time.
Names that are not reflected UFunctions or SDK properties are **my labels**.

Re-check after a game update (all read only, run with `tools\pyvenv\Scripts\python.exe -I`, from `scripts/research/`):

| Script | What it re-checks |
|---|---|
| `targeting_claims.py` | the facts tagged **[T..]** below: vtable slots, caller sets, constants, key instructions. Exit 1 on any failure |
| `check_signatures_targeting.py` | the signatures in section 5 (`targeting_signatures.tsv`) match exactly once, at the stated RVA |
| `targeting_readers.py [--field a,b] [--pos]` | which functions read or write a targeting field or target getter (linear scan: can miss, confirm with `pe.py dis`) |
| `decomp.ps1 -Requests targeting_decomp.tsv` | rebuilds every decompile cited here into `research/disasm/c/` |

## Short answer

One component per AI controller, `UTargetingComponent` (controller `+0x428`), holds almost everything. It re-picks
the target every tick, so writing `TrackedTarget` does nothing. It can be steered through its inputs:

1. **Whom it may target:** `CharactersSeen` (seconds each character has been in view). A value under the reaction
   time means "not seen". Writing it vetoes a target, with no code patch.
2. **Where it thinks the target is:** `LastKnownTargetPosition`. Most combat moves go there.
3. **Where it cheats:** a few places read the other actor's true position. One pointer write and two small
   detours close the important ones.

## 1. How a target is chosen and stored

`UTargetingComponent` fields (SDK reflected): `CharactersSeen +0x230` (`TMap<character, float>`),
`KnownFriendlies +0x288`, `KnownNeutrals +0x298`, `KnownEnemies +0x2A8`, `LastKnownTargetPosition +0x2B8`,
`LastKnownEnemyPosition +0x300`, `TimeSinceLastSeenTarget +0x330`, `TimeSinceLastSeenEnemy +0x334`,
`TrackedTarget +0x3E0`, `LastTrackedTarget +0x3E8`, `LastKnownEnemy +0x3F0`. **[T1]**

**Tick** (`4C23010`, vtable slot 120) **[T2]**, in order. **C**
1. Adds `DeltaTime` to every `CharactersSeen` value; drops values above 60. **[T5]**
2. For each known character (friendly, neutral, enemy): if perception holds a live sight stimulus, add an entry at
   0.0 when there is none (an existing value is never reset); otherwise remove the entry.
3. Head tracking (`HeadTrackingLocation +0x118`, copied to character `+0x22B8`): the visible target; else
   `LastKnownTargetPosition`; 5 s after losing it, the nearest known character in the front half. **[T12]**
4. Picks `TrackedTarget`: nearest enemy that is not down/surrendered/arrested and passes the gate; else any enemy
   that passes; else a neutral in range that no closer friendly is on.
5. While it has one: copies its **true** position to `LastKnownTargetPosition` (and `LastKnownEnemyPosition` for
   enemies), zeroes the time-since timers, sets the controller's focus on it.

**The gate**, `CanCharacterBeSeen` (`4BFAEF0`) **[T3]**: `CharactersSeen[c] >= reaction time` (controller vtable
`+0x9B0`); with no entry, true if `controller->DamagedBy[c]` is under 0.5 (read as seconds since damage, **I**). Ten callers **[T4]**, and the tick
also has an **inlined copy** (`4BF1540`), so a detour on `4BFAEF0` alone leaks. **[T4b]**

**Who gets into the known lists**
- Senses are queued per controller (`ActorSightSenseMap +0x850`, sound `+0x860`, damage `+0x870`) and released by the
  controller tick (`4B7D1E0`) after a reaction delay, to vtable slots 311 (see), 312 (hear), 313 (damage). **[T9]**
  Who fills the queues: not traced.
- "Saw a character" (slot 298: base `4B62070`, suspect `4B22FF0`, SWAT `4B22CB0`, civilian `4B22530`) adds to
  Known* by relationship and to `CharactersSeen`. **[T7]**
- A suspect that sees another alerted AI copies all of its enemies. SWAT push theirs into every known friendly's
  component, with no line-of-sight test. **C** `ASquadManager` "member saw a character" (`4DCF6A0`) also writes
  squadmates' last-known position. **[T16]** These only make candidates; the gate still applies.
- Heard (slot 312 `4B5C4C0`, then slot 299) **[T8]**: sets `HeardActorInstigator +0x490`. A SWAT member adds a heard
  character as an enemy behind a further check (`vt+0x770`, **I**: line of sight).
- `OnPerceptionUpdated` (`4B601E0`) takes every stimulus, keeps `Latest*Stimulus` (`+0x698`, hearing `+0x748`), and
  forwards to the current, combat and combat-move activities. **C**

**How the trigger gets its target.** Nothing is stored in the activity: each pull reads `TrackedTarget` at that
moment. `4CFB010` (suspect/civilian actions, falls back to `LastTrackedTarget`), `4D122D0` and `4D154D0` then call
`TryFireWeapon(activity, target, ...)`; `4D3B250` (SWAT) is the fourth caller. **[T6]** The first two also require
`TimeSinceLastSeenEnemy < 0.5` or the gate (`4D08F50`, **C**). So no target means no aimed fire.

**SWAT** use the same component and gate; `USwatCombatActivity` slot 89 (`4D53400`) only maintains
`LastTrackedTarget`. Ordered activities (arrest, less-lethal) take their subject from the order and were not traced.
**Civilians** use the same component; their flight is driven by `NearestThreat` (below).

## 2. What drives movement and searching

Activities move through `UBaseActivity::SetLocation` (`4D1BC60`, reflected): projects to the navmesh, stores
`Location +0x130`, requests the move. **C** `ACyberneticController::RequestMoveAsync` (`4B72FE0`, reflected) is only
for idle AI: it returns -1 while there is a `CurrentActivity +0x888` **[T22]** or a combat move. `AddActivity(Activity,
bOverride)` (`4B3BFB0`) starts an activity at once if there is none, else queues or replaces. **C**

Where the goals and aim points come from (slot labels are mine, **I**: 124 pick a spot, 109 focal point, 136 tick):

| Combat move (function) | Position it uses |
|---|---|
| Flanking tick `4D16A50`, spot `4D0E400` | `LastKnownTargetPosition`; the spot search also reads the target's **true** position (also for `LastTrackedTarget`) |
| Dueling `4D0DF10`, `4D16030` | `LastKnownTargetPosition`, plus the tracked target |
| Soft cover `4D186D0` | `LastKnownTargetPosition` |
| Suppression `4D18C60`, `4D12180` | `LastKnownTargetPosition`; **true** position of the last target when `bHasLOSToLastTarget` |
| Push focal `4D12010` | **true** position of target or `LastTrackedTarget`, else `LastKnownTargetPosition` |
| Flanking / Charge focal `4D11C00`, `4D11930` | true position of `TrackedTarget` (gated for flanking) |
| Fleeing `4D0F170` | `NearestThreat +0x5B0` **[T21]**: a world query within 7 m (`4F4ECA0`; no perception input seen, **I**) |

**[T14] [T20]** "True position" goes mostly through one controller virtual, slot 279 (`4B4F650`,
`FVector* (controller, out, actor)`), shared by all four controller classes. **[T13]**

**Investigating** (`UInvestigateStimulusActivity`, tick `4D15000`): goes to the perceived noise (`Stimulus +0x240`,
location `+0x250`, projected to `+0x2A0`). One second after arriving it counts 4 s more, then walks to the
**current true position** of `Instigator +0x298`. **[T11]** With `Instigator` null it finishes instead (**I**: the
null branch calls `4B4A680`, which I take to be the finish).

## 3. Where the stock AI knows what it never perceived

| # | Leak | Proof | Fixed by part |
|---|---|---|---|
| L1 | Investigator walks to whoever made the noise, wherever they now are | [T11] | 1 |
| L2 | Suspect hearing an enemy sets `LastKnownTargetPosition` to its exact position (`4B20370`) | [T10] | 4 |
| L3 | Gaining a target forces me into **their** `KnownEnemies`, with `CharactersSeen` already at reaction time | [T15], C | 3 |
| L4 | Head turns to known characters through walls, 5 s after losing them | [T12] | 5 |
| L5 | Push and Suppression aim at the true position of a target no longer seen | [T14] | 5 |
| L6 | Flanking reads the target's true position: its activation `4D1F1F0` overwrites the copied last-known position with it, and the spot search `4D0E400` judges paths against the target's true place, facing and head | C | while unseen, `TrackedTarget` and `LastTrackedTarget` are null for the length of those two calls (`natives.cpp`); the path-crosses-their-view test is skipped then. Not yet run in game |
| L7 | Squad and buddy sharing gives live exact positions | [T7] [T16] | 3 (targets), 4 (positions) |
| L8 | A stimulus with a zero location gets the actor's true one (`4B601E0`) | C | 4 |
| L9 | `NearestThreat` is a radius query, through walls | I | not fixed |

Kept on purpose: being hit lets the AI target the shooter for 0.5 s (`DamagedBy`). It was perceived.

## 4. Intervention points

**Reflected, preferred (plain reads and writes from the existing game-mode tick hook, or ProcessEvent calls)**

| Lever | Use | Risk |
|---|---|---|
| `TargetingComponent->CharactersSeen` values | veto or restore a target | write the value in place only; never add or remove from the mod (reallocates under the game) |
| `->LastKnownTargetPosition`, `->LastKnownEnemyPosition` | where stock believes the target is | stock rewrites them every tick **while it tracks**; write only when `TrackedTarget` is null |
| `InvestigateStimulusActivity->Instigator` | stop L1 | stock may set it again on a new stimulus: apply every tick |
| `controller->HeardActorInstigator +0x490`, `LatestHearingStimulus +0x748` | read what stock heard | pairing of the two is **I** (one is set after the reaction delay) |
| `UBaseActivity::SetLocation`, `ACyberneticController::AddActivity`, `UActivityManager::CreateActivity`/`GiveActivityTo` | deliberate searching | fights the scheduler if done every frame |
| `AddKnownEnemy`, `AddCharacterToSeenMap` | not recommended | `KnownEnemies` persists and feeds L4; the seen entry is removed next tick without a stock sight stimulus |

**Not levers:** `TrackedTarget` (recomputed each tick), `RequestMoveAsync` (no-op while busy).

**Detours** (MinHook, verified as in `natives.cpp`; signatures in section 5)

| RVA | Label | Prototype | Status |
|---|---|---|---|
| `4B4F650` | controller actor position (slot 279) | `FVector* (controller, FVector* out, AActor*)` | C |
| `4BF1160` | pick nearest character in front (head tracking only) | `AActor* (UTargetingComponent** self, TArray<AActor*>* list)` | C (args), I (first arg's shape) |
| `4BFAEF0` | `CanCharacterBeSeen` | `bool (UTargetingComponent*, character*)` | C; only if the data veto proves too weak, and `4BF1540` stays open |
| `4C23010` | component tick | `void (component, float, ...)` | not needed |
| `4B20370` | suspect heard a character | `void (controller, instigator, FAIStimulus*)` | not needed: the per-tick write covers it within a frame |

**Risks**
- *Crash:* validate controller, component and actors by object index before each write (they die and are reused);
  detours run in hot paths: no allocation, constant-time agent lookup, fall through to the original on any doubt.
- *Scheduler:* a veto removes the target, which ends charges and flanks and can drop an AI out of the fight. A
  flickering verdict would be worse than stock, hence the time window in part 3 and the shadow run in part 0.
- *Co-op:* all of this is AI state on the host. Apply only with authority; clients see the results (**I**).
- *Mod off (F7):* restore the `CharactersSeen` values, or the AI stays blind to someone until it loses sight.

## 5. Signatures

```
4BFAEF0  48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 48 8B FA 48 8B D9
4B4F650  48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 48 8B EC 48 81 EC 80 00 00 00 49 8B D8
4BF1160  48 8B C4 48 89 70 20 55 48 8D 6C 24 80 48 81 EC 80 01 00 00
4C23010  40 55 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 98 05 00 00
4B20370  48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 70 49 8B D8 48 8B FA
```

## 6. Recommended design, smallest first

**Rule:** NeoAI never creates a target stock has not perceived. It removes targets NeoAI does not believe in,
and replaces positions with NeoAI's. Reason: forcing a target needs fake perception and fights the component;
removing and correcting is a handful of writes and the existing stock behaviour follows.

**"Sees now" (A, B)** = `A.sights[B].last` within 1.0 s. NeoAI looks every 0.2 s, so 1.0 s rides out a missed
slot. Apply only to `IsThreat(A, B)` pairs, and never veto for an `A` whose own look is overdue.

**Part 0: watch, change nothing.** Each tick read `TrackedTarget`, `LastTrackedTarget`,
`LastKnownTargetPosition`, the investigate `Instigator`. Overlay and log: stock target, when NeoAI last saw it,
distance from stock's last-known position to the truth and to NeoAI's belief.
*Verify:* in plain view the two agree; after breaking line of sight, count frames where stock targets someone
NeoAI does not see. Tune the window and NeoAI's sight range/angle until disagreements are only real ones.

**Part 1: investigators stop walking to the truth.** While the AI does not see the `Instigator`, set it to null.
*Verify:* make a noise round a corner from a suspect, walk far off silently. With F7 off it arrives, waits about
5 s, then walks to you (this also confirms L1 in game). With NeoAI on it ends the search there.

**Part 2: NeoAI hears what stock heard.** When `LatestHearingStimulus` changes and `HeardActorInstigator` is a
tracked character, `memory.Observe` a hearing stimulus at the stimulus location. Without this, parts 3 and 4
have no belief where stock's ears are better than NeoAI's footstep rule.
*Verify:* overlay shows a contact appear for gunfire and door noise, not only footsteps.

**Part 3: veto unseen targets.** Every tick, for each entry `v` of `CharactersSeen` that is a threat pair:
```
seen = SeesNow(a, b) || controller->DamagedBy[b] < 1 s      // +0x570, reflected
if (!seen && v > -500) v -= 1000;      // vetoed, stock keeps counting underneath
if ( seen && v < -500) v += 1000;      // restored, with stock's accumulated seconds
```
Why this and not a detour: it covers the gate and its inlined copy; stock never overwrites an existing entry
(tick, `AddCharacterToSeenMap`, the forced mutual entry all add only when missing), and removes it itself when
sight is lost. **C** (decompiles of `4BF2680` and `4C23010`) One-frame gaps remain for a brand-new entry if a reaction time were 0 (**I**: none is), and
for a forced entry made after the mod's write; the existing trigger hook should also refuse unseen targets.
*Verify:* stand where stock sees you but NeoAI does not (beyond 60 m, or mostly hidden): no tracking, no fire,
F7 off restores both. In plain view they engage after the usual delay. Log vetoes per second to catch flicker.

**Part 4: believed positions.** Every tick, when `TrackedTarget` is null and `LastKnownTargetPosition` is not
zero: take the contact for `LastTrackedTarget` (else the newest hostile one); if there is one, write its believed
position to `LastKnownTargetPosition` (and `LastKnownEnemyPosition` if not zero). No contact: leave stock's. For
a contact only ever heard, pick a point inside `uncertaintyRadius`, seeded per observation so it holds still
(today `believedLocation` of a sound is exact).
*Verify:* be seen in room A, move silently to room B. Flanking, soft cover and push head for A. Overlay marks
stock's value, the belief and the truth. After a suspect hears you, the value jumps back to the belief.

**Part 5: two detours for the remaining true-position reads.**
(a) `4B4F650`: call the original; if the actor is a threat this AI does not see and it has a contact, add
`believed - actor location` to the result (keeps the game's own height offset).
(b) `4BF1160`: call the original; return null if the result is a threat this AI does not see.
*Verify:* (a) lose a pushing or suppressing suspect behind a wall: its aim stays on the last spot instead of
following you. (b) 5 s after losing you, move behind the wall it faces: the head does not follow.

**Part 6 (only if 1 to 4 leave the AI too passive): deliberate search.** When there is no target, no combat
move and a fresh hostile contact: `SetLocation(believed)` on a current investigate activity, or give a
`UMoveToActivity` with `AddActivity`. Issue once per new observation, not per frame. **I**, untested; how
`MoveToActivity` interacts with the utility scheduler is unknown.
*Verify:* suspect walks to the belief, searches, gives up; combat still interrupts it.

Surprise and behaviour already come from NeoAI's memory; after parts 1 to 4 the target, aim point and movement
goal come from what it saw and heard.

## 7. Not established

- Nothing was run in the game. Frame order between the mod's tick and component ticks is unmeasured.
- Reaction-time values (slot 310) and who fills the sense queues.
- Where stock AI reads true positions outside the targeting component's users (the scan only follows
  controller `+0x428` and the target getters; an activity that reads an actor it got elsewhere is not found).
- SWAT ordered activities (arrest, less-lethal, door work) and Blueprint/BlueprintNative overrides.
