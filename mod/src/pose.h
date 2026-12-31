// The game freezes the skeletons of characters that are far off or not being drawn, partly or
// wholly. What needs the body to move then never happens: a lean, a throw's release (an event
// in its animation), a gun brought round. A character is kept posed while anything of ours
// needs it. The game decides how often on every frame, more than once: that it leaves these be is
// seen to where it does (natives.cpp, PoseRateDetour).
#pragma once

#include <cstdint>

#include "sdk.h"

namespace mod::pose {

enum Why : unsigned { Leaning = 1, Throwing = 2, Firing = 4, Ambushing = 8 };

struct Kept {
    unsigned holders = 0;   // Why bits
    std::uint8_t tick = 0;  // the mesh's settings from before the first of them
    bool rate = false, ticking = true;
    float interval = 0;
};

// Asked again each frame: the game puts its own settings back.
void Keep(SDK::AReadyOrNotCharacter* actor, Kept& kept, Why why);
// The game's settings come back once nobody needs them posed.
void Release(SDK::AReadyOrNotCharacter* actor, Kept& kept, Why why);

}  // namespace mod::pose
