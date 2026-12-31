// Hands half up: the game's own way of standing and walking for one who hesitates before an
// officer, put on them by NeoAI when it is NeoAI that has them hesitate. Game thread only.
#pragma once

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::halfup {

// Asked for again each time they are thought about. False when the game has them moving in some
// way of its own just now, or has no such style for them.
bool On(const Agent& agent);
void Off(const Agent& agent);
bool Worn(const Agent& agent);

// The game puts a style of its own on them: ours goes first, or it would be what they go back to.
void StepAside(SDK::UObject* style);
void Reset();  // a new level

}  // namespace mod::halfup
