// Counting the walls, floors and ceilings between a sound and whoever hears it. The mod follows
// the straight line from the listener to the sound with one trace after another and shows what it
// meets to a WallCount, which says what counts, what belongs to the one before, and from where
// to look on. The sizes were settled by casting rays through the geometry of seven of the game's levels
// (scripts\research\wallcount, docs/design.md, "Hearing"). No Unreal types.
#pragma once

#include "neoai/core.h"

namespace neoai {

// Something solid on the line.
struct Obstacle {
    float along = 0;     // cm from the listener to where the line meets it
    Vec3 normal;         // of the face met, a unit vector
    // How big the whole thing is, cm: upright, and the longer and the shorter of its level sides.
    float height = 0, length = 0, width = 0;
    bool building = true;   // false: glass, cloth, leaves, a vehicle, a person, a thing carried
    bool ground = false;    // the ground itself: always counts
    bool shutDoor = false;  // the leaf of a door that is shut

    // Its size, from half of each side of its box, as they stand in the world.
    void Measure(const Vec3& x, const Vec3& y, const Vec3& z);
};

class WallCount {
public:
    // A wall is at least this high and long, a slab this wide both ways. Less is furniture or trim.
    static constexpr float kWallHeight = 180.0f, kWallLength = 100.0f, kSlabWidth = 200.0f;
    // Faces this near to each other, straight through, are one and the same: both sides of a wall
    // and the panels on it; a ceiling, what is above it and the floor on top.
    static constexpr float kWallDeep = 75.0f, kSlabDeep = 130.0f;
    // Whatever way they face, met this soon after another they are its corner or its frame.
    static constexpr float kCorner = 30.0f;

    WallCount() = default;
    WallCount(const Vec3& listener, const Vec3& sound);

    // What the line meets next, looking on from Along(). True when it is one more.
    bool Meet(const Obstacle& it);
    void Free() { along_ = length_; }  // nothing more up to the sound

    // From where to look on, cm from the listener.
    float Along() const { return along_; }
    bool Done() const { return along_ >= length_; }
    float Length() const { return length_; }
    Vec3 At(float along) const;

    int Walls() const { return walls_; }    // without the doors
    int Doors() const { return doors_; }    // shut ones; one whose frame is met first counts as a wall
    int Floors() const { return floors_; }  // slabs between storeys: a ceiling and the floor on it are one

private:
    struct Last {
        bool any = false;
        float along = 0;
        Vec3 normal;
    };
    bool Same(const Last& last, const Obstacle& it, float deep) const;

    Vec3 from_, way_;
    float length_ = 0, along_ = 0;
    int walls_ = 0, doors_ = 0, floors_ = 0;
    Last wall_, slab_;
};

// How many walls to expect on a line that is known to be blocked, when there is no time to count:
// as many as such a line meets on average in the game's levels, and never fewer than one.
int WallsExpected(float distance);

}  // namespace neoai
