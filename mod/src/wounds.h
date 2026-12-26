// What rounds do to people in the game (docs/design.md, "Wounds"): armour-piercing rounds
// put suspects and civilians down rather than kill them, hollow points kill more readily,
// battle rifles hurt limbs more, and somebody down and restrained counts as arrested. The
// decisions are core/include/neoai/wounds.h.
#pragma once

#include "agents.h"

namespace mod::wounds {

// The two detours the damage goes through. Call once, with the other native hooks.
void Install();
bool Hooked();

// A few times a second: who went down, and whose arrest is to be credited.
void Tick(Roster& roster, double now);
void Reset();

}  // namespace mod::wounds
