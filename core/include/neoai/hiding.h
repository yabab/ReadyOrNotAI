// Somebody in one of the game's hiding spots, a suspect or a civilian: when they come out of it
// (docs/design-surrender.md). Engine-free; the numbers are under [hiding] in the tuning.
#pragma once

#include <cstdint>

namespace neoai {

// How long they keep to it, drawn as they go in.
struct HidingTimes {
    float stay = 90;      // s, and then they have had enough
    float quiet = 20;     // s without hearing or seeing anybody, and then they think they are alone
};
HidingTimes DrawHiding(std::uint64_t seed);

struct HidingInput {
    bool door = false;        // the spot has a door of its own (a closet), not a bed or a table
    bool seen = false;        // an officer has a clear line to some part of them, and is looking
    bool gunOnThem = false;   // an officer's gun is on where they are, with only the spot between
    float hidden = 0;         // s since they went in
    float sinceNoise = 0;     // s since they last heard or saw one of the other side, or since they went in
    HidingTimes times;
};

// Yelling is not among the reasons: it brings nobody out who has not been found.
enum class ComesOut { No, Found, HadEnough, Quiet };
const char* ComesOutName(ComesOut why);
ComesOut Leaves(const HidingInput& input);

// A spot somebody thinks of hiding in, as they have things.
struct SpotInput {
    float walk = -1;         // cm on foot to it; negative: no way there
    float toDanger = 0;      // cm from them to whoever they hide from
    float closest = 0;       // how near to those the way there comes
    bool inSight = false;    // those would see them go in
};
// Negative: it will not do. Of those that will, the nearest is worth the most.
float SpotWorth(const SpotInput& input);

}  // namespace neoai
