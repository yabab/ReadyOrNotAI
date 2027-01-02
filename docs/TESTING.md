# Testing NeoAI in game

Built for Ready or Not v1.6.1 only. On any other build NeoAI does nothing and says so in its log.
It acts only in single player or when you host; as a client it stays idle.

## Install

Close the game, then from `myMods\NeoAI`:

    powershell -ExecutionPolicy Bypass -File scripts\install.ps1

Run `scripts\build.ps1` first only if the code has changed. Install adds no UE4SS (NeoAI does not
need it; `-Ue4ss` adds it, and it switches the game's console on and binds keys of its own, Insert
among them).

Start the game as usual and load a mission. It was tested on `RoN_Valley_BarricadedSuspects_Core`.

## What you should see

Top left:

    NeoAI ON  (Insert on/off, Home hide)
    suspects 12  civilians 6  SWAT 4
    AI shots 0, held back 0, NeoAI surrenders 0
    stress:on hiding:on discipline:on aim:on bursts:on lean:on placement:on senses:on melee:on orders:on
    movement:on yield:on crouch:on civilians:on doors:on

`UNAVAILABLE` after discipline, aim, bursts, senses, melee, orders or doors means a hook did not
install; send the log.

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
| `swing 90% (believes 72%)  taken 2 held 1` | real chance the swing lands, what this AI thinks it is, swings made and turned down. Shown for 3 s |
| `WAIT: swing would miss` / `HOLD: swing would miss` | not choosing to swing / a swing it had chosen is not made |
| `REACTING` | has noticed you, not yet acted |
| `HOLD: odds too low` / `cannot see them` / `wall too close to raise the gun` / `friendly in the way` | why they are not firing |
| `AIMING: stop and settle` | stopping to improve the shot |
| `FIRING` | taking the shot |
| `GAVE UP` | surrendered through NeoAI |
| `lean down-left` | the lean their body is in now |
| `placing: walking 130 cm to right` | on their way to a spot, to lean right there |
| `placing: peeking right 45% (sees 100%, shows 20% / 0%)` | holding a spot: the pose (`hiding` while ducked back) and how far into it, how much of you it shows them, and how much of them it shows you when peeking / hiding |
| `placing: on a way in, peeking left (...)` | holding a spot before anyone has turned up, watching where they would come from |
| `searching: walking to a doorway, stop 2 of 4` | gone to look for someone they lost |
| `moving: held to 240, down` | the speed cap on them, whether they are down, and what they just did about others (`waiting for a line of fire`, `out of a doorway`, `out of your way`) |
| `temperament: hider, hide (danger: hiding), making for it` | a civilian's temperament, state, the reason, and how their walk to a refuge goes |

## How they shoot now

* **The gun's own numbers** decide how fast it swings and settles, how much it kicks and spreads,
  what its attachments change, and how close to a wall it can be raised.
* **What they can see of you** is where they aim: show only your head and they shoot at your head,
  with the odds that a head deserves.
* **Single, burst or automatic** is chosen per trigger pull from the odds. Point-blank against a
  target in the open they often fire one round because one is enough; a few metres further, or
  against a moving or half-hidden target, expect bursts and short strings. NeoAI's choice of fire
  mode replaces the stock AI's switch to full auto at close range.
* **Low ready** is obeyed with the game's own figure for each gun, but for one: the player version
  of the G3A3 (what a squad member would carry, and some suspects) has a 200 cm extra in the game's
  data, which would stop its owner firing within about 2.7 m of a wall. It is left out, giving the
  G3A3 the suspects' figure (about 0.7 m). `G3A3LowReady=1` under `[Features]` obeys it.
* **Officers use up what they carry** (`OfficerAmmo`): a reload takes a magazine or shell from
  them, as yours does; a magazine with rounds left in it is kept. The game on its own fills an
  officer's gun from nowhere. To see it, press Home and watch an officer's `ammo` line through a
  reload, or set `Log=1` and look for `reload:` lines. With nothing left for the gun in hand
  they keep it, and in a fight the game has them draw the other one.
* **Officers change ammunition with you** (`AmmoTypes`, `FollowAmmo`): give them two types in the
  loadout, change yours in a quiet moment, and within a few seconds two at a time change their
  magazines. Press Home: the `ammo` line ends in the type in the gun. The log's `ammo:` lines say who
  follows and who carries none of it. `scripts\tests\ammo-types.ps1` checks it.
* **Officers follow your infrared laser** (`OfficerLasers`): give yourself and an officer a PEQ-15 or a
  MAWL, put your night vision on, pick the infrared laser and switch it on. Within 5 s theirs comes
  on, and goes off with yours. An officer with no infrared laser on their gun shows none. With `Log=1`
  the `lights:` lines say who switches what.
* **Your own low ready** (`LowReadyByLength`): the mod sets each weapon you carry to be lowered
  within its own length of a wall: the muzzle and the game's 5 cm, further by whatever a silencer
  or barrel sticks out (a short barrel takes some off), a pistol by its length and 20 cm for the
  arm. The G3A3 goes from 2.7 m to about 0.7 m. Guns with no margin typed in do not change.
* **Machine guns** (suspects only) have no recoil and no weight in the game's data. NeoAI gives the
  M249 the M4A1's recoil and 7.5 kg, the RPD its own recoil (see below) and 7.4 kg. Change them in
  `[WeaponRecoil.M249]`, `[WeaponRecoil.RPD]` and `[WeaponWeight]`.
* **The AKs kick realistically, each its own** (degrees a round from the hip): AKM 2.6, AK103
  2.0, AKS74U 1.75, AK104 1.55, AK102 1.5, the suspects' AK103 1.35; the RPD 2.2. Your SLR47
  is left at the game's 2.5. The suspects' AKs were 0.45, so expect their bursts to climb and
  hit less. The master switch (Insert) gives the game's values back within half a second; per gun,
  `[WeaponRecoil.<name>]`, `Replace=0`. In co-op only the host's guns change.

## How they swing now

Suspects and civilians hit with a knife, their gun or their hands only when they believe it will
land (`Melee`): the game's swing is one narrow sweep a metre and a half ahead, a moment after it
starts. A knife reaches the middle of you from about 1.4 m, a gun butt or a fist from about 2 m
because the animation lunges. Back away or slip to the side and a knife swing is often not tried;
inexperienced ones still flail at what they misjudge. SWAT and your own melee are unchanged.

## What they know about you

Targeting, looking and moving now go by what an AI has seen or heard (`[Features] Senses`).

* **Break line of sight and they lose you.** They do not track you through the wall, turn their head
  after you or aim where you really are. The ones that do something about it go to, or watch, where
  they last saw or heard you. About a second out of sight is enough to lose their aim; they go on
  remembering you.
* **Noise tells them roughly where.** A shot or a kicked door is remembered within a few metres, not
  to the centimetre, and someone investigating it goes to the noise, not to you.
* **A flashbang blinds them.** While flashed they see nothing (they still hear); gas and stingers
  leave their eyes working. Steps behind a wall or on another floor carry only half as far.
* **Grenades frighten where they go off**, your officers' too. With `Log=1`, `Grenade type ... went off at` gives the
  place and who threw it: for an officer's it must be neither `0 0 30` nor `unknown`. A 9-bang has one such line.
  So has each round out of a launcher (`launched by`): type 1 for a flash, 2 for a stinger, 3 for gas. Not played yet.
* **Loud music covers you** (`LoudMusic`; not seen in the game yet). In the club of Neon Tomb and in the house of
  Overdrive, suspects, civilians and your officers hear less the nearer the speakers they are: steps beside them to
  about 3 m instead of 8, a door to 4 instead of 10, gunfire at the other end of the building not at all. Turn the music
  off (the stereo in Overdrive, the DJ's mixer in Neon Tomb) and they hear as usual at once; turn it on and it is back.
  A shot or a yell within 10 m does what it always did, and so do your orders. With `Log=1`:
  `Music: Throttle_Hard_Rock at 1488 -3529 445 ... it is on` once a level (`Music: none in this level is loud enough`
  elsewhere, half a minute in), `Music: ... has been turned off` and `on` as you use the switch, and `music:` every
  30 s with how many hear less for it. `hearing:` lines of people in it say `in music (x2.5)`.
* **In plain view nothing changes:** they pick you up as fast as before. With you appearing in front
  of 31 suspects (`scripts\measure-reaction.ps1`), they had you targeted in 0.15 s (median) with
  `Senses` on and 0.24 s with it off, and opened fire within 6 s 9 times of 16 and 6 of 15.
  Someone looking the other way who had you handed to them by a friend now has to see you first.
* If someone who plainly sees you just stands there, that is a fault: note the level, turn on
  `Log=1` and `SensesLog=1` and send the log.

## Whom they fight, and looking for you

Passes its staged check (`scripts\tests\tactics.ps1`); not yet played through a mission.

* **Choice of target** (`ThreatChoice`). Among those they can see they weigh how near each is,
  whether their weapon is on them (the trained read this; a ganger barely does), who is firing and
  who has hurt them, and tend to stay on the one they have. The game would simply take the nearest.
* **Going to look** (`Search`). Some suspects who lose you (the better trained, the calmer and the
  braver more often) go to where they last saw you, then try doorways and cover around it. Heard
  again, they turn towards the noise. SWAT are never moved by this: they go where you send them.
* **Flanking** works from where they believe you are, not where you are.

## Suspect tactics

Passes its staged checks (`maneuver.ps1`, `coverfire.ps1`, `throwables.ps1`); not yet played
through a mission. All of it goes only by what that suspect has seen or heard, and needs `Senses`.

* **Push, hold or give ground** (`Tactics`). A suspect with a fresh idea of where you are weighs
  nerve, training, wounds, stress, friends in sight and ammunition. The result is to advance on
  you, go round by another door, hold and watch the way you would come, fall back to a room
  further off, or leave it to the game.
* **Rooms and doors.** On the way they open, peek and then open, kick, or flash and go straight
  in; a locked door is kicked or held at. Whoever gets to a door first takes it, the others wait
  behind and follow.
* **Together or alone.** The practised keep with another of theirs they can see; the green fight
  alone.
* **Throwables** (`Throwables`). A suspect who carries a grenade or a launcher uses it on where
  they believe you are. The game arms only the Lily Order on A New America (flashbangs).
* **Grenades for soldiers and terrorists** (`[Grenades]`). Each of these has a 15% chance of one
  flashbang: the Lily Order and Black Sentinel on A New America; the hired guns, not the pirates,
  on 3 Letter Triad; the bank professionals (All Gods Burn); the veterans (Ides of March); the
  terrorists of Neon Tomb and Relapse. `Chance=0` gives nobody any.
* **Launchers for soldiers** (`[Launchers]`). A soldier (Lily Order, Black Sentinel, the hired
  guns, the bank professionals, the Ides of March veterans) has a 5% chance of a grenade
  launcher, at most one in a mission. Its round is a flashbang: the game has no lethal one. The
  long gun gives way to the launcher and a pistol (`KeepLongGun=1` keeps it). `Chance=0` for
  none.
* **Fire through cover** (`CoverFire`). Just after losing you (or on hearing you, for the
  practised) they may put rounds through what is in the way, with real ammunition and the game's
  penetration figures. The green do not know what stops a bullet. On their way somewhere, some
  stop for it. Officers do it too (`[Officers] CoverFire`): standing still, at a suspect they had
  just seen and were allowed to shoot, with nobody near the line. A sound draws it only from right behind
  a wall, and a kicked door only if it is a door of their own room. The log's `through cover` line
  counts the strings, the rounds, and why any never fired.
* **Random fire** (`[RandomFire] Levels`; not seen in the game yet). Suspects who know of nobody fire a burst of a
  second or two at the walls and floor round them, now and then. On Elephant (Campus) and No Good Deed (Pier) it is the
  game's own; on Neon Tomb (Club), Relapse (Hospital) and No Reservations (Lantern) NeoAI adds it for some of them; on
  Mirage at Sea (Boat) too, but only once the Sheik has ordered the civilians killed. On every other level there
  is none, Overdrive (Throttle) among them, where the game has it. Wait outside for a few minutes and listen; let
  one see or hear you, and it has to stop at once. On Mirage at Sea nothing may be fired at random before
  the order, which comes after two minutes at the soonest while all is quiet, and never if the Sheik is arrested
  first. With `Log=1`:
  `random fire on <level>` says what the level has; `is one who does it` and `is not one who does it` who was drawn;
  `the Sheik has ordered the civilians killed` when that was seen; `fired 7 rounds in 1.4 s at a point 380 cm off, over`
  each burst, or `stopped at once:` and why; `the game would have ... fire at random` what was let or kept from
  it; `out of view: ... RANDOM FIRE` its first round. Every 30 s a `random fire:` line counts them and says what keeps
  the others from it.
* **A suspect who comes at you or an officer with a gun up** is a threat to the officers who see
  it, whether or not they have fired or the gun is on anyone yet. Not one who walks past, backs
  off, or has the gun down. To try: stand where a suspect must come round to you, officers beside
  you, and hold your own fire.
* **A change to damage:** the game limits a suspect's round through more than token cover to 4.5
  damage, while yours and SWAT's are not limited. NeoAI lifts that limit, as AI play by the
  player's rules. `[Suspects] SuspectCoverCap=1` puts it back.

`[Suspects]` in the ini says how each is carried out; each switches one piece for another way of
doing it, or off: `UseActivities`, `VetoStockMoves`, `KickActivity`,
`Launchers`, `RoomMoves`. Numbers are under `[tactics]` and `[penetration]`.
The overlay adds a `tactics:` line, and the log `TACTICS` lines and a `tactics:` count.

An error in one of these switches off only that part until the game restarts: the tactics, the
rooms, the throwing (launchers too) or the fire through cover. The log says
`FAULT in <part> at step '<step>'`, then that the part is off; send that log. Order menus and
everything else in NeoAI carry on.

### Questions only the game can answer (P1 to P8)

    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\probes\tactics-probes.ps1

About 20 minutes; answers in `out\probes\<time>\answers.txt`; what could not be staged is listed
there as `NOT STAGED`. The questions are in [stock-ai/tactics.md](stock-ai/tactics.md) 8. All have
an answer from the run of 2026-12-24, so every switch is on:

| | question | answer |
| --- | --- | --- |
| P1 | which squads breach with a flash, on which maps | only the Tower mission's, of the two looked at |
| P2 | does the cover figure match a real round | yes where tried: a round through a wooden door (factor 0.84) took the player from 1.00 to 0.76 health; a solid armoured door stopped it |
| P3 | do alerted AI open doors on a move order | sometimes (one of three got through in time); NeoAI opens them itself |
| P4 | can suspects run the game's kick and flash activities | yes: three of three kicked the door open, and both took the flash activity (which never let go in play: the mod opens the door and throws) |
| P5 | does the throw animation let go, and where does it land | yes, 0.7 to 4.2 m from the aim; a grenade thrown straight from the hand never goes off, so that way was taken out. A suspect the game starts complying mid-throw never lets go |
| P6 | whom a suspect's own flashbang stuns | the thrower and a friend beside it, not a player further off |
| P7 | does scripted fire send rounds through cover | yes: 3 of 3 from 3 m behind a door, 1 of 3 from 0.5 m |
| P8 | can AI fire a launcher | yes (M320) |

If walks fail (`gives up going` in the log), `UseActivities=0` uses plain move orders; if
suspects dither between NeoAI's walk and the game's, keep `VetoStockMoves=1`; `RoomMoves=0`
leaves rooms and doors alone.

## Company, and how hard they are to talk down

* **Company** (`Company`). While the police are about, a suspect or civilian with others of their
  own side close by, or seen a moment ago, loses stress with each one who joins them and gets
  some morale back, the game's too; while they stay it wears off faster. `Trace=1` writes a
  `company:` line.
* **Difficulty** (`Defiance`). A suspect gives up only with an officer's gun on them and nothing in
  between, yours or an AI officer's. Told to, they may not: they stall, back away, turn their gun on
  you or make as if to give up, seldom on CASUAL, far more often and for longer on HARD. From behind,
  with more officers on them, flashed, wounded, or told again it gets easier. The log gets a `DRAW`
  line each time. `DefianceLevel` under `[Mod]` picks a level other than the game's, for reaction
  times, dodging and hearing you run as well.
* **Hearing** (`[hearing]`). Walk, jog, jog at low ready and open doors outside a house, on the floor above and in the
  next room. Outside or a floor away they should at most turn or come and look, or not notice; a jog at low ready in
  the next room should have them ready for you, and a walk there, crouched or not, should never be noticed. Two rooms further, or two floors, they should not notice, and a kicked
  door or a shot should be lost on those a few rooms away as well. `hearing:` lines say who heard what, how far off it
  was, what was in between (`2 walls, 1 floor`), how far off it sounded, and whether that was `plain`, `faint, only wary`
  or `not heard` (a line for each pair and kind of noise every 10 s, or when it changes). Every 30 s one
  counts them and one, `walls:`, the lines looked along, how many were guessed for want of traces, and the traces.
* **Shots at something out of view.** Kick doors, run and shoot elsewhere in the building: nobody should fire
  at a wall, a floor or a ceiling for it. Step behind a thin wall in plain sight of one: they still may. With
  `Log=1` every such string has a line `out of view: <who> (<kind>, <skill>) fires at a place 412 cm off and 115 cm
  above their own floor, the same storey, 1 wall; <which rule>: <what set it off>, <how long ago>`. Shots with no such
  line went at somebody in view (or are further rounds at the same place). `may not fire at a door kicked in` is the game's own action being kept back.
* **Yelled at with nobody on them** (`UNSEEN` in the log) they never give up: they hide, get out of
  sight, stay or cover the way in.
* **Hiding** (`Hiding`). Suspects and civilians come out of a closet or from under a bed when found, or
  after a while (`HIDES`, `COMES OUT`). To see one quickly: `[hiding] stay_seconds = 10, 10`.

By eye: whether one backing away, turning on you or faking it looks right, and the way out of a
hiding spot. Whether you ever find somebody on their knees whom no officer had a gun on.

## Factions and difficulty

[design-factions.md](design-factions.md) is the whole of it. None of it has been played yet. With
the readout on (Home), everybody's label says who they are taken for (`meth addicts, drugged, will
low`; an officer's mood in Commander Mode), how far their aim has built, and `dodging`. What to
look for:

* **Reaction.** On HARD nobody practised stands and looks at you: 0.2 to 0.4 s for the Elite and
  Professional, plus raising and turning the gun. CASUAL gives you 2.5 times as long.
* **Aim.** Their first rounds go wide and close in. Moving across them, leaning and ducking keep
  it from building.
* **Dodging.** Hold your sights on a practised one who sees you: they duck, change lean or step
  aside, again and again but never evenly. Officers do it too.
* **Crouching.** Suspects go down under fire, in the game's own crouch. Look at one turning on the
  spot, and at the arms of one with a pistol.
* **Your officers** have a suspect's health, and are stopped by flashbangs, gas and tasers, yours
  and their own included: goggles stop the flash and a gas mask the gas. Do they still get through a
  flash and clear, and do they shoot straight away when it wears off? 9-bangs stop them too since 1.3.0, as long as a
  suspect, and goggles stop those as well: not seen in the game yet.
* **Drugged** ones (every meth addict, one street thug in five): quick one time and slow the next, may shrug
  off one beanbag, taser or pepper hit, may charge, and may shoot through the door when you run at
  it or kick it.
* **Your own nerve.** Rounds passing close spread your own (`Player=` under `[Skills]`,
  `PlayerPenalties=0` to be rid of it).
* **Wounds.** The AP, JHP and limb rules now hold for you and your officers as well.

## Movement and civilians

`movement.ps1` and `civilians.ps1` pass in staged cases; nobody has played a mission through with
them, and whether feet slide at the new speeds has only your eyes to judge it. How they work is in
[design.md](design.md), "Movement and civilians". Try:

* **Watch them move.** With a gun up on someone, AI should go at your jog (240 cm/s) at most; nobody
  should be faster than 416; a calm civilian strolls. None should fire while running.
* **Shoot near one.** Your officers and suspects should crouch and move low and slow, a civilian
  standing still should cower, and all be up again once it is quiet.
* **Walk at your officers, and aim down a corridor.** They should be out of your way before you
  reach them, leave doorways, and wait or go behind you rather than cross your sights.
* **Gas** on a room with civilians in it: within two seconds or so of breathing it they run for the way out. With
  `Log=1`, `GAS civilian` lines say when, where to and when they were done with it. Not seen in the game yet.
* **Civilians.** Fire a shot near a few: some freeze, some cower behind something, some hide, some
  leave, none should run past where the shot was. Shout at them: most give up.
* **Watch for:** sliding feet (probe P3); a civilian who cowers while sliding along; officers
  dithering or blocking your orders (`Yield=0`); a mission's hostage or VIP wandering off (`Civilians=0`).

Each has its own switch under `[Features]`: `Movement`, `CrouchUnderFire`, `Yield`, `Civilians`.
Numbers are under `[movement]` and `[civilians]`. The log gets `movement:` and `civilians:` counts,
and with `Trace=1` each step aside, civilian state change and refuge.

### Questions only the game can answer

    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\probes\movement-probes.ps1

About 10 minutes (an estimate); answers and screenshots in `out\probes\<time>`. Only characters who walk
when told are asked about; what could not be answered is listed at the end, and the exit code is 1. The questions are in
[stock-ai/movement-civilians.md](stock-ai/movement-civilians.md), at the end.

| | question | if the answer is no |
| --- | --- | --- |
| P1 | how fast do AI walk as the game has them | adjust the figures under `[movement]` |
| P2 | does getting down show: height with no crouch, with the game's flag, with the engine's `Crouch()`, and a civilian's cowering | answered for the first three (only officers, only with `Crouch()`); the cowering is to be seen |
| P3 | does the speed multiplier hold and halve the speed; do feet slide | `Movement=0` until it is done with gaits |
| P5 | which actions the game weighs for civilians | the veto list in `mod/src/civilian.cpp` |

## A VIP under escort

Lantern, Throttle and Wet Market (The Fifth Gate). Played on Lantern and Throttle; what has not been
seen yet, the VIP's death above all, is listed in [design-vip.md](design-vip.md), with the design.

* Take the VIP along with everybody dealt with: TOC warns you, and others come in one by one, scattered
  over the level, all of them armed. With only a few left they come too, and those few join.
  With many left nothing changes. The number that decides is drawn anew each mission.
* They look for you: they do not know where you are. Leave the VIP alone and one who finds them
  shoots them. Stay with the VIP and they fight you first.
* If the VIP dies the escort fails and the mission waits for you to leave: "Extract Manually".
* You walk and run as fast as without the VIP, still with your sidearm.
* The VIP can be escorted (from behind) and never carried. Other suspects and civilians still can.
* With `Log=1`, `hunt:`, `vip:` and `mission:` lines tell what was decided and why.

## Leaning and placement

Every suspect, civilian and officer can lean left, right, up, down, down-left and down-right. The
head, gun and hitboxes go with the body: what they see, where their shots start and where you can
hit them all change. SWAT use the player character's own lean animation; suspects and civilians
have no such animation, so NeoAI bends their pose itself (how it looks is under `[Lean]`).

**Before anyone turns up** (`BeforeContact` under `[Placement]`), a suspect who has heard something,
and some who have merely stood about for a while, take up a spot and a lean on the way they expect
you: the nearest doorway on the way from the noise.

Someone who knows of a threat within 35 m picks a pose, and sometimes a spot, that shows the
threat to them while showing less of themselves:

* **Suspects** walk up to 4 m to an edge, a door frame or a cover point, peek for a second or three,
  duck back, peek again. Out of ammunition or under fire they stay back.
* **Civilians** only look: short glimpses, never a step towards you.
* **SWAT** only work an angle on someone they can see, and step at most 1 m.
* Where lean and no lean show about the same, they just stand. Someone already walking somewhere
  is left to it.
* **How far** they lean goes by skill. An Elite comes out just as far as it takes to have a shot at
  you, and follows you as you move; an Untrained mostly leans any old amount, too far or not far
  enough to see you, and may leave a shoulder out when ducking back. With `Log=1` and `Trace=1`
  every look has a `LEAN` line: what it took, how far past that they went, and what that shows.

To look at the leans themselves, set `LeanTest=left` (or `right`, `up`, `down`, `downleft`,
`downright`, `cycle`) under `[Debug]`, with `LeanTestRole=suspect`, `civilian`, `swat` or empty for
everyone. Placement pauses while it is set; clear it to resume.

## Things to try

1. **Caught from behind.** Get behind a suspect who has not noticed you and shout for compliance. A good
   share give up within a second or two (tests saw odds from 14% to 93%, depending on type, nerves,
   who else is around and whether you are aiming at them). The log gets a `SURRENDER` line with the reasons.
2. **Compare with a fair warning.** Let a suspect see you from a distance first. Surprise is low, so NeoAI
   adds nothing and the stock compliance rules apply. The same goes for noise: go in within about
   3 s of kicking the door (`muster_seconds` under `[surprise]`) and they are still caught out; wait
   longer and only coming from behind surprises them.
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
11. **Slip away.** Let a suspect see you, step behind a wall and walk on. Then peek from somewhere else:
    they should still be watching the place you left. In the stock game they follow you through it.
12. **Kick a door on them.** `stress` should jump on those close to it, once per bang.
13. **Keep a knife at arm's length.** Stay two or three metres off a suspect with a knife and watch
    `swing`: they should close in before swinging. A suspect who just stands there while you are
    within reach is a fault: send the log (`Trace=1` says why a swing was not chosen).
14. **Compare with stock.** Press **Insert**: `NeoAI OFF (stock AI)`, readout stays, behaviour is the game's.
15. **Lose a suspect and wait.** Let one see you, get out of sight and watch the place you left. Some
    should come to it and then check the doorways around; none should walk straight to your new spot.
    One who turns back and forth, or stands at a wall, is a fault: send the log (`Trace=1`).
16. **Make a noise and come in slowly.** Expect suspects near the noise to have set themselves up on
    a door, leaning, rather than standing in the middle of the room.
17. **C2 with somebody behind the door.** Mirror a door, wait for a suspect to stand within 3 m of it, and blow it: they should be
    incapacitated or dead, also with a box or a desk between. Set `Log=1` and look for `C2:`. One line says which door and who set the
    charge; then one for everybody within 5 m, with health before and after and who hit them. `The game's blast missed them (in its way: ...)`
    names what shielded them. Somebody knocked down who gets up again, with `in the open` in their line, is a fault: send the log. Not
    played yet.
18. **Two in view.** Let an officer go in ahead of you and see whom the suspects turn on: usually the
    nearer, sometimes the one aiming at them.

## SWAT orders

What should happen is in [design.md](design.md), "SWAT orders". `scripts\tests\orders.ps1` checks
most of it, and the shorter `scripts\tests\order-menus.ps1` what the menus say about one officer
(headings, the codename said, "Swap With" fallen in and stacked up, the flash colour, Cover
against Focus). Both take `-Map RoN_<Name>_BarricadedSuspects_Core`; levels differ in their doors
and stairs, so run them on more than one. To look for yourself:

1. Look at a door and open the command menu (middle mouse button, or F5 to F7). The bottom line
   reads `TO GENERIC`; press **Tab**: the team page, `TO CONTEXTUAL`. Watch whether Tab also brings
   up the tablet or scoreboard.
2. Press the member keys (**F8** to **F11** unless you bound others): the menu of Alpha to Delta
   (red team's first and second officer, then blue team's), headed `Codename: Name`, ending in
   `Equip...`. F11 must not change the window, and no console may open (with UE4SS installed
   it would, on F10 and F11; the mod keeps its keys off the console's list).
   In the game's settings, Controls, Teamwork: four entries, `Alpha Command Menu` to `Delta
   Command Menu`, beside the team keys. Change one; the new key opens that menu, also after a
   restart. The squad list at the bottom right reads each officer as the menus do, codename
   first: `Alpha: Name` to `Delta: Name`.
3. From a member's menu at a door, `Stack Up`: only they go. Then give the whole team an order and
   see that it takes all of them, and that the single officer's order did not change the others.
   From two members' menus in turn, `Stack Up Left` at the same door: the second queues behind
   the first, and neither pushes the other off their spot.
   Then send one of them across and back (`Stack Up Right`, `Stack Up Left`) with someone on both
   sides: they take a free place each time. `scripts\tests\stacking.ps1` does this by itself.
   Queue an order for one team at a door (hold the queue key), then open the menu of one of them,
   and of one of the other team, at that door: each finds the door, and stays in the page you go
   to. The team's own key still shows Execute and Cancel.
4. With the team stacked up, or fallen in, open an officer's menu: queue places read `2. Delta`,
   not `Bravo`. The squad list reads Alpha, Bravo (red), Charlie, Delta (blue) from the top.
5. `Equip...`, pick the sidearm: they draw it, and still hold it after moving and after contact.
6. Pick a team with its key, close the menu, press a member key: you say the codename (the end of
   your "Swap with ..." line), not the team's name. Does it sound cleanly cut?
7. Give one officer an order from their menu: the flash is yellow, whatever their team. A team's
   order flashes in the team's colour.

If the added lines vanish and the readout says `orders:OFF (fault)`, the menu code hit an error
and handed the menus back to the game: send the log (`Trace=1` lists the steps before it).
`orders.ps1` ends by causing one on purpose.

## SWAT officers

What should happen is in [design.md](design.md), "SWAT officers". `scripts\tests\officers.ps1`
checks it (`-Only alone,shield` for some of it; `-Map` for another level; `-Stock` also does the
orders with NeoAI off, to compare). The check keeps the player behind the squad and out of its
way, and counts a result as not staged if the player was in an officer's way at any look; run it
on several maps. To look for yourself:

1. `Fall In` next to someone who has given up: nobody cuffs them or picks anything up. Order it by
   name (`Restrain`) and they do.
2. Send one officer alone (their key) to clear a room that opens into another: the others stay where
   they are through the whole of it, the next room included.
3. Look through an open door or a passageway at the floor beyond it and order `Move To` (at a
   door, `Tab` or BACK gets the page that has it): they go through, not to your side of it.
4. Give an officer with a shield an `Equip...` order, then `Deploy Shield`: the shield stays out.
5. `Search Area`, or `Search and Secure` once the level is done: the officers keep going from one
   thing to the next, hiding places included, and none stands about by a bag of contraband.
6. Order `Move & Clear` and follow them in with your sights up: nobody on the clear steps aside or
   stops for you, and all of them finish it.
7. With the squad well back from a door, order `Move & Clear`: nobody goes in until all four
   are stacked, then all four go. The same for one team (both of them), and for one officer
   (they go at once).

8. Order a breach with a stinger or CS gas thrown by hand: it lands well inside, near the suspects your officers know
   of or else near the middle. With a flashbang or 9-bang it lands by the door; mirror the door first, with nobody near
   it on the other side, order the breach within some ten seconds, and it goes deeper. In a closet, and out of a launcher,
   it is as before. With `Log=1` each throw has two lines, `Breach throw: ... throws a ...` and `Breach throw: the ... went
   off ...`. Not played yet.

`[Officers] FallInSecures=1`, `FollowUps=0`, `WaitForTeam=0`, `MoveThroughDoorways=0`,
`SearchPassesOver=0` and `GrenadesDeeper=0` give the game its own ways back. If the log says
`Officers: a fault`, send it.

## Pulling a door

What should happen is in [design-doors.md](design-doors.md). `scripts\tests\doorpull.ps1` checks most
of it, posting your bound keys to the game's window only; to look for yourself:

The AI at doors, by hand (`scripts\tests\doors-ai.ps1` checks the same):

* Look at a shut door, open the menu: **Pull Door...** is the last line. An officer goes to the door and
  it comes towards them, ajar or open; the others standing in its way step aside first.
* **Open Door** still pushes it.
* Stand against a door a suspect or officer is opening: after a moment it is pulled or kicked. Kicked,
  you are stunned briefly and thrown back.
* Kick a door with a suspect against it: they are stunned for a moment.

Suspects and their own traps (`scripts\tests\traps.ps1` checks the same): be heard on the far side of
a door they have trapped. They come by another way, stay behind it, or one stands at it for some ten
seconds, cuts the wire and comes through; the trap does not go off. In the log, `Traps:` lines say who
knows, goes round, is kept from a door or takes a trap off, and `A SUSPECT` is on the line of any trap
one of them did set off.

1. Look at the handle of a shut door: under `Open` a second line, `Hold <key> to Pull Door Open`. Tap the
   key: it swings away from you as ever, when the key comes up. Close it. Hold the key: you step
   back if you have to, and it comes towards you.
2. Look at the panel: `Peek` and `Pull Door Ajar`. On a door whose lock you have not checked, also
   `Double tap <key> to Check Lock`. Tap twice: the handle is tried and the door does not move.
   Tap once: it peeks, a quarter of a second after the key comes up. If your double taps come out
   as peeks, raise `[Doors] DoubleTapSeconds`.
3. Peek a shut door with a tap, then look at its middle: `Open`, and `Hold <key> to Close Door`.
   Hold: it shuts. Peek it again and tap at the handle: it opens.
4. Listen and watch: does the step back feel right, and do the handle and your hands look right
   as the door comes? (The game's own animation is for pushing.)

If the line vanishes and the log says `The doors part of NeoAI is off`, the mod hit an error and
handed the key back to the game: send the log.

## Turning it off, and tuning

| | |
| --- | --- |
| **Insert** | every behaviour change off / on (`[General] MasterKey`) |
| **Home** | readout on / off (`[General] OverlayKey`; it starts hidden, `Overlay=1` to start with it) |
| **F8**..**F11** | the command menu for Alpha..Delta: change them in the game's controls settings (`[Orders]` sets what they start as) |
| **F5**..**F7** | the game's team keys: now they open the menu too |
| Settings | `<game>\ReadyOrNot\Binaries\Win64\NeoAI\NeoAI.ini` |
| One feature | `[Features]`: `AiDoorPull`, `BlockedDoors`, `KickStun`, `OwnTraps`, `Stress`, `ShareStress`, `Hiding`, `FireDiscipline`, `AimModel`, `FireModes`, `Lean`, `Placement`, `Senses`, `Melee`, `Orders`, `ThreatChoice`, `Search`, `CoverFire`, `Tactics`, `Throwables`, `Movement`, `Yield`, `CrouchUnderFire`, `Civilians`, `Company`, `Defiance`, `Wounds`, `BattleRifleLimbs`, `IncapArrest`, `Ambush`, `Brace`, `OwnTrigger`, `DoorPull` = 0; `[Placement] BeforeContact=0` |
| The game's own distances for lowering your weapon | `[Features] LowReadyByLength=0` |
| Obey the G3A3's long low ready | `[Features] G3A3LowReady=1` (off) |
| Stance, stress and wounds do not spoil your own aim | `[Features] PlayerPenalties=0` (on) |
| Rounds put down and kill as the game has it | `[Features] Wounds=0`; battle rifle limbs `BattleRifleLimbs=0`; no arrest for the incapacitated `IncapArrest=0` (numbers under `[Wounds]`) |
| How soon someone out of sight is lost | `[Mod] LostSightSeconds` (1.0) |
| Leaning | `[Lean]`: how far suspects and civilians bend; `[Placement]`: range, how far they move, traces a frame |
| Frame cost | `[Mod]`: `TraceBudget` (line traces a frame), `DecisionsPerFrame` |
| Everything | `[General] Enabled=0` (restart the game) |
| Remove | `scripts\uninstall.ps1` (also deletes the settings file and log) |

Saved changes to the settings apply within a second. `[Skills]` sets experience per archetype,
`[WeaponClass]` the few things a gun's own data does not say, and the lower-case sections tune the
decision model ([design.md](design.md)). The old `[Weapons]` section is no longer read. Install never overwrites an
existing settings file; delete it and reinstall to get new defaults. A file from before the SWAT
order menus has `MasterKey=F7` (the game's red team key) and `OverlayKey=F8` (Alpha's): change
them to `Insert` and `Home`. existing settings file; delete it and reinstall to get new defaults. **If yours is older than this
build, it still says `Suspect_Common=Amateur`**: change it to `Untrained` under `[Skills]` (or
delete the file and reinstall). The other new settings take their defaults without being listed.

## Log

`<game>\ReadyOrNot\Binaries\Win64\NeoAI\neoai.log`, rewritten each launch. As it ships (`[Debug] Log=0`)
it holds only the line saying NeoAI loaded and whatever is not working. **Wherever this guide says to
set `Trace=1` or `SensesLog=1`, set `Log=1` as well.** With `Log=1` it has one block
per weapon type handed out (the values read from it, and what NeoAI filled in) and a `cost over N
frames` line every 30 s, a `placement:` line when anyone placed themselves, and up to 60 `PEEK`
lines a level saying who chose what (all of them with `Trace=1`). With targeting active it also
writes a `senses:` line (how often the game was held to what NeoAI knows) and `So far this level`
(noises heard, frights from doors and blasts, screams). `SensesLog=1` under `[Debug]` records each
one. Set `Trace=1` under `[Debug]` to record every shot decision, or `Survey=1`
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
| `senses.ps1` | 7 min | SWAT still fight; who is seen is tracked as fast as stock; no tracking through walls; quarry taken from investigators; sounds remembered roughly; switching off restores; menu and back, and SWAT still carry out an arrest order |
| `stress.ps1` | 3 min | a kicked, rammed or blown door and a cry of pain frighten those near, once each |
| `behaviour.ps1` | 5 min | with surrender and placement on: surprise at once after a noise but not 5 s later; flash blinds and gas does not; a flashbang frightens without placing the thrower; walls muffle steps; the master switch and the stress switches give the game its value back; aim state lowered; live `[factions]`; a replaced move is not stopped. All passed |
| `orders.ps1` | not timed | the SWAT order menus: member and team keys (also pressed for real while the game window is in front), TO GENERIC / TO CONTEXTUAL at a door, an order to one officer reaches only them, codenames for queue places, Equip, off gives the game's menus back. All passed |
| `accuracy.ps1` | 10 min | predicted hit chance against what the game counts, about 900 rounds |
| `melee.ps1` | 15 min | predicted odds of a swing against what the game's sweep strikes, about 340 swings; good swings are taken and hopeless ones held; a knife left to itself still attacks; switching off restores. `-Plan smoke` is a 3 min version, `-Plan measure` re-measures the game's swing |
| `silhouette.ps1` | 5 min | the model's body rectangles against what a bullet can strike, about 100 views |
| `coverfire.ps1` | 6 min | rounds through a shut door at where the player was; none with `CoverFire=0`; the practised hold with a friend on the line. All passed. An officer does it too, not with `[Officers] CoverFire=0`: added since, not run yet |
| `throwables.ps1` | 6 min | a given flashbang goes where the player was; none with a friend there, nothing to throw, or `Throwables=0`. All passed (two throws of four tried) |
| `maneuver.ps1` | 6 min | a heard player gets a decision; an advance takes the door; silent movement does not move their idea of you; the hurt do not advance; the practised pair up; none with `Tactics=0`. Last, a staged fault in the tactics switches off only them. All passed |
| `movement.ps1` | about 7 min | no faster than your sprint, the multiplier does slow them, walking with a gun up, a calm civilian strolls, the master switch gives speeds back; a civilian cowers and officers and suspects crouch under fire; an officer leaves a doorway, gets out of your way, waits rather than cross your sights; the surrendered are left alone; nobody shoots running. All passed. A timed case that fails while the game runs slowly (in the background) says it could not be measured |
| `civilians.ps1` | about 4 min | each temperament to a shot far off and close; runners and hiders set off and keep clear of the shot; a gun on them; nothing from what they have not sensed; your shout; a round you really fire is heard; `Civilians=0` leaves them alone. All passed. It goes near them first: the game puts those far from you to sleep |
| `civrefuge.ps1` | about 4 min | on the mission named by `-Map`: hiders and runners each find somewhere and set off; "nowhere to go" only where the game has next to nothing either; on the Valley also from the upper floor room whose only way out starts towards the shot |
| `civsurrender.ps1` | about 3 min | on the mission named by `-Map`: a civilian whose nerve is gone does not kneel with nobody there; nobody gives up to a gun at their back they have not seen; yelled at they turn to you first, within 3 s, take a moment, and most give up within three yells. All passed. It leaves out those the game does not take the yell to (it wants a clear line from the one yelling) |
| `civorders.ps1` | about 4 min | on the mission named by `-Map`, through the command menu on civilians who gave up to your shout: Move To Exit with you walking at them, and from a doorway; Move To and Stop; Turn Around; nothing of NeoAI's moves them |
| `tactics.ps1` | 10 min | the tracked enemy is the chosen one; a suspect who loses the player goes to where they were seen, and not with `Search=0`; one who only heard sets up on a way in, and not with `BeforeContact=0`; the G3A3 setting. All passed; whether one suspect goes to look is its own choice, so a run can fail that case by luck |
| `vip.ps1` | about 2 min a part, not run yet | on a map with a VIP: `-Part order`, with everybody dealt with a group is sent in, none close to you, Bring Order to Chaos stays ticked, they walk the level, kill the VIP nobody is with, and the mission stays open with an objective that says so; `-Part some`, nothing with everybody up, and with one left that one joins them |
| `ui.ps1` | 3 min | the member keys are listed on the game's controls screen, a changed key works and holds after a restart; red is Alpha and Bravo, and the squad list reads Alpha to Delta. All passed. It puts `Input.ini` back |
| `lowready.ps1` | not timed | the player's weapons are lowered near a wall by their length as fitted: the G3A3, a silencer, a short barrel, a pistol, two shotguns with no muzzle point; off with the mod |
| `launchers.ps1` | not timed | one soldier in a mission gets a launcher and a pistol, loses their long guns, and can fire it |
| `grenades.ps1` | not timed | with the chance forced, every listed soldier carries a grenade and nobody else |
| `judgement.ps1` | 6 min | what the untrained believe about a shot against its true odds; more rounds from the badly stressed |
| `doorpull.ps1` | about 7 min a map | (`-Map RoN_<Name>_BarricadedSuspects_Core` for another map, `?game=coop` after it where it loads with no AI) your bound use keys, posted to the game's window: a press on a door opens or peeks it away when the key comes up, a hold towards you, with the player stepping clear, a double tap checks the lock and moves nothing; no pull line on Close, a one-way door or with the mod off, where Check Lock is the game's hold again; an officer walks through a pulled door and closes it |
| `doors-ai.ps1` | about 2 min | officers pull a door ajar and open when told to and push it when not; a suspect does either; a door held shut is pulled or kicked open; a kicked door stuns an officer, a suspect and you behind it (`-Map`) |
| `traps.ps1` | about 3 min, not run yet | an alarm trap put on a door: the suspects know it and your officers do not; a suspect's push, pull or kick leaves it; one sent through takes it off, from either side, and is through; one in the wire does not trip it; you do (`-Map`) |
| `gates.ps1` | 4 min | Greased Palms: the way across a shutter goes by a door; an officer ordered from outside to cuff a civilian behind it goes by the door beside it, opening it if closed, and the arrest completes; with the mod off the walking map is the game's |
| `penalties.ps1` | not timed | `PlayerPenalties`: off, no round of the player's is touched; on, only a stressed or hurt one's |
| `lean.ps1` | about 4 min with the loading; `-Map` picks the level | an officer and a suspect lean part of the way when told to, the further the further, to within 20 cm of where NeoAI expects them (an officer fully to the left can miss that on Hospital: see leaning.md); officers peeking at a suspect work out how far to; Elite suspects peeking at the player go as far as it takes and no further, and never show more than a full lean would; Untrained ones miss that by a good deal |
| `factions.ps1` | about 4 min; `-Map` picks the level (Twisted Nerve unless said) | every suspect comes from a roster entry NeoAI knows; officers are Trained or better, have a suspect's health and are stopped by a flash, gas and a taser but not through goggles or a mask; a suspect crouches in the game's animation with a rifle and with a pistol, gun on target; a drugged suspect shrugs off one beanbag and not a second, and charges; nothing has faulted or failed to install |
| `refusals.ps1` | about 2 min a part; `-Map` picks the level | what those do who will not give up. `-Part civilians`: hesitating puts their hands half up, one who backs away gets further off with their face to you, one who bolts runs, and every one of them can still be talked down after, with nothing of it left on them. `-Part suspects`: a grab for a hostage gets there; one who backs off lies in wait. `-Part hidden`: the yell that brings a civilian out of a hiding spot is answered without a second one. `-Part disguised` (Hospital): one with a pistol out of sight counts as armed, draws it and fires |
| `surrender.ps1` | 3 to 6 min a part; `-Map` picks the level (Hospital unless said) | the game's difficulties are read; no fewer give up on CASUAL than on HARD, some stand firm on STANDARD and HARD, sneaking up still works; one told to give up backs away or turns on you; company takes stress down and lifts morale; yelled at unseen none give up; one who fakes it lays the gun down and comes back up with it, or goes for a sidearm on their knees; one who means it tosses the gun or lays it down; into a hiding spot and out again. `-Part company`, `difficulty`, `ambush`, `stand`, `unseen`, `fake`, `hide` for one or several (commas) of them |
| `recoil.ps1` | not timed | the player's AKs climb as `[WeaponRecoil.*]` says, against the game's own |
| `wounds.ps1` | not timed | your own rounds at suspects and civilians: the third AP round kills (bursts in the torso, legs, arms), one or two in a limb put down or not by the set chances (with a tally), JHP kills, battle rifle limbs hurt more, the restrained incapacitated count as arrested; the game's own with the switches or Insert off; `-Map` picks a level with 18 suspects or more (`<level>?game=coop` if it comes up with none) |
| `soak.ps1` | not timed | a scripted mission with everything on: no faults, no crash, frame cost in hand |
| `ambush.ps1` | about 4 min | suspects who hear a fight set up off a doorway, those far off are placed unseen, coming through is taken on, none with `Ambush=0` (`-Map` picks the mission). All passed on Tower. WetMarket and Pier ran an older build, with 1 and 2 failures on where an ambusher aimed, not rerun since. The step that wakes far-placed suspects has not run |
| `breach.ps1` | about 5 min | a shut-in civilian kicks a locked door; suspects force single and double doors; with nobody listed they hold (`-Map`). All passed on Tower; on WetMarket all but an assertion corrected since. Shotgun entry has not come up |

The in-game ones need the game closed (they refuse otherwise) and the computer left alone. Each
launches through `test-game.ps1` and puts saves, game settings and `NeoAI.ini` back even when it
fails. Logs and tables go to `out\tests\`. A saved log can be judged again without the game:
`accuracy.ps1 -Analyze <neoai.log>`, `melee.ps1 -Analyze <neoai.log>`, `silhouette.ps1 -Analyze <neoai.log>`.

Two more scripts measure rather than pass or fail, and compare one `[Features]` switch on and off:
`scripts\measure-reaction.ps1` (how fast AI act on seeing you, and whether they shoot; 8 min) and
`scripts\measure-cost.ps1` (frame cost; 5 min).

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

The checks and probes start the game with `CoverFire`, `Tactics`, `Throwables`, `Movement`,
`Yield`, `CrouchUnderFire` and `Civilians` off unless they ask for them, so that the other checks
measure what they did before.

A character parked under the map is gone from the mod and cannot be brought back, so the tactics
checks and probes keep the suspects they will use and park only the rest and the finished ones
(`lib\Cast.ps1`). In `place`, `covermin` and `covermax` are the share of the target **in view**.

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

Targeting by senses adds nothing that shows: in a mission left to the game's own AI, NeoAI took
0.17 ms a frame on average with `Senses` off and on alike
(`scripts\measure-cost.ps1` compares any one `[Features]` switch this way). None of the figures here
was measured with searching, choice of target or placement before contact. The first seconds of a
level can have one frame of up to about 65 ms, with it off or on. In the fights `senses.ps1` stages, the busiest 30 s
took 0.3 to 0.7 ms a frame on average and up to 17 line traces a frame (about 210 in the worst one:
the budget of 200 is checked before each look, which can run a little over).

## Not in this build

* **Leans are not sent to clients** for suspects and civilians when you host co-op.
* Leaning was checked by engine screenshots and measurement, placement in staged fights on one
  mission; nobody has played a mission through with it.
* Changing fire mode plays no selector animation or sound.
* Reloading is still the stock AI's, and so are its own investigations, charges and flanks (which
  now go by what the AI believes).
* Choice of target works by withholding nearer enemies from the game, so an AI may look past
  someone at arm's length for one further off who is the greater danger.
* A suspect whose game orders keep moving them does not search; the game's move comes first.
* Searching, choice of target, placement before contact and flanking have only been run in staged
  checks, not through a mission.
* The suspect tactics leave out: locking a door behind them when falling back, stepping out of a
  grenade's way for all the practised (the game does it for one type), reloading only out of
  sight, choosing cover by what stops rifle rounds, and breaching with a tool or launcher (no
  suspect carries one). Their walks take the gait the game picks, within the speed cap.
* A suspect the game starts complying while taking out or throwing a grenade drops the throw.
* Civilians do not react to suspects ordering them about, and no weapon or armour weight is made
  up: the game's weight changes nobody's speed, yours included.
* A civilian who finds nowhere to run or hide crouches or waits where they are and looks again.
* NeoAI removes only the two stock moves that send a suspect to a place a squadmate knows of
  (`AdvanceToEnemyPosition`, `KickDoorToTarget`) when they have nothing of their own; the stock
  rally and regroup still share.
* AI do not pass NeoAI's knowledge to each other; the game's own squad sharing still hands out
  targets, which are now held back until seen.
* An AI far from the player that the game has put to sleep keeps its last state until it wakes.
* If NeoAI switches itself off after a fault mid-mission, targets it was withholding are not handed
  back; the AI get them when they next lose and regain sight.
* The SWAT order menus have been run by `orders.ps1` with a keyboard and mouse. Gamepads and
  co-op were not considered for them.
* Not tested: co-op, NeoAI's own keys themselves (editing the settings file live was tested), and
  breaching with the ram, charge or shotgun in a player's hands (the doors were told to break by the
  script).
