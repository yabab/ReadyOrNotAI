// Suspects above CASUAL standing firm when told to give up (core/include/neoai/resolve.h):
// the game's surrender is held off for a while and they hesitate, back away or turn on the
// officer instead. CASUAL is left alone. Game thread only.
#pragma once

#include <string>

#include <neoai/resolve.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::resolve {

struct State {
    neoai::Defiance what = neoai::Defiance::Yield;  // what they are doing instead
    double until = -100;      // nothing talks them down before then
    double weighed = -100;    // game time of the last shout they made up their mind about
    double refused = -100;    // ...and of the last surprise they would not give up to
    int stood = 0;            // times they have stood firm
    float health = 1;         // when the stand began: hurt since, it is over
    bool focused = false;
    neoai::Vec3 focus;
};

// The difficulty NeoAI plays to: the game's, unless [Mod] DefianceLevel says otherwise.
neoai::Difficulty Level(SDK::UWorld* world);
// ...the last one read, in words, for the readout.
const char* LevelName();
// Log odds NeoAI's surprise surrender loses now: 0 on Casual and with [Features] Defiance=0.
float SurprisePenalty(SDK::UWorld* world);
bool Standing(const Agent& agent, double now);
// Whether this action of the game's is one the stand may hold off (a surrender, or for one
// turning on the officer, a hesitation). Cheap: asked for every action the game weighs.
bool Concerns(const SDK::FAIActionData& action);
// Whether it is one of the game's hesitations, standing or moving.
bool Hesitation(const SDK::FAIActionData& action);
// ...and whether the stock AI may take it now. Asked about one after a new shout is when they
// make up their mind.
bool ActionWanted(SDK::UWorld* world, Roster& roster, Agent& agent, const SDK::FAIActionData& action);
// NeoAI's surprise surrender was due, and only the difficulty stopped it.
void Refused(SDK::UWorld* world, Roster& roster, Agent& agent, double now);
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
void Reset();

}  // namespace mod::resolve
