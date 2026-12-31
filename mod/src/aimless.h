// Suspects firing at random round them while they know of nobody, by level (neoai/aimless.h,
// docs/design-tactics.md): on two levels the game's own "Fire Randomly" is let be, on others NeoAI
// has some of them do the same, and on every other the game's is refused too. What a burst is
// made of is the game's in both cases: its scripted fire at a point, off by its penalty for that,
// with ammunition that does not come out of their magazine. Putting civilians and hostages to
// death is none of this and is left alone. Game thread only.
#pragma once

#include <string>

#include <neoai/aimless.h>

#include "agents.h"

namespace mod::aimless {

// Whose random fire this suspect is at: the game's action, a burst of NeoAI's (or one that ended
// just now), or nobody's.
neoai::aimless::Source At(const Agent& agent, double now);

// Whether this is the game's "Fire Randomly". Cheap: asked of everything the game weighs.
bool IsRandomFire(const SDK::FAIActionData& action);
// ...and whether the game may have `self` do it: not where the level has none, nor too early.
bool Allows(SDK::UWorld* world, const Agent& self, double now);

// Once a frame, after whatever else has a use for them.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
std::string Describe(const Agent& agent, double now);  // a line for the readout, may be empty
std::string Report(const Roster& roster);              // for the log; empty where there is none
void Reset();                                          // a new level

}  // namespace mod::aimless
