// Every shot passes through here before the game acts on it: whether an AI takes it, where
// it goes, and who it frightens. Game thread only.
#pragma once

#include "agents.h"

namespace mod::fire {

// An AI is about to shoot `target` along the trace the game has just worked out. Decides
// whether it should, and if so where the bullet really goes. `change` is false while the
// master switch is off: the odds are still worked out for the overlay, nothing is altered.
// Returns true when the shot must not happen.
bool HoldTrigger(SDK::UWorld* world, Roster& roster, Agent& shooter, Agent& target, double now, bool change);

// A shot is going out: `params` is BaseMagazineWeapon.Server_OnFire's. Who it frightens,
// who hears it.
void OnShot(Roster& roster, SDK::ABaseMagazineWeapon* weapon, void* params, double now);

// Trace only. `params` is BaseMagazineWeapon.Multicast_OnFire's: logs how far the direction
// the game broadcasts is from the one handed to it, which shows any spread it adds itself.
void OnEcho(void* params);

}  // namespace mod::fire
