// Free lean for AI in the six directions the player character has: left, right, up, down,
// down-left and down-right, and anywhere between upright and all the way. Values are counted
// as the game counts its own free lean: x to the right (+-40), z up (to 30) and down (to -40).
//
// SWAT use the player's animation blueprint, which leans from the game's own fields, so
// writing those is all it takes. Suspects and civilians use a blueprint that ignores them:
// for those the upper body is bent after each animation evaluation, before the game moves
// hitboxes, sockets, attachments and eyes to the bones, so everything moves together. A
// suspect crouches in the game's own animation (crouch.h), and a lean goes on top of it as it
// does standing. Where that animation cannot be had, or their hands are empty, the crouch is
// made the same way as a lean: hips down, knees bent, feet where the animation has them.
#pragma once

#include <string>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::lean {

// The points of a body that matter for seeing and being seen, cm in the character's own
// frame: x the way it faces, y to its right, z up, from the actor's location.
struct Points {
    neoai::Vec3 eye, muzzle, head, chest, pelvis, kneeLeft, kneeRight, footLeft, footRight;
};
constexpr int kJoints = 11;  // the joints the bending turns about (see lean.cpp)

// How far they lean, in the game's own measure. Nothing: upright.
struct Amount {
    float x = 0, z = 0;
    bool operator==(const Amount&) const = default;
};
Amount Full(neoai::Lean direction);  // all the way
Amount Between(const Amount& from, const Amount& to, float share);
neoai::Lean Direction(const Amount& amount);  // which of the six it comes to
float Share(const Amount& amount);            // how far of all the way, 0..1

// A character's posed skeleton standing straight, as last seen, per stance.
struct Upright {
    bool valid = false;
    double at = -100;
    Points points;
    neoai::Vec3 joint[kJoints];
};

struct State {
    Amount want;
    Upright upright[2];  // standing, crouched
    Amount dodge;  // comes before `want` until then (Dodge)
    double dodgeUntil = -100;
    float x = 0, z = 0;  // where the lean is now
    bool low = false;    // told to crouch (Crouch)
    float crouch = 0;    // 0..1: how far down that has them
    bool animated = false;  // by the game's animation, not by bending
    bool pistol = false;    // ...which holds a pistol, and has the torso to turn back (Square)
    double at = -1;      // game time x, z and crouch were last advanced
    bool held = false;   // the game's fields are ours, and the mesh is kept posed
    double takenAt = -100, wakeUntil = -100;  // see Wake
    double thereAt = -1;  // since when they have been leaning as far as asked, -1: on the way
    int stepped = -1;     // which leg is out to the side with it, for the bent (Solve)
    long long bentOn = -1;  // for the log: the frame they were last bent on, where that left the
    neoai::Vec3 chest;      // chest in the mesh's space, and how far it had taken it
    float taken = 0;
};

// Where the body would be if the character leaned that far, worked out from its own
// skeleton without posing it: for suspects and civilians by the same bending that will be
// applied, for SWAT by what the player's animation was measured to do. False until the
// character has been seen standing straight in its present stance (`Look` sees to that).
bool Leaned(const Agent& agent, const Amount& amount, Points& out);
bool Leaned(const Agent& agent, neoai::Lean direction, Points& out);  // all the way
// Reads the upright shape if the character stands straight; `fresh` even if just read.
void Look(Agent& agent, double now, bool fresh = false);
// A point of those, for a character at `at` facing `yawRadians`.
neoai::Vec3 ToWorld(const neoai::Vec3& local, const neoai::Vec3& at, float yawRadians);
neoai::Vec3 ToLocal(const neoai::Vec3& world, const neoai::Vec3& at, float yawRadians);

void Reset();  // a new level

void Want(Agent& agent, const Amount& amount);
// Leaves that lean for another until the given time, to get out from under a gun.
void Dodge(Agent& agent, const Amount& amount, double until);
// Down into a crouch, or up again, for a suspect. Asked again while they are to stay down.
void Crouch(Agent& agent, bool down);
// Something is left to do for them (Update).
bool Needed(const Agent& agent, double now);
// Whether they have been leaning just as far as asked for that many seconds.
bool Settled(const Agent& agent, double now, double seconds);
// The game stops posing the skeletons of characters far off or unseen. `Posed` says whether
// this one's can be read as it now is; `Wake` has it posed until the given time.
bool Posed(const Agent& agent, double now);
void Wake(Agent& agent, double until);
// Once a frame for everyone leaning or wanting to: moves the lean along and gives the
// character back to the game once it is upright again.
void Update(Agent& agent, double now);
// The animation of `animInstance` has just been evaluated.
void OnPose(const SDK::UObject* animInstance, Roster& roster, double now);

// How far the character is leaning now, by what has actually been applied, and which way.
Amount Now(const Agent& agent);
neoai::Lean Current(const Agent& agent);
bool GameAnimated(const Agent& agent);
const char* Name(neoai::Lean direction);
// Since the last time asked, with [Debug] Log on: whether the bent stayed bent.
std::string Report();

}  // namespace mod::lean
