// The level's rooms and the ways between them, from the game's own threat awareness points
// and doors. Gathered once a level. Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/tactics.h>

#include "sdk.h"

namespace mod::rooms {

struct Way {
    SDK::ADoor* door = nullptr;     // null: an opening with no door
    int doorIndex = -1;
    neoai::Vec3 middle;
    neoai::Vec3 normal;             // horizontal, towards room `a`
};

struct Building {
    std::vector<neoai::Portal> portals;  // one for each way, same order
    std::vector<Way> ways;
    std::vector<std::vector<neoai::Vec3>> points;  // places in each room
    std::vector<std::string> names;                // of each room
};

const Building& Get(SDK::UWorld* world);
// The room of the nearest place on the same floor; -1 when there is none near.
int RoomOf(SDK::UWorld* world, const neoai::Vec3& at);
// `off` cm from a way's middle, on the side of `room`.
neoai::Vec3 SideOf(const Building& building, int way, int room, float off);
void Reset();

}  // namespace mod::rooms
