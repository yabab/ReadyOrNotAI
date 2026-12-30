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
