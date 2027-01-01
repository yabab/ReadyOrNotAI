// A door's leaf as the game has it: where it hangs, how far round it is and where it is going.
// Shared by the player's pull (doors.h) and the AI's (doorpull.h). Game thread only, from inside
// a guarded handler.
#pragma once

#include <neoai/door.h>

namespace SDK {
class ACharacter;
class ADoor;
}

namespace mod::doorleaf {

constexpr float kShut = 0.5f;  // degrees: a leaf no further round than this is shut

// The angle the leaf is swinging to (GetTargetAngle), which the SDK does not name. It counts
// from when the leaf starts to move: written straight after the game's own opening.
float& Target(SDK::ADoor* door);
// Whether that is still where the game keeps it.
bool TargetKnown(SDK::ADoor* door);

// The middle of the panel, where it is now.
neoai::Vec3 PanelMiddle(SDK::ADoor* door);
// The leaf as it stands closed, coming towards `at`.
neoai::door::Leaf LeafOf(SDK::ADoor* door, const neoai::Vec3& at);

// A level direction that turns with the panel, as it is with the door shut.
neoai::Vec3 WhenShut(SDK::ADoor* door, const neoai::Vec3& direction);

// What the leaf keeps off somebody, from their middle, or the game takes them to be in its way
// and shuts the door again. cm.
float Room(const SDK::ACharacter* who);

}  // namespace mod::doorleaf
