// Everything the game knows about a weapon, read off the item, the weapon, its ammunition
// and its attachments, in the game's own units (neoai::WeaponData). Game thread only.
#pragma once

#include <string>

#include <neoai/core.h>

#include "sdk.h"

namespace mod::weapons {

struct Info {
    neoai::WeaponData data;
    std::string name;  // "MP510", from the class
    int index = -1;    // object table slot: tells a recycled pointer from the original
    double readAt = -100;
};

// Reads the weapon (again every couple of seconds, so a changed attachment shows), and
// logs what was found the first time each weapon is seen.
const Info& Read(SDK::ABaseMagazineWeapon* weapon, double now);

// The weapon's numbers with NeoAI.ini's fill-ins where the game leaves them unset: a
// weight, and a recoil block for the machine guns. `note`, when given, says what was filled.
neoai::WeaponData Filled(const Info& info, std::string* note = nullptr);

// The game, not NeoAI, kicks the player's gun, so recoil that [WeaponRecoil.*] replaces is
// also written into the weapon itself: whoever holds it gets the same. Call every so often
// for weapons in hand; RestoreTuned gives them all the game's own values back.
void Tune(SDK::ABaseMagazineWeapon* weapon);
void RestoreTuned();

void Clear();  // on a change of level

}  // namespace mod::weapons
