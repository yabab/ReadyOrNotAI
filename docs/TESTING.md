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
    stress:on surrender:on discipline:on aim:on

`UNAVAILABLE` after discipline or aim means the fire hook did not install; send the log.

Over the nearest AI (up to 8 within 40 m; **the labels show through walls**, so they spoil the map):

| Line | Meaning |
| --- | --- |
| `SUSPECT amateur  unaware` | role, experience, what they know: unaware, suspicious, alert, searching, ENGAGED, compliant, down |
| `stress 12%  morale 100%  ammo 20/20 +3` | stress, morale, rounds in the gun / capacity, spare magazines |
| `hit 48% (believes 61%)  shots 3 held 5` | real chance the next shot lands, what this AI thinks it is, shots taken and not taken. Shown while they are shooting or want to |
| `give-up odds 55%  surprise 60%` | shown for a caught-out suspect who has not decided to give up |
| `gave up earlier, resisting again (stock AI)` | surrendered, then the game's own behaviour had them resume; NeoAI will not offer it again |
| `REACTING` | has noticed you, not yet acted |
| `HOLD: odds too low` / `cannot see them` / `friendly in the way` | why they are not firing |
| `AIMING: stop and settle` | stopping to improve the shot |
| `FIRING` | taking the shot |
| `GAVE UP` | surrendered through NeoAI |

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
5. **Moving targets and moving shooters.** A running suspect should be badly inaccurate.
   **Watch the other side of this:** a suspect standing still a few metres away is now far more accurate
   than in the stock game. If that is too harsh, raise `hand_error_degrees` under `[accuracy]`, or set
   `AimModel=0`.
6. **Compare with stock.** Press **F7**: `NeoAI OFF (stock AI)`, readout stays, behaviour is the game's.

## Turning it off, and tuning

| | |
| --- | --- |
| **F7** | every behaviour change off / on |
| **F8** | readout off / on |
| Settings | `<game>\ReadyOrNot\Binaries\Win64\NeoAI\NeoAI.ini` |
| One feature | `[Features]`: `Stress`, `ShareStress`, `SurpriseSurrender`, `FireDiscipline`, `AimModel` = 0 |
| Everything | `[General] Enabled=0` (restart the game) |
| Remove | `scripts\uninstall.ps1` (also deletes the settings file and log) |

Saved changes to the settings apply within a second. `[Skills]` sets experience per archetype,
`[Weapons]` the accuracy of each weapon class, and the lower-case sections tune the decision model
([design.md](design.md)). `SurrenderSurprise` under `[Mod]` sets how caught out a suspect must be.
Install never overwrites an existing settings file; delete it and reinstall to get new defaults.

## Log

`<game>\ReadyOrNot\Binaries\Win64\NeoAI\neoai.log`, rewritten each launch. Set `Trace=1` under `[Debug]`
to record every shot decision, or `Survey=1` for every AI's state every 10 seconds. If something looks
wrong, send the log; for a crash also the newest folder in `%LOCALAPPDATA%\ReadyOrNot\Saved\Crashes`.

## Not in this build

* **Leaning and placement.** SWAT already do the stock quick lean. Suspects and civilians use an animation
  set that ignores lean, so making them lean needs an animation change.
* Weapon accuracy comes from per-class numbers in the settings file, not from each gun's own stats: the
  game's spread values read near zero on the AI weapons checked.
* Reloading and choosing targets are still the stock AI's.
* AI do not yet pass on what they know to each other.
* Not tested: co-op, the F7/F8 keys themselves (editing the settings file live was tested), and
  the stress from screams and door breaches.
