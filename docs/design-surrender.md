# Design: one decision to surrender

## The goals, in your words

> 1. Randomization. Ready Or Not is a game that heavily relies on RNG and we want to honor that in
>    this mechanic: every encounter with a suspect or civilian should be uncertain and go in
>    different ways.
> 2. Suspects are the antagonists of the game and the ultimate goal is to force them to surrender and
>    arrest them cleanly. But every encounter with one or more suspects should end in a different way:
>    surrendering, fake surrendering, opening fire, retreating, setting up an ambush, advancing to
>    engage the player preemptively, taking a civilian hostage or any of the other behaviors they have
>    in vanilla.
> 3. Civilians are the goal: you're not a soldier in Ready Or Not, you're a police offer. Preserving
>    life and saving innocents is the reason you're doing the job. However, civilians are not trained.
>    They can and should act as complications sometimes. If bullets start flying, they may run or hide.
>    Having a civilian running around an active firefight is extremely dangerous. Having them run and
>    hide can lead them into the arms of suspects. They may hesitate, resist or retreat when you ask
>    for compliance instead of surrendering; which could take your attention off of more dangerous
>    threats like actual suspects.
> 4. In some levels, suspects disguise as civilians and that puts a completely new spin on the
>    gameplay. You may have trained yourself to ignore them, and now all of a sudden you're being shot
>    by an apparent civilian.

"The possibility of interesting outcomes should always be there. The player may mitigate the chance
of something weird, dangerous or strange happening by employing tactics such as LTL weapons,
flashbangs, stingers and gas, approaching from behind or surrounding someone; but it's never a
certainty." And: "there's a right way to play to achieve compliance; but even then a chance for
something interesting to happen is always there."

## Who does what (2026-12-31)

Most of this was there already, NeoAI's or the game's. What was missing or in the way is marked
**new**. Built 2026-12-31; `refusals.ps1` checks the new parts in game.

| Suspects | By whom |
|---|---|
| Give up, stall, back away, turn on you, fake it | the draw, sections 1 to 4. Its odds are as they were |
| Argue | the game's own action. NeoAI took it for a surrender by its name and refused it; **new:** allowed, but for one who is faking or fighting |
| Lie in wait | `ambush.cpp`, until now only for those who *heard* a fight. **New:** half of those who back away or get out of sight set one up once nobody has them in view |
| Come at you first | the tactics (advance, flank, the drugged charge) and the game's own push |
| Take a hostage | the game's own scene. It says somebody is taking a hostage only once they have hold of them, so on the walk there NeoAI's tactics could send them elsewhere. **New:** everything of NeoAI's leaves them to it from the first step, and going for a civilian within reach is a way to refuse |
| Pass for a civilian | **new:** section 10 |
| Play dead | **new:** section 11 |
| Shoot themselves, startle, melee | the game's own, not held back |

| Civilians | By whom |
|---|---|
| Give up | section 9 |
| Run, hide, cower, freeze, break out | [design-movement-civilians.md](design-movement-civilians.md) |
| Attack an officer | the game's own, not held back |
| Hesitate, argue, back away, bolt | **new:** what those do who will not, section 9. The game's own "hesitate and back away", its first choice for a frightened civilian, was refused by NeoAI because it moves them |

The numbers marked *first value* are mine, to be settled by playing.

## The one draw

Built 2026-12-30, played, and it "feels great for suspects". The draw and the hiding rules are in `core/src/resolve.cpp`
and `core/src/hiding.cpp`, the game's side in `mod/src/resolve.cpp` and `mod/src/hiding.cpp`, the
numbers under `[resolve]`, `[hiding]` and `[factions]`. The factions' wills and what they do when
they refuse are as agreed in `design-factions.md`, section 11.

**The bug, in your words:** "Suspects not in direct sight of an officer are often complying with a
yell to surrender; this should be possible, but EXTREMELY rare. If they're that scared, I'd rather
they hide in one of the game's very under utilized hiding spots or, if that's impossible, retreat."

**The goal, in your words:** "The goal is to reward tactical maneuvering, so catching someone from
behind should definitely encourage surrendering. But we don't want the experience of turning a
corner and finding a suspect already on their knees. The fun is in the encounter: not knowing
whether the suspect will comply, fire back, fake surrender, stall, retreat, etc..."

## Decided

* Surrendering with no officer watching is **impossible**, not just rare. Not as realistic, but it
  adds much to the game. Somebody flashbanged waits until an officer is on them.
* **Any officer counts, player or AI.** Finding somebody on their knees is fine if a teammate can
  have caused it.
* "Officer close behind" needs **both** checks: no wall between, and an aimed gun.
* An officer's Negotiator trait and less-lethal hits are **bonuses in the one draw**, no longer
  surrenders of their own.
* **The officer behind has precedence.** With several of them on a suspect, the one furthest round
  behind decides the odds, never only the one in front.
* **Hidden behind a closed door** (a closet) there is no chance of coming out for a yell. With the
  door open and somebody looking at them, 100%. Where there is no door (a bed), it takes somebody
  looking at them or pointing a gun at them.
* **Hiding is not an end in itself.** Suspect or civilian, they come out after a while, or when they
  hear nobody around. A room that was not cleared can put somebody behind you.
* **Faking it with a gun in hand:** the give-up animation is broken off, the weapon comes up to aim,
  and then they fire. Otherwise it is the game's own animation, reaching back for a sidearm or a
  blade.
* A hiding spot nearby is used, whatever it was made for; with none they retreat, if they would have
  given up. The radius is larger than the 10 m first proposed.

Everything below marked *proposed* is a first value of mine, and a setting.

## 1. May they surrender at all?

All of these, for the same officer, at the moment they would give up:

| Check | Value |
|---|---|
| Nothing solid between them | a clear line, eyes to body |
| A gun on them | raised, pointed within 6° or passing within 35 cm (as for dodging), up to 25 m *(proposed)* |
| They know it | they see that officer, or saw or heard them in the last 5 s |

A less-lethal weapon counts as a gun. A shield, a ram or a lowered weapon does not.

They do not have to face the officer: from behind works, and works better. With several officers all
of this has to hold for each to count; it is enough that they know of one of them.

## 2. When they make up their mind

* An officer yells and section 1 holds.
* A less-lethal hit or a stun of any kind, and section 1 holds: see below.
* A gun has been on them for 1.5 s without a yell: once an encounter, at worse odds *(proposed)*.

One draw each time. What comes out holds for 3, 5 or 8 s (CASUAL, STANDARD, HARD, as now), and
nothing talks them down meanwhile. After that a new yell asks again. An encounter is over when no
officer has had a gun on them for 10 s *(proposed)*.

**Stuns** (put right 2026-12-31). *"This is actually a bug I noticed, the stuns are way less effective at causing
surrenders because of this. By the time the stun wears off, they often refuse to surrender anyway."* The game was
not in the way: it takes a surrender from somebody stunned ([hooks.md](stock-ai/hooks.md), 5a). NeoAI was:

* a flashbang, gas and a stinger did not count at all, neither as a reason to decide nor for the +0.8 below;
* a hit counted for 3 s only, while a flash lasts 4 s on HARD and 8 s on STANDARD: whoever came in after it was late;
* the +0.8 ran from the start of the stun;
* a beanbag, a pepperball or a rubber ball on somebody who had just refused was lost.

Now a stun of any kind counts from its start until 3 s after it wears off, the +0.8 until 10 s after, for civilians
too, and it ends a refusal. Hits that follow each other have them think again every 3 s at most, like yells.

**That was not enough** (played 2026-12-31, on HARD, from the log):

> Suspects are coming out of flash stuns and still pointing guns at me, forcing me to put them down. Flashbangs,
> 9-Bang Flashes, Stingers and CS Gas are tools designed for forcing suspects and civilians to comply. Same for
> tasers and pepper spray. C2 already has a physical effect on suspect standing near a blown door, but a
> psychological effect on them also wouldn't go amiss.

Four suspects were stunned and one gave up. The president, stunned for 4 s in front of four officers, was never asked
until it was over (39%); two gunmen you flashed were asked 0.5 and 0.8 s after it (51% and 73%) and fought. So:

* **By tool.** A flashbang, a 9-bang, a stinger, gas, a taser and pepper spray give +2.5 (`stunned`), a beanbag, a
  pepperball and a rubber ball the +0.8 they had, C2 on a door up to +1.5 (`blast`): in full within 3 m, nothing from
  12 m, a wall in between counting as distance. The strongest counts, they do not add up. Those three would have been
  asked at 78, 85 and 94%. A fanatic still refuses about every third time or more: nobody is certain.
* **They find their feet first** (`[stun]`). For 1.5 to 3.5 s after it wears off, by skill, x 0.7 to 1.3, less and less
  of it is left. For the first 70% of that the gun stays down, they fire nothing and make no move, and officers do not
  take them for a threat. It is the same for officers who are stunned.
* **Refusing in that state** few turn on you, fake it or go for a hostage: 35% of those who would (`stunned_fight`);
  the rest stall. And a yell every 3 s gets through to them although they have refused.
* **A stun counts as answered only once they have been asked.** The gun on them was looked for twice, and one that swung
  off in between lost them the question. That is the likely cause of the president's silence; the log did not say.
* C2 close by also has them make up their mind, as a stun does.

With `Log=1`, `STUN` lines tell twice a second who is near somebody stunned, how far off the gun is and whether
anything is in between, and `BLAST` lines how hard a charge hit whom.

Played 2026-12-31 on HARD, with flashbangs only: *"Now it's much better, chance of stunning is increase without it
being an absolute certainty."* Of nine suspects flashed seven gave up and two were shot; both civilians gave up. The
other tools were checked in the game's code and data, not in play.

## 3. The draw

It starts from what was agreed: the chance to give in to the first yell by will, on HARD about
60 / 40 / 25 / 15 / 6% from very low to fanatical, and the same factors for STANDARD and CASUAL.
Then, in log odds (all *proposed*):

| What | Shift |
|---|---|
| Behind them (more than 110° off their view) | +1.2 |
| From the side (60 to 110°) | +0.6 |
| Stress, 0 to 1 | up to +1.5 |
| Morale lost, 0 to 1 | up to +1.5 |
| Each further officer with a gun on them, 3 at most | +0.3 |
| Each friend with them, 3 at most | -0.6 |
| No gun, or none with rounds | +1.5 |
| Each time they have refused this encounter | +1.2, +0.9, +0.6 on CASUAL, STANDARD, HARD |
| An officer has the Negotiator trait (the game asks it of the squad) | +0.8 |
| In a flash, a sting, gas, a taser or pepper spray in the last 10 s | +2.5 |
| ...or near a door blown in with C2 | up to +1.5 |
| ...or hit by a beanbag, a pepperball or a rubber ball | +0.8 |
| Not yelled at | -1.0 |

Never under 2% nor over 95%: nobody is certain.

Shifts, not multiplying as now, so that will still counts from behind. Today somebody behind and
surprised gives up 86 to 94% of the time whatever their will.

**Not in the draw**, since they already move stress and morale: wounds, flashbangs, gas, surprise,
a breached door, a friend falling or giving up. Today most of them count twice or three times.

What that gives on HARD, for an Amateur on the first yell unless it says otherwise. The stress is
what `[stress]` adds for those events, with none before:

| Situation | Very low | Low | Medium | High | Fanatical |
|---|---|---|---|---|---|
| Front, calm | 60 | 40 | 25 | 15 | 6 |
| Front, calm, two friends with them | 31 | 17 | 9 | 5 | 2 |
| Front, three officers on them | 73 | 55 | 38 | 24 | 11 |
| Front, door just breached, surprised | 80 | 64 | 47 | 32 | 16 |
| Front, flashbanged | 87 | 76 | 60 | 45 | 24 |
| Behind, the yell is the first they know of you | 90 | 81 | 67 | 53 | 30 |
| Front, wounded, two friends down | 94 | 89 | 80 | 69 | 46 |
| Front, gun on them, no yell | 36 | 20 | 11 | 6 | 3 |
| Front, calm, second yell | 73 | 55 | 38 | 24 | 11 |
| Front, calm, third yell | 83 | 69 | 52 | 37 | 19 |

Medium will by difficulty, CASUAL / STANDARD / HARD: front and calm 74 / 55 / 25, flashbanged
93 / 85 / 60, behind 95 / 89 / 67.

## 4. If they do not give up

What they do instead goes by the faction, as agreed: stall, back away or turn on the officer.
Backing away is not open to somebody caught from behind.

**Fake surrender** is new: a share of the refusals, the rest shrinking to make room. Half as often on
STANDARD and a quarter on CASUAL, and once at most for each suspect.

* With a gun in hand they lay it down and come back up with it, or really give it up and go for a sidearm:
  section 12.
* With no gun in hand, or an empty one, and a sidearm or blade put away, it is the game's own.
* With neither, they cannot.

**A grab for a hostage** (2026-12-31) is another share of the refusals, when there is a civilian to be
had: within 10 m and in view, standing or on their knees but not restrained, with no officer within
5 m of them, and a sidearm or a blade to hold to them. Those are the game's own rules, and the scene
from there on is the game's own. So an officer next to a civilian keeps them safe, and leaving the
surrendered behind unrestrained does not. On HARD, half as often on STANDARD, a quarter on CASUAL
*(first values)*:

| Share | Factions |
|---|---|
| 20% | Foreign terrorists |
| 15% | Cultists, thugs, pirates, cartel |
| 10% | Meth addicts, bikers, mobsters |
| 5% | Eco terrorists, MLO |
| 2 to 3% | Untrained young adults, private security, military veterans, the two who belong to nobody |

**Lying in wait** (2026-12-31): of those who back away, or are yelled at unseen and get out of sight,
half (`lurk`, *first value*) mean to set up an ambush. They do it if within 20 s they have stopped
and no officer has been in view for a second, and by the rules for any other ambush: a gun in hand,
and somewhere to watch a way in from.

**Fake surrenders**, on HARD *(proposed)*:

| Share | Factions |
|---|---|
| 15% | Mobsters, cartel, foreign terrorists |
| 10% | Cultists, thugs, bikers, pirates, military veterans, MLO |
| 5% | Eco terrorists, private security |
| 2% | Meth addicts, untrained young adults |

On screen it has to look like a real one. The log says which it was.

## 5. Yelled at with no officer on them

They cannot surrender. The yell adds its stress as now. If nobody has a gun on them within 0.7 s, the
same draw says how scared they are:

* **Would have given up:** they hide, if there is a spot; else they retreat out of sight; else they
  stay where they are. Nothing of it is remembered: when an officer finds them it is a new draw,
  with the stress they have by then.
* **Would not have:** by the faction again. Those who would turn on you cover the way in, those who
  would back away retreat out of sight, those who would stall stay put.

What they chose holds for the 3, 5 or 8 s of a refusal. An officer with a gun on them ends it.

**Which spot:** the nearest within 25 m on foot *(proposed)* that is free, that whoever yelled could
not see them get into, and with no way there right past them. Which teams a spot was made for does
not matter.

**Out of sight** uses the search civilians already have (`[civilians] refuge_tries`), and the
farther end of the next room when that finds nothing.

**Coming out**, for suspects and civilians, sent there by NeoAI or by the game:

| | Behind a door (closet) | No door (bed, table, corner) |
|---|---|---|
| A yell | no | no |
| An officer looks their way (35° *proposed*) and some part of them shows | always | always |
| An officer's gun is on them within 8 m *(proposed)*, with only the spot in between | no | always |
| 45 to 120 s in there *(proposed)* | yes | yes |
| 12 to 30 s without hearing or seeing anybody *(proposed)* | yes | yes |
| Hit, or shots close by | as the game has it | as the game has it |

Coming out is not giving up: once out it is an ordinary encounter, with the ordinary draw.

## 6. What goes

| Way to surrender today | Then |
|---|---|
| NeoAI: caught out (`mind.cpp`, suspects) | gone |
| NeoAI: told to at gunpoint (`resolve.cpp`) | becomes the one draw |
| Game: Surrender, Standing Surrender, Surrender with no weapon | refused |
| Game: Comply, Surrender Precombat (never checked today) | refused |
| Game: Negotiator roll on the first yell | refused, +0.8 in the draw |
| Game: roll after a less-lethal hit | refused, +0.8 in the draw |
| Game: from inside its hiding activity | refused |
| Game: yelled at while about to shoot themselves | refused: the ordinary draw |
| Game: fake surrender, whenever its AI likes | refused: a share of the refusals |

They are refused in two places: the gate NeoAI already has on the game's actions, and a hook on
`ACyberneticCharacter::Surrender` (`4B2B740`), which every native surrender found so far goes
through. The hook lets NeoAI's own and every civilian's through.

With it go two faults: a refusal that a surrender overrides within a second (5 of 10 in the logs),
and surrenders the log does not show. Every draw will be logged with who was watching, from where,
the odds and the outcome.

Civilians have rules of their own: section 9.

The one left to the game is a suspect with a hostage in hand: bargaining with them is a scene of its
own.

## 7. Found out while building

From the game's code alone; none of it has been seen in play.

* Restraining somebody does not go through `Surrender`, so arrests are as they were.
* Refusing the game's own ways to give up by their name (`Compl..`, 1.2.2) also took away the only thing that laid a
  gun down slowly. From then to 1.3.0 every gun was tossed. Section 12 brings it back.
* The game's fake surrender turns into a real one the second time, so it is only used once.
* `UTakeCoverAtLandmarkActivity` takes the spot it is given and does the walk, the way in and the way
  out by itself. It refuses a team the spot was not made for: NeoAI shows it another list while it
  sets off.
* The game lets somebody out of some spots when any officer has a clear line to them, looking or
  not, and half the time for a yell. Both are off.

## 8. To judge in game

* Whether the wait after a yell feels right for civilians, and whether they turn to you in time.
* Whether the way out of a closet and from under a bed looks right for a suspect with a rifle.
* How giving the gun up and the two fakes look: section 12 has the list.
* Whether somebody under a bed counts as seen when you would say so.
* The odds themselves. The log has a `DRAW` line for each, with who was on them, from where, the
  chance and what came of it; `UNSEEN` for a yell with nobody on them; `HIDES` and `COMES OUT`.

## 9. Civilians

Built 2026-12-30 and 31, checked in game by `civsurrender.ps1` and `refusals.ps1`, played 2026-12-31
("feels a lot better"). The rules are in `core/src/civilian.cpp` (`Answers`,
`GiveUpChance`), the game's side in `mod/src/civilian.cpp` (`MakeUpMind`), the numbers under
`[surrender]`.

**The fault, in your words:** "civilians still surrender way too fast and sometimes either without
visual line of sight to the officer or even without being yelled at. What truly makes it jarring is
that since they're using being aimed at for surrendering without facing the officer, they can
sometimes feel psychic because they surrender without being yelled at and without ever turning to
look at who's coming."

**Where it came from:**

| Way to surrender | What it asked for | Now |
|---|---|---|
| NeoAI: an officer aims within 8 m, or yells | the officer anywhere in their field of view, which reaches 75 degrees and more to each side; a lowered gun counted; odds of 82 to 100% in every log; no wait beyond their reaction time | the draw below |
| Game: a civilian whose morale has run out (controller tick, `4B7D1E0`) | nothing else: no officer, no yell. Shots, yells and their own hesitating all wear it down | refused |
| Game: Surrender to Suspects (hostage and threatened civilians) | nothing: only how many suspects are near | refused, but for one a suspect holds |
| Game: Surrender, Walking Surrender | a yell and a target, whichever way they face | refused |
| Game: Negotiator roll on the first yell | the yeller sees them | refused |
| Game: Hesitate (hands half up) | a target | only once they look at an officer |

**They look first.** Yelled at, or with a gun on them in the corner of their eye, they stop and turn
to the officer, eyes and body, at 150 to 300 degrees a second. A focal point alone does not do it:
the game keeps its own look for somebody standing about, and one in the first test stood with their
back to a yelling officer for 12 s. So NeoAI holds the game's scripted look on the officer and brings
the body round itself, but for those in one of the game's poses (`UWorldBuildingActivity`: sitting,
leaning), who turn their eyes only. Nothing comes of it until their *body* is within 45 degrees of one they can see. One
who cannot turn, on a chair say, is let off that after 3 s.

**Then they take it in.** After a yell 0.8 to 2.5 s of looking; with only a gun on them, 3 to 7 s,
once an encounter. Drawn each time.

**Then one draw.** The chance on a first yell by temperament: complier 85%, freezer and hider 55%,
runner 40%, defiant 12%. In log odds on top:

| What | Shift |
|---|---|
| A gun on them, that they can see | +0.5 |
| Stress, 0 to 1 | up to +1 |
| Health lost, morale lost | up to +2, up to +1 |
| Each further officer they are looking at, 3 at most | +0.3 |
| Each time they have refused this encounter | +0.9 |
| In a flash, a sting, gas, a taser or pepper spray in the last 10 s | +2.5 |
| ...or near a door blown in with C2 | up to +1.5 |
| ...or hit by a beanbag, a pepperball or a rubber ball | +0.8 |
| Not yelled at | -1.5 |

| The officer who began it came from behind (more than 110° off) | +0.6 *(first value)* |

Never under 2% nor over 95%. The encounter is over after 10 s with no officer and no yell.

**Those who will not do something about it** (2026-12-31), drawn each time, with the game's own moves
and voices:

* **Hesitate:** they stand there with their hands half up.
* **Argue:** the game's montage and lines for it.
* **Back away:** hands half up, eyes on you, to where the game would have them back off to, for 2.5 to 5 s.
* **Bolt:** they run from you as from any danger, for 4 to 8 s, to a place chosen without a thought for
  who else is there. A yell after them does nothing. Less-lethal stops them, and so does a suspect's
  gun on them.

After it, or after 1.5 to 4 s of the first two, a yell asks again. Percent by temperament *(first
values)*:

| | Hesitate | Argue | Back away | Bolt |
|---|---|---|---|---|
| Complier | 70 | 5 | 20 | 5 |
| Freezer | 80 | 3 | 14 | 3 |
| Hider | 35 | 5 | 40 | 20 |
| Runner | 20 | 10 | 25 | 45 |
| Defiant | 15 | 55 | 15 | 15 |

**The right way to play it** takes from arguing and bolting and gives to hesitating: x 0.7 with a gun
on them, x 0.7 for each officer after the first, x 0.7 within 3 m, x 0.5 just hit with something less
than lethal. Never less than x 0.15 is left, so a surrounded and beanbagged one can still run. With
nowhere to go they neither back away nor run.

Found in game: your yell sets the game's own hesitation (`AIAction_HesitateStationary`) off before
they have made up their mind, and it holds their speed at nothing until it ends (it puts a reason in
`ReasonsToStandStill`). One who then bolted stood on the spot. So a refusal ends it first, for
suspects as well, and it may not start again on a suspect who is backing away. And the game's
`FindPositionAwayFromSwat` looks at the place alone: one told to back away walked at the officer to
get to it. A place is only taken if the way there comes no more than 40 cm nearer to them.

While they take in what they are told, 70% put their hands half up. It says that they have heard you,
not what they will do.

Prisoners and those in training missions keep the game's own, and so does everybody who has already
given up.

In the log: `DRAW civilian` for each, with how long ago the yell was and how long they had been
looking at whom; `the game would have had them give up` for what was refused.

## 10. Suspects who pass for civilians

2026-12-31. The levels' disguised suspects carry a pistol out of sight and have nothing in hand.
NeoAI took that for being unarmed: they gave up more readily than anybody else, and never turned on
you. Now a gun nobody has seen is a gun:

* No bonus to giving up, and turning on you is open to them: they draw it, and use it. It is the
  game's own draw for the kind of gun, and as in the game they can do nothing else for the first half
  of it, so there is something to see and a moment to act on it.
* They take as long to answer as a civilian does, and put their hands half up as often. Answering
  sooner would give them away.
* When they stall they do what a civilian would: hands half up, or an argument.
* Yelled at by somebody they cannot see, they do not draw to cover the way in.

The same goes for any suspect with nothing in hand and a loaded gun put away.

## 11. Playing dead

> Suspects can fake death or incapacitation. There's even an achievement called 'The Magician' for
> arresting a suspect that's pulling off this move. Can our AI engage in this behavior? It should.

The game has all of it, and as good as never uses it on its own. NeoAI held nothing back. Of its three ways
there (C, `stock-ai/hooks.md` 5a):

| The game's way | Why it does not happen |
|---|---|
| the "Play Dead" action, 15% | its gate asks for damage in the last 0 seconds, which nobody ever has |
| hit by the player from over 7 m with 35% health or less, 40% | at 50% they are incapacitated already |
| a door blown up within 5 m of them | this one can happen, and only in one state of theirs (`4B50F40` gives 3; which that is was not read) |

**So NeoAI starts it, and the game does the rest.** A suspect hit by you or an officer who is still on
their feet may go down with it. It is drawn once for each, at the first hit that allows it, and done once.
Never with whoever shot them within `feign_cm` (7 m, the game's own number), nor while hiding, holding
somebody hostage, stunned or faking a surrender.

The first odds, the faction's `fakes` x 1, 2, 3, ran up to 45% and highest for the cartel and the like:

> That's too high. Let's renormalize this entire table between 3% and 10% across the board. Also invert
> the odds: hardened factions should get the lower end of the spectrum and more amateur factions get the
> higher odds.

> Also invert the HARD and CASUAL odds, it should happen more often in CASUAL than in HARD.

So each faction has a number of its own (`[factions] .._plays_dead`, for CASUAL), 10 to 5 by the average skill
of its people, x `[resolve] feign` (1, 0.8, 0.6 on CASUAL, STANDARD, HARD). The drugged do as the rest of theirs.

| Hit and still up, percent who play dead | CASUAL | STANDARD | HARD |
|---|---|---|---|
| No faction | 10.0 | 8.0 | 6.0 |
| Meth addicts, Young adults | 9.5 | 7.6 | 5.7 |
| Cultists | 9.0 | 7.2 | 5.4 |
| Eco terrorists, Street thugs | 8.5 | 6.8 | 5.1 |
| Biker gang | 8.0 | 6.4 | 4.8 |
| Mobsters, A level NeoAI does not know, Pirates | 7.5 | 6.0 | 4.5 |
| Cartel | 7.0 | 5.6 | 4.2 |
| Foreign terrorists | 6.5 | 5.2 | 3.9 |
| Private security | 6.0 | 4.8 | 3.6 |
| Military veterans | 5.5 | 4.4 | 3.3 |
| MLO | 5.0 | 4.0 | 3.0 |

What the game then does (C): they fall, and count as down to its own officers. After 10 s with no police
looking at them, or 2.5 s after the last one looked away, they get up and fight. Aimed at by you from within
5 m for 1.25 s, yelled at from in front (30%), hit or stunned, they have been found out. In the game that is
the end of it: they have given up, for certain.

**Found out, they decide like anybody else.** Asked whether being found out should go through NeoAI's odds:

> Build it straight, we use everything NeoAI offers; even the double trick. We'll fine tune as I play test.

So the game is told to stand them up and no more (`4D5ECE0`), and once on their feet it is the one draw of
sections 1 to 4, at once and with nothing added or taken off for where they were. Yelled at in the 3 s before
or while they got up, or stunned, they have been told to; else there is only the gun. They may give up,
stall, back away, turn on you, go for a hostage, or make as if to give up: the double trick. If nobody has a
gun on them by then, a yell counts as one from somebody who does not have them (section 5), and with no yell
they are free.

Getting up is an animation, and during it they can neither act nor give up. The game holds its own AI
back for that long; NeoAI now does as well (`Agent::rising`), whether they were found out or not, so nobody
shoots from the floor. Officers take them for a threat from the moment they move, and watch them.

**No executions.** Being found out used to be a surrender there and then. Now there is a while in which somebody
has not had the chance to, and officers could then use deadly force on anyone armed who had ever fired. So
(`roe.h`; since then the same goes for every suspect, [design.md](design.md), 7):

* no officer opens on them on the floor, while they get up, or before they have made up their mind;
* nor on one of them who is giving up and whom the game has not got round to yet: it takes no surrender while
  the get-up animation plays, and NeoAI asks again every half second. Only of them:
  of anybody else an officer cannot tell what they mean to do;
* once up, what they did before is over with. It takes something new: coming at you with a weapon up, a shot, an
  attack, a hostage; or, after the chance to give up, a gun on someone or reaching for a weapon. One who just
  stands there with a gun is shouted at, or stunned.

The player may do as they like, and an order to use less-lethal force holds, on the floor too.

NeoAI's officers are fooled as well: somebody playing dead is no threat to them (`IsThreat`) until they get up.

**Not seen in the game.** To see it at once, put `feign = 50, 50, 50` in the ini and shoot somebody in the
leg from over 7 m. With `Log=1` it says `plays dead`, `lies there, playing dead`, how that ended, `is up,
after .. s`, and for one found out a `DRAW .., found out, playing dead` line with the odds and what came of it.

To judge in play: whether the odds should lean further to giving up for somebody caught on the floor, and
whether the fake right after it is one trick too many.

## 12. How the gun is given up, and faking it (2026-12-31)

> Fake surrender must not play if the animation used by the suspect to surrender involves him tossing his gun. It
> looks weird and broken. The fake surrender should include reaching for a side arm while kneeling, if the suspect
> has a sidearm in that scenario. The current fake surrender should only play if the suspect is slowing placing his
> gun on the ground. Which is honestly a behavior I haven't seen a lot of recently after some new code we shipped.
> So double check that: suspect near the threshold of surrending should use that behavior of hesitating and slowly
> putting his weapon down instead of throwing their weapon to the ground.

**Whether** they give up is the draw of sections 1 to 4, unchanged. This is what it looks like (`handover.cpp`).

**Toss or lay down.** Every animation the game's `Surrender` can play lets go of the gun within half a second. The
ones that lay it on the ground are two others, 9.0 s with a long gun and 5.2 s with a pistol
([hooks.md](stock-ai/hooks.md), 5a). Which it is goes by how far past the point of giving up the draw was (`margin`,
in log odds: 0 when it only just came out that way):

| `[resolve]` | | |
|---|---|---|
| `place_near` | 95% | lay it down, only just talked into it |
| `place_far` at `place_margin` | 25% at 2.5 | ...and that far past it or further; in between, in between |
| `place_stunned` | x 0.3 | with a stun or a blown door still in them |

| Chance to give up | 10% | 30% | 50% | 70% | 90% |
|---|---|---|---|---|---|
| Of those who do, lay it down | 68% | 65% | 61% | 54% | 41% |
| ...stunned | 20% | 19% | 18% | 16% | 12% |

Over the draws in the logs of 1.2.2 to 1.3.0 that comes to 52% of the unstunned and 13% of the stunned. It was 0%.

The game's surrender runs underneath either way, from the first moment: the same words, they can be cuffed from the
start, and shooting them counts against you after 1.5 s. Stunned or cuffed half way, the gun falls. After laying it
down they kneel.

**Faking it** is drawn as often as it was. What it consists of:

* **With the gun** (`BreakOff`): only while laying it down, never with one that is tossed, and never once it has
  left the hand. After `fake_seconds` (1.2 to 3.1 s) they come back up, in the game's own animation of that from where
  they are far enough down for it.
* **With a sidearm** (`Sidearm`): the gun in hand is really gone, tossed or laid down by the same odds as for somebody
  who means it. On their knees they wait `reach_wait` (1.5 to 5 s), and then for a moment: a chance each second by skill
  and by whether somebody they can see has a gun on them (`reach_watched`, shared out over the guns;
  `reach_unwatched`). Only one they carry, with rounds in it. Who could do either does this half the time
  (`fake_sidearm`).

| While they pretend | |
|---|---|
| an officer within 1.5 m (`reach_near_cm`) | they do not; with the gun in hand, they lay it down after all |
| an officer on the way to cuff them, or at it | cannot: the game's own rule |
| cuffed | over, and they have given up |
| yelled at again on their knees | 35% leave it at that (`reach_yelled`) |
| stunned | the gun in hand: over, and the stun asks them again like anybody. On their knees: 65% leave it at that (`stunned_fight`) |
| hurt | the gun in hand: over, back in the fight. On their knees: they leave it at that |
| no moment for it in 15 s (`reach_patience`) | they leave it at that |

Leaving it at that is a real surrender from then on.

**Fair.** From the first movement anybody can see (10 cm of the hand) to the first possible shot: **0.88 s** for the
sidearm, **0.40 s** for the gun in hand. An average police officer reacts in 0.25 s.

**Rules of engagement.** Officers take them for surrendered until that first movement, and for somebody going for a
weapon from then on: no second warning. The score lets you shoot from the same moment (0.15 to 0.25 s before, to be exact).
Friends who see a fake lose no heart over it until it is real.

Nothing tells a fake from the real thing before it shows, but the log: `HANDOVER` for each surrender, real or not, and
`FAKE` for what came of a fake.

**Not seen in the game.** To judge:

* whether the gun sits right in the hands while it is laid down, and the kneeling after it;
* whether the change into coming back up shows a jump;
* how cuffing somebody half way looks;
* whether 10 to 13 s until they kneel, with a long gun, is too long (`place_speed`).
