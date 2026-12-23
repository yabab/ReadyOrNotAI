// What each character sees and hears, fed into its core Memory. Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::senses {

// Where the character is looking, as a unit vector.
neoai::Vec3 ViewDirection(const SDK::AActor* actor);

// `self` has just become aware of `threat`. `fresh` means it was not already tracking them;
// only then is it measured for surprise.
void Notice(Agent& self, const Agent& threat, bool fresh, double now);

// Sight, and the footsteps of anyone moving nearby, for one character.
void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// Whether `self` had no sighting or close report of `other` in the last few seconds.
bool IsFresh(const Agent& self, const Agent& other, double now);

}  // namespace mod::senses
