// How close to a wall your character lowers a weapon ([Features] LowReadyByLength). The game
// adds a margin set by hand in each weapon's data (200 cm on the player's G3A3) and one in
// each silencer's (none for several, 33 cm for a 20 cm one). NeoAI measures how far the
// weapon as fitted really sticks out instead. Game thread only.
#pragma once

#include "sdk.h"

namespace mod::lowready {

// Sets the weapon's distances from its length. Call now and then for the weapons the player
// carries: what is fitted may change.
void Fit(SDK::ABaseMagazineWeapon* weapon);
void Restore();  // the game's own values back
void Clear();    // on a change of level

}  // namespace mod::lowready
