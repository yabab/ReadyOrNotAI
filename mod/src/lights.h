// The light and lasers on your officers' guns, which go by yours: there is no order for it, they
// see what you have on and do the same. The game's own copying asks a gun for its first laser and
// no other. On a unit with a visible and an infrared one (PEQ-15, MAWL) that is the visible one,
// so yours in infrared looked switched off to them; with an infrared pointer on your pistol they
// lit up the visible laser on their rifles.
// Only what the game has put on an officer's gun is ever switched. Game thread only.
#pragma once

#include "sdk.h"

namespace mod {
class Roster;
}

namespace mod::lights {

// Once a frame.
void Frame(SDK::UWorld* world, const Roster& roster, double now, bool changing);

}  // namespace mod::lights
