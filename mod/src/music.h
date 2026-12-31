// Loud music. In the club of Neon Tomb and the house of Overdrive it covers other sounds, and
// suspects, civilians and officers all hear less for it, the nearer the speakers the less, until
// somebody turns it off; if it is turned on again, so does this. How loud it is where somebody
// stands goes by how far off the speakers are and what is in between; what that does to a sound
// is the core's to say (neoai/hearing.h). What the game plays there, how it is turned off and how
// loud everything else is: docs/stock-ai/music.md. Nothing is written to the game, and what the
// player hears and the orders officers get have nothing to do with it. Game thread only.
#pragma once

#include <string>

#include <neoai/hearing.h>

#include "agents.h"

namespace mod::music {

// Each frame of a level with its characters in: finds the music, sees whether it is on, and works
// out Agent::noise. `damp`: whether it is to make any difference (the feature and the master switch).
void Frame(SDK::UWorld* world, Roster& roster, double now, bool damp);
void Quiet(Roster& roster);  // as if there were none

// `self` did not hear a shout or a shot of `maker`'s for the music.
void Drowned(const Agent& self, const Agent& maker, neoai::SoundKind kind, float distance);
std::string Report(const Roster& roster);  // "" where there is no loud music
void Reset();                              // a new level

}  // namespace mod::music
