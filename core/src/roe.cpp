#include <algorithm>
#include <cmath>

#include <neoai/roe.h>
#include <neoai/tuning.h>

namespace neoai {
namespace {

// What makes a suspect still standing a threat to life; nullptr: nothing does. `chance`: whether they
// are owed the chance to give up before it does.
const char* Threat(const Subject& s, bool chance) {
    // Fists count while they fly, a gun or a blade for as long as the fight lasts.
    if (s.fighting && (s.armed || s.sinceForce < GetTuning().roe.forceSeconds)) return "fighting";
    if (chance && s.stopped) return nullptr;
    if (s.armed && s.holdsHostage) return "armed and holding a hostage";
    if (s.armed && s.advancing) return "coming at us with a weapon up";
    if (chance && !s.warned) return nullptr;
    if (s.armed && s.gunOnSomeone) return "gun on someone";
    if (s.reaching) return "going for a weapon";
    return nullptr;
}

}  // namespace

const char* TurnName(Turn turn) {
    switch (turn) {
        case Turn::None: return "nothing new";
        case Turn::Fights: return "is fighting";
        case Turn::BreaksOff: return "has broken off the fight";
        case Turn::Stopped: return "is stopped";
        case Turn::Warned: return "has had the chance to give up";
        case Turn::Over: return "has been left alone";
    }
    return "nothing new";
}

Turn Follow(Conduct& c, const Glimpse& g, float seconds, double now) {
    const auto& roe = GetTuning().roe;
    const auto afresh = [&c, now](Turn turn) {
        const bool changed = c.fighting || c.warned;
        c.fighting = c.warned = false;
        c.calm = 0;
        c.since = now;
        c.toldAt = -2000;
        return changed ? turn : Turn::None;
    };
    const double yelled = now - g.sinceYell;
    c.pressedAt = std::max(c.pressedAt, g.inSight || g.underGun >= 0 ? now : yelled);

    if (g.stopped && g.acted) c.wildAt = now;
    if (g.floored || (g.stopped && now - c.wildAt >= roe.threatLasts)) return afresh(Turn::Stopped);
    if (g.acted) {
        const bool already = c.fighting;
        Attacked(c, now);
        return already ? Turn::None : Turn::Fights;
    }
    if (c.fighting) {
        if (g.aiming || g.advancing || g.reloading) {
            c.calm = 0;
            c.foughtAt = now;
        } else if (g.inSight) {
            c.calm += std::max(seconds, 0.0f);
        }
        const bool over = c.calm >= roe.breakOffSeconds || now - c.foughtAt >= roe.quietSeconds;
        return over ? afresh(Turn::BreaksOff) : Turn::None;
    }
    if (c.warned) return now - c.pressedAt >= roe.quietSeconds ? afresh(Turn::Over) : Turn::None;

    if (c.toldAt < c.since && yelled >= c.since) c.toldAt = yelled;
    const bool told = c.toldAt >= c.since && now - c.toldAt >= roe.chanceSeconds[0];
    const bool faced = g.underGun >= 0 && std::min<double>(g.underGun, now - c.since) >= roe.chanceSeconds[1];
    if (!told && !faced) return Turn::None;
    c.warned = true;
    return Turn::Warned;
}

void Attacked(Conduct& c, double now) {
    c.fighting = true;
    c.calm = 0;
    c.foughtAt = now;
}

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

Ruling LethalForce(const Subject& s) {
    if (!s.suspect) return {false, "a civilian"};
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.floored) return {false, "on the floor, or getting up"};
    if (s.unjustified) return {false, "the score would call it unjustified"};
    if (const char* threat = Threat(s, true)) return {true, threat};
    if (s.stopped) return {false, "stunned"};
    if (!s.warned && Threat(s, false)) return {false, "has yet to have the chance to give up"};
    return {false, "no threat now"};
}

bool StillThreat(const Subject& s) {
    return s.suspect && !s.down && !s.givenUp && !s.floored && !s.unjustified && !s.stopped && !s.holdsHostage &&
           (s.fighting || s.warned);
}

Ruling LessLethalForce(const Subject& s, bool ordered) {
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.stunned) return {false, "already stunned"};
    if (ordered) return {true, "ordered"};
    if (s.floored) return {false, "on the floor, or getting up"};
    if (!s.suspect) return {false, "a civilian, and no order"};
    if (const char* threat = Threat(s, false)) return {true, threat};
    if (s.inView < GetTuning().roe.shoutSeconds) return {false, "shouting first"};
    return {true, "has not complied"};
}

}  // namespace neoai
