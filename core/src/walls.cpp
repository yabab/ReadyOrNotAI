// Counting the walls, floors and ceilings between a sound and whoever hears it.
#include "neoai/walls.h"

#include <algorithm>
#include <cmath>

namespace neoai {
namespace {

constexpr float kLevel = 0.7f;        // a face whose normal is this upright is a floor or a ceiling
constexpr float kPastFace = 1.0f;     // cm on from a face before looking for the next
constexpr float kPastThing = 5.0f;    // ...and from one that does not count
constexpr float kFarthestJump = 80.0f;  // cm along the line, however flat it meets a wall
constexpr float kCmPerWall = 850.0f;

float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

}  // namespace

void Obstacle::Measure(const Vec3& x, const Vec3& y, const Vec3& z) {
    const Vec3 sides[3] = {x, y, z};
    float full[3], steep[3];
    int up = 0;
    height = 0;
    for (int i = 0; i < 3; ++i) {
        full[i] = 2 * std::sqrt(Dot(sides[i], sides[i]));
        steep[i] = full[i] > 0 ? 2 * std::fabs(sides[i].z) / full[i] : 0;
        height += 2 * std::fabs(sides[i].z);
        if (steep[i] > steep[up]) up = i;
    }
    const float a = full[(up + 1) % 3], b = full[(up + 2) % 3];
    length = std::max(a, b);
    width = std::min(a, b);
}

WallCount::WallCount(const Vec3& listener, const Vec3& sound) : from_(listener) {
    const Vec3 line{sound.x - listener.x, sound.y - listener.y, sound.z - listener.z};
    length_ = std::sqrt(Dot(line, line));
    if (length_ > 0) way_ = {line.x / length_, line.y / length_, line.z / length_};
}

Vec3 WallCount::At(float along) const {
    return {from_.x + way_.x * along, from_.y + way_.y * along, from_.z + way_.z * along};
}

bool WallCount::Same(const Last& last, const Obstacle& it, float deep) const {
    if (!last.any) return false;
    const float on = it.along - last.along;
    return on < kCorner || on * std::fabs(Dot(way_, last.normal)) < deep;
}

bool WallCount::Meet(const Obstacle& it) {
    const bool slab = !it.shutDoor && std::fabs(it.normal.z) > kLevel;
    const bool counts = it.ground || it.shutDoor ||
                        (it.building && (slab ? it.width >= kSlabWidth
                                              : it.height >= kWallHeight && it.length >= kWallLength));
    if (!counts) {
        along_ = std::max(along_, it.along) + kPastThing;
        return false;
    }
    Last& last = slab ? slab_ : wall_;
    const float deep = slab ? kSlabDeep : kWallDeep;
    const bool same = Same(last, it, deep);
    if (!same) {
        last = {true, it.along, it.normal};
        ++(slab ? floors_ : it.shutDoor ? doors_ : walls_);
    }
    // What is left of its depth holds nothing new.
    const float straight = std::max(std::fabs(Dot(way_, last.normal)), 0.05f);
    const float behind = std::min(last.along + deep / straight, it.along + kFarthestJump);
    along_ = std::max({along_, it.along + kPastFace, behind});
    return !same;
}

int WallsExpected(float distance) {
    return std::max(1, static_cast<int>(std::lround(0.75f + distance / kCmPerWall)));
}

}  // namespace neoai
