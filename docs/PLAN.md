# NeoAI: the original plan

**Goal:** a complete rewrite of Ready or Not's AI, C++ internals included: "a true AI for every suspect, civilian and SWAT member".
**Core complaint:** "the AI is not symmetrical with the player; and the player already has a pretty good action set."

## Problems with the stock AI (your words)
1. They don't keep an actual ammo count.
2. There doesn't seem to be a gauge for whether a shot is likely to land or not.
3. As a consequence of 1 and 2, they always fire at their targets.
4. They don't use the free leaning system avaiable to the player character, which is excellent.
5. The stress system is completely nonsensical and relies solely on armament type rather than actual logic, which means a group of 5 SWAT members spamming flash grenades, yelling and causing everyone in the map to scream generates 0 stress as opposed to using a lethal weapon.
6. When caught from behind or by surprise, the suspect AI should be very motivated to give up instead of fighting it out.
7. Suspects have perfect aim while moving whereas the player character's aim in motion is heavily influenced by the type of weapon and *(cut off in the original)*

## Core features (your words, "just core stuff", non-exhaustive)
1. **Senses:** the AI should have a true model of what it has heard and seen and who it thinks is where. This information is used to determined whether something caught it by surprise or not.
2. **Accuracy:** the AI needs to play using the same rules as the player character. The game needs a formula that calculates the odds any attack will land accurately. That formula needs to account for character posture, speed, stress level, weapon being used, distance to target, how much of the target is visible, etc.
3. **Experience:** an offset on the results of the earlier formula. Experienced shooter AI archetypes get a smaller offset from the true formula result, inexperienced shooters can be wildly misjudge their shot accuracy chance and act based on that imperfect information. For example, if the true chance of landing a shot is 63%, a soldier AI will see a chance around 58-66% and work based on that information. A ganger with no formal training could see that same 63% as 89-92% or 31-44%.
4. **Placement:** Ready or Not lets the player character lean up, down, left, right, down left and down right. I want the AI to use that animation system and to place itself with intent to use that leaning.

## Added since
- Put all the data the game offers into the aim model, weighing distance and how much of the body is visible.
- Consider burst or auto-fire at close range, where the weapon has it.
- AI sharing knowledge: out of scope for now.

## Added 2026-12-24 (your words, lightly trimmed)
**Suspects get the full package.** "Some AI archetypes in the game can open doors, breach doors and even flash before breaching a room. If we're rewriting everything, we might as well give them the full package. AI should be able to move between rooms, decide to advance on SWAT instead of hiding, more experienced suspects should be able to group together, inexperienced ones should prefer to fight alone. Etc."

**Shooting through cover.** "The vanilla AI can shoot through cover sometimes, our model should be able to; but instead of doing so on omniscience they should use their senses to do it."

**Throwables and launchers.** "The Mariposa Lily Order soldiers (MLO) can definitely flash before entering a room, but sure; they should be able to use throwables whenever they want to. Launchers too."

**SWAT orders.**
1. "The game has a generic team order menu and contextual team order menus. You can't switch between them and get stuck on the contextual menu in some situations. The game already has a 'BACK' function for multi level orders in the team command menu. Let's use that to allow the player to switch between the generic command menu and the contextual command menu when a contextual menu is active. There should be a new option TO GENERIC and TO CONTEXTUAL at the bottom of the menus using the BACK button to switch between them."
2. "You get two generic team order menus: one for teams and one for individuals. Those need to be merged. Teams stays as it is, individuals get the commands from teams plus an EQUIP command that lets you tell the AI teammate what weapon to equip and use."
3. "There's keybinds for RED team, BLUE team and GOLD (BLUE & RED) team. We need keybinds for ALPHA, BRAVO, CHARLIE & DELTA with the individual command menus."
4. "The keybinds (new and old) should open the command menu, not just select the team."
5. "Reference to team members in the menus are generic. First in line is ALPHA, second in line is always BRAVO. Change that, use their actual codenames and add a prefix ("1.", "2.", etc.) to specify their order in any queue."

**Movement and civilians.** "Make a pass on Movement and Civilian routines and rewrite as you see fit."

## Where it stands (2026-12-25)
Everything below is built. **Most of it has not been re-checked in the game since the last changes**
(see "What is left"): the staged checks (`scripts/tests`) place characters and ask one thing at a
time. On 2026-12-25 you played a couple of levels and the AI was not broken. The faults you found
are under "Found in live play".

- **Senses:** what AI have seen and heard decides whom they may target and where they aim, look and
  go, as well as surprise and peeking. No tracking through walls; sounds are placed roughly.
- **Fighting and searching from their own knowledge:** choice among visible enemies, going to look
  for one lost from sight, and suspects setting up on the way in before anyone turns up.
- **Accuracy:** guns, and melee with hands or a knife. Predicted odds match hit rates in staged
  fights (design.md, "Measured in game"). Hits the game lets through cover are not modelled.
- **Experience:** what a shooter believes is the true chance plus or minus a band, high and low
  alike: 30 points for the untrained (common suspects), 20 amateur, 10 trained, 5 professional
  (your officers, soldiers), 3 elite. Each draws their own. Stress widens the band both ways.
  (Until 2026-12-27 the untrained mostly guessed high and stress only ever raised a guess, which
  is not what you asked for.)
- **Moving:** spoils aim by kind of weapon: pistol least, then PDW, submachine gun, shotgun,
  rifle, battle rifle, machine gun.
- **Placement and leaning:** all six directions, after contact and before it.
- **Problems 1-7:** addressed (the stock game already counted ammo). Door breaches and screams
  stress those who hear them, once each.
- **Suspects' full package:** push, hold or give ground; open and kick doors and throw a flash
  before going in; move from room to room; the practised pair up, the rest fight alone.
- **Shooting through cover:** only at where they last saw or heard you.
- **Throwables and launchers:** used when the suspect carries one. Soldier factions and the
  terrorists of Neon Tomb and Relapse now and then carry a flashbang (15%). A soldier may
  carry a grenade launcher (5% each, at most one in a mission), with a pistol to fall back on.
- **SWAT orders 1-5:** all five. Member keys are F8 to F11 to begin with.
- **Member keys in the game's settings:** the controls screen lists one for each of Alpha to
  Delta (Teamwork), saved with your other bindings.
- **Codenames:** red team is Alpha and Bravo, blue Charlie and Delta. Each stands beside the
  officer's name at the bottom right, and the list reads Alpha to Delta from the top.
- **Lowering your weapon near a wall:** by how far it sticks out as fitted, not by the margins
  typed into the game's data (`LowReadyByLength=1`). AI leave out the G3A3's extra 2 m too
  (`G3A3LowReady=0`).
- **Posture, stress and injury on your own rounds:** built, off (`PlayerPenalties=0`).
- **Movement and civilians:** nobody outruns the player, officers crouch under fire and keep out of
  your way and your sights; civilians freeze, cower, hide, run, comply or argue by temperament.

**Cannot be done with what the game has:** suspects do not crouch (no animation for it).

## What is left (2026-12-25)

**Your four points about hit chance**

| point | where it stands |
| --- | --- |
| The true chance is honoured | Walking shooters: 23% predicted, 26% hit, over 622 rounds. One spot, peeking past a corner, was predicted wrongly; fixed. The full `accuracy.ps1` run is still to do |
| Moving spoils aim by kind of weapon | Met: a unit test holds the order, and the game matched the walking odds within sampling error |
| The inexperienced misjudge shots, the experienced barely | Believed lies within the band around the true chance, unit tests and `judgement.ps1` |
| Stress brings more poor shots | **Not shown.** At 25 m calm and stressed both fire. `judgement.ps1` now asks at 36 m; if the stressed fire no more there, the rule needs changing |

**To run in the game, on the current build:** `judgement`, `accuracy`, `accuracy -Plan moving`,
`lowready`, `launchers`, `penalties`, `grenades`, `ui`, `stage`, `orders`, `throwables`,
`civilians`, `maneuver`, `melee`, `soak`, `tactics`, `coverfire`, `behaviour`, `movement`,
`senses`, `stress`, `silhouette`, `recoil`.

**Fixed and waiting for those runs to confirm**
- A shooter peeking past a corner was taken to have a blocked gun, and held fire.
- The checks' log reader handed the whole log over as one item. In `ui`, `lowready`, `launchers`,
  `penalties`, `grenades` and `judgement` a "no faults" line could not fail, and `judgement` and
  `penalties` read no rounds at all. `ui`'s earlier pass says nothing about faults.
- `stage.ps1` scanned after both characters had strafed, sometimes into a wall.
- Flashing a room before going in crashed on a regroup (`throwables.ps1`).

**Open**
- In one staged case on the Valley's upper floor, fleeing and hiding civilians found nowhere to
  go. The log now says why each spot was passed over (`civilians.ps1`).

**Found in live play (2026-12-25)**
- Focus and Cover orders work the same. Check whether their code does anything different; if it
  does not, take one of the two off the individual command menu.
- Civilians' "Move to Exit" behaviour does not seem to work any more. The log of that session is
  kept in `out/tests/live-20261225-0522/neoai.log` (this PC only).
- Titles of the individual command menus do not match: the generic one shows the officer's name
  ("Tan"), the contextual one shows none, and the member-key one only the codename. All three
  should read `<Codename>: <Name>`.
- An individual order flashes on screen in that officer's team colour. It should use the special
  yellow of individual orders (not the Gold team's colour).
- "Swap With" names the officers wrongly when ordered while the squad is standing around in
  "Fall In": "1. (Alpha)" when Alpha is not first in the queue, and "2. (Open)", "3. (Open)",
  "4. (Open)" for the rest. Each entry should give the queue position and that officer's codename,
  with no parentheses. During a stack up it is correct.
- "Fall In" makes officers restrain people and collect evidence. Take that behaviour out of the
  order.
- After an officer has been told to equip a weapon, even back to the one they started with, they
  cannot deploy the shield: they take it out when asked and put it away at once. The equip order
  probably lingers, and may be blocking other equipment too; check the rest.
- When trying to use the "Move To" order beyond a threshold, the AI won't do it and instead will
  try to "Move To" in the same room they're already in. This is probably behavior we'll need to
  override/rewrite. (A threshold is the boundary between logical AI zones in the map, like doors
  and passageways.)
- The player character still says the team name instead of the codename when addressing an
  individual through their keybind menu. The game has player character audio lines for the
  codenames, we need to use those.
- Revise the logic behind incapacitation as opposed to death. If incapacitation is consistently
  achievable through the employment of the right ammo type and shot placement, treat
  incapacitation as a clean arrest for ranking purposes. If it isn't, we need to make it so.
  - JHP rounds cause massive damage to flesh, so those kill easier; though are ineffective
    against armor.
  - AP rounds defeat armor, but usually pass clean through flesh and deal less damage; thus more
    easily incapacitate rather than kill, something that should be even easier to achieve when
    placing AP shots in limbs as opposed to the torso.
  - This is less about damage numbers and more about the result of shooting someone with AP or
    JHP rounds. Damage doesn't need to change for this.
  - (Added 2026-12-26.) Make sure the AP/JHP round changes don't make people unable to be killed
    by AP rounds. Enough AP rounds will kill anyone.
  - (Added 2026-12-26.) A burst of AP rounds should kill anyone. One or two well placed (limbs
    rather than torso) AP rounds should have a likelier chance to incapacitate rather than kill.
    But that's it. If I shoot someone and several AP shots hit, they die instantly. Don't make
    this game arcade, it's a realistic tactical shooter.
- Add a secondary action to both peek and open commands for doors. Press acts as it does now:
  door is pushed in and swings away from the person. Hold is the new action that now pulls the
  door to swing towards the person. Close is still close, no change and the secondary action is
  only available when the normal open or peek command is available. Place the action with its own
  help line in the UI.
- "Move -> Clear" command for certain rooms that have a passageway between rooms isn't being
  cleared properly. Only the first SWAT AI in the queue actually moves into the final room, the
  other three stand waiting in the passageway. (Unchecked: may share a cause with the "Move To"
  item, as both involve a threshold.)
- Numbers should lower stress and increase morale. AI's that come together and/or are aware of
  each other when in contact with SWAT should have their stress lowered and their morale
  increased. Check what the code does now. The code should only be improved if it doesn't already
  behave the way I described.
- When I send an individual to move and clear a room alone and that room has an adjacent room the
  AI automatically wants to move and clear itself to do a thorough job, that secondary command
  pulls the other member of the team; it shouldn't, it should be performed by the individual
  clearing the room. There's probably more instances of this in the code, I've experienced it
  several times but only pinpointed the reason for this particular example I've given you.
- 'Search and Secure', the command that unlocks at the end of levels and lets the SWAT AI roam
  the level and restrain civilians, incapacitated or dead suspects and collect evidence isn't
  working. I suspect 'Search Room' and 'Search Area' might be suffering in the same way.
  (The log as it stood when this was reported: `out/tests/live-20261225-1908/neoai.log`, this
  PC only.)
- Check if there's already coded behavior that lets AI suspects place themselves for an ambush.
  The idea is that once shooting, explosions, yelling and screaming start happening the suspect
  AI's from other areas of a level have a random chance of pre-placing themselves in protected
  positions and already have their sights trained on doors, passageways and other chokepoints
  throughout the level to ambush incoming SWAT. If there isn't, create it.
- The current balance for suspects surrendering needs work. It's currently fine for the CASUAL
  difficulty, but suspects need to be a little more resilient in STANDARD and a lot more more
  stubborn in HARD. Mind you I still want surprise to work in all difficulties, but suspects
  should try to move away from SWAT, hesitate to give up and sometimes try something other than
  just giving up or outright open fire more frequently in STANDARD and a lot more in HARD.
- Battle Rifle rounds need to damage limbs more, we should take inspiration from the damage
  profile from shotguns; which seemingly deal a great deal of damage to limbs.
- Some soldier archetypes can kick and breach locked doors, this should be possible for more
  suspect AI archetypes, maybe even some civilian archetypes.
- (Added 2026-12-26.) The Hold command to pull the door in the Peek door spot is conflicting with
  the check door lock command. Let's change the check door lock command to double tap.

**Then:** fix what fails and run it again, merge `suspect-tactics` into `main`, rebuild, install.

**Untried:** the order menus have only been tried with keyboard and mouse.

## Where the live-play items stand (2026-12-27, `suspect-tactics`)

The items in order, as listed under "Found in live play" and added since. "Seen" means staged in
the game. A full pass of every check on one build is the last thing before the merge into `main`.

| # | item | where it stands |
| --- | --- | --- |
| 1 | Focus and Cover | The two differ in the game's code (Cover leaves the line and takes cover, Focus stays and turns), so both stay |
| 2 | Move to Exit | Fixed: NeoAI's own forced surrender left civilians stuck. Seen on Valley only |
| 3 | Menu titles | Done, seen |
| 4 | Order flash in yellow | Done, seen |
| 5 | Swap With codenames | Done, seen |
| 6 | Fall In secures nothing | Seen on Meth, Hospital, Dealer |
| 7 | Shield after Equip | Seen on Valley, Meth, Dealer |
| 8 | Move To past a threshold | Seen on Valley, Meth, Hospital, Dealer, the squad's order and one officer's |
| 9 | Codename voice lines | Done and on (`CodenameVoice=1`); heard by you. English only |
| 10 | AP and JHP | Third AP round kills, seen in torso and legs (arm only: not shown). One or two in limbs put down more often than they kill. The same third-round rule for JHP has not been staged |
| 11 | Hold to pull, and double tap to check a lock | Seen on Tower, Hospital; on Wet Market and Port all but the check's own door reset, since fixed |
| 12 | Move, Clear through a passageway | Reproduced on Meth's attic (order from the room at the foot of the stairs, player aiming up them): as at your session 1 of 4 gets up, now 4 of 4. The cause was officers on a clear being stepped aside and held for lines of fire |
| 13 | Company lowers stress | Suspects: seen. Civilians' share not staged |
| 14 | A lone officer's follow-up | Seen on Meth, Hospital, Dealer |
| 15 | Search Room, Area, and Search and Secure | Room and Area seen on Meth, Dealer, Hospital. Search and Secure at a real level end not staged |
| 16 | Suspect ambushes | Seen on Tower; rifles come onto the player in sight. Some wait with the rifle lowered until then, and some hold fire for seconds with you lined up |
| 17 | Surrender by difficulty | Passes `surrender.ps1`. Whether HARD is stubborn enough is yours to judge |
| 18 | Battle rifle limb damage | Seen on legs; arms by unit test only |
| 19 | More kinds force locked doors | Seen on Tower, Wet Market, Pier |

Also fixed along the way: grenade launchers, grenades thrown by suspects who had not been seen,
civilians kicking doors, the flash before entering a room, characters out of view keeping their
poses.

## Found in live play (2026-12-28, your words)

- "ALPHA was told to STACK UP against a threshold and his order never changed. But he started
  moving on his own and eventually got killed. That's the bug: why was ALPHA moving if his order
  was to STACK UP and he was already stacked up."

  Cause: Bravo, ALPHA's teammate, was given Open and Clear on their own afterwards. The game
  writes that order's door into the red team's one stack up record, which ALPHA's order reads, and
  NeoAI's one-officer orders did not keep that record apart (`docs/design.md`, "An order to one
  officer"). Fixed and unit tested (`neoai.records`); not yet seen in the game.
