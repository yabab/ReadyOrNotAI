// The one detour: UObject::ProcessEvent. It gives us the game thread at known points
// and a view of every RPC, delegate and Blueprint event.
#pragma once

namespace mod {

// Checks that the game is the build the SDK was made from, then installs the detour.
// Blocks until the game window exists. Call from a worker thread.
bool InstallHook();

// Turns the mod off for the rest of the session and lets stock behaviour run.
// Runs `body` as an event handler is run: only on the game thread, never re-entrantly, and
// a fault in it disables the mod. Returns what `body` returned, or false if it did not run.
bool Guard(bool (*body)(void*), void* context);

// For the test stage, from inside a guarded handler: runs `body` so that the game calls it
// makes are seen by the hooks, as the game's own are.
void AsTheGame(void (*body)(void*), void* context);

void Disable(const char* reason);
bool Disabled();

}  // namespace mod
