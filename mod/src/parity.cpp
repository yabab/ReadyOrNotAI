#include "parity.h"

#include <windows.h>

#include <cwchar>

#include "config.h"
#include "director.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"

namespace mod::parity {
namespace {

bool Stuns() { return Cfg().officerStuns && director::Changing(); }

// ---- Health --------------------------------------------------------------------
// Wherever an officer is made (the squad of a mission, of the campaign, of Commander Mode with
// what its staff adds) their health is the AI configuration's "SwatHealth", asked for by name.
// They are given its "SuspectHealth", with whatever the level and the difficulty say of that.

// float UReadyOrNotAIConfig::GetFloat(FString key, float fallback), virtual. It frees the key.
constexpr std::uintptr_t kGetFloatRva = 0x4E91830;
constexpr const char* kGetFloatBytes = "4C 8B DC 49 89 5B 08 57 48 83 EC 70 49 8D 43 10";
constexpr wchar_t kOfficers[] = L"SwatHealth";
constexpr float kSuspectHealth = 160.0f;  // what the game falls back on for a suspect

using GetFloatFn = float(__fastcall*)(void* config, SDK::FString* key, float fallback);
GetFloatFn g_getFloat = nullptr;

struct Asked {
    void* config;
    float health = 0;
};

bool AskForSuspects(void* context) {
    auto* asked = static_cast<Asked*>(context);
    // Made by the game, for the game to free.
    SDK::FString key = SDK::UKismetStringLibrary::Concat_StrStr(SDK::FString(L"Suspect"), SDK::FString(L"Health"));
    if (key.Num() <= 0) return false;
    asked->health = g_getFloat(asked->config, &key, kSuspectHealth);
    return asked->health > 0;
}

float __fastcall GetFloatDetour(void* config, SDK::FString* key, float fallback) {
    const bool officers = key && key->Num() == static_cast<int>(std::size(kOfficers)) && key->CStr() &&
                          std::wmemcmp(key->CStr(), kOfficers, std::size(kOfficers) - 1) == 0;
    const float stock = g_getFloat(config, key, fallback);
    if (!officers || !Cfg().officerHealth || !director::Changing()) return stock;
    Asked asked{config};
    if (!Guard(&AskForSuspects, &asked)) return stock;
    Log("parity: an officer's health is %.0f, a suspect's (the game's: %.0f)", asked.health, stock);
    return asked.health;
}

// ---- What stops them -----------------------------------------------------------

// ASWATCharacter's own StartStun is an empty function it shares with much else, so it is its
// place in the class's table that is changed. The table's next door neighbour is checked too.
constexpr std::uintptr_t kOfficerTable = 0x74E9290;
constexpr std::size_t kStunSlot = 0xF00 / 8, kHurtsSlot = 0xF30 / 8;
constexpr std::uintptr_t kEmptyRva = 0xB08FD0;

void __fastcall OfficerStun(SDK::UObject* self, std::uint8_t type, void* causer, float duration) {
    if (Stuns()) Stun(self, type, causer, duration);
}

// bool ..::(UDamageType*), virtual: whether a kind of damage does anything to them. The officers'
// own says no to all gas; everyone's looks at who they are and what they wear.
constexpr std::uintptr_t kOfficerHurtsRva = 0x4B19A20;
constexpr const char* kOfficerHurtsBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B FA 48 8B F1 48 85 D2 74 ?? E8 ?? ?? ?? ??";
constexpr std::uintptr_t kHurtsRva = 0x4B19960;
constexpr const char* kHurtsBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B DA 48 8B F1 48 85 D2 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30";
using HurtsFn = bool(__fastcall*)(void* self, void* damageType);
HurtsFn g_officerHurts = nullptr, g_hurts = nullptr;

bool __fastcall OfficerHurtsDetour(void* self, void* damageType) {
    return (Stuns() ? g_hurts : g_officerHurts)(self, damageType);
}

// bool USwatCombatActivity::CanFire(), virtual: everyone's says no to somebody stunned, the
// officers' own never asks.
constexpr std::uintptr_t kOfficerFiresRva = 0x4D39650;
constexpr const char* kOfficerFiresBytes =
    "40 53 48 83 EC 20 48 8B D9 48 8B 89 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B 10";
constexpr std::uintptr_t kActivityCharacter = 0x208;
using FiresFn = bool(__fastcall*)(void* activity);
FiresFn g_officerFires = nullptr;

bool Dazed(void* activity) {
    const auto* who =
        *reinterpret_cast<SDK::AReadyOrNotCharacter**>(static_cast<std::uint8_t*>(activity) + kActivityCharacter);
    return game::IsAlive(who) && who->IsStunned();
}

bool __fastcall OfficerFiresDetour(void* activity) {
    if (Stuns() && Guard(&Dazed, activity)) return false;
    return g_officerFires(activity);
}

// void UStunDamage::..(character, amount, event, controller, causer): stingers and what else
// has no rule of its own. It turns away at a SWAT character before it does anything.
constexpr std::uintptr_t kStopRva = 0x4C18780;
constexpr const char* kStopBytes = "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 5C 24 10 57 48 83 EC 50";
constexpr std::uintptr_t kStunType = 0x770;  // on the damage type: the EStunType it is
using StopFn = void(__fastcall*)(void* damage, void* who, void* amount, void* event, void* controller, void* causer);
StopFn g_stop = nullptr;

bool Spared(void* who) {
    const auto* character = static_cast<const SDK::AReadyOrNotCharacter*>(who);
    return game::IsA(character, SDK::ASWATCharacter::StaticClass()) && !character->IsDeadOrUnconscious();
}

void StopOfficer(void* damage, void* who, void* causer, float seconds) {
    Stun(static_cast<SDK::UObject*>(who), static_cast<std::uint8_t*>(damage)[kStunType], causer, seconds);
}

void __fastcall StopDetour(void* damage, void* who, void* amount, void* event, void* controller, void* causer) {
    g_stop(damage, who, amount, event, controller, causer);
    if (!damage || !who || !Stuns() || !Guard(&Spared, who)) return;
    // As it does for the rest: for as long as the game has that kind of stun last.
    StopOfficer(damage, who, causer, -1.0f);
}

// The same of a 9-bang, which has one of its own and calls it for each bang. It is a flash, so that
// goggles stop it (natives.cpp, WeighStun).
constexpr std::uintptr_t kNineRva = 0x4C183A0;
constexpr const char* kNineBytes = "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 56 48 83 EC 60";
StopFn g_nine = nullptr;

// How long it stuns an AI, a number of its own that the level and the difficulty have a say in.
bool AskOfNine(void* context) {
    SDK::UReadyOrNotAIConfig* config = SDK::UReadyOrNotAIConfig::Get();
    if (!g_getFloat || !game::IsAlive(config)) return false;
    SDK::FString key =
        SDK::UKismetStringLibrary::Concat_StrStr(SDK::FString(L"AINineBanger"), SDK::FString(L"StunDuration"));
    if (key.Num() <= 0) return false;
    *static_cast<float*>(context) = g_getFloat(config, &key, 0.0f);
    return true;
}

void __fastcall NineDetour(void* damage, void* who, void* amount, void* event, void* controller, void* causer) {
    g_nine(damage, who, amount, event, controller, causer);
    if (!damage || !who || !Stuns() || !Guard(&Spared, who)) return;
    float seconds = 0;
    // Without it, for as long as any other flash.
    if (!Guard(&AskOfNine, &seconds) || !(seconds > 0)) seconds = -1;
    StopOfficer(damage, who, causer, seconds);
}

bool PutInTable(std::uintptr_t table, std::size_t slot, std::uintptr_t was, void* now, const char* what) {
    auto* module = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
    void** at = reinterpret_cast<void**>(module + table) + slot;
    DWORD old = 0;
    if (*at != module + was || !VirtualProtect(at, sizeof *at, PAGE_READWRITE, &old)) {
        LogAlways("%s is not where it is looked for, not touched", what);
        return false;
    }
    *at = now;
    DWORD ignored = 0;
    VirtualProtect(at, sizeof *at, old, &ignored);
    Log("Took the place of %s", what);
    return true;
}

bool Goggled(void* context) {
    const auto* who = static_cast<const SDK::AReadyOrNotCharacter*>(context);
    if (!game::IsA(who, SDK::AReadyOrNotCharacter::StaticClass())) return false;
    const SDK::UInventoryComponent* worn = who->InventoryComp;
    return game::IsAlive(worn) && worn->IsWearingAntiFlashGoggles();
}

struct Gassing {
    void* who;
    bool harmless = false;
};

// The very question the game's gas asks before it does anything (4C17E10).
bool AskOfGas(void* context) {
    auto* gassing = static_cast<Gassing*>(context);
    const auto* who = static_cast<const SDK::UObject*>(gassing->who);
    if (!game::IsA(who, SDK::ACyberneticCharacter::StaticClass())) return false;
    void* gas = SDK::UCSGasDamageType::GetDefaultObj();
    if (!gas) return false;
    gassing->harmless = !reinterpret_cast<HurtsFn>((*static_cast<void***>(gassing->who))[kHurtsSlot])(gassing->who, gas);
    return true;
}

}  // namespace

bool FlashProof(const SDK::UObject* character) {
    return character && Stuns() && Goggled(const_cast<SDK::UObject*>(character));
}

bool GasProof(const SDK::UObject* character) {
    Gassing gassing{const_cast<SDK::UObject*>(character)};
    return character && g_hurts && Guard(&AskOfGas, &gassing) && gassing.harmless;
}

void Install() {
    Hook(kGetFloatRva, kGetFloatBytes, reinterpret_cast<void*>(&GetFloatDetour), reinterpret_cast<void**>(&g_getFloat),
         "the AI configuration's numbers");

    g_hurts = reinterpret_cast<HurtsFn>(Code(kHurtsRva, kHurtsBytes, "what kinds of damage do anything"));
    // All of it or none: an officer stunned with their gun still firing would be neither.
    if (!g_hurts || !StunsHooked() ||
        !Hook(kOfficerFiresRva, kOfficerFiresBytes, reinterpret_cast<void*>(&OfficerFiresDetour),
              reinterpret_cast<void**>(&g_officerFires), "whether an officer can fire")) {
        LogAlways("Officers cannot be stunned here: flashbangs, gas and tasers stay harmless to them");
        return;
    }
    auto* module = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
    if (reinterpret_cast<void**>(module + kOfficerTable)[kHurtsSlot] != module + kOfficerHurtsRva ||
        !PutInTable(kOfficerTable, kStunSlot, kEmptyRva, reinterpret_cast<void*>(&OfficerStun),
                    "an officer's empty StartStun")) {
        LogAlways("Officers cannot be stunned here: flashbangs, gas and tasers stay harmless to them");
        return;
    }
    Hook(kOfficerHurtsRva, kOfficerHurtsBytes, reinterpret_cast<void*>(&OfficerHurtsDetour),
         reinterpret_cast<void**>(&g_officerHurts), "what does nothing to an officer");
    Hook(kStopRva, kStopBytes, reinterpret_cast<void*>(&StopDetour), reinterpret_cast<void**>(&g_stop),
         "a stinger's stun");
    Hook(kNineRva, kNineBytes, reinterpret_cast<void*>(&NineDetour), reinterpret_cast<void**>(&g_nine),
         "a 9-bang's stun");
}

}  // namespace mod::parity
