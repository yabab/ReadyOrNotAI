#include "natives.h"

#include <MinHook.h>
#include <windows.h>

#include <cstdint>
#include <cstdlib>

#include "director.h"
#include "fire.h"
#include "hook.h"
#include "log.h"
#include "sdk.h"

namespace mod {
namespace {

// bool UBaseCombatActivity::TryFireWeapon(AActor* target, bool infiniteAmmo): one round at
// most, behind the game's ammunition, cooldown, weapon-up, time-on-target and low-ready
// gates. All AI fire goes through it.
constexpr std::uintptr_t kTryFireRva = 0x4D02610;
constexpr const char* kTryFireBytes =
    "48 8B C4 48 89 58 10 55 56 57 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC B0 01 00 00 48 83 B9 ?? ?? ?? ?? 00";
// bool UBaseCombatActivity::ComputeAimAndTrace(AActor* target). TryFireWeapon calls it last,
// after its gates, so this is the moment a suspect's, civilian's or SWAT member's shot would
// really go out. It leaves the shot's line in the character's cached trace; returning false
// means no shot.
constexpr std::uintptr_t kAimRva = 0x4CFDB50;
constexpr const char* kAimBytes =
    "48 8B C4 55 53 56 57 41 54 41 55 41 56 48 8D A8 ?? ?? ?? ?? 48 81 EC E0 05 00 00";
// void AReadyOrNotGameMode::Tick(float): once a frame, where the rounds of a burst are fired.
constexpr std::uintptr_t kTickRva = 0x4EFD800;
constexpr const char* kTickBytes = "40 55 57 41 57 48 8D 6C 24 D0 48 81 EC 30 01 00 00";

constexpr std::uintptr_t kActivityCharacter = 0x208;
constexpr std::uintptr_t kActivityInfiniteAmmo = 0x280;  // set for scripted fire

using TryFireFn = std::uint64_t(__fastcall*)(void* activity, SDK::AActor* target, std::uint8_t infiniteAmmo);
using AimFn = bool(__fastcall*)(void* activity, SDK::AActor* target);
using TickFn = void(__fastcall*)(void* gameMode, float seconds);
TryFireFn g_tryFire = nullptr;
AimFn g_aim = nullptr;
TickFn g_tick = nullptr;
bool g_triggerHooked = false;
ULONGLONG g_tickedAt = 0;
fire::Pull* g_pull = nullptr;  // the TryFireWeapon call in progress, game thread only

bool Decide(void* context) {
    return director::HoldTrigger(*static_cast<fire::Pull*>(context));
}

bool After(void* context) {
    director::AfterPull(*static_cast<fire::Pull*>(context));
    return true;
}

std::uint64_t __fastcall TryFireDetour(void* activity, SDK::AActor* target, std::uint8_t infiniteAmmo) {
    fire::Pull pull;
    const auto* bytes = static_cast<const std::uint8_t*>(activity);
    // Scripted moments play out as written.
    const bool ours = activity && target && !infiniteAmmo && !bytes[kActivityInfiniteAmmo];
    if (ours) {
        pull.activity = static_cast<const SDK::UObject*>(activity);
        pull.activityIndex = pull.activity->Index;
        pull.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
        pull.target = target;
    }
    fire::Pull* const outer = g_pull;
    g_pull = ours ? &pull : nullptr;
    const std::uint64_t result = g_tryFire(activity, target, infiniteAmmo);
    g_pull = outer;
    pull.RestoreModes();  // whatever happens next, the weapon gets its selector back
    if (pull.tracked) Guard(&After, &pull);
    return result;
}

bool __fastcall AimDetour(void* activity, SDK::AActor* target) {
    if (!g_aim(activity, target)) return false;
    const auto* bytes = static_cast<const std::uint8_t*>(activity);
    if (!activity || !target || bytes[kActivityInfiniteAmmo]) return true;
    fire::Pull alone;  // when TryFireWeapon could not be hooked
    alone.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
    alone.target = target;
    fire::Pull* pull = g_pull && g_pull->activity == activity ? g_pull : &alone;
    return !Guard(&Decide, pull);
}

struct DueList {
    fire::Due rounds[32];
    int count = 0;
};

bool Collect(void* context) {
    auto* due = static_cast<DueList*>(context);
    due->count = director::GameTick(due->rounds, 32);
    return true;
}

void __fastcall TickDetour(void* gameMode, float seconds) {
    g_tick(gameMode, seconds);
    g_tickedAt = GetTickCount64();
    DueList due;
    Guard(&Collect, &due);
    // Outside the guard: the shot's own events must be seen like any other's.
    for (int i = 0; i < due.count && !Disabled() && g_tryFire; ++i) {
        TryFireDetour(const_cast<SDK::UObject*>(due.rounds[i].activity),
                      static_cast<SDK::AActor*>(const_cast<SDK::UObject*>(due.rounds[i].target)), 0);
    }
}

bool Matches(const std::uint8_t* at, const char* pattern) {
    for (const char* p = pattern; *p;) {
        if (*p == ' ') {
            ++p;
            continue;
        }
        if (p[0] != '?' && *at != static_cast<std::uint8_t>(std::strtoul(p, nullptr, 16))) return false;
        ++at;
        p += 2;
    }
    return true;
}

bool Hook(std::uintptr_t rva, const char* bytes, void* detour, void** original, const char* what) {
    auto* target = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + rva;
    if (!Matches(target, bytes)) {
        Log("%s does not match its signature, not touched", what);
        return false;
    }
    if (MH_CreateHook(target, detour, original) != MH_OK || MH_EnableHook(target) != MH_OK) {
        Log("Could not detour %s", what);
        return false;
    }
    Log("Detoured %s", what);
    return true;
}

}  // namespace

void InstallNativeHooks() {
    g_triggerHooked = Hook(kAimRva, kAimBytes, reinterpret_cast<void*>(&AimDetour), reinterpret_cast<void**>(&g_aim),
                           "ComputeAimAndTrace");
    if (!g_triggerHooked) {
        Log("AI fire stays stock");
        return;
    }
    const bool trigger = Hook(kTryFireRva, kTryFireBytes, reinterpret_cast<void*>(&TryFireDetour),
                              reinterpret_cast<void**>(&g_tryFire), "TryFireWeapon");
    const bool tick = Hook(kTickRva, kTickBytes, reinterpret_cast<void*>(&TickDetour),
                           reinterpret_cast<void**>(&g_tick), "the game mode's tick");
    if (!trigger || !tick) Log("No bursts or automatic fire: one round at a time, mode chosen by the game");
}

bool TriggerHooked() {
    return g_triggerHooked;
}

bool CanString() {
    return g_tryFire && g_tickedAt && GetTickCount64() - g_tickedAt < 500;
}

}  // namespace mod
