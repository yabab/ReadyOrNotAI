// What rounds do to people in the game (docs/design.md, "Wounds"), officers and the player
// included: the third armour-piercing round to hit somebody kills them, one or two in a limb
// are likelier to put them down than kill, hollow points kill more readily, battle rifles hurt
// limbs more, and a suspect or civilian down and restrained counts as arrested. The decisions
// are core/include/neoai/wounds.h.
#pragma once

#include "agents.h"

namespace mod::wounds {

// The two detours the damage goes through. Call once, with the other native hooks.
void Install();
bool Hooked();

// Damage by the game's own way of dealing it, as a blast of its own would: `event` is an
// FDamageEvent. Only when Hooked().
float Deal(SDK::AReadyOrNotCharacter* who, float damage, const void* event, SDK::AController* by, SDK::AActor* causer);

// A trigger pull has sent a round out of `weapon`: what it hits next is that one round.
void Fired(const SDK::AActor* weapon, double now);

// A few times a second: who went down, and whose arrest is to be credited.
void Tick(Roster& roster, double now);
void Reset();

}  // namespace mod::wounds
