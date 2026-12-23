// Runs the mod: owns the per-AI state, reacts to game events and draws the overlay.
// Everything here runs on the game thread.
#pragma once

#include "sdk.h"

namespace mod::director {

enum class Event {
    GrenadeDetonated,  // object: ABaseGrenade
    Shout,             // object: the character shouting
    Scream,            // object: the character screaming
    WeaponFired,       // object: ABaseMagazineWeapon, params: the RPC's direction and origin
    WeaponEcho,        // the same shot as broadcast by the game
    Damaged,           // object: the character hurt
    Downed,            // object: the character killed or incapacitated
    Breach,            // object: the door blown or kicked in
};

// A safe point, at most once a frame.
void Frame();
// Called before the game handles the event. Returns true to stop it from happening, which
// only ever applies to WeaponFired.
bool OnEvent(Event event, const SDK::UObject* object, void* params);
// An AI is about to pull the trigger on `target`. Returns true to keep its finger off it.
bool HoldTrigger(const SDK::UObject* shooter, const SDK::UObject* target);

}  // namespace mod::director
