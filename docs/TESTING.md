# Testing NeoAI in game

Built for Ready or Not v1.6.1 only. On any other build NeoAI does nothing and says so in its log.
It acts only in single player or when you host; as a client it stays idle.

## Install

Close the game, then from `myMods\NeoAI`:

    powershell -ExecutionPolicy Bypass -File scripts\install.ps1

Run `scripts\build.ps1` first only if the code has changed. Install also adds UE4SS, which NeoAI
does not need. To leave it out: `scripts\uninstall.ps1`, then `scripts\install.ps1 -NoUe4ss`.

Start the game as usual and load a mission. It was tested on `RoN_Valley_BarricadedSuspects_Core`.

## What you should see

Top left:

    NeoAI ON  (F7 on/off, F8 hide)
    suspects 12  civilians 6  SWAT 4
    AI shots 0, held back 0, NeoAI surrenders 0
    stress:on surrender:on discipline:on aim:on bursts:on lean:on placement:on

`UNAVAILABLE` after discipline, aim or bursts means a hook did not install; send the log.

Over the nearest AI (up to 8 within 40 m; **the labels show through walls**, so they spoil the map):

| Line | Meaning |
| --- | --- |
| `SUSPECT amateur  unaware` | role, experience, what they know: unaware, suspicious, alert, searching, ENGAGED, compliant, down |
| `stress 12%  morale 100%  ammo 20/20 +3` | stress, morale, rounds in the gun / capacity, spare magazines |
| `MP510 2.5kg reach 40cm swing 0.26s kick 1.0 [single burst auto]` | the gun in their hands: weight, how far it reaches past them (what a wall gets in the way of), time to swing it onto you, degrees of kick a round, fire modes |
| `hit 82% (believes 86%)  shots 2 held 0` | real chance the next pull lands, what this AI thinks it is, shots taken and not taken. Shown while they are shooting or want to |
| `BURST x2  sees head torso L.arm` | the mode and number of rounds chosen for this pull, and which parts of you are visible to both their eyes and their muzzle |
| `give-up odds 55%  surprise 60%` | shown for a caught-out suspect who has not decided to give up |
| `gave up earlier, resisting again (stock AI)` | surrendered, then the game's own behaviour had them resume; NeoAI will not offer it again |
| `REACTING` | has noticed you, not yet acted |
| `HOLD: odds too low` / `cannot see them` / `wall too close to raise the gun` / `friendly in the way` | why they are not firing |
| `AIMING: stop and settle` | stopping to improve the shot |
| `FIRING` | taking the shot |
| `GAVE UP` | surrendered through NeoAI |
| `lean down-left` | the lean their body is in now |
| `placing: walking 130 cm to right` | on their way to a spot, to lean right there |
| `placing: peeking down (sees 100%, shows 20% / 20%)` | holding a spot: the pose (`hiding` while ducked back), how much of you it shows them, and how much of them it shows you when peeking / hiding |

## How they shoot now

* **The gun's own numbers** decide how fast it swings and settles, how much it kicks and spreads,
  what its attachments change, and how close to a wall it can be raised.
* **What they can see of you** is where they aim: show only your head and they shoot at your head,
  with the odds that a head deserves.
* **Single, burst or automatic** is chosen per trigger pull from the odds. Point-blank against a
  target in the open they often fire one round because one is enough; a few metres further, or
  against a moving or half-hidden target, expect bursts and short strings. NeoAI's choice of fire
  mode replaces the stock AI's switch to full auto at close range.
* **Low ready** is obeyed with the game's own figure for each gun. The player version of the G3A3
  (what a squad member would carry) has a 200 cm extra in the game's data, so its owner will not
  fire within about 2.7 m of a wall. Suspects' G3A3 has no extra (about 0.7 m).
* **Machine guns** (suspects only) have no recoil and no weight in the game's data. NeoAI gives the
  M249 the M4A1's recoil and 7.5 kg, the RPD the AKM's recoil and 7.4 kg. Change them in
  `[WeaponRecoil.M249]`, `[WeaponRecoil.RPD]` and `[WeaponWeight]`.

## Leaning and placement

Every suspect, civilian and officer can lean left, right, up, down, down-left and down-right. The
head, gun and hitboxes go with the body: what they see, where their shots start and where you can
hit them all change. SWAT use the player character's own lean animation; suspects and civilians
have no such animation, so NeoAI bends their pose itself (how it looks is under `[Lean]`).

Someone who knows of a threat within 35 m picks a pose, and sometimes a spot, that shows the
threat to them while showing less of themselves:

* **Suspects** walk up to 4 m to an edge, a door frame or a cover point, peek for a second or three,
  duck back, peek again. Out of ammunition or under fire they stay back.
* **Civilians** only look: short glimpses, never a step towards you.
* **SWAT** only work an angle on someone they can see, and step at most 1 m.
* Where lean and no lean show about the same, they just stand. Someone already walking somewhere
  is left to it.

To look at the leans themselves, set `LeanTest=left` (or `right`, `up`, `down`, `downleft`,
`downright`, `cycle`) under `[Debug]`, with `LeanTestRole=suspect`, `civilian`, `swat` or empty for
everyone. Placement pauses while it is set; clear it to resume.

## Things to try

1. **Caught from behind.** Get behind a suspect who has not noticed you and shout for compliance. A good
   share give up within a second or two (tests saw odds from 14% to 93%, depending on type, nerves,
   who else is around and whether you are aiming at them). The log gets a `SURRENDER` line with the reasons.
2. **Compare with a fair warning.** Let a suspect see you from a distance first. Surprise is low, so NeoAI
   adds nothing and the stock compliance rules apply.
3. **Flashbang.** Throw one near suspects and watch `stress` jump (4% to 41% for one at arm's length).
   Behind a wall the effect is much weaker. Shouting raises it too.
4. **Fire fight from cover.** Stay mostly hidden or far off. Expect `HOLD` and `AIMING` lines and a rising
   held-back count instead of constant fire.
5. **Head over cover.** Show only your head and watch `sees head`; they should aim there and miss more.
6. **Moving targets and moving shooters.** A running suspect should be badly inaccurate.
   **Watch the other side of this:** a suspect standing still a few metres away is far more accurate
   than in the stock game. If that is too harsh, raise `hand_error_degrees` under `[accuracy]`, or set
   `AimModel=0`.
7. **Weight.** Heavy guns are slower to swing and settle, a penalty the game itself does not have.
   If it feels wrong, set `weight_exponent = 0` under `[handling]`.
8. **Peek at a doorway.** Open fire from a doorway or a corner, then watch the suspects who saw you.
   Expect them to move a little and lean out rather than stand in the open. Look at what sticks out:
   it should be a head and a shoulder, and that is what you can hit.
9. **The other side of it.** A suspect who only ducks, or walks to and fro, or leans into a wall is a
   fault: note the level and send the log. `Placement=0` leaves leaning available but unused.
10. **Orders.** While officers are carrying out your orders, check that placement does not pull them
    off them (`SwatStep=0` keeps them where they are).
11. **Compare with stock.** Press **F7**: `NeoAI OFF (stock AI)`, readout stays, behaviour is the game's.

## Turning it off, and tuning

| | |
| --- | --- |
| **F7** | every behaviour change off / on |
| **F8** | readout off / on |
| Settings | `<game>\ReadyOrNot\Binaries\Win64\NeoAI\NeoAI.ini` |
| One feature | `[Features]`: `Stress`, `ShareStress`, `SurpriseSurrender`, `FireDiscipline`, `AimModel`, `FireModes`, `Lean`, `Placement` = 0 |
| Leaning | `[Lean]`: how far suspects and civilians bend; `[Placement]`: range, how far they move, traces a frame |
| Frame cost | `[Mod]`: `TraceBudget` (line traces a frame), `DecisionsPerFrame` |
| Everything | `[General] Enabled=0` (restart the game) |
| Remove | `scripts\uninstall.ps1` (also deletes the settings file and log) |

Saved changes to the settings apply within a second. `[Skills]` sets experience per archetype,
`[WeaponClass]` the few things a gun's own data does not say, and the lower-case sections tune the
decision model ([design.md](design.md)). `SurrenderSurprise` under `[Mod]` sets how caught out a
suspect must be. The old `[Weapons]` section is no longer read. Install never overwrites an
existing settings file; delete it and reinstall to get new defaults.

## Log

`<game>\ReadyOrNot\Binaries\Win64\NeoAI\neoai.log`, rewritten each launch. It always has one block
per weapon type handed out (the values read from it, and what NeoAI filled in) and a `cost over N
frames` line every 30 s, a `placement:` line when anyone placed themselves, and up to 60 `PEEK`
lines a level saying who chose what (all of them with `Trace=1`). Set `Trace=1` under `[Debug]` to record every shot decision, or `Survey=1`
for every AI's state every 10 seconds. If something looks wrong, send the log; for a crash also the
newest folder in `%LOCALAPPDATA%\ReadyOrNot\Saved\Crashes`.

**Do not launch with `-nosound`.** The one launch made that way crashed inside the game's sound
library while loading a mission. Launches without it did not crash.

## Scripted checks

One command builds, runs the unit tests, installs and runs every in-game check; the exit code is
the number of steps that failed:

    powershell -ExecutionPolicy Bypass -File scripts\tests\run-all.ps1
    powershell -ExecutionPolicy Bypass -File scripts\tests\run-all.ps1 -Offline        # no game
    powershell -ExecutionPolicy Bypass -File scripts\tests\run-all.ps1 -Only accuracy

| script (`scripts\tests`) | about | what it checks |
| --- | --- | --- |
| `stage.ps1` | 1 min | the staging aid does what it says: range, crouch, strafe, arming, traces |
| `accuracy.ps1` | 10 min | predicted hit chance against what the game counts, about 900 rounds |
| `silhouette.ps1` | 5 min | the model's body rectangles against what a bullet can strike, about 100 views |

The in-game ones need the game closed (they refuse otherwise) and the computer left alone. Each
launches through `test-game.ps1` and puts saves, game settings and `NeoAI.ini` back even when it
fails. Logs and tables go to `out\tests\`. A saved log can be judged again without the game:
`accuracy.ps1 -Analyze <neoai.log>`, `silhouette.ps1 -Analyze <neoai.log>`.

A new check is another `.ps1` in that folder (`run-all.ps1` picks it up), built on
`lib\GameTest.psm1`:

    Import-Module "$PSScriptRoot\lib\GameTest.psm1" -Force
    try {
        Start-GameTest -Settings @{ 'Debug/ShotLog' = 1 }   # NeoAI.ini keys as 'Section/Key'
        Open-Mission
        $r = Send-Stage 'list'                              # verbs: mod\src\stage.h
    } finally { Stop-GameTest }

Two `[Debug]` settings serve them, both off by default. `Stage=1` lets a script place characters,
arm them, make them strafe or crouch and scan a target, through a `stage.cmd` file beside the log.
`ShotLog=1` writes one `shot-record` line per AI round: predicted chance, conditions, and what
happened to it.

### How a hit is observed, and what that cannot tell

* A round counts as a hit when the game raises `Server_ApplyPointDamage`, `Multicast_TakeDamage`
  or `Multicast_DamageBlocked` for its target (a player in god mode raises only the last). A
  second witness is our own trace along the line the game broadcast for the round: the two agreed
  on every round but those through cover.
* **Through cover:** the game lets some bullets through walls and furniture. The model does not
  know which; those hits are the `cover` column and are left out of the judged gap.
* Only rounds NeoAI aimed are recorded. A shotgun shell hits if any pellet does.
* The target is the player in god mode or an idle suspect, placed by script: real fights have
  more movement, turning and half-seen targets than these.
* A suspect told to crouch by the stage does not always take the pose.

## Cost

With about 34 characters on the tested map, NeoAI took 0.6 to 0.7 ms a frame on average and up to
about 5 ms in the worst frames, tracing off. With leaning and placement, in short staged fire fights
it took 0.2 to 0.65 ms on average, worst 8 ms; line traces stayed near the 200 a frame budget (20 to
30 on average, 206 in the worst).

## Not in this build

* **Leans are not sent to clients** for suspects and civilians when you host co-op.
* Leaning was checked by engine screenshots and measurement, placement in staged fights on one
  mission; nobody has played a mission through with it.
* Changing fire mode plays no selector animation or sound.
* Reloading and choosing targets are still the stock AI's.
* AI do not yet pass on what they know to each other.
* Not tested: co-op, the F7/F8 keys themselves (editing the settings file live was tested), and
  the stress from screams and door breaches.
