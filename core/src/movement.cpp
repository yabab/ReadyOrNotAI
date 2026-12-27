// Speed by the player's rules, getting down under fire, and keeping out of each other's way.
#include "neoai/movement.h"

#include <algorithm>
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

constexpr float kStorey = 200.0f;  // further apart in height than this is another floor

struct Flat {
    float x = 0, y = 0;
};

Flat operator-(Flat a, Flat b) { return {a.x - b.x, a.y - b.y}; }
Flat Of(const Vec3& v) { return {v.x, v.y}; }
float Dot(Flat a, Flat b) { return a.x * b.x + a.y * b.y; }
float Cross(Flat a, Flat b) { return a.x * b.y - a.y * b.x; }
float Length(Flat a) { return std::hypot(a.x, a.y); }

// Unit length, or nothing for no direction at all.
Flat Unit(Flat a) {
    const float length = Length(a);
    return length > 1e-3f ? Flat{a.x / length, a.y / length} : Flat{};
}

float PointToSegment(Flat point, Flat from, Flat to) {
    const Flat along = to - from;
    const float squared = Dot(along, along);
    const float share = squared > 1e-3f ? detail::Clamp01(Dot(point - from, along) / squared) : 0.0f;
    return Length(point - Flat{from.x + along.x * share, from.y + along.y * share});
}

float SegmentToSegment(Flat a, Flat b, Flat c, Flat d) {
    const float d1 = Cross(b - a, c - a), d2 = Cross(b - a, d - a);
    const float d3 = Cross(d - c, a - c), d4 = Cross(d - c, b - c);
    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return 0.0f;
    return std::min({PointToSegment(a, c, d), PointToSegment(b, c, d), PointToSegment(c, a, b),
                     PointToSegment(d, a, b)});
}

Vec3 Offset(const Vec3& from, Flat direction, float distance) {
    return {from.x + direction.x * distance, from.y + direction.y * distance, from.z};
}

}  // namespace

PlayerPace Sane(PlayerPace pace) {
    const PlayerPace usual;
    if (!(pace.runSpeed >= 200.0f && pace.runSpeed <= 500.0f)) pace.runSpeed = usual.runSpeed;
    if (!(pace.crouch >= 0.2f && pace.crouch <= 1.0f)) pace.crouch = usual.crouch;
    if (!(pace.sprint >= 1.0f && pace.sprint <= 2.0f)) pace.sprint = usual.sprint;
    return pace;
}

const char* UrgencyName(Urgency urgency) {
    switch (urgency) {
        case Urgency::None: return "none";
        case Urgency::Walk: return "walk";
        case Urgency::Hurry: return "hurry";
        case Urgency::Run: return "run";
    }
    return "?";
}

float SpeedCap(const Going& going, const PlayerPace& pace) {
    const auto& m = GetTuning().movement;
    const float walk = pace.runSpeed * m.walkShare;
    const float run = pace.runSpeed * pace.sprint;
    // With a gun up and someone to use it on they walk, unless they are running to get away.
    float cap = going.engaged && going.urgency != Urgency::Run ? walk : run;
    if (going.urgency == Urgency::Walk) cap = std::min(cap, m.walkPace);
    else if (going.urgency == Urgency::Hurry) cap = std::min(cap, m.hurryPace);
    else if (going.urgency == Urgency::None && going.role == Role::Civilian && going.calm)
        cap = std::min(cap, m.civilianCalm);
    if (going.crouched) cap *= pace.crouch;
    if (going.escorting) cap *= m.escortFactor;
    return cap;
}

float SpeedMultiplier(float base, float cap, float gaitSpeed) {
    if (!(base > 0)) return 0.0f;
    if (!(gaitSpeed > 1.0f) || !(cap >= 0)) return base;
    return base * std::min(1.0f, cap / gaitSpeed);
}

bool Running(float speed) { return speed > GetTuning().movement.fireMaxSpeed; }

bool MayFireAtSpeed(float speed, float secondsSinceRunning) {
    return !Running(speed) && secondsSinceRunning >= GetTuning().movement.fireSettleSeconds;
}

bool CrouchUnderFire(float suppression, bool down, float secondsInPose, float secondsCalm) {
    const auto& m = GetTuning().movement;
    if (!down) return suppression >= m.duckAt && secondsInPose >= m.upSeconds;
    return !(secondsCalm >= m.riseSeconds && secondsInPose >= m.downSeconds);
}

bool InDoorway(const Vec3& at, const Vec3& middle, const Vec3& across, float width) {
    const float height = at.z - middle.z;
    if (height < -60.0f || height > kStorey) return false;
    const Flat through = Unit(Of(across));
    if (through.x == 0 && through.y == 0) return false;
    const Flat off = Of(at) - Of(middle);
    // Its own frame is not the opening: a body against the jamb is out of the way.
    return std::fabs(Cross(through, off)) <= width / 2 - 5.0f &&
           std::fabs(Dot(through, off)) <= GetTuning().movement.doorDepth;
}

bool HeldAtJamb(const Vec3& at, const Vec3& middle, const Vec3& across, float width, const Vec3& sent) {
    const float height = at.z - middle.z;
    if (height < -60.0f || height > kStorey) return false;
    const Flat through = Unit(Of(across));
    if (through.x == 0 && through.y == 0) return false;
    constexpr float kBody = 30.0f;  // half a body: this far past the frame's line it still narrows the way
    const Flat off = Of(at) - Of(middle);
    const float depth = GetTuning().movement.doorDepth;
    if (std::fabs(Cross(through, off)) > width / 2 + kBody || std::fabs(Dot(through, off)) > depth) return false;
    const float goal = Dot(through, Of(sent) - Of(middle));
    return std::fabs(goal) > depth && Dot(through, off) * (goal > 0 ? 1.0f : -1.0f) < 10.0f;
}

bool AheadInCorridor(const Vec3& from, const Vec3& heading, const Vec3& other) {
    const auto& m = GetTuning().movement;
    const Flat way = Unit(Of(heading));
    if ((way.x == 0 && way.y == 0) || std::fabs(other.z - from.z) > kStorey) return false;
    const Flat off = Of(other) - Of(from);
    const float along = Dot(off, way);
    return along > 0 && along <= m.corridorAhead && std::fabs(Cross(way, off)) <= m.corridorHalf;
}

float LineClearance(const Vec3& from, const Vec3& to, const Vec3& lineFrom, const Vec3& lineTo) {
    if (std::fabs(from.z - lineFrom.z) > kStorey && std::fabs(from.z - lineTo.z) > kStorey) return 1e9f;
    return SegmentToSegment(Of(from), Of(to), Of(lineFrom), Of(lineTo));
}

bool CrossesLine(const Vec3& from, const Vec3& to, const Vec3& lineFrom, const Vec3& lineTo) {
    return LineClearance(from, to, lineFrom, lineTo) <= GetTuning().movement.lineMargin;
}

std::vector<Vec3> SidestepCandidates(const Vec3& at, const Vec3& from, const Vec3& heading) {
    const auto& m = GetTuning().movement;
    const Flat way = Unit(Of(heading));
    if (way.x == 0 && way.y == 0) return {};
    const Flat left{-way.y, way.x};
    const float lateral = Dot(Of(at) - Of(from), left);
    const float side = lateral < 0 ? -1.0f : 1.0f;
    const float clear = m.corridorHalf + 40.0f;
    std::vector<Vec3> out;
    // Just outside the corridor on their own side, further out, then across to the other.
    out.push_back(Offset(at, left, side * clear - lateral));
    out.push_back(Offset(at, left, side * (clear + 80.0f) - lateral));
    out.push_back(Offset(at, left, -side * clear - lateral));
    // No room to either side: on ahead until there is.
    out.push_back(Offset(at, way, 150.0f));
    out.push_back(Offset(at, way, 300.0f));
    return out;
}

std::vector<Vec3> DoorwayCandidates(const Vec3& at, const Vec3& middle, const Vec3& across, const Vec3& goal,
                                    bool sent) {
    const Flat through = Unit(Of(across));
    if (through.x == 0 && through.y == 0) return {};
    const Flat along{-through.y, through.x};
    float side = Dot(Of(goal) - Of(middle), through);
    if (std::fabs(side) < 10.0f) side = Dot(Of(at) - Of(middle), through);
    side = side < 0 ? -1.0f : 1.0f;
    const float off = GetTuning().movement.doorDepth + 90.0f;
    const Vec3 centre{middle.x, middle.y, at.z};
    std::vector<Vec3> out;
    const auto ring = [&](float to) {
        const Vec3 straight = Offset(centre, through, to * off);
        // Beside the frame before straight out, which would be the next in line's way.
        out.push_back(Offset(straight, along, 90.0f));
        out.push_back(Offset(straight, along, -90.0f));
        out.push_back(straight);
    };
    ring(side);
    ring(sent ? side * 2 : -side);
    // The squad that went in ahead of them can fill both.
    if (sent) ring(side * 3);
    return out;
}

Vec3 Behind(const Vec3& shooter, const Vec3& lineTo) {
    const Flat back = Unit(Of(shooter) - Of(lineTo));
    return Offset(shooter, back, 100.0f);
}

}  // namespace neoai
