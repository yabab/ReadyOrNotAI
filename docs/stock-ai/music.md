# Music in the levels

Which levels have music that people in them would hear, how loud it is and what turns it off. For what NeoAI makes
of it see `../design.md`, Hearing. **C** = confirmed in the game's data or code, or measured; **I** = inferred.
Read 2026-12-31, build 1.6.1. Not yet seen in the game.

The stock AI takes no notice of it: its hearing knows distance alone (`attacks-and-noises.md`). **C**

## The two that drown everything

| | Overdrive | Neon Tomb |
|---|---|---|
| Level | `Throttle` (`LD_Throttle` is named so) **C** | `Club` (`LD_Club`) **C** |
| Sound | event asset `Throttle_Hard_Rock` **C** | `Club_Music_Speakers_Big` **C** |
| Held by | `BP_Throttle_HardRock_C`, a Blueprint of `ABaseTriggerable`, component `Sound`, in `Ron_Throttle_Audio` **C** | an `AFMODAmbientSound` in `RoN_Club_Audio` **C** |
| Where, cm | 1488, -3529, 445 **C** | 22, -913, 938, high up in the dance hall **C** |
| Reach as set | 5 to 150 m **C** | 5 to 120 m **C** |
| Turned off by | the player using that same actor: `MusicSwitch` | the DJ's mixer, `BP_DJMixer_Master_C` ("Turn Off Music"), held 1.5 s |
| Which does | `SetPaused(true)` on the sound, and global parameter `ThrottleMusicSTART` = 1 **C** | its own `Volume` to 0, which the level's script puts into global parameter `MasterZackVolume` every tick **C** |
| On again | the same way: `SetPaused(false)` **C** | the same way: `Volume` to 1 **C** |
| Shot at | nothing: neither has a handler for damage **C** | |

Both start on. The hard rock begins once the level's audio areas are up. **C**

**Lesser speakers repeat them.** Overdrive has six more places with `Throttle_Hard_Rock_SP`, Neon Tomb twenty-odd with
`Club_Music_Speakers_Small`, `_Mid`, `_Occluder` and the sauna's own. They carry the main sound on (an FMOD
transceiver): with it paused, the hard rock's are silent. **C** One of them in Overdrive follows the player about.

**Whether the sound is playing says nothing.** The ambient sounds hang on `AReadyOrNotAudioVolume`s, whose tick
(`4A23790`) plays and stops them by whether the *player's camera* is in the area, and the FMOD plugin stops what is
out of reach. **C** Read the switch instead: `UFMODAudioComponent::GetPaused`, and
`UFMODBlueprintStatics::GetGlobalParameterByName`. At `MasterZackVolume` 0.5 the club is already 43 dB quieter. **C**

How loud the player hears it where is set by those areas and their parameters, placed by hand. They follow the
player's camera, so they cannot be asked about anybody else. **C**

## How loud it all is

Measured from the game's own banks, without the game: `scripts/research/music_loudness.py` (20 s; `--check` exits 1
when the two below no longer stand out or their switches no longer silence them). Mean of the first minute, dB
below full scale, every other setting as the bank has it. **C** as a comparison; what the game's areas and mix make
of it in play is **I**.

| Sound | 5 m | 10 m | 20 m | 40 m |
|---|---|---|---|---|
| **Neon Tomb, big speakers** | -21 | -22 | -24 | -28 |
| **Overdrive, hard rock** | -18 | -19 | -21 | -24 |
| `WetMarket`, mariachi in a car | -24 | -30 | -39 | -56 |
| `Streamer`, the streamer's song | -25 | -37 | none | none |
| `Dealer`, rock in the garage | -26 | -30 | -111 | none |
| `Meth_Apartments`, through a wall | -29 | -31 | -34 | -43 |
| `Pier`, alien cups | -31 | -35 | -45 | none |
| `Narcos`, stereo | -31 | -47 | none | none |
| Valley of the Dolls (`Valley`), pop song | -32 | -32 | -36 | -46 |
| `WetMarket`, rap | -35 | -39 | -51 | none |
| `Pier`, carousel | -35 | -37 | -44 | -74 |
| `FastFood`, van | -35 | -39 | -48 | -112 |
| `Tower`, piano | -37 | -40 | -47 | -102 |
| `FastFood` restaurant, `Agency` store, `Gas` jukebox | -44 to -49 | -49 to -54 | -61 or less | none |

`Boat`'s lounge music can be turned off as well (`Interact_Boat_LoungeMusic_C`), and is quieter than any of these. **C**

So the reach a sound is given does not tell how loud it is, and neither does its name. NeoAI knows the two by the
names of their sounds (`kTunes` in `mod/src/music.cpp`): a level that plays one of them again is covered, and new loud
music has to be measured and added there, with what turns it off.
