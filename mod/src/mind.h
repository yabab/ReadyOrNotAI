// Stress, morale and the decision to give up. Game thread only.
#pragma once

#include <neoai/core.h>
#include <neoai/hearing.h>

#include "agents.h"

namespace mod::mind {

// One frightening thing happened `distance` cm away from `agent`.
void Stress(Agent& agent, neoai::StressEvent event, float distance);
void Morale(Agent& agent, neoai::MoraleEvent event);

// They give up, here and now. False when they are past that already. Whether they do is for
// resolve.h (suspects) and civilian.h to say.
bool GiveUp(Agent& agent, double now, const char* why);
// What wears off the player's nerves and what tells on them, when [Features] PlayerPenalties
// has them feel anything at all.
void ThinkPlayer(SDK::UWorld* world, const Roster& roster, Agent& player, float seconds);

// A cry of pain or fear as `listener` hears it, and what it does to them.
neoai::Heard HearScream(SDK::UWorld* world, Agent& listener, const Agent& screamer);

// Recovery, the game's own stress value, and surrender. `seconds` since the last call.
void Think(SDK::UWorld* world, Roster& roster, Agent& agent, float seconds, double now, bool change);

int Surrenders();  // since the level loaded
void Reset();

}  // namespace mod::mind
