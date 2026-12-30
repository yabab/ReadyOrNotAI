// The game's hiding spots (closets, beds, tables and the like), for suspects and civilians
// (docs/design-surrender.md). The game's own activity takes them there, in and out; NeoAI picks
// the spot for a suspect, and says for everyone when they come out: when found, and otherwise
// after a while. Game thread only.
#pragma once

#include <string>

#include <neoai/core.h>
#include <neoai/hiding.h>

#include "activities.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::hiding {

struct State {
    // The hiding they are at, sent by NeoAI or by the game.
    const SDK::UObject* activity = nullptr;
    int index = -1;
    activities::Given sent;       // ...by NeoAI
    double sentAt = -100;
    const SDK::UObject* spot = nullptr;
    bool in = false;              // in the spot, or getting into it
    double since = -100;          // ...since then
    double lookedAt = -100;
    neoai::HidingTimes times;
    neoai::ComesOut out = neoai::ComesOut::No;
    std::string finder;           // who found them
};

// Sends a suspect to the nearest spot that will do, away from whoever is at `from`. False:
// there is none, or the game would not.
bool Send(SDK::UWorld* world, const Roster& roster, Agent& agent, const neoai::Vec3& from, double now);
// On their way to a spot, in one, or getting out of it: nothing else moves them.
bool Owns(const Agent& agent);
// In one: they neither shoot nor make up their mind about anything.
bool Hidden(const Agent& agent);
// Stops one NeoAI has sent before they are in it.
void CallOff(Agent& agent, const char* why);

void Update(SDK::UWorld* world, const Roster& roster, double now, bool change);
void InstallHooks();
bool Hooked();

std::string Describe(const Agent& agent, double now);  // a line for the readout, may be empty
std::string Report();                                  // for the log; empty when nothing was done
void Reset();

}  // namespace mod::hiding
