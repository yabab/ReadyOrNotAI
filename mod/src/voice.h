// The codenames out loud (docs/design.md, "SWAT orders"): the player's own "Swap with
// Alpha", cut down to "Alpha" as FMOD loads it.
// Game thread only, the detour aside.
#pragma once

namespace SDK {
class AReadyOrNotCharacter;
}

namespace mod::voice {

// False when FMOD's loading of sounds could not be hooked: nothing can be cut, and the
// game's own lines are to stay. The first call does the hooking, once fmod.dll is there.
bool Ready();
// `player` says the codename of member `member` (0..3).
void SayCodename(SDK::AReadyOrNotCharacter* player, int member);

}  // namespace mod::voice
