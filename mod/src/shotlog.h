// Opt-in shot telemetry ([Debug] ShotLog): for every AI round NeoAI aims, what the model
// predicted and under what conditions, and what the game then says it hit. One line per
// round, "shot-record {json}", read by scripts/tests. Game thread only.
//
// The outcome is the game's own: the BaseItem.Server_ApplyPointDamage the weapon raises
// when its hitscan strikes something that takes damage (with the FHitResult of that
// trace), backed up by the victim's Multicast_TakeDamage / Multicast_DamageBlocked.
#pragma once

#include <cstdint>

#include <neoai/core.h>

#include "agents.h"

namespace mod::shotlog {

// The round NeoAI has just aimed, before the game fires it.
struct Aimed {
    const Agent* shooter = nullptr;
    const Agent* target = nullptr;
    SDK::ABaseMagazineWeapon* weapon = nullptr;
    const neoai::ShooterState* state = nullptr;
    const neoai::TargetView* view = nullptr;
    neoai::AimSolution aim;        // where the model points
    neoai::AimOffset error;        // what was added on top of that point
    int round = 0, planned = 1;
    neoai::FireMode mode = neoai::FireMode::Single;
    std::uint64_t seed = 0;        // of the string
    neoai::Vec3 origin, direction, chest;
    float perceived = -1;
};

void Planned(const Aimed& aimed, double now);
// The weapon's Server_OnFire: the round really left.
void Fired(SDK::ABaseMagazineWeapon* weapon, const void* params, double now);
// Server_ApplyPointDamage, raised by a weapon or a character.
void Damage(Roster& roster, const SDK::UObject* object, const void* params);
// Multicast_TakeDamage or Multicast_DamageBlocked on a character.
void Hurt(const Agent& victim, const void* params, bool blocked);
// Multicast_PerformHitscan: the line of the game's own trace, one call per projectile.
void Hitscan(const SDK::UObject* weapon, const void* params);
// Writes out the rounds whose outcome is in. Call once a frame.
void Flush(double now);
void Reset();

}  // namespace mod::shotlog
