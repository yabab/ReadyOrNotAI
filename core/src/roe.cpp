#include <neoai/roe.h>
#include <neoai/tuning.h>

namespace neoai {
namespace {

// What makes a suspect still standing a threat to life; nullptr: nothing does.
const char* Threat(const Subject& s) {
    if (s.armed && s.gunOnSomeone) return "gun on someone";
    if (s.armed && s.holdsHostage) return "armed and holding a hostage";
    if (s.armed && (s.hasFired || s.hurtUs)) return "has been shooting";
    if (s.reaching) return "going for a weapon";
    if (s.sinceForce < GetTuning().roe.forceSeconds) return "just attacked";
    return nullptr;
}

}  // namespace

Ruling LethalForce(const Subject& s) {
    if (!s.suspect) return {false, "a civilian"};
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.unjustified) return {false, "the score would call it unjustified"};
    if (const char* threat = Threat(s)) return {true, threat};
    return {false, "no threat yet"};
}

Ruling LessLethalForce(const Subject& s, bool ordered) {
    if (s.down) return {false, "down"};
    if (s.givenUp) return {false, "has given up"};
    if (s.stunned) return {false, "already stunned"};
    if (ordered) return {true, "ordered"};
    if (!s.suspect) return {false, "a civilian, and no order"};
    if (const char* threat = Threat(s)) return {true, threat};
    if (s.inView < GetTuning().roe.shoutSeconds) return {false, "shouting first"};
    return {true, "has not complied"};
}

}  // namespace neoai
