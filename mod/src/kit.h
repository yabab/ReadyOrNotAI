// What NeoAI adds to a suspect's kit: a flashbang, now and then, for the soldiers and
// terrorists the game sends out without one, and rarely a launcher for a soldier. Game thread
// only.
#pragma once

#include <string>
#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::kit {

// Where a grenade is, thrown or out of a launcher: the mesh of it, from where the game has it go off.
// The actor itself is not to be asked.
neoai::Vec3 PlaceOf(const SDK::AActor* grenade);

// An item of the game's by its asset name, spawned on someone; null and `why` otherwise.
SDK::AActor* SpawnItem(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                       const std::string& name, std::string& why);

// The mission roster entries ("sp_m_hired") of the spawn point a suspect came from; empty if
// there is none. Usually one.
std::vector<std::string> RosterRows(const Agent& agent);

// Fills the magazines of a weapon; returns how many.
int Refill(SDK::ABaseMagazineWeapon* weapon);

// Decides, once for each suspect and after the game has given them their weapons, whether
// they get a launcher ([Launchers] in NeoAI.ini) or a grenade ([Grenades]).
void Issue(SDK::UWorld* world, Agent& agent);

// A new mission: the count of launchers starts again.
void Reset();

}  // namespace mod::kit
