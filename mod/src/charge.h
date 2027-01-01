// A C2 charge going off on a door: whoever the game's blast passes over though they stand in the open
// behind the door is hurt by it all the same (neoai/charge.h, docs/design-doors.md, "Charges"). The
// blast itself, the door flying apart and everything that goes with them are the game's, and so is the
// way the damage is dealt. Game thread only.
#pragma once

#include "agents.h"

namespace mod::charge {

// With the other native hooks, after those of wounds.h: it is told there whom the blast reached.
void InstallHooks();
// Once a frame: who there is.
void Frame(const Roster& roster);
void Reset();  // another level

// Somebody is being dealt damage by `causer`: noted when that is the charge going off now.
void Dealt(const SDK::AReadyOrNotCharacter* who, const SDK::AActor* causer);

}  // namespace mod::charge
