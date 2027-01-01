// Whom a C2 charge on a door hurts besides those the game's own blast found. The game sends its blast
// from the mirror gun's place under the door, 5 cm off the floor, and passes over whoever has anything
// at all in the way of that one line (docs/stock-ai/attacks-and-noises.md, "The blast of a charge").
// Whoever it missed is hurt as it would have hurt them, if
//   - they are on the far side of the door, away from the charge and the team that set it,
//   - within 3 m of the middle of the door, and
//   - more than one part of them is in a straight line from there, at chest height.
// The mod says where everybody is and what is solid; the rest is decided here. Numbers: Tuning::charge,
// under [charge]. docs/design-doors.md, "Charges".
#pragma once

#include <span>

#include "neoai/core.h"

namespace neoai::charge {

// One face of a leaf: a point on it, and the level unit vector to the side the charge is on.
struct Face {
    Vec3 at, team;
};
// How far somebody is past the door, cm; negative on the team's side. An open leaf no longer lies in
// the doorway, and they have to be past both: the leaf as it hangs, and as it is when shut.
float Beyond(const Vec3& person, const Face& leaf, const Face& shut);

// Where the lines start: the middle of the leaf at chest height, a little off its far face, so that
// neither the leaf nor its frame is in the way. `bottom` is the height of the leaf's lower edge.
Vec3 Start(const Vec3& middle, float bottom, const Vec3& team);

// Somebody who may stand in the way of another.
struct Body {
    Vec3 head, hips, feet;
};
// A part of somebody the blast may reach, and whether something solid is before it: a wall, a shut
// cupboard, furniture as far up as it goes.
struct Part {
    Vec3 at;
    bool solid = false;
};
// Whether `other` is in the way of the line.
bool Covers(const Body& other, const Vec3& from, const Vec3& to);
// How many of the parts nothing and nobody is before.
int Clear(const Vec3& from, std::span<const Part> parts, std::span<const Body> others);

struct Person {
    Role role = Role::Suspect;
    bool reached = false;  // by the game's own blast, whatever it took from them
    bool down = false;     // dead, unconscious or incapacitated before it went off
    bool immune = false;   // the engine lets nothing hurt them, so the blast does not ask after them
    float beyond = 0;      // Beyond()
    float distance = 0;    // cm from Start() to their middle
    int clear = 0;         // Clear()
};
enum class Outcome {
    Reached,   // the game's blast has dealt with them: never a second time
    Down,
    Immune,
    TeamSide,
    TooFar,
    Spared,    // a civilian, and the settings say so
    Shielded,
    Hit,       // missed by the blast and in the open: they take its damage now
};
// Giving up, cuffs and playing dead make no difference, as they make none to the game's blast.
Outcome Judge(const Person& person, bool civilians);
const char* Why(Outcome outcome);

}  // namespace neoai::charge
