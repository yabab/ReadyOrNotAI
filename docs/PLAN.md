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

## Where it stands (2026-12-23)
- **Senses:** built. What AI have seen and heard now decides whom they may target, where they aim, look and go, besides surprise and peeking: no tracking through walls, sounds placed roughly (`Senses`, `scripts/tests/senses.ps1`). Which threat to take on and how to search are still the stock AI's, and flanking still picks its spot from your true position. Not yet played through a mission.
- **Accuracy:** built for guns; predicted odds match hit rates in staged fights (design.md, "Measured in game"); hits through cover are not modelled. Melee with hands or a knife too (`Melee`): 340 staged swings, 54% predicted, 57% struck (design.md §7c). That last full `melee.ps1` pass predates the final simplification of the model and is to be re-run on the merged build; not yet played through a mission. Thrown grenades are not covered: suspects and civilians have no throw, and SWAT throw on your orders.
- **Experience:** built. Common suspects are set to "amateur", who misjudge less than your ganger example.
- **Placement:** built. Only reacts after contact; finds side edges, cover points and the nearest door.
- **Problems 1–7:** addressed (the stock game already counted ammo). Door breaches and screams now stress those who hear them, once each (`scripts/tests/stress.ps1`).
- **Undecided:** G3A3 low-ready distance, posture/stress/injury penalties that only the AI gets.
- **Next (proposed):** play missions through with it; then let AI search and pick threats from what they know.
