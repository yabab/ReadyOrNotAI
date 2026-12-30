// The type of ammunition the AI load (docs/design.md, "Ammunition types"). Magazines and shells
// have a type each, and the game loads the type the gun's owner has asked for. Only the player
// ever asks: an AI's gun asks for the first type it takes, whatever its owner had in it.
//   - An AI keeps to the type they have loaded for as long as they carry any.
//   - When you change yours, your officers change to the same kind in their own guns.
// Game thread only, from inside a guarded handler, but for InstallHooks.
#pragma once

#include <string>
#include <vector>

#include "sdk.h"

namespace mod {
class Roster;
struct Agent;
}

namespace mod::ammotypes {

void InstallHooks();

// Once a frame: whether the player has changed to another type, and whom that concerns.
void Frame(const Roster& roster, double now, bool changing);
void Reset();  // another level

// An AI's `weapon` is about to be loaded: has it ask for the type its owner wants. True when
// that is another than it holds, and carried: what is loaded has to come from what they carry.
bool Prefer(SDK::ABaseMagazineWeapon* weapon);

// Whether `officer` is to put in a magazine of another type now: one is wanted, and nobody
// threatens them.
bool Due(const Roster& roster, const Agent& officer, double now);

// The row of the type in the gun, the one it is loaded with: "556x45FMJ"; empty when unknown.
std::string LoadedRow(const SDK::ABaseMagazineWeapon* weapon);

// For the test stage: every gun they carry, what is in it and what is wanted.
std::vector<std::string> Describe(const Agent& agent);
// ...and the player changes type as with the game's own keys; false when they cannot.
bool PlayerSwitch(SDK::APlayerCharacter* player, const std::string& row);

}  // namespace mod::ammotypes
