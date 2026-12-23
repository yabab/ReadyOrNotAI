// Turns the raw ProcessEvent stream into the few events the mod cares about.
#pragma once

#include "sdk.h"

namespace mod {

// Returns true to stop the game from running the call. Game thread only.
bool OnProcessEvent(const SDK::UObject* object, SDK::UFunction* function, void* params);

}  // namespace mod
