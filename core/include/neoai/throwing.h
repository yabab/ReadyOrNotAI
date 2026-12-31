// Where an officer's grenade is to land when it is thrown through a door ahead of going in. The game
// never picks a spot: it lets go in the middle of the doorway and leaves the rest to the physics
// (docs/stock-ai/tactics.md, 4). What lands where:
//   - stinger and gas go well into the room: near the suspects the officers know of, else near its middle;
//   - flash and 9-bang stay by the door, as the game has it, unless the officers know nobody is
//     holding it; then they go as far in as the others;
//   - whatever cannot be reached gives way to the nearest place that can, and in the end to the game.
// The mod says what is known and what the room looks like; the engine's own answers (is there floor
// here, is this line free) come through World. Numbers: Tuning::throwing, under [throwing].
// docs/design-doors.md, "Grenades through a door".
#pragma once

#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "neoai/core.h"

namespace neoai::throwing {

enum class Grenade { Flash, NineBang, Stinger, Gas, Other };
const char* Name(Grenade grenade);

// A suspect as the officers know of them: never where they really are.
struct Known {
    Vec3 at;                // on the floor or at body height; only its place on the map counts
    float doubt = 0;        // cm they may be off it by now
    float age = 0;          // s since this was seen or heard
    bool seen = false;      // seen, not only heard
    bool behind = true;     // the place is in the room behind the door
    std::optional<Vec3> facing;  // which way they faced when seen
};

// What there is to know about who is by the door on the other side.
enum class Door {
    Unknown,  // nobody has had a good look lately, or somebody may have come to it since
    Held,     // somebody was seen near it, or turned to it
    Free,     // the whole of what is by it was seen a moment ago, with nobody holding it
};
struct DoorView {
    Door door = Door::Unknown;
    const char* why = "";
};
// `looks`: for each place by the door, inside, how many seconds ago somebody saw it (negative: never).
DoorView JudgeDoor(const Vec3& doorway, std::span<const float> looks, std::span<const Known> known);

struct Throw {
    Grenade grenade = Grenade::Other;
    Vec3 doorway;           // where it passes through, the middle of the opening
    Vec3 inward;            // level unit vector, from the thrower's side into the room
    std::vector<Vec3> room;     // places on its open floor
    std::vector<Known> known;
    std::vector<float> looks;   // as for JudgeDoor
    std::vector<Vec3> friends;  // officers and you
    float hand = 0;         // cm it flies before it is in the doorway
    float fuse = 0;         // s from the hand to the bang
};

struct World {
    // The open floor of that same room at a place, or right next to it; nothing when there is none.
    std::function<std::optional<Vec3>(const Vec3&)> floor;
    // Whether a grenade gets along this line.
    std::function<bool(const Vec3&, const Vec3&)> clear;
};

struct Plan {
    bool ours = false;      // false: the game's own throw, untouched
    Vec3 spot;              // on the floor
    std::vector<Vec3> flight;  // from the doorway (not among them) to over the spot
    Vec3 heading;           // unit vector: which way it leaves the doorway
    bool atSuspects = false;
    DoorView door;
    const char* why = "";
};
Plan Choose(const Throw& throwing, const World& world);

// How long a thrown grenade takes over these legs, s, as the game moves it: 1500 cm/s gaining to
// 2500, and at least a frame for each.
float FlightSeconds(float hand, const Vec3& doorway, std::span<const Vec3> flight);

}  // namespace neoai::throwing
