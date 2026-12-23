// Detours on the game's own (unreflected) functions. Addresses and byte signatures come
// from docs/stock-ai/hooks.md; each is checked before it is touched.
#pragma once

namespace mod {

// Call once, after MinHook is initialised. A function whose bytes do not match is left alone.
void InstallNativeHooks();

// False when AI fire could not be hooked: fire discipline and the aim model are then off.
bool TriggerHooked();

}  // namespace mod
