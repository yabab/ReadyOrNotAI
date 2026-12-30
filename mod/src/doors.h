// The pull: a hold of the use key opens or peeks a door towards the player, where a press
// pushes it away as the game has it (docs/design-doors.md). Game thread only, from inside a
// guarded handler.
#pragma once

#include <string>

#include <neoai/core.h>

namespace SDK {
class AActor;
class ADoor;
class UObject;
class UWorld;
}

namespace mod::doors {

// Once a frame: the prompt's line, the press or hold under way, and the player's step back.
void Frame(SDK::UWorld* world, bool changing);

// True for the floating prompt of the spot whose line is on show (compared, never read).
bool OwnsLine(const void* prompt);

// At every event: the door's own tick empties a panel's ring, so it is filled again for the
// HUD, which reads it after.
void Fill();

// The game is about to act on a press of the use key on a door (ADoor::Interact, through
// `useable`). True when the hold is on offer there: the game is then not to act, and Frame
// does the press when the key comes up, or the pull when it has been down long enough.
bool Deferred(void* useable, SDK::AActor* who, SDK::UObject* component, bool changing);

// A pull peek has left the leaf ajar at this angle, and whether one still stands so: the player's
// hold there pulls it the rest of the way.
void KeepAjar(SDK::ADoor* door, float angle);
bool PulledAjar(const SDK::ADoor* door);

// For the test stage: where a door's spot is, and what the prompt and the door are doing.
bool SpotAt(SDK::ADoor* door, const std::string& part, neoai::Vec3& at);  // open, peek or both
std::string Status(SDK::UWorld* world, SDK::ADoor* door, bool changing);

}  // namespace mod::doors
