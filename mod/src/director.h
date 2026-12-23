// Runs the mod: owns the per-AI state, reacts to game events and draws the overlay.
// Everything here runs on the game thread.
#pragma once

#include "sdk.h"

namespace mod::fire {
struct Pull;
struct Due;
}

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
    Posed,             // object: an anim instance whose pose has just been evaluated
    PointDamage,       // object: the weapon (or character) reporting a hit, params: what it struck
    DamageBlocked,     // object: the character whose armour stopped a round
    Hitscan,           // object: the weapon, params: the shot's broadcast line
};

// A safe point, at most once a frame.
void Frame();
// Called before the game handles the event. Returns true to stop it from happening, which
// only ever applies to WeaponFired.
bool OnEvent(Event event, const SDK::UObject* object, void* params);
// An AI is about to pull the trigger. Returns true to keep its finger off it.
bool HoldTrigger(fire::Pull& pull);
// The game's trigger function has returned from a pull NeoAI is following.
void AfterPull(fire::Pull& pull);
// Once a frame, from the game's own tick: the rounds of running bursts that are ready to
// be fired are written to `out`; returns how many.
int GameTick(fire::Due* out, int capacity);

}  // namespace mod::director
