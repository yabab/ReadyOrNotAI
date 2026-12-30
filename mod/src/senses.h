// What each character sees and hears, fed into its core Memory. Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::senses {

// `self` has just become aware of `threat`, by eye if `sighted`. `fresh` means it has not been
// watching them; only then is it measured for surprise. Also raises the alarm that the muster
// time runs from (core Memory::Alarm).
void Notice(Agent& self, const Agent& threat, bool fresh, bool sighted, double now);

// `self` has `other` in view just now, `visible` (0..1) of them. Coming into view, how long
// they take to act on it is drawn (core ReactionDelay), afresh each time: Sight::actsAt. To be
// called before the look is remembered (Memory::Observe, Notice), which ends the surprise.
void Sighted(Agent& self, const Agent& other, float visible, double now);
// Whether they have had time to act on seeing them.
bool Reacted(const Agent& self, neoai::ActorId other, double now);

// Whether `self` is looking toward `at`, within sight of it, and not flashed. No trace.
bool Faces(const Agent& self, const neoai::Vec3& at);

// Sight, and the footsteps of anyone moving nearby, for one character.
void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// The friends and civilians `self` can see, kept in Agent::others. A trace each.
void LookAround(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// Whether `self` has not seen `other` in the last few seconds, or not since being flashed.
// Hearing them coming does not count: that is what the muster time is for.
bool IsFresh(const Agent& self, const Agent& other, double now);

// How far off a step of `source` sounds to `self`, from `distance` cm: a wall or a floor in
// between doubles it, and past the range of a footstep it is then not heard (false).
bool Footfall(SDK::UWorld* world, const Agent& self, const Agent& source, float& distance);

// Where `self` places `source` from a noise made at `at`, `distance` cm off.
neoai::Vec3 Placed(const Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance,
                   double now);

// `self` hears `source` make a noise at `at`, `distance` cm off. With Senses on it is placed
// somewhere within what that noise can tell (core HeardLocation), the same place for the
// noises of the next few seconds, so that a burst or a walk is one impression.
void Hear(Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance, double now,
          bool hostile = false);

}  // namespace mod::senses
