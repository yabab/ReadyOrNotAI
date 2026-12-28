// Everything the game knows about a weapon, read off the item, the weapon, its ammunition
// and its attachments, in the game's own units (neoai::WeaponData). Game thread only.
#pragma once

#include <string>

#include <neoai/ammo.h>
#include <neoai/core.h>

#include "config.h"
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

// Which kind of weapon this is. The game files PDWs with submachine guns and battle rifles
// with assault rifles; what the gun is chambered for tells them apart.
WeaponKind KindOf(const SDK::ABaseMagazineWeapon* weapon);

// The rounds in the gun and what there is to reload it with. A shotgun's are not where a
// magazine weapon's are.
neoai::ammo::Count Ammo(const SDK::ABaseMagazineWeapon* weapon);

// The weapon's numbers with NeoAI.ini's fill-ins where the game leaves them unset: a
// weight, and a recoil block for the machine guns. `note`, when given, says what was filled.
neoai::WeaponData Filled(const Info& info, std::string* note = nullptr);

// The game, not NeoAI, kicks the player's gun, so recoil that [WeaponRecoil.*] replaces is
// also written into the weapon itself: whoever holds it gets the same. Call every so often
// for weapons in hand; RestoreTuned gives them all the game's own values back.
void Tune(SDK::ABaseMagazineWeapon* weapon);
// NeoAI says for itself how moving spoils an AI's aim, so while an AI holds a gun the game's
// own spread per cm/s is taken off it; anyone else who holds it gets it back.
void SteadyOnTheMove(SDK::ABaseMagazineWeapon* weapon, bool heldByAi);
void RestoreTuned();  // gives back both

void Clear();  // on a change of level

}  // namespace mod::weapons
