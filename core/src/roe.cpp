#include <algorithm>
#include <cmath>

#include <neoai/roe.h>
#include <neoai/tuning.h>

namespace neoai {
namespace {

// What makes a suspect still standing a threat to life; nullptr: nothing does.
const char* Threat(const Subject& s) {
    if (s.armed && s.gunOnSomeone) return "gun on someone";
    if (s.armed && s.advancing) return "coming at us with a gun up";
    if (s.armed && s.holdsHostage) return "armed and holding a hostage";
    if (s.armed && (s.hasFired || s.hurtUs)) return "has been shooting";
    if (s.reaching) return "going for a weapon";
    if (s.sinceForce < GetTuning().roe.forceSeconds) return "just attacked";
    return nullptr;
}

}  // namespace

bool ComingAt(const Vec3& from, const Vec3& velocity, const Vec3& to) {
    const auto& roe = GetTuning().roe;
    const float x = to.x - from.x, y = to.y - from.y;
    const float distance = std::hypot(x, y), speed = std::hypot(velocity.x, velocity.y);
    if (distance < 1.0f || speed < 1.0f) return false;
    const float towards = (velocity.x * x + velocity.y * y) / distance;
    if (towards < roe.advanceSpeed) return false;
    const float off = std::acos(std::clamp(towards / speed, -1.0f, 1.0f)) * 57.29578f;
    return off <= roe.advanceDegrees;
}

void StartAfresh(Subject& s, float sinceUp, float sinceShot) {
    if (sinceShot >= sinceUp) s.hasFired = s.hurtUs = false;
    if (s.sinceForce >= sinceUp) s.sinceForce = 1e9f;
}

Ruling LethalForce(const Subject& s) {
    if (!s.suspect) return {false, "a civilian"};
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.floored) return {false, "on the floor, or getting up"};
    if (s.unjustified) return {false, "the score would call it unjustified"};
    if (const char* threat = Threat(s)) return {true, threat};
    return {false, "no threat yet"};
}

Ruling LessLethalForce(const Subject& s, bool ordered) {
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.stunned) return {false, "already stunned"};
    if (ordered) return {true, "ordered"};
    if (s.floored) return {false, "on the floor, or getting up"};
    if (!s.suspect) return {false, "a civilian, and no order"};
    if (const char* threat = Threat(s)) return {true, threat};
    if (s.inView < GetTuning().roe.shoutSeconds) return {false, "shouting first"};
    return {true, "has not complied"};
}

}  // namespace neoai
