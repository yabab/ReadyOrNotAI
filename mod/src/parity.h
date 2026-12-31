// What the game spares your AI officers and nobody else, taken away: they have a suspect's
// health (OfficerHealth), and what stops a suspect without killing stops them (OfficerStuns).
// Their protection is what they wear: anti-flash goggles against a flash, a gas mask against
// gas, and the goggles do the same for a suspect who has them.
#pragma once

#include "sdk.h"

namespace mod::parity {

void Install();

// A flash does nothing to this one.
bool FlashProof(const SDK::UObject* character);
// Whether gas does nothing to them, by the game's own rule: a mask on, or who they are.
bool GasProof(const SDK::UObject* character);

}  // namespace mod::parity
