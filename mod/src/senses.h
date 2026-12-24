// What each character sees and hears, fed into its core Memory. Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::senses {

// `self` has just become aware of `threat`. `fresh` means it was not already tracking them;
// only then is it measured for surprise.
void Notice(Agent& self, const Agent& threat, bool fresh, double now);

// Sight, and the footsteps of anyone moving nearby, for one character.
void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// Whether `self` had no sighting or close report of `other` in the last few seconds.
bool IsFresh(const Agent& self, const Agent& other, double now);

// `self` hears `source` make a noise at `at`, `distance` cm off. With Senses on it is placed
// somewhere within what that noise can tell (core HeardLocation), the same place for the
// noises of the next few seconds, so that a burst or a walk is one impression.
void Hear(Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance, double now,
          bool hostile = false);

}  // namespace mod::senses
