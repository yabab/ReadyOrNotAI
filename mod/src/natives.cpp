#include "natives.h"

#include <MinHook.h>
#include <windows.h>

#include <cstdint>
#include <cstdlib>

#include "director.h"
#include "hook.h"
#include "log.h"
#include "sdk.h"

namespace mod {
namespace {

// bool UBaseCombatActivity::ComputeAimAndTrace(AActor* target). TryFireWeapon calls it last,
// after its own ammunition, cooldown, weapon-up and aim gates, so this is the moment a
// suspect's, civilian's or SWAT member's shot would really go out. It leaves the shot's line
// in the character's cached trace; returning false means no shot.
constexpr std::uintptr_t kAimRva = 0x4CFDB50;
constexpr const char* kAimBytes =
    "48 8B C4 55 53 56 57 41 54 41 55 41 56 48 8D A8 ?? ?? ?? ?? 48 81 EC E0 05 00 00";
constexpr std::uintptr_t kActivityCharacter = 0x208;
constexpr std::uintptr_t kActivityInfiniteAmmo = 0x280;  // set for scripted fire

using AimFn = bool(__fastcall*)(void* activity, SDK::AActor* target);
AimFn g_aim = nullptr;
bool g_triggerHooked = false;

struct Trigger {
    const SDK::UObject* shooter;
    const SDK::UObject* target;
};

bool Decide(void* context) {
    const auto* trigger = static_cast<const Trigger*>(context);
    return director::HoldTrigger(trigger->shooter, trigger->target);
}

bool __fastcall AimDetour(void* activity, SDK::AActor* target) {
    if (!g_aim(activity, target)) return false;
    const auto* bytes = static_cast<const std::uint8_t*>(activity);
    // Scripted moments play out as written.
    if (!activity || !target || bytes[kActivityInfiniteAmmo]) return true;
    Trigger trigger{*reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter), target};
    return !Guard(&Decide, &trigger);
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

}  // namespace

void InstallNativeHooks() {
    auto* target = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + kAimRva;
    if (!Matches(target, kAimBytes)) {
        Log("ComputeAimAndTrace does not match its signature: AI fire stays stock");
        return;
    }
    if (MH_CreateHook(target, reinterpret_cast<void*>(&AimDetour), reinterpret_cast<void**>(&g_aim)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        Log("Could not detour ComputeAimAndTrace: AI fire stays stock");
        return;
    }
    g_triggerHooked = true;
    Log("Detoured ComputeAimAndTrace");
}

bool TriggerHooked() {
    return g_triggerHooked;
}

}  // namespace mod
