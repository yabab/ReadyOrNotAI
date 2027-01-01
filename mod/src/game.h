// Small, safe accessors over the SDK. Game thread only.
#pragma once

#include <string>

#include <neoai/core.h>

#include "sdk.h"

namespace mod::game {

// Whether the pointer still names a live, not-being-destroyed object.
bool IsAlive(const SDK::UObject* object);
// The same for a pointer kept across frames: looks only at the object table, never at the
// object itself. `index` is the object's Index, read while it was known to be alive.
bool IsAlive(const SDK::UObject* object, int index);
bool IsA(const SDK::UObject* object, const SDK::UClass* type);
std::string Name(const SDK::UObject* object);
std::string ClassName(const SDK::UObject* object);
SDK::FName MakeName(const wchar_t* text);
// False when the game has put them to sleep for being far from the player: they neither walk
// nor animate.
bool Awake(SDK::UWorld* world, const SDK::AActor* actor);

SDK::UWorld* World();
SDK::AReadyOrNotGameState* GameState(SDK::UWorld* world);
// The game's difficulty settings, and the tag of the one the player chose
// ("Difficulty.Standard.Hard"); empty when the game cannot say.
SDK::UDifficultySubsystem* Difficulties();
std::string DifficultyTag();
// True on the host and in single player, the only places the mod may change anything.
bool HasAuthority(SDK::UWorld* world);
double Time(SDK::UWorld* world);

neoai::Vec3 ToCore(const SDK::FVector& v);
SDK::FVector ToGame(const neoai::Vec3& v);
neoai::Vec3 Location(const SDK::AActor* actor);
neoai::Vec3 Forward(const SDK::AActor* actor);
neoai::Vec3 Velocity(const SDK::AActor* actor);
float Distance(const neoai::Vec3& a, const neoai::Vec3& b);
// Angle in degrees between `facing` and the direction from `from` to `to`, ignoring height.
float BearingDegrees(const neoai::Vec3& facing, const neoai::Vec3& from, const neoai::Vec3& to);
// The AI crouches by the game's own flag, the player by the engine's; neither sets the
// other's.
bool Crouched(const SDK::AReadyOrNotCharacter* character);

// Where the character looks from.
neoai::Vec3 Eyes(const SDK::AActor* character);
// Unit vectors: where the character looks, and where the gun in their hands points (the
// view when there is none).
neoai::Vec3 ViewDirection(const SDK::AActor* character);
neoai::Vec3 WeaponDirection(const SDK::AReadyOrNotCharacter* character);
float AngleDegrees(const neoai::Vec3& a, const neoai::Vec3& b);

// True when nothing blocks the straight line, ignoring the actors given (any may be null).
// The same trace, with what it struck. False when nothing is in the way.
bool LineHit(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, SDK::AActor* ignoreA,
             SDK::AActor* ignoreB, SDK::FHitResult& hit, SDK::AActor* ignoreC = nullptr,
             SDK::AActor* ignoreD = nullptr);
bool ClearLine(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to,
               SDK::AActor* ignoreA, SDK::AActor* ignoreB, SDK::AActor* ignoreC = nullptr,
               SDK::AActor* ignoreD = nullptr);
// A ball of `radius` cm swept from `from` to `to` on the same channel, as the game's melee
// does it. True when it meets something.
bool SphereHit(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, float radius,
               SDK::AActor* ignoreA, SDK::AActor* ignoreB, SDK::FHitResult& hit);
// What the straight line hits first, for diagnostics: "actor/component", or "clear".
std::string Blocker(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to,
                    SDK::AActor* ignoreA, SDK::AActor* ignoreB);
// How much of `target` can be seen from `from`, 0..1, sampled at head, body and legs.
// `aim`, when given and something is visible, receives the middle of what can be seen.
float VisibleFraction(SDK::UWorld* world, const neoai::Vec3& from, SDK::AActor* viewer,
                      SDK::AReadyOrNotCharacter* target, neoai::Vec3* aim = nullptr);
// Whether the top of the head or a forearm shows: what the game's own sight also counts,
// for when VisibleFraction finds nothing and the game says they are in view.
bool Glimpsed(SDK::UWorld* world, const neoai::Vec3& from, SDK::AActor* viewer, SDK::AReadyOrNotCharacter* target);

}  // namespace mod::game
