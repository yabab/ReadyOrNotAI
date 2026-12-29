// Where the game's own doing takes officers off what they were told (docs\design.md, "SWAT
// officers"):
//   - it looks for people to restrain and evidence to collect, and hands them to whoever is
//     falling in;
//   - what follows from an order (the search after a clear, the next room, a trap found) goes to
//     the whole team, whoever the order reached;
//   - a look through a doorway meets the doorway itself, so a Move To ordered there goes to the
//     near side of it.
#pragma once

#include <string>
#include <vector>

#include "sdk.h"

namespace mod::officers {

// Call once, after orders::InstallHooks.
void InstallHooks();

// An order has been given from the menu: to the officer `one`, or with `one` empty to all of
// `team`. `marked`: it is one of the team's orders, told to reach `one` alone. `type` is the
// command's.
void Ordered(SDK::USWATManager* manager, SDK::ASWATCharacter* one, bool marked, SDK::ETeamType team, int type);

// Once a frame, in a level NeoAI may change: the log of how a breach is getting on.
void Frame(SDK::UWorld* world);

// What the game is to take an order of type `type` as looking at: `looked` is its FHitResult.
// For a Move To through an open doorway, `beyond` is filled with what lies behind the doorway
// and returned in its place.
void* LookThrough(int type, void* looked, SDK::FHitResult& beyond);

// For the test stage: what each officer is at, what there is to secure, and the openings
// between rooms that have no door.
std::vector<std::string> Report(SDK::UWorld* world);
std::vector<std::string> Securables(SDK::UWorld* world);
std::vector<std::string> Openings(SDK::UWorld* world);
// What the command menu was last built for: where the player looks, what is there, and where the
// last order given from it went.
std::vector<std::string> Looked(SDK::UWorld* world);
// Where the game has officers go in the rooms either side of the door with object index `door`.
std::vector<std::string> ClearPoints(SDK::UWorld* world, int door);

}  // namespace mod::officers
