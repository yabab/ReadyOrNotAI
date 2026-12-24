// What NeoAI adds to a suspect's kit: a flashbang, now and then, for the soldiers and
// terrorists the game sends out without one. Game thread only.
#pragma once

#include <string>
#include <vector>

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::kit {

// An item of the game's by its asset name, spawned on someone; null and `why` otherwise.
SDK::AActor* SpawnItem(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                       const std::string& name, std::string& why);

// The mission roster entries ("sp_m_hired") of the spawn point a suspect came from; empty if
// there is none. Usually one.
std::vector<std::string> RosterRows(const Agent& agent);

// Decides, once for each suspect and after the game has given them their weapons, whether
// they get a grenade ([Grenades] in NeoAI.ini).
void Issue(SDK::UWorld* world, Agent& agent);

}  // namespace mod::kit
