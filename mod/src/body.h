// What a shooter can actually see of a target, part by part, and how much room there is in
// front of the gun. Game thread only.
#pragma once

#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod::body {

constexpr int kSamples = 27;  // points traced on a body (each from the eyes, then the muzzle)

// One traced point: whose it is, where (as the offsets below) and whether it was clear.
struct Seen {
    neoai::BodyPart part;
    float right, up;
    bool clear;
};

// Traces points over `target`'s skeleton. A point counts only when both the eyes and the
// muzzle have a clear line to it. Offsets are cm right and up of `chest` as seen from the
// eyes; `facingDegrees` is how the target is turned (0 faces the shooter).
neoai::BodyView Measure(SDK::UWorld* world, SDK::AReadyOrNotCharacter* shooter, SDK::AReadyOrNotCharacter* target,
                        const neoai::Vec3& eyes, const neoai::Vec3& muzzle, const neoai::Vec3& chest,
                        float facingDegrees, std::vector<Seen>* seen = nullptr);

// Where the game's low ready would see a wall: free space ahead of the eyes along `direction`,
// 0 when there is none within reach. `blockedCm` is the weapon's own low-ready range.
float Clearance(SDK::UWorld* world, SDK::AReadyOrNotCharacter* shooter, const neoai::Vec3& eyes,
                const neoai::Vec3& direction, float blockedCm);

// "head torso L.arm", or "nothing".
const char* Describe(const neoai::BodyView& view, char* buffer, int size);

}  // namespace mod::body
