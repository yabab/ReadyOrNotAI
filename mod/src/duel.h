// A gunfight as each of the AI goes through it, frame by frame: their aim coming on (core
// AimBuild), whose gun is on them, and getting out from under it. The rules are in
// neoai/engage.h, the same for suspects and officers. Game thread only.
#pragma once

#include <map>
#include <string>

#include <neoai/engage.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::duel {

// Somebody's gun, as long as it stays on them.
struct GunOn {
    double since = -100, last = -100;
    float reaction = 0;  // how long they take to make something of it, drawn when it came on
};

struct State {
    // The part they are aiming at, followed to see how fast it crosses their view.
    neoai::ActorId followed = 0;
    int part = -1;
    neoai::Vec3 at, eyes;     // where it was, and their eyes from their own middle
    double sampledAt = -100;
    float across = 0;         // cm/s, smoothed
    double updatedAt = -100;

    std::map<neoai::ActorId, GunOn> guns;
    neoai::ActorId under = 0;  // whose gun they are under now, 0: nobody's
    double nextDodge = -100;   // none before this
    neoai::DodgeWay way = neoai::DodgeWay::None;
    double dodgedAt = -100;
    int dodges = 0;
};

// Once a frame, before placement carries out its leans.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);

// How fast what they aim at on `target` moves across their view, their own leaning included;
// `otherwise` while it is not being followed.
float Across(const Agent& agent, neoai::ActorId target, double now, float otherwise);
// Whether this gun points at `target`, or passes within a hand's breadth of them. No trace.
bool GunOnThem(const Agent& holder, const Agent& target);

std::string Report();  // for the log; empty when nothing was done
void Reset();

}  // namespace mod::duel
