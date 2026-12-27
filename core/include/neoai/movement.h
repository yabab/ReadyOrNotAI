// How AI move, by the player's own rules: nobody outruns what the player can do, nobody
// fires while running, those under fire get down, and people keep out of doorways, the
// player's way and lines of fire. Engine-free: the mod reads the characters and carries out
// what comes back. cm and seconds; docs/design-movement-civilians.md is the design, the
// numbers are under [movement] in the tuning.
#pragma once

#include <vector>

#include "neoai/core.h"

namespace neoai {

// What the player's character can do, read from it where it says (the game's own figures).
struct PlayerPace {
    float runSpeed = 320.0f;  // RunSpeed: a walk is movement.walk_share of it
    float crouch = 0.5f;      // SpeedModifier_Crouch
    float sprint = 1.3f;      // SpeedModifier_SprintMax
};
// Figures that cannot be a player's are replaced by the ones above.
PlayerPace Sane(PlayerPace pace);

// How much of a hurry whoever moves them is in. None: the game is moving them.
enum class Urgency { None, Walk, Hurry, Run };
const char* UrgencyName(Urgency urgency);

struct Going {
    Role role = Role::Suspect;
    Urgency urgency = Urgency::None;
    bool engaged = false;    // the gun is up and there is someone to use it on
    bool crouched = false;
    bool escorting = false;  // or carrying
    bool calm = false;       // a civilian with nothing to hurry about
};
// The fastest the player could go doing the same.
float SpeedCap(const Going& going, const PlayerPace& pace);

// The speed multiplier that holds a gait of `gaitSpeed` to `cap`, on top of `base`: what
// the game itself had set, for armour or compliance. Never above `base`.
float SpeedMultiplier(float base, float cap, float gaitSpeed);

// Too fast to have a gun up.
bool Running(float speed);
// Whether a gun can be fired: not while running, nor just after.
bool MayFireAtSpeed(float speed, float secondsSinceRunning);

// Whether someone under fire is, or stays, down. `secondsInPose` since they last went down
// or got up by this rule, `secondsCalm` since suppression was last at rise_below or more.
bool CrouchUnderFire(float suppression, bool down, float secondsInPose, float secondsCalm);

// ---- Room for others ------------------------------------------------------------
// Everything is judged on the level floor; heights only tell storeys apart.

// `middle` on the floor, `across` through the door, `width` of the opening. `at` is a
// character's own position (about 90 cm up).
bool InDoorway(const Vec3& at, const Vec3& middle, const Vec3& across, float width);

// Whether someone sent to `sent`, on the far side of this doorway, has stopped at its frame
// short of getting through: not in it by InDoorway's measure, but whoever follows cannot get
// by them.
bool HeldAtJamb(const Vec3& at, const Vec3& middle, const Vec3& across, float width, const Vec3& sent);

// Whether `other` is ahead of someone at `from` going `heading`, near enough to be in the
// way.
bool AheadInCorridor(const Vec3& from, const Vec3& heading, const Vec3& other);

// How near the walk from `from` to `to` comes to the line of fire, and whether that is in
// it. Standing still is `to` == `from`.
float LineClearance(const Vec3& from, const Vec3& to, const Vec3& lineFrom, const Vec3& lineTo);
bool CrossesLine(const Vec3& from, const Vec3& to, const Vec3& lineFrom, const Vec3& lineTo);

// Places out of the way of something going `heading` from `from`, for one at `at`: the
// side they are on first, then the other, then further on the way it is going. The caller
// takes the first they can walk to.
std::vector<Vec3> SidestepCandidates(const Vec3& at, const Vec3& from, const Vec3& heading);

// Places out of a doorway: the side nearer to `goal` first (where they were going; `at`
// itself when nowhere). `sent`: they were ordered to that side, so the other is no way out and
// there are places further in instead.
std::vector<Vec3> DoorwayCandidates(const Vec3& at, const Vec3& middle, const Vec3& across, const Vec3& goal,
                                    bool sent = false);

// Where to cross behind someone at `shooter` who aims at `lineTo`.
Vec3 Behind(const Vec3& shooter, const Vec3& lineTo);

}  // namespace neoai
