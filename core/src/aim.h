// The target geometry and the error model shared by single shots and strings of fire.
//
// A projectile lands at: where the shooter points, plus a bell-shaped error, plus the
// weapon's even spread (the game draws it that way), plus recoil not held down.
#pragma once

#include <array>
#include <span>
#include <vector>

#include "neoai/core.h"

namespace neoai::detail {

// A rectangle of the target as angles seen by the shooter, degrees right and up of the
// line to the reference point.
struct Rect {
    float x = 0, y = 0;
    float halfWidth = 0, halfHeight = 0;
    float weight = 1;           // -1 takes the overlap of two parts back out
    int part = -1;
};

constexpr int kMaxRects = 32;   // seven parts and their 21 possible overlaps
struct Silhouette {
    std::array<Rect, kMaxRects> rects{};
    int solid = 0;              // the parts themselves, listed first
    int count = 0;              // ...followed by the overlaps
};
Silhouette Outline(const TargetView& target, float distance);

// The scatter of one projectile about its line, per axis, degrees.
struct Scatter {
    float sigmaX = 0, sigmaY = 0;  // standard deviation of the bell-shaped part
    float evenX = 0, evenY = 0;    // half range of the even part
};

struct AimError {
    float human = 0;            // the pointing: rounds of a string mostly share it
    Scatter weapon;             // fresh for every projectile
    float climbX = 0, climbY = 0;  // earlier kick not yet pulled back
};
// `part`: the BodyPart aimed at, -1 for the plain silhouette (a body).
AimError SplitAimError(const ShooterState& shooter, const TargetView& target, int part);
// The part SolveAim picks, for those who only need the error. -1 where it makes no difference.
int PartAimedAt(const ShooterState& shooter, const TargetView& target);
// Pointing error plus weapon scatter, as one error per axis.
Scatter Combined(const AimError& error);

// Something is in sight and in range, and the weapon can be brought to bear.
bool Shootable(const ShooterState& shooter, const TargetView& target);
int Pellets(const WeaponProfile& weapon);
// Chance that one projectile with this scatter, pointed at (x, y), lands on the silhouette.
double ChanceAt(const Silhouette& silhouette, float x, float y, const Scatter& scatter);

// One round of a string.
struct Round {
    Scatter scatter;            // of each projectile, less the error all rounds share
    float aimX = 0, aimY = 0;   // the pointing part of scatter's sigma (not weapon spread)
    float climbX = 0, climbY = 0;
};
constexpr int kMaxString = 40;
float SecondsBetweenRounds(const WeaponProfile& weapon);
// `common` is the standard deviation of the error the rounds share.
float CommonError(const AimError& error);
std::vector<Round> StringRounds(const ShooterState& shooter, const TargetView& target, int rounds, int part);

constexpr int kMaxNodes = 41;
// Aiming at (x, y): every projectile's error is one part shared by all (sigma `common`)
// plus its own. `after[i]` receives the chance that any of rounds 0..i has landed,
// `each[i]` the chance that round i does. `nodes` <= kMaxNodes sets the accuracy.
void StringChances(const Silhouette& silhouette, float x, float y, float common,
                   std::span<const Round> rounds, int pellets, int nodes, std::span<float> after,
                   std::span<float> each);

}  // namespace neoai::detail
