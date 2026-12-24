// Detours on the game's own (unreflected) functions. Addresses and byte signatures come
// from docs/stock-ai/hooks.md; each is checked before it is touched.
#pragma once

namespace mod {

// Call once, after MinHook is initialised. A function whose bytes do not match is left alone.
void InstallNativeHooks();

// False when AI fire could not be hooked: fire discipline and the aim model are then off.
bool TriggerHooked();

// Bursts and automatic fire need the trigger function hooked and the game's frame tick
// arriving; without them every pull is one round, as the game chooses.
bool CanString();

// False when the targeting component's tick could not be hooked: the stock AI then targets
// and moves as it always did, whatever Features Senses says.
bool SensesHooked();

}  // namespace mod
