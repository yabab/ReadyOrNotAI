# Design: pulling a door towards you

A **press** of the use key is the game's own: it opens or peeks a door away from you, or closes it.
A **hold** opens or peeks it **towards** you. The hold has its own line in the game's prompt, worded
as the game words its own holds: "Hold <key> to Pull Door Open" at the handle and "Hold <key> to
Pull Door Ajar" at the panel, with whatever key you have bound.

`[Features] DoorPull=0` turns it off, and so does the master switch (Insert).

## What the game does

* The use key (your `Use` or `UseOnly` binding) calls `ADoor::Interact` as it goes down. The door's
  two spots are the handle (`DoorOpenInteractableComp`: Open or Close) and the panel
  (`DoorPushInteractableComp`: Peek, and a hold that checks the lock). Double doors have their own
  pair, which moves both leaves.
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
* For the pull it has the game open or peek the door as for a press, then turns the target angle
  about before the leaf has moved. Sounds, traps, locks, wedges and what the AI hear are the game's.
* If you stand where the leaf will come, you first step back and aside (about 0.2 s), never round
  behind the door. If something is in your way, the door opens only as far as leaves you clear.
  `[Doors] StepBack=0`: you stay, and the door opens as far as there is room.

## Where the hold is not offered

| Where | Why |
| --- | --- |
| The prompt says Close, or a second peek would shut the door | there is nothing to open |
| A one-way frame | the door cannot come towards you, or a press already brings it |
| The panel of a lockable door whose lock nobody knows | a hold there is the game's **Check Lock**. Once the lock is known the pull peek appears. `[Doors] PullPeekOverLockCheck=1` gives the hold to the pull instead. The handle's pull is offered either way |
| You are bleeding and have a bandage | a hold of the use key dresses the wound |
| Locked (and known to be), wedged, broken | the game offers no Open either |

Across all the game's maps (from the map files) 20 doors of 2733 are one-way, all on Port, and
about half are lockable.

## AI

A pulled door is in the state a door is in when someone on the far side opened it, which the AI
handle as they always have: nothing of theirs is changed. NeoAI's own door handling reads the
doorway, not which way the leaf went. The check has seen a path found through a pulled door, an
officer walking through it and closing it, and a door pulled into an officer springing shut as
the game does.
