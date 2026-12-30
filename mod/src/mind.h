// Stress, morale and the decision to give up. Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::mind {

// One frightening thing happened `distance` cm away from `agent`.
void Stress(Agent& agent, neoai::StressEvent event, float distance);
void Morale(Agent& agent, neoai::MoraleEvent event);

// They give up, here and now. False when they are past that already.
bool GiveUp(Agent& agent, double now, const char* why);
// What wears off the player's nerves and what tells on them, when [Features] PlayerPenalties
// has them feel anything at all.
void ThinkPlayer(SDK::UWorld* world, const Roster& roster, Agent& player, float seconds);

// Recovery, the game's own stress value, and surrender. `seconds` since the last call.
void Think(SDK::UWorld* world, Roster& roster, Agent& agent, float seconds, double now, bool change);

// A civilian the police are telling to get down gives up on the spot by the odds in [surrender],
// once they have taken the officers in. True: they just have. Suspects: resolve.h.
bool CivilianSurrender(Roster& roster, Agent& civilian, double now);

int Surrenders();  // since the level loaded
void Reset();

}  // namespace mod::mind
