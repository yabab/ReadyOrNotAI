// What lies between somebody and a sound: the walls, shut doors and floors on the straight line,
// counted by one trace after another (neoai/walls.h says what is one). Whether the line is clear
// is always found out afresh; what is counted on one that is not is kept for a second, so that a
// walk or a burst is counted once. Game thread only.
#pragma once

#include <functional>
#include <string>

#include <neoai/hearing.h>

#include "agents.h"

namespace mod::walls {

struct Line {
    neoai::Vec3 at;                 // the place of the sound, for the storey and in or out of doors
    neoai::Vec3 from;               // where on its maker it comes from: the end of the line
    SDK::AActor* maker = nullptr;   // neither is in its own way
    SDK::AActor* thing = nullptr;
    float own = 0;                  // cm round `from` that are part of what makes it: a door's frame and other leaf
    // An answer of a moment ago does for whether it is clear: for gunfire, a dozen noises a second.
    bool again = false;
};

// Fills in what `path` has to come through to `self`. Asked after each wall, `lost` says whether
// more would make no difference: the rest is then not counted. Out of traces for this frame, the
// last count for about this line stands, or an estimate by the distance (SoundPath::guessed).
void Measure(SDK::UWorld* world, const Agent& self, const Line& line, neoai::SoundPath& path,
             const std::function<bool(const neoai::SoundPath&)>& lost);

// "2 walls and a floor", "a shut door", "clear", for the log.
std::string Between(const neoai::SoundPath& path);

std::string Report();  // "" when nothing was counted
void Reset();

}  // namespace mod::walls
