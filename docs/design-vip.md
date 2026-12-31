# Design: suspects who come for a VIP

## The request, in your words

> The game should spawn (in the outskirts of the map) a new group of enemies (matching the faction
> count for the map and their proportions, factions should be spawned separately at different spots)
> that roam the level in search of the VIP when you start escorting them if you've brought order to
> chaos (all suspects have been arrested, incapacitated or killed) or the enemy count in the map is
> below a certain threshold. This threshold should be a RANDOM percentage between 20% and 40% of the
> map's tabled number of suspects for the active difficulty. It needs to be random because I don't
> want players cheesing this value by knowing it before hand.
>
> TOC should let you know using a special line. If order hasn't been brought to chaos when escorting
> the VIP starts, but the remaining enemy count is under the threshold, the remaining enemies should
> also start roaming alongside the freshly spawned enemies from where they are. If order hasn't been
> brought to chaos when escorting the VIP start and the remaining enemy count is over the threshold,
> enemies don't change their behavior at all.
>
> If enemies find the VIP completely unattended, they kill them. If they find the VIP near you, they
> try to attack you first; but the VIP may still end up dead in the gunfight if you don't protect it
> or outmaneuver them. If the VIP is killed, the player then must finish the mission with the task of
> extracting the VIP failed or extract manually. The spawned enemies MUST NOT untick the Bring Order
> to Chaos objective if it's been already achieved. However, the death of the VIP must not trigger the
> end of the mission if all evidence has been secured, suspects and civilians have been restrained and
> there's nothing else to do. Manual extraction is the only way out and perhaps a new fresh objective
> should be added to let the player know that.
>
> In order for this to work, the movement speed penalty from escorting must be removed. Escorting the
> VIP forces the use of the secondary weapon, but doesn't reduce movement speed at all.

And: "Make this as modular as possible, the next task ('On Call' game mode) will feature VIP's
randomly and any NPC should be possible to become a VIP."

And, after playing the first package of 1.3.0, which was never uploaded:

> Reinforcements for the VIP Hunt gameplay loop should actually be spawned scattered around the map.
> Otherwise they tend to take the same path towards the team due to their pathfinding algorithm.

> Disable carrying the VIP NPC without disabling carrying normal suspects and civilians. VIP NPC's
> should only be able too be escorted.

## State (2026-12-31)

Built, and in 1.3.0. **Changed since it was played and not yet seen in the game**: everyone comes in alone and
scattered, nobody unarmed among them, the last of the escort's slowness, no carrying of VIPs. The rules are unit tested (`tests/test_hunt.cpp`). Played by the user on two maps,
one session, from its log:

* Throttle: set off with nobody left of 9. 7 came in, 81 m on foot from the VIP; the VIP got out.
* Lantern: set off with 3 left of 15. 10 came in, 37 m on foot from the VIP, and the 3 joined them. One
  found the VIP with nobody there 41 s later; the level ended soon after.

**Not seen in the game**: a VIP killed, and with it the failed escort, the mission that stays open and
"Extract Manually"; WetMarket; more than one faction. `scripts/tests/vip.ps1` has not been run. How the
game itself handles VIPs, objectives and the end of a mission is in `stock-ai/missions.md`.

## The parts

| Part | Does | Knows nothing of |
|---|---|---|
| `mod/src/vip` | who is a VIP, who has them, whether they are here, safe or lost; lifts the escort's slowness; keeps them from being carried | hunts, levels |
| `core/hunt.h` | every rule and number: threshold, size, ways in, where to look, whom to shoot | the engine |
| `mod/src/hunt` | sends them in, walks them round, hands `fire.cpp` a target | where VIPs come from |
| `mod/src/mission` | keeps the mission open, adds an objective, puts a line on the screen | who was hunting |

**Being a VIP is a role.** The game's own are whoever has `bCanBeEscorted` when the level starts.
`vip::Designate(agent)` gives it to any other suspect or civilian, and everything here follows from
that alone. A mode that decides for itself when one is safe says so with `vip::MarkSafe(id)`. 'On
Call' needs those two calls and `mission::AddObjective`.

## When they come

Looked at **each time somebody sets off with a VIP**, until they have come once for that VIP.
*Tabled* is `MaxSuspects` of the level for the difficulty, read the way the game's spawner reads it.
*Standing* is every suspect neither down nor in custody, VIPs left out. The threshold is drawn once a
mission, `[hunt] threshold_least` to `threshold_most` of tabled.

| Standing | What happens |
|---|---|
| none | a group is sent in |
| under the threshold | a group is sent in, and those left go looking too, each from where they are |
| at or over it | nothing |

Setting off with 6 left and shooting 4 on the way changes nothing until you let go of the VIP and
take them again. That is the request as written ("when you start escorting them").

## Who comes, and where

As many as a share of tabled, drawn between `size_least` and `size_most` (0.5 to 0.8). The request
gives no number; this is mine. Shared out by faction as the level's own suspects were, at least one of
each, and drawn from the same roster rows, so weapons, armour and skill are that faction's. VIPs do
not count towards the shares, nor does anybody who was never seen with a gun: Lantern lists its two
prisoners (`sp_lantern_restrained`) as suspects and has them in restraints only later. The row alone
does not tell: five rows of other levels name no weapon either, `sp_m_cartel_pistol` among them.

Each comes in alone, all over the level, and looks for the VIP on their own. As first played, a whole faction
came through one way in at the edge of the level and then all took the same shortest path. The ways
in are the level's own spawn points, at least `police_cm` from every officer and out of their sight, and
`walk_cm` from the VIP on foot with a whole path there. Of those each gets the one furthest from where
the others came in, or any that is `apart_cm` from all of them, and rather not one by the way out. With
fewer ways in than people one is used again. Where a level
has nowhere that far off (Lantern's spawn points lie within 26 by 26 m), the two distances shrink to
`ease_least` over `ease_seconds`; into the sight of an officer nobody ever comes in. A party with no
place at all waits, up to 90 s, for you to move on. The ways in are gone round once for everybody, and
one is placed or spawned a frame.

TOC says "Be aware of potential reinforcements of hostile cells. Adapt and neutralise without delay,
secure the area." It is a line the game ships (`TOC_FISA`, `StartGeneric_9`), with a line of text on
the screen that names the VIP.

## What they do

They do **not** know where the VIP is. Each goes from place to place (spawn points, cover,
doorways), looks round at each, prefers what is near, ahead and not looked at lately, and goes at once
to where they saw or heard something themselves. A fight, a search for somebody they lost, or a wound
takes them out of this and they come back to it after. They do not set up ambushes: they have come to look.

| In view | They |
|---|---|
| you or an officer | fight you, as any suspect does |
| the VIP held by somebody, or police known within `attended_cm` in the last `known_seconds` | go up to them and look for whoever that is |
| the VIP and nobody else for `doubt_least` to `doubt_most` seconds | stop and shoot, with their own aim and odds |

A suspect holds fire when another suspect is in the line. One who came for a VIP does not do so for
the VIP: rounds meant for you can hit them.

## If the VIP is lost

* The escort objective fails. The game's own zone does that too where it is set up to.
* The mission no longer ends by itself. The game's check is told the mission is not *cleared*, so it
  offers to leave, as it does when something is left undone, and waits. The score, the results and
  the tablet still get the truth.
* An objective, "Extract Manually", is added. It is ticked when you leave, and is worth nothing.

**Bring Order to Chaos** cannot be unticked: the game only ever looks at objectives in progress. If it
was not ticked yet, those who came have to be dealt with for it as well. Arresting or killing them
adds nothing to the score, and they are not wanted for clearing the mission.

## Escorting

The game slows whoever escorts somebody twice, and NeoAI lifts both (`[Features] EscortSpeed`):

* one number and a cap in the settings of its escort component, for everybody (x0.8, 800 cm/s);
* x0.6 more for the player, written into their own tick (`4B677F4`). As first played this one was missed, so you still
  walked at 60%. The tick asks whether you are escorting, and is told no at that one place.

NeoAI's own x0.6 for AI is now x1. The forced sidearm is untouched, and so is how fast you can look
round (`EscortHorizontalLookSensitivity`), which the game turns down while you have somebody.

A VIP cannot be carried while `VipHunt` is on: the game is told they cannot be picked up, by the prompt
and again by the carrying itself. Everybody else can be. "Escort" shows when you stand behind them, as
the game has it; from the front there is now no prompt, where it used to offer carrying.

## Settings

`[Features] VipHunt`, `EscortSpeed`, and `[hunt]`. Needs `Senses`.

## Not known yet

* Whether they now come at you from all sides, how long they take to find you, whether there are the
  right number of them.
* Throttle's table is small (8 to 9 on Hard), so the threshold there is 2 or 3 suspects.
* As a client in co-op nothing of this runs. As the host the other players' TOC line and objective
  should reach them, which is not checked.
