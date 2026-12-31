// Where a grenade lands that an officer throws through a door before going in: into the room rather
// than just past the doorway (neoai/throwing.h, docs/design-doors.md, "Grenades through a door").
// The order, who throws, where they stand, the throw itself and when they go in are the game's: only
// the flight is carried on, from the doorway to the spot. Reached by no other throw: not a
// launcher's round, nor a grenade ordered to a place, nor yours, nor a suspect's.
// Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::breachthrow {

void InstallHooks();

// Once a frame: what the team gets to see of the rooms behind doors.
void Frame(SDK::UWorld* world, Roster& roster, double now, bool change);
// A grenade's first bang, for the log.
void WentOff(const SDK::AActor* grenade, const neoai::Vec3& at);
void Reset();  // another level

}  // namespace mod::breachthrow
