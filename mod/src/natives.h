// Detours on the game's own (unreflected) functions. Addresses and byte signatures come
// from docs/stock-ai/hooks.md; each is checked before it is touched.
#pragma once

namespace SDK {
class AActor;
}

namespace mod {

// Call once, after MinHook is initialised. A function whose bytes do not match is left alone.
void InstallNativeHooks();

// The game caps a suspect's damage through cover; `stock` false takes the cap off, so that
// they play by the player's rules. Nothing happens when the code is not what is expected.
void SetSuspectCoverCap(bool stock);
// Whether the cap is in force now.
bool SuspectCoverCapped();

// False when AI fire could not be hooked: fire discipline and the aim model are then off.
bool TriggerHooked();

// Bursts and automatic fire need the trigger function hooked and the game's frame tick
// arriving; without them every pull is one round, as the game chooses.
bool CanString();

// False when the targeting component's tick could not be hooked: the stock AI then targets
// and moves as it always did, whatever Features Senses says.
bool SensesHooked();

// False when AI_DoMelee could not be hooked: melee then stays as the game has it.
bool MeleeHooked();
// For the test stage: the game's own swing, through the hook as the game's calls go.
void CallMelee(SDK::AActor* character, SDK::AActor* target);

}  // namespace mod
