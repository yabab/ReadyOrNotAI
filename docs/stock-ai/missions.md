# VIPs, objectives and the end of a mission

Read 2026-12-31 for `docs/design-vip.md`, statically. **C** confirmed in code or data, **I** inferred.

## VIPs

- Maps with one: `RoN_Lantern`, `RoN_Throttle`, `RoN_WetMarket_BarricadedSuspects_Core` (The Fifth
  Gate), all plain `ACoopGM`. Lantern's and WetMarket's is a suspect, Throttle's a civilian. C.
- What makes one: `ACyberneticCharacter::bCanBeEscorted` (`+0x27D8` bit 0), from the roster row. C.
- `AReadyOrNotCharacter::EscortedCharacter` (`+0x1288`) and `EscortedByCharacter` (`+0x1290`) are the
  pair; `APlayerCharacter::Server_Escort` and `Server_CancelEscort` make and break it. C.
- `BP_Throttle_VIP_EscortZone_C` stands on all three maps. Somebody with its `ObjectiveTag` walking in
  completes the escort objective. Each tick it fails its `Fail objectives` once a character of its
  `VIPSpawner` list is dead or incapacitated. C. What that list holds on each map: not read.
- Escorting: `UEscortSetup::SpeedModificator` (`+0x54`) and `MaxEscortSpeed` (`+0x50`), applied in
  `GetMaxSpeed` (`4BCCBE0`) to anybody. The player's tick takes x0.6 more, for walking and crouched
  (`4B677F4`). Both ask `IsEscorting` (`4E9AD70`). C.
- "Escort" is offered from behind only (`4B09320`: the way they face against the way to the player, dot below
  -0.15). Otherwise the prompt (`4E87540`) and the use key (`4E99C40`) go on to carrying: `CanBePickedUp`
  (`4E83680`), and `CanCarryCharacter` (`4E84E30`) as it begins (`4EB0F10`). No squad order carries
  anybody. C.

## Tabled suspects

`MinSuspects` and `MaxSuspects` by level and difficulty (Casual / Standard / Hard). C.

| Level | |
|---|---|
| WetMarket | 8-9 / 10-11 / 12-14 |
| Lantern | 11 / 11-13 / 13-15, a VIP and two in restraints among them |
| Throttle | 4-5 / 6-8 / 8-9 |

The spawner (`4A34A40`) asks an object (`4E8CBD0`) for them: vtable `+0x2B8`,
`int (this, FString* Key, int Fallback)`, which frees the key. C.

## Objectives

- `AGameState.MissionObjectives` (`+0x560`), with `OnMissionObjectivesUpdated` at `+0x570`.
- The check of an objective (vtable `+0x718`) runs only for those **in progress** (`4DDD960`), so
  nothing that happens later unticks one. C.
- `AObjective` itself never completes: its check (`4EBC4F0`) only calls `TickObjective_BP`. C.
- `Multicast_UnlockObjective` (vtable `+0x710`, `4EA1550`) clears `bHiddenObjective`, has the lists
  drawn again and puts the name on screen, whether or not it was hidden; `UnlockMethod` 3 keeps the
  notice back. C.
- A failed objective ends the mission only with `bFailureEndsMission`. No VIP objective has it. C.

## Events of a level

`UMissionEventSubsystem` keeps the events (gameplay tags) that have been fired: `FireEvent(Tag, bAllowRefire)`,
`HasEventFired(Tag)` (`4DC5260`, walks the list at `+0x30`, count `+0x38`), all reflected. C. Nothing was found that
takes one off the list. It is a world subsystem, so a level begun again has a new, empty one: five starts in a row of
Overdrive in one saved log each came with another world. C the class, I that no restart keeps the world.

`Events.ActiveShooter` opens the killing of civilians: the preset "Target Next Civilian" (`AP_TargetNextCiv`)
asks for it, and for the character tag `ActiveShooterOverride`. D. Elephant and No Good Deed fire it from their own
scripts.

**Mirage at Sea: the Sheik's order.** The script of `RoN_Boat_BarricadedSuspects` asks every frame, and fires
`Events.ActiveShooter` once, when all of this holds: D

- the Sheik (`sp_m_oligarch`, tag `IsOligarch`) is up and free (`IsActive`);
- `Events.OligarchTriggered` has been fired (the level's own conditions: the Sheik overstressed and not in custody, and
  a count of characters), or they have been there for `ASTimeBeforeTargetingFirstCivilian`, 120 s;
- by their own targeting component no friend was stunned or killed for 60 s, and no enemy seen for 30 s.

From then on the guards with that tag (`sp_m_securityheavy`) go for the civilians. So this event is the order, and not
`Events.OligarchTriggered`, which is only one of its causes and can come without it. `Events.OligarchCommand` belongs to a
world action that is switched off. With the Sheik arrested or dead first, the order never comes. `aimless.cpp` asks
`HasEventFired` four times a second, and once more before each burst. What the player sees or hears of the order was
not looked for.

## The end

`ACoopGM`'s check (`4BFBE20`) asks the scoring (`4DC50C0`) for *cleared*, *soft cleared* and *failed*:

- cleared, or the co-op state (`ACoopGS+0xA60`) at 2: the mission ends;
- else soft cleared with that state at 0: leaving is offered, and it becomes 1. An objective in
  progress of level *Primary* holds that back.

Leaving by hand (`4A02FD0`) takes the vote, or goes straight to `ExfiltrateMission`. C.

A score bonus with `bEnabled` off counts neither towards the total nor towards *cleared*. C.

## Who can hurt whom

`TakeDamage` asks vtable `+0x778` (`4EB46D0`), which asks the game mode (`+0x950`):

- `ACoopGM` (`4BFB0E0`) refuses damage between two different AI who are both officers (teams 1, 2 and
  5). Suspects and civilians have no such protection from their own side. C.
- Every mode (`4ECC330`) refuses it within a team if the shooter has `bNoTeamDamage`. No native code
  sets that. C.

```
4DC50C0  48 89 74 24 18 4C 89 74 24 20 41 57 48 83 EC 20 4D 8B F0
4E8CBD0  48 83 EC 38 48 8D 44 24 40 48 89 44 24 28 48 8D 15
B2E5E0   48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 ED
B8B370   48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 41 8B D8 48 8B 0D
```
