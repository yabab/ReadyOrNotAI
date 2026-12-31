// Suspects who come for a VIP the police have taken along (neoai/hunt.h): when they come, sending
// them in from the outskirts by faction, having them and whoever is left look the level over, and
// letting them shoot a VIP nobody is with. They go by what they see and hear. Knows a VIP only
// through vip.h. docs/design-vip.md. Game thread only.
#pragma once

#include <string>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::hunt {

// Whether they are one of those looking for a VIP...
bool Seeking(const Agent& agent);
// ...and are on their way or looking about for one just now: nothing else is to move them.
bool Walking(const Agent& agent);
// A VIP this suspect is to shoot now: one in view with nobody there to protect them, as far as
// they can tell. Null for everybody else. The police in view always come first.
const Agent* Target(const Roster& roster, const Agent& agent, double now);

// Once a frame.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// For the test stage: they come now, whatever is left on the level. False with no VIP here.
bool Force(Roster& roster, double now);
std::string Describe(const Agent& agent);  // a line for the readout, may be empty
std::string Status();                      // for the log and the test stage
void Reset();                              // a new level

}  // namespace mod::hunt
