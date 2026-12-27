// How close to a wall your character lowers a weapon ([Features] LowReadyByLength). The game
// adds a margin set by hand in each weapon's data (200 cm on the player's G3A3) and one in
// each silencer's (none for several, 33 cm for a 20 cm one). NeoAI measures how far the
// weapon as fitted really sticks out instead; from an AI's gun it takes only a long margin,
// which its own shot rules leave out ([Features] G3A3LowReady). Game thread only.
#pragma once

#include "sdk.h"

namespace mod::lowready {

// A margin set by hand that is this long is a rule about walls, not the gun's own reach.
inline constexpr float kLongOffsetCm = 100.0f;

// Sets the weapon's distances from its length. Call now and then for the weapons the player
// carries: what is fitted may change.
void Fit(SDK::ABaseMagazineWeapon* weapon);
// Takes a long margin off a gun an AI holds, so the game does not keep it pointed down
// where they are allowed to fire.
void Unpad(SDK::ABaseMagazineWeapon* weapon);
void RestoreFitted();    // the game's own values back, on the player's
void RestoreUnpadded();  // ...and on an AI's
void Clear();            // on a change of level

}  // namespace mod::lowready
