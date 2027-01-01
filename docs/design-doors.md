# Design: pulling a door towards you

A **press** of the use key is the game's own: it opens or peeks a door away from you, or closes it.
A **hold** opens or peeks it **towards** you, or, in the middle of a door that stands peeked away
from you, **closes** it. The hold has its own line in the game's prompt, worded as the game words
its own holds: "Hold <key> to Pull Door Open" or "Close Door" at the handle and "Hold <key> to
Pull Door Ajar" at the panel, with whatever key you have bound. A **double tap** checks the lock
where the game offers **Check Lock**, which is a hold without this, and its line says so.

`[Features] DoorPull=0` turns all of it off, and so does the master switch (Insert): the keys and
lines are then the game's.

## What the game does

* The use key (your `Use` or `UseOnly` binding) calls `ADoor::Interact` as it goes down. The door's
  two spots are the handle (`DoorOpenInteractableComp`: Open or Close) and the panel
  (`DoorPushInteractableComp`: Peek, and a hold that checks the lock). Double doors have their own
  pair, which moves both leaves.
* Check Lock is the second line of the panel of a single lockable door whose lock your team does
  not know. A press there only starts a timer: the key up within 0.2 s peeks, up later than that
  does nothing, and held 0.45 s checks the lock. A peek or a try of the door also makes the lock
  known. Double doors have no Check Lock.
* Each spot's prompt has four lines; the game fills up to three. NeoAI uses the fourth.
* The prompt that floats on the door (the game's **World Space Action Prompts** setting, on unless
  you turn it off) cannot draw a fourth line: the two functions that set and show its lines look
  for it under number 4 where the rest of the game passes 3. NeoAI passes 4 for the door it wrote
  a line on. It checks the two comparisons first, so a game update that fixes them is left alone.
  With the setting off, prompts are on the screen and the game draws four lines itself.
* A door swings either way. Opening or peeking, the game picks the angle away from whoever acts. A
  frame that lets it swing one way only (`bOneWay`) picks that way whatever side you are on.
* A door that hits someone as it opens springs shut and shoves them. A closing one opens again.

## What NeoAI does

* While the hold is on offer, the press is done when the key **comes up** (before the hold time,
  `[Doors] HoldSeconds`, 0.45 s as for Check Lock), so that the two can be told apart. Elsewhere a
  press acts on the way down, as before.
* Where Check Lock is offered a press also waits for a second one, `[Doors] DoubleTapSeconds`,
  0.25 s after the key comes up, and then peeks. A second press in that time, at the same panel,
  is the double tap: nothing moves, and as it comes up the game is given a hold that has run its
  time, so the check, its sounds and what your team learns are the game's own. A press held on
  there past the pull's time is the pull, or a press where there is none (a one-way frame).
* The line is the game's Check Lock line with its kind changed to a double tap, so the game words
  and translates it itself. It is put back as soon as you look away.
* For the pull it has the game open or peek the door as for a press, then turns the target angle
  about before the leaf has moved. Sounds, traps, locks, wedges and what the AI hear are the game's.
* A pull peek leaves the door ajar towards you, so the game words the spot in the middle of the
  door **Close Door** (after a press peek it says Open Door there). The press stays the game's and
  closes it; under it NeoAI offers **Hold to Pull Door Open**, which sends the leaf on the way it
  already stands. This is for a door you pull peeked yourself, until it is shut or opened wide.
* The other way about, at a door standing ajar away from you the game's press there is **Open
  Door** and it has no Close, so the hold is **Close Door**, the game's own closing. Whoever left
  it so: your peek, an officer's, or the level. One-way frames too.
* If you stand where the leaf will come, you first step back and aside (about 0.2 s), never round
  behind the door. If something is in your way, the door opens only as far as leaves you clear.
  `[Doors] StepBack=0`: you stay, and the door opens as far as there is room.

## Where the hold is not offered

| Where | Why |
| --- | --- |
| The prompt says Close (but for a door you pull peeked), or a second peek would shut the door | there is nothing to open |
| A one-way frame (the pull; an ajar one still closes) | the door cannot come towards you, or a press already brings it |
| You are bleeding and have a bandage | a hold of the use key dresses the wound |
| Locked (and known to be), wedged, broken | the game offers no Open either |

Across all the game's maps (from the map files) 20 doors of 2733 are one-way, all on Port, and
about half are lockable.

## AI

`[Features] AiDoorPull=0` turns the first two of these off, `BlockedDoors=0` the third and
`KickStun=0` the fourth.

**Officers, told to.** The menu of a door has one more line at its end, **Pull Door...**, with
**Pull Door Ajar** and **Pull Door Open** behind it, for the team and for one officer alike. The
game's own lines keep their keys. The order is the game's own Open Door in other words: who goes,
how they get there, queueing and the refusals are the game's, and only as their hand reaches the
door is it pulled and not pushed. Open Door pushes it, as before. A door they have pulled ajar can be
pulled the rest of the way by them or by your hold of the use key.

**Suspects, as they see fit.** Where a suspect pushes at an enemy through a door ("Doors and entry" in
[design-tactics.md](design-tactics.md)), a peek is pulled ajar and an opening pulled open by a
chance that goes by skill (`pull_ajar`, `pull_open` under `[tactics]`); otherwise they push it as
before, and at no skill does either way go. The practised look first whether a friend stands where
the leaf will come (`pull_look`). A door that will not come after all is pushed.

**The way the leaf comes.** Those of the puller's side who stand in it step out of it first, facing
as they were, for 1.2 s at most; you are never moved. It then opens as far as leaves everybody on
that side clear, and with no room at all it stays shut.

**Held shut.** The game shuts a door again that meets somebody as it opens, and lets whoever leans
on one that is ajar push it back. An AI whose push is stopped so by somebody on the far side takes
a moment (`blocked_seconds`) and then pulls it or kicks it (`kick_blocked`, by skill); if that does
not do it, the other. They kick only if their kind may (`[Breach]`; officers always may) and never
into one of their own. This goes for officers in the middle of the game's breach too. You have the
same two at hand: the hold, and the game's kick.

**Kicked open.** The game means a kicked door to hurt whoever it hits, but passes over your officers
and anyone who was touching the door already, which is whoever holds it shut. With NeoAI it hits
everybody its leaf reaches on the far side, suspects, civilians, officers and you: the game's stun for
a door, for 0.5 to 2.2 s (`kick_stun_low`, `kick_stun_high`; less near the hinge), and a shove away
from it (`kick_shove`). Your own kick does the same. With a ballistic shield in your hands you are
only shoved: the game lets nothing but gas stun you behind one.

A pulled door is otherwise in the state a door is in when someone on the far side opened it, which
the AI handle as they always have.

## Grenades through a door

`[Officers] GrenadesDeeper=0` turns this off. Numbers: `[throwing]`. Rule: `core/src/throwing.cpp`. Game side:
`mod/src/breachthrow.cpp`. What the game does: [tactics.md](stock-ai/tactics.md), 4, "Breach grenades". Not yet seen
in game.

> "Improve AI grenade throwing behavior during breaches. See if it's possible for the AI to throw stinger and gas
> grenades farther into the room; possibly near its center or near the suspects if their location is known. Flash and
> 9-Bang Flashes still have use if thrown near the door before a breach, but also give the AI the ability to throw
> Flash and 9-Bang Flashes deeper into the room if they know no one is holding the door while they enter. Grenades
> fired from launchers don't have this problem and shouldn't be changed."

The game has every hand-thrown breach grenade fly to the middle of the doorway and roll on from there. It never picks a
place. NeoAI carries the same flight on, from the doorway to a spot in the room, and lets it drop there. That is all it
changes: the order, who throws, where they stand, the animation, the fuse, and that nobody goes in before the bang are
the game's, and so is the order's data. It goes for each way of opening (open, kick, shotgun, ram, C2, move and clear,
a door that is open already), for either team and for one officer.

**Where to.**

* **Stinger and CS gas**: near the suspects the officers know of in the room behind that door, where most of them are
  together (`together_cm`); with none known, near the middle of the room, which is the mean of the game's own places in
  it.
* **Flashbang and 9-bang**: by the door, as the game has it, unless the door is known to be free. Then as the others.
* Anything else (smoke, and what mods add) is left alone.

**What they know** is what the officers have in memory between them, with what you see, what your wand sees and what an
officer's mirror sees under a door. It is never where a suspect is, only where they were seen or heard. A suspect counts
as a place to aim at while they can be no further than `doubt_cm` (15 m) from there, and that grows by a metre a second:
about 15 s after they were seen, less after a sound. One who has given up or is down is not aimed at.

**Holding the door**: a suspect seen within `holding_cm` (4 m) of the doorway on the far side, or seen further in but
turned to it (`watching_degrees`). **Known to be free** takes a look: `swept_share` (85%) of eight places by the door on
the far side, the corners to both hands among them, seen by somebody within the last `fresh_seconds` (12 s), and no
suspect near it or turned to it in that. A look is an officer's or your own eyes through the door while it is ajar, open
or gone, your wand under it, or an officer's mirror under it. A suspect who was heard since, and who may have come to the
door by now, takes that back. No look means not known, and not known means by the door.

**Whether it can be thrown there.** The spot is on the navigation mesh (open floor, not in a cupboard), in that room and
on that storey, 2 to 10 m from the doorway (`nearest_cm`, `farthest_cm`). The way there has to be free for the grenade: an
arc, flat first and then higher over furniture, swept with a ball of 6 cm against walls, frames, the leaf, ceilings and
things. If the wanted spot is not to be had, the next nearest is tried, twelve at most (`tries`): so round the corner of an
L-shaped room it goes as near as the doorway lets it. Suspects nobody can get within `beside_cm` of: the middle of the
room. Nothing at all, as in a closet: the game's own throw.

**Their own side.** Every spot is further from the stack than the doorway, and it drops there without a push, so it does not
come back at them. It lies there before the fuse ends or the spot is not taken. It is not thrown within `friend_cm` (7 m) of an
officer or you if already in that room. Their masks and goggles count as ever: without a mask, officers still
walk into their own gas, but it is now further from the door.

**Civilians** make no difference to it, known of or not, as in the game.

Each throw gets a line in the log (`Breach throw: ... throws a ...`): who, what, which door and order, what was
known, and where it was aimed or why it was left to the game; and a second one when it goes off, with how far
from that.

## Charges

`[Features] ChargeHits=0` turns this off, `ChargeHitsCivilians=0` leaves civilians out of it. Numbers: `[charge]`. Rule:
`core/src/charge.cpp`. Game side: `mod/src/charge.cpp`. What the game does, and who is missed:
[attacks-and-noises.md](stock-ai/attacks-and-noises.md), 3, "The blast of a charge". Not yet seen in game.

> "C2 doesn't always take out a suspect standing right behind the blown door. [...] Suggested fix: when a charge blows, check
> everyone within 3 m on the far side; whoever the blast missed but has a clear line from the middle of the door at chest height takes
> the game's normal 100 damage."

The game's blast starts 5 cm off the floor and anything low shields from it. NeoAI leaves that blast as it is, and straight after
it deals the same damage to whoever it passed over, if they

* are on the **far side**. The charge faces the side it was set from, and the game's own blast goes by that too. Of a door that is ajar or open they
  have to be past the leaf as it hangs and past it as it is when shut, so that nobody stacked along the wall counts as
  behind it. Of a double door, the leaf with the charge on it counts.
* are **within 3 m** (`reach_cm`) of the middle of that leaf, which is as far as the game's blast goes;
* are **in the open**: at least two (`parts`) of head, chest, hips and both upper arms are in a straight line from the middle of
  the leaf, 130 cm above its foot (`chest_cm`) and 20 cm off it (`off_cm`).

**What is in the way.** Whatever stops sight does: walls, a shut cupboard, and furniture as far up as it goes. So a low box, a desk or a bed
shields nobody who stands behind it, and somebody who crouches behind a solid counter is shielded, as they would be from fragments.
Somebody else in the line shields too (`body_cm`): the one in front takes it. The door that is blown, its other leaf and its frame never do, nor
the pieces, which fly only after the blast.

**Nobody takes it twice.** The blast is one call for each charge, however often the charge is reported. NeoAI notes whom the damage reaches during that call;
reached is hit, whatever it then cost, and only the others are looked at, once, when the call is over.

**How it is dealt.** By the function the blast itself ends in, with the blast's own amount, damage type, maker and charge. So the score, whose
kill it is, what clients see, friendly fire, and what it does to morale and stress are those of any charge. It comes before the door flies
apart and before the knockdown, as the blast does.

**Who.** Everybody, as with the game's blast:

| | |
|---|---|
| Suspects | hit; with 160 to 190 health that incapacitates them |
| Civilians, hostages and a VIP among them | hit, and with their 100 health they die, unless `ChargeHitsCivilians=0` |
| Officers and you, on the far side | hit; not with the game's friendly fire off |
| Surrendered or arrested | hit: the blast does not ask |
| Playing dead | hit |
| Dead, unconscious or incapacitated already | left alone |

`ChargeHitsCivilians=0` spares them NeoAI's share only. The game's own blast still kills the ones it reaches.

With `Log=1` each charge has a line (`C2: ... is blown, set by ...`) and one for everybody within 5 m: health before and after, whether the
game's blast hit them, what was in its way if not, and whether NeoAI did or why not.

## Their own traps

`[Features] OwnTraps=0` turns this off.

The game sets traps on doors for the suspects and never tells the suspects. Its own officers cannot
trip a wire; suspects can, and whatever NeoAI had them do at a door asked nothing about a trap. With
this on:

* **They know.** Every live trap on a door is known to all suspects (the game's own flag for it, looked
  at twice a second). The game's route rules for suspects already leave such doors out, and its own
  opening of doors now refuses them.
* **They go round.** Planning a way through the building, a trapped door counts as so much further to
  walk (`disarm_detour_cm`, by skill, give or take 30%), so any way round no longer than that is
  taken. Following a friend, giving ground, setting an ambush or charging, it is no way at all.
  Plain moves that the game would lead through the door are asked for again by its rules for suspects,
  and its flanking move, the one of its moves that allowed trapped doors, goes by them too.
* **Or they take it off.** One going at you who has no better way may disarm it: a chance between
  `disarm_low` and `disarm_high` by how much they want to get at you, and they stay of one mind about
  one door. They do it as your officers do: at the trap, with the same animation and the door ajar if
  the trap is on its far side. It takes them about 7 to 14 s by skill (`disarm_pace`). Then they go
  in as through any other door. An enemy in view or a hit, and they leave it, live.
* **Or they stay.** Otherwise they hold the door and watch it. A locked door with a trap on it is
  always left.
* **Whatever else happens**, a suspect does not open, pull, peek or kick a door with a live trap, and
  their feet do not trip its wire. The log says so when it comes to that, with who and where, and it
  says who set off any trap that goes off.

Shooting a door to pieces or blowing it up still sets the trap off, whoever does it. Civilians are not
told, but NeoAI no longer has them open or kick a trapped door, as the game's route rules never led
them through one. When a suspect takes a trap off you get the points for it, which you could not earn any
more, and no message.
