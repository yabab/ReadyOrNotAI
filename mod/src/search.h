// Going to look for an enemy lost from sight: to where they are believed to be, then the
// doorways and cover round it, all from what this AI saw and heard. Suspects only: officers
// go where the player sends them. The game's own moves come first: one it starts is left
// alone, and the search picks up when the AI stands again. Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::search {

// Waiting: a move of the game's replaced ours; ours is taken up again when that one is done.
enum class Phase { Idle, Going, Looking, Waiting };

struct State {
    Phase phase = Phase::Idle;
    neoai::ActorId quarry = 0;
    double lost = -1;       // the sighting last decided on: each loss is weighed once
    double informed = -1;   // the newest thing known of them that has been acted on
    neoai::Vec3 believed;   // where they are thought to be, on the floor
    neoai::Vec3 heading;    // the way they were last seen moving
    std::vector<neoai::Vec3> tried;
    neoai::Vec3 goal;       // where this leg goes, on the floor
    bool opening = false;   // ...which is a doorway
    neoai::Vec3 across;     // ...facing this way, towards the far side
    neoai::Vec3 focus;
    bool focused = false;
    int stops = 0, yields = 0;
    double startedAt = -100, moveDeadline = -100, slowAt = -100, lookUntil = -100, nextCheck = 0;
};

// Ends a search under way: something else has a use for them.
void Cancel(Agent& agent);
// Once a frame: starts, drives and ends searches.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// A line for the readout, empty when there is nothing to say.
std::string Describe(const Agent& agent);
// What was done since the last call, for the log; empty when nothing was.
std::string Report();
void Reset();  // a new level

}  // namespace mod::search
