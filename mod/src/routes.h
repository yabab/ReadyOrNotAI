// Two things wrong with the ways the game finds, both seen at the shutters of Greased Palms.
//
// Its breakable gates stop a body but are left out of its walking map. Whoever's way lay
// through one, SWAT and suspects alike, walked into it and stayed there, and an officer sent
// to cuff the one behind it stood trying through the wall. While the mod is changing things
// the gates are put into the map, so that the way found goes round them. A gate that is
// broken loses its collision, and with that its place in the map.
//
// The rules an officer walks by rule out every closed door. With the gate in the map, that
// sends a restrain job behind it the long way round the building past the door beside it. So
// where the way through a closed door is far shorter, the officer sent to cuff somebody takes
// it, and opens it. Never a locked or a trapped one. Game thread only.
#pragma once

#include "sdk.h"

namespace mod::routes {

void InstallHooks();  // from the hook thread
bool Hooked();

// Each frame of a level with its characters in, `in` being the master switch.
void Frame(SDK::UWorld* world, bool in);
void Reset();  // a new level: the old one's gates and jobs are gone with it

}  // namespace mod::routes
