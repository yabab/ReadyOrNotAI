// Parts of the mod that can fail on their own. A fault or exception inside one switches that
// part off until the game restarts; the rest of NeoAI, and the player's mission, go on.
// What the game was halfway through when it faulted is not put right. Game thread only.
#pragma once

#include <type_traits>

namespace mod::parts {

enum class Part { Tactics, Rooms, Throwing, CoverFire, Defiance, Ambush, Doors, Routes, Trigger, Dodging, Hiding, Lights, Vips, Music, RandomFire, BreachThrow, Charge };
constexpr int kParts = 17;

const char* Name(Part part);

// False once the part has faulted.
bool On(Part part);
// Names what is being done, for the log should it fault. String literals only.
void At(const char* step);

// Runs `body` as `part`'s: not at all when it is off. True when it ran to its end.
bool Run(Part part, const char* step, void (*body)(void*), void* context);
// ...and whether it is off or not: for putting back what was under way.
bool Cleanup(Part part, const char* step, void (*body)(void*), void* context);

// Test staging: the next time the part is run it faults.
void FaultNext(Part part);

template <class Body>
bool Run(Part part, const char* step, Body&& body) {
    using Type = std::remove_reference_t<Body>;
    return Run(part, step, [](void* context) { (*static_cast<Type*>(context))(); }, &body);
}

template <class Body>
bool Cleanup(Part part, const char* step, Body&& body) {
    using Type = std::remove_reference_t<Body>;
    return Cleanup(part, step, [](void* context) { (*static_cast<Type*>(context))(); }, &body);
}

}  // namespace mod::parts
