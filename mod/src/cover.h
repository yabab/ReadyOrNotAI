// What stands between a muzzle and a point, as a bullet would find it: each solid's
// thickness and material from traces both ways, against the game's own penetration table.
// Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/tactics.h>

#include "sdk.h"

namespace mod {
class Roster;
}

namespace mod::cover {

struct Ammo {
    float distance = 0;     // the ammunition's PenetrationDistance
    int level = 0;          // its PenetrationLevel
    float damage = 0;
};
Ammo AmmoOf(const SDK::ABaseMagazineWeapon* weapon);

struct Probe {
    neoai::CoverPath path;
    std::vector<neoai::Solid> solids;
    std::vector<float> at;              // how far along the line each begins, cm
    std::vector<std::string> names;     // what each is, for the log
    int traces = 0;
};

// Characters and what they hold are not solids. `ammoLevel` is for the path's `stopped`.
Probe Measure(SDK::UWorld* world, const Roster& roster, const neoai::Vec3& from, const neoai::Vec3& to,
              int ammoLevel);

// How far a round fired from `from` along `direction` (a unit vector) gets, cm: to the face of
// whatever stops it, or `reach`. Characters do not stop it.
float Travels(SDK::UWorld* world, const Roster& roster, const neoai::Vec3& from, const neoai::Vec3& direction,
              float reach, const Ammo& ammo);

// One line: each solid's thickness and density, and the depth.
std::string Describe(const Probe& probe);

void Reset();  // a new level

}  // namespace mod::cover
