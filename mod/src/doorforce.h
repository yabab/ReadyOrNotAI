// A door with somebody against it (docs/design-doors.md). Pushed at them it springs shut, or they
// push it back: an AI who was opening it then pulls it or kicks it. A door kicked open strikes
// whoever is behind it, player and AI alike.
// Game thread only. Frame from inside a guarded handler; the rest only take notes for it.
#pragma once

#include <cstdint>

namespace SDK {
class ADoor;
class AReadyOrNotCharacter;
}

namespace mod {
class Roster;
}

namespace mod::doorforce {

void InstallHooks();

// The game has just opened a door for somebody, its target angle `before` that: watched for being
// stopped.
void Opened(SDK::ADoor* door, SDK::AReadyOrNotCharacter* who, float before);

// Once a frame: doors stopped, the answers to that, and who a kicked one hits.
void Frame(const Roster& roster, double now, bool changing);
void Reset();  // another level

// An AI is about to pull or kick this door because it was stopped, or is at it.
bool Busy(const SDK::ADoor* door);

}  // namespace mod::doorforce
