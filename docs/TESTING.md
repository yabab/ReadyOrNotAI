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
    stress:on surrender:on discipline:on aim:on bursts:on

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
8. **Compare with stock.** Press **F7**: `NeoAI OFF (stock AI)`, readout stays, behaviour is the game's.

## Turning it off, and tuning

| | |
| --- | --- |
| **F7** | every behaviour change off / on |
| **F8** | readout off / on |
| Settings | `<game>\ReadyOrNot\Binaries\Win64\NeoAI\NeoAI.ini` |
| One feature | `[Features]`: `Stress`, `ShareStress`, `SurpriseSurrender`, `FireDiscipline`, `AimModel`, `FireModes` = 0 |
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
frames` line every 30 s. Set `Trace=1` under `[Debug]` to record every shot decision, or `Survey=1`
for every AI's state every 10 seconds. If something looks wrong, send the log; for a crash also the
newest folder in `%LOCALAPPDATA%\ReadyOrNot\Saved\Crashes`.

**Do not launch with `-nosound`.** The one launch made that way crashed inside the game's sound
library while loading a mission. Launches without it did not crash.

## Cost

With about 34 characters on the tested map, NeoAI took 0.6 to 0.7 ms a frame on average and up to
about 5 ms in the worst frames, tracing off.

## Not in this build

* **Leaning and placement.** SWAT already do the stock quick lean. Suspects and civilians use an animation
  set that ignores lean, so making them lean needs an animation change.
* Changing fire mode plays no selector animation or sound.
* Reloading and choosing targets are still the stock AI's.
* AI do not yet pass on what they know to each other.
* Not tested: co-op, the F7/F8 keys themselves (editing the settings file live was tested), and
  the stress from screams and door breaches.
