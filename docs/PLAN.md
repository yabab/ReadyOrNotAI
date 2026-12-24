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

## Where it stands (2026-12-23)
- **Senses:** built. What AI have seen and heard now decides whom they may target, where they aim, look and go, besides surprise and peeking: no tracking through walls, sounds placed roughly (`Senses`, `scripts/tests/senses.ps1`). Which threat to take on and how to search are still the stock AI's, and flanking still picks its spot from your true position. Not yet played through a mission.
- **Accuracy:** built for guns; predicted odds match hit rates in staged fights (design.md, "Measured in game"); hits through cover are not modelled. Melee with hands or a knife too (`Melee`): 340 staged swings, 54% predicted, 57% struck (design.md §7c). That last full `melee.ps1` pass predates the final simplification of the model and is to be re-run on the merged build; not yet played through a mission. Thrown grenades are not covered: suspects and civilians have no throw, and SWAT throw on your orders.
- **Experience:** built. Common suspects are set to "amateur", who misjudge less than your ganger example.
- **Placement:** built. Only reacts after contact; finds side edges, cover points and the nearest door.
- **Problems 1–7:** addressed (the stock game already counted ammo). Door breaches and screams now stress those who hear them, once each (`scripts/tests/stress.ps1`).
- **Undecided:** G3A3 low-ready distance, posture/stress/injury penalties that only the AI gets.
- **Next (proposed):** play missions through with it; then let AI search and pick threats from what they know.
