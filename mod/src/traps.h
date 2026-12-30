// Suspects and the traps their own side has set on doors (docs/design-doors.md, "Their own
// traps"). The game never tells them of one, nor does it ask when NeoAI opens a door for them: here
// they know, are led round, and may take one off to go through. The police's part, finding a trap
// and taking it off, stays the game's.
// Game thread only, from inside a guarded handler, but for InstallHooks and Refuses.
#pragma once

#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::rooms {
struct Building;
}

namespace mod::traps {

void InstallHooks();

// Once a frame: which doors have a live trap, and that the suspects know it.
void Frame(SDK::UWorld* world, double now, bool changing);
void Reset();  // another level

// The live trap on a door, the same for both leaves of a pair, else nullptr.
SDK::ATrapActorAttachedToDoor* On(const SDK::ADoor* door);
// Whether a trap closes this door to `agent`: a live one, and they are not of the police.
bool Bars(const Agent& agent, const SDK::ADoor* door);

// For the hooks on what opens and kicks doors: whether `who`, a suspect, is about to set off a
// trap of their own at it. It is then not to be done.
bool Refuses(const void* door, const void* who, const char* doing);

// What the trap on this door makes of it as a way for them (neoai/door.h, TrapToll). `pressing`:
// they are going at the enemy with this much `drive`.
float Toll(const Agent& agent, SDK::ADoor* door, bool pressing, float drive);
// The same for every way of a building, for neoai::FindRoute; empty when no trap is live.
std::vector<float> Tolls(const Agent& agent, const rooms::Building& building, bool pressing, float drive);

// The route rules for a plain move of theirs to `goal`: none, as ever, unless that way leads
// through a trapped door. Then the game's own for their kind, which leave those out.
SDK::TSubclassOf<SDK::UNavigationQueryFilter> Rules(const Agent& agent, const neoai::Vec3& goal);

// ---- Taking one off --------------------------------------------------------------------------

enum class Work { Going, Done, Failed };
// They set about the trap on this door, standing at it. False: it cannot be done from here, or
// somebody is at it already.
bool Begin(const Agent& agent, SDK::ADoor* door, double now);
// One frame of it. Done: the trap is off, by them or somebody else.
Work Drive(const Agent& agent, double now);
// Where they look while at it.
bool LookAt(const Agent& agent, neoai::Vec3& at);
// Leaves it as it is, live. Nothing when they are not at one.
void Stop(const Agent& agent);

}  // namespace mod::traps
