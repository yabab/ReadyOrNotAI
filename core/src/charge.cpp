#include "neoai/charge.h"

#include <algorithm>
#include <cmath>

#include "neoai/tuning.h"

namespace neoai::charge {
namespace {

constexpr float kHighest = 0.75f;  // of the leaf's height: the lines of a low one start no higher

Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The shortest distance between two straight pieces, a to b and c to d.
float Apart(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    const Vec3 u = Minus(b, a), v = Minus(d, c), w = Minus(a, c);
    const float uu = Dot(u, u), vv = Dot(v, v), uv = Dot(u, v), uw = Dot(u, w), vw = Dot(v, w);
    float s = 0, t = 0;  // how far along each the nearest points are
    const float square = uu * vv - uv * uv;
    if (uu > 0 && square > 1e-4f * uu * vv) s = std::clamp((uv * vw - vv * uw) / square, 0.0f, 1.0f);
    if (vv > 0) t = std::clamp((uv * s + vw) / vv, 0.0f, 1.0f);
    if (uu > 0) s = std::clamp((uv * t - uw) / uu, 0.0f, 1.0f);
    const Vec3 gap{w.x + u.x * s - v.x * t, w.y + u.y * s - v.y * t, w.z + u.z * s - v.z * t};
    return std::sqrt(Dot(gap, gap));
}

float Past(const Vec3& person, const Face& face) {
    return -((person.x - face.at.x) * face.team.x + (person.y - face.at.y) * face.team.y);
}

}  // namespace

float Beyond(const Vec3& person, const Face& leaf, const Face& shut) {
    return std::min(Past(person, leaf), Past(person, shut));
}

Vec3 Start(const Vec3& middle, float bottom, const Vec3& team) {
    const auto& t = GetTuning().charge;
    const float height = std::max(2.0f * (middle.z - bottom), 0.0f);
    return {middle.x - team.x * t.offCm, middle.y - team.y * t.offCm, bottom + std::min(t.chestCm, kHighest * height)};
}

bool Covers(const Body& other, const Vec3& from, const Vec3& to) {
    const float thick = GetTuning().charge.bodyCm;
    return Apart(from, to, other.head, other.hips) < thick || Apart(from, to, other.hips, other.feet) < thick;
}

int Clear(const Vec3& from, std::span<const Part> parts, std::span<const Body> others) {
    return static_cast<int>(std::count_if(parts.begin(), parts.end(), [&](const Part& part) {
        return !part.solid && std::none_of(others.begin(), others.end(),
                                           [&](const Body& other) { return Covers(other, from, part.at); });
    }));
}

Outcome Judge(const Person& person, bool civilians) {
    const auto& t = GetTuning().charge;
    if (person.reached) return Outcome::Reached;
    if (person.down) return Outcome::Down;
    if (person.immune) return Outcome::Immune;
    if (person.beyond <= 0) return Outcome::TeamSide;
    if (person.distance > t.reachCm) return Outcome::TooFar;
    if (person.role == Role::Civilian && !civilians) return Outcome::Spared;
    if (static_cast<float>(person.clear) < t.parts) return Outcome::Shielded;
    return Outcome::Hit;
}

const char* Why(Outcome outcome) {
    switch (outcome) {
        case Outcome::Reached: return "The game's blast hit them";
        case Outcome::Down: return "down already";
        case Outcome::Immune: return "nothing in the game can hurt them";
        case Outcome::TeamSide: return "on the team's side of the door";
        case Outcome::TooFar: return "too far off";
        case Outcome::Spared: return "a civilian, spared by the settings";
        case Outcome::Shielded: return "no clear line from the middle of the door";
        case Outcome::Hit: return "in the open";
    }
    return "";
}

}  // namespace neoai::charge
