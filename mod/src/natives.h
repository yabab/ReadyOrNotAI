// Detours on the game's own (unreflected) functions. Addresses and byte signatures come
// from docs/stock-ai/hooks.md; each is checked before it is touched.
#pragma once

#include <cstdint>

namespace SDK {
class AActor;
class APlayerCharacter;
class UObject;
}

namespace mod {

// The game's function at `rva` when its bytes match the pattern ("??" for any), else
// nullptr, with a line in the log.
void* Code(std::uintptr_t rva, const char* bytes, const char* what);
// Code(), detoured: false when it did not match or could not be hooked.
bool Hook(std::uintptr_t rva, const char* bytes, void* detour, void** original, const char* what);

// For the engine's own arrays, which only the engine can make longer or give back. `array` is an
// SDK::TArray of pointers. False when it could not be made longer.
bool AppendTo(void* array, void* pointer);
void FreeArray(void* array);

// Call once, after MinHook is initialised. A function whose bytes do not match is left alone.
void InstallNativeHooks();

// The game caps a suspect's damage through cover; `stock` false takes the cap off, so that
// they play by the player's rules. Nothing happens when the code is not what is expected.
void SetSuspectCoverCap(bool stock);
// Whether the cap is in force now.
bool SuspectCoverCapped();

// Whether NeoAI can fire a gun itself: the weapon's fire function found and the frame tick running.
bool TriggerOwnable();
// False when AI fire could not be hooked: fire discipline and the aim model are then off.
bool TriggerHooked();

// Bursts and automatic fire need the trigger function hooked and the game's frame tick
// arriving; without them every pull is one round, as the game chooses.
bool CanString();

// False when the targeting component's tick could not be hooked: the stock AI then targets
// and moves as it always did, whatever Features Senses says.
bool SensesHooked();

// The game's own answer to a press of the use key on a door (ADoor::Interact).
void Interact(void* useable, SDK::AActor* who, SDK::UObject* component);

// False when the door's use could not be hooked: a hold then does what the game has it do.
bool DoorsHooked();

// The player's own handlers for the use key, as a key going down or coming up calls them: the
// game has two (`which` 1 or 2). For the test stage, where the game window has no focus. False
// when the code is not what is expected.
bool UseKey(SDK::APlayerCharacter* player, int which, bool down);

// Stuns somebody as the game would (the base characters' StartStun, EStunType), with what NeoAI
// has to say of it: nothing for one who shrugs it off or whose goggles stop the flash. The player
// too, who has a version of their own: behind a ballistic shield only gas stuns them.
void Stun(SDK::UObject* character, std::uint8_t type, void* causer, float duration);
bool StunsHooked();

// False when AI_DoMelee could not be hooked: melee then stays as the game has it.
bool MeleeHooked();
// For the test stage: the game's own swing, through the hook as the game's calls go.
void CallMelee(SDK::AActor* character, SDK::AActor* target);

}  // namespace mod
