// The people the police are to bring out alive. Being one is a role, not a character: whoever the
// game lets be escorted has it from the start, and Designate() gives it to anybody else. What
// follows from it (hunt.h, mission.h) asks here and knows of no level or name. Also takes away
// what escorting costs in speed, and keeps them from being carried. docs/design-vip.md. Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::vip {

enum class Fate { Here, Safe, Lost };  // on the level, brought out, dead or out cold

struct Vip {
    neoai::ActorId id = 0;
    SDK::AReadyOrNotCharacter* actor = nullptr;
    int index = -1;
    std::string name;
    bool stock = false;        // one of the game's own, with objectives of the game's
    Fate fate = Fate::Here;
    bool escorted = false;     // by somebody just now
    int taken = 0;             // times somebody has set off with them
    double takenAt = -100;     // the last of those
    neoai::Vec3 location;
};

// Everyone who is one, on this level.
const std::vector<Vip>& All();
const Vip* Find(neoai::ActorId id);
bool Is(const Agent& agent);

// Makes `agent` a VIP: they can be escorted once restrained, as the game's own can. False when
// the character is not one that can be.
bool Designate(Agent& agent);
// Says one has been brought out, for a mission that decides that itself. The game's own are
// known to be from their objective.
void MarkSafe(neoai::ActorId id);

// Where they are to be brought: the game's zones, else where the police came in.
const std::vector<neoai::Vec3>& Exits(SDK::UWorld* world);

// Once a frame.
void Frame(SDK::UWorld* world, Roster& roster, double now, bool change);
void Reset();  // a new level
void InstallHooks();

}  // namespace mod::vip
