// Stress, morale and the decision to give up. Game thread only.
#pragma once

#include <neoai/core.h>

#include "agents.h"

namespace mod::mind {

// One frightening thing happened `distance` cm away from `agent`.
void Stress(Agent& agent, neoai::StressEvent event, float distance);
void Morale(Agent& agent, neoai::MoraleEvent event);

// Recovery, the game's own stress value, and surrender. `seconds` since the last call.
void Think(SDK::UWorld* world, Roster& roster, Agent& agent, float seconds, double now, bool change);

// A civilian the police are telling to get down gives up on the spot by the odds a suspect
// would have, once they have taken the officers in. True: they just have.
bool CivilianSurrender(Roster& roster, Agent& civilian, double now);

int Surrenders();  // since the level loaded
void Reset();

}  // namespace mod::mind
