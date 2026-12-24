// A suspect's or civilian's swing: the odds that the game's sweep strikes (core
// TrueMeleeHitChance), what the attacker believes them to be, and so whether it swings.
// With [Debug] ShotLog, one record per swing of what was predicted and what the sweep then
// struck. Game thread only.
#pragma once

#include <string>

#include "agents.h"

namespace mod::melee {

// The AI's decision system asks whether `attacker` may choose to swing at `target` now.
bool Wanted(SDK::UWorld* world, Agent& attacker, const Agent& target, double now, bool change);

// The game is about to play `attacker`'s swing at `target`. Returns true when it must not.
// `change` is false while the master switch is off.
bool HoldSwing(SDK::UWorld* world, Agent& attacker, const Agent& target, double now, bool change);

// The game's function has returned: whether a swing is now playing.
void Started(Agent& attacker, double now);

// The swing has reached its notify: the sweep has been made and the game is about to apply
// it (`attacker`'s RecentMeleeVictim is what it struck).
void Swept(Roster& roster, const SDK::UObject* attacker, double now);
// `victim` is being told it was struck.
void Meleed(const SDK::UObject* victim, const void* params);

// Writes out the swings whose outcome is in. Call once a frame.
void Flush(double now);
void Reset();

// For the test stage: the next swing carries `tag` in its record and, with `force`, is not
// held back.
void Stage(const std::string& tag, bool force);

}  // namespace mod::melee
