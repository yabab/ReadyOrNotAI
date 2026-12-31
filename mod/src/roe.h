// What the officers go by before they shoot a suspect (neoai/roe.h): what each of them is seen at,
// whether a fight is still on, whether they have had the chance to give up, and what became of a
// hostage. docs/design.md, section 7. Game thread only.
#pragma once

#include <neoai/roe.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::roe {

struct State {
    neoai::Conduct conduct;
    double at = -100;          // last followed
    double lookedAt = -100;    // last looked whom the gun is on, and who sees them: the traces
    bool aiming = false, inSight = false;
    double shotAt = -100;      // their last shot taken in
    float sinceForce = -1;     // the game's time since their last attack, as last read
    neoai::ActorId hostage = 0;
    double heldAt = -100;      // last had hold of them
    double killedAt = -100;    // killed the one they held
};

// Once a frame, after the suspects have made up their minds.
void Update(SDK::UWorld* world, Roster& roster, double now);

// What the rules are to judge `other` on, as this officer has it. The last of it is the mission score's
// own rule, asked so that no round of an officer's costs the player.
neoai::Subject SubjectOf(const Roster& roster, const Agent& officer, const Agent& other, double now);

// Has hold of a hostage, alive: only a shot that is all but certain will do.
bool HoldsHostage(const Agent& suspect, double now);
// Has just killed theirs: no more waiting for a better shot.
bool JustKilled(const Agent& suspect, double now);

}  // namespace mod::roe
