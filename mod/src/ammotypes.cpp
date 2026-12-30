#include "ammotypes.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#include <neoai/ammo.h>
#include <neoai/names.h>

#include "agents.h"
#include "config.h"
#include "director.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"

namespace mod::ammotypes {
namespace {

using Weapon = SDK::ABaseMagazineWeapon;

// void USwatCombatActivity::..(), virtual: an officer sees to the gun in their hands, every tick
// of their combat activity. The game reloads here, or draws the other gun.
constexpr std::uintptr_t kSeeToGunRva = 0x4D62D10;
constexpr const char* kSeeToGunBytes = "48 89 5C 24 18 48 89 7C 24 20 41 56 48 83 EC 20 F3 0F 10 05";
// void UReloadSafelyActivity::..(float), virtual: its tick, which gives up on a gun that is full.
constexpr std::uintptr_t kReloadTickRva = 0x4D52510;
constexpr const char* kReloadTickBytes = "40 55 56 41 54 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC A8 01 00 00";
// void UBaseCombatActivity::StartReload(AActor* target), hooked by natives.cpp.
constexpr std::uintptr_t kStartReloadRva = 0x4D15A90;
// void APlayerCharacter::..(FName row): the player picks this type.
constexpr std::uintptr_t kPlayerPicksRva = 0x4B7CEB0;
constexpr const char* kPlayerPicksBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B DA 48 8B F9 E8 ?? ?? ?? ?? 48 8B F0 48 85 C0 74 ?? E8";
constexpr std::uintptr_t kActivityCharacter = 0x208;  // UBaseActivity: whose it is
constexpr std::uintptr_t kTypeName = 0xE68;           // ABaseWeapon: FName, the row of CurrentAmmoType

constexpr double kQuietSeconds = 3.0;  // since the last sign of a threat, before the magazine is changed
constexpr double kSoonest = 0.4, kLatest = 2.5;  // after the player's change, a draw for each officer

using SeeToGunFn = std::uint64_t(__fastcall*)(void* activity);
using ReloadTickFn = void(__fastcall*)(void* activity, float seconds);
using StartReloadFn = void(__fastcall*)(void* activity, void* target);
SeeToGunFn g_seeToGun = nullptr;
ReloadTickFn g_reloadTick = nullptr;

// The type a gun has been told to take.
struct Wanted {
    int index = -1;  // object table slot: tells a recycled pointer from the original
    int type = -1;
    double from = 0;  // its owner sets about it then
};
std::unordered_map<const Weapon*, Wanted> g_wanted;

// The gun the player holds and what they last asked of it.
struct Lead {
    const Weapon* weapon = nullptr;
    int index = -1;
    int asked = -1;
    std::string row;
};
Lead g_lead;

bool Shotgun(const Weapon* weapon) { return game::IsA(weapon, SDK::AShotgun::StaticClass()); }

int Types(const Weapon* weapon) { return std::clamp(weapon->AmmunitionTypes.Num(), 0, 16); }
int Magazines(const Weapon* weapon) { return std::clamp(weapon->Magazines.Num(), 0, 32); }

std::string Row(const Weapon* weapon, int type) {
    return type >= 0 && type < Types(weapon) ? weapon->AmmunitionTypes[type].ToString() : std::string();
}

// The type of the magazine in the gun, or of the last shell put into a shotgun; -1 when unknown.
int Loaded(const Weapon* weapon) {
    int type = -1;
    if (Shotgun(weapon)) {
        const auto* shotgun = static_cast<const SDK::AShotgun*>(weapon);
        const int shells = std::clamp(shotgun->Shells.Num(), 0, 64);
        type = neoai::ammo::LastLoaded(shells ? &shotgun->Shells[0] : nullptr, shells);
        if (type < 0) {  // empty: what it fired last
            for (int i = 0; i < Types(weapon) && type < 0; ++i) {
                if (std::memcmp(&weapon->AmmunitionTypes[i], reinterpret_cast<const std::uint8_t*>(weapon) + kTypeName,
                                sizeof(SDK::FName)) == 0) {
                    type = i;
                }
            }
        }
    } else if (weapon->MagIndex >= 0 && weapon->MagIndex < Magazines(weapon)) {
        type = weapon->Magazines[weapon->MagIndex].AmmoType;
    }
    return type >= 0 && type < Types(weapon) ? type : -1;
}

// Whether a magazine or a slot of shells of this type, not the one in the gun, holds any.
bool Spare(const Weapon* weapon, int type) {
    const bool shotgun = Shotgun(weapon);
    for (int i = 0; i < Magazines(weapon); ++i) {
        const SDK::FMagazine& one = weapon->Magazines[i];
        if (one.Ammo > 0 && one.AmmoType == type && (shotgun || i != weapon->MagIndex)) return true;
    }
    return false;
}

const Wanted* WantedOf(const Weapon* weapon) {
    const auto found = g_wanted.find(weapon);
    return found != g_wanted.end() && found->second.index == weapon->Index ? &found->second : nullptr;
}

// Told to take another type than it holds, and there is some to put in.
bool Owed(const Weapon* weapon) {
    const Wanted* wanted = WantedOf(weapon);
    if (!wanted || Loaded(weapon) == wanted->type || !Spare(weapon, wanted->type)) return false;
    // A full shotgun takes no more: the next shell after a shot is the first of the new type, as
    // it is for the player.
    return !Shotgun(weapon) ||
           static_cast<const SDK::AShotgun*>(weapon)->Shells.Num() <
               static_cast<const SDK::AShotgun*>(weapon)->MaxShellsInWeapon;
}

template <class Each>
void EachGun(const Agent& agent, Each&& each) {
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return;
    const SDK::TArray<SDK::ABaseItem*>& items = inventory->InventoryItems;
    for (int i = 0; i < std::min(items.Num(), 32); ++i) {
        if (game::IsAlive(items[i]) && game::IsA(items[i], Weapon::StaticClass())) each(static_cast<Weapon*>(items[i]));
    }
}

std::vector<neoai::ammo::Carried> CarriedFor(const Weapon* weapon) {
    std::vector<neoai::ammo::Carried> types(Types(weapon));
    for (int i = 0; i < Types(weapon); ++i) types[i].row = Row(weapon, i);
    for (int i = 0; i < Magazines(weapon); ++i) {
        const SDK::FMagazine& one = weapon->Magazines[i];
        if (one.AmmoType < types.size()) types[one.AmmoType].rounds += one.Ammo;
    }
    return types;
}

// The player has changed to `row`: the officers follow, in every gun they carry the like of it
// for. The one in their hands is seen to first (Due), another when it is next in them.
void Follow(const Roster& roster, const std::string& row, double now) {
    for (Agent* officer : roster.All()) {
        if (!officer->ai || officer->role != neoai::Role::Swat || !officer->Active()) continue;
        const double share = static_cast<double>(officer->Seed() >> 11) * 0x1.0p-53;
        const double from = now + kSoonest + (kLatest - kSoonest) * share;
        EachGun(*officer, [&](Weapon* weapon) {
            const std::vector<neoai::ammo::Carried> types = CarriedFor(weapon);
            const int type = neoai::ammo::Answer(row, types);
            if (type < 0) {
                Log("ammo: %s has nothing like %s for %s", game::Name(officer->actor).c_str(), row.c_str(),
                    game::ClassName(weapon).c_str());
                return;
            }
            g_wanted[weapon] = {weapon->Index, type, from};
            Log("ammo: %s follows you to %s with %s (%d rounds; %s in it)", game::Name(officer->actor).c_str(),
                types[type].row.c_str(), game::ClassName(weapon).c_str(), types[type].rounds,
                LoadedRow(weapon).c_str());
        });
    }
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    auto* brain = agent.actor->Controller;
    return game::IsAlive(brain) && game::IsA(brain, SDK::ACyberneticController::StaticClass())
               ? static_cast<SDK::ACyberneticController*>(brain)
               : nullptr;
}

bool Reloads(const Agent& agent) {
    SDK::ACyberneticController* brain = BrainOf(agent);
    SDK::UBaseCombatActivity* combat = brain ? brain->CombatActivity : nullptr;
    return game::IsAlive(combat) && combat->ReloadSafelyActivity &&
           brain->CurrentActivity == combat->ReloadSafelyActivity;
}

// ---- Hooks --------------------------------------------------------------------------------

struct Look {
    void* activity;
};

bool ShouldChange(void* context) {
    const auto* look = static_cast<const Look*>(context);
    return director::AmmoDue(
        *reinterpret_cast<SDK::UObject**>(static_cast<std::uint8_t*>(look->activity) + kActivityCharacter));
}

std::uint64_t __fastcall SeeToGunDetour(void* activity) {
    Look look{activity};
    if (Guard(&ShouldChange, &look)) {
        static const auto start =
            reinterpret_cast<StartReloadFn>(reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + kStartReloadRva);
        start(activity, nullptr);  // through natives.cpp's hook, as the game's own reload
        return 0;
    }
    return g_seeToGun(activity);
}

// A gun as full as it gets passes for one a round short, for the length of a tick.
struct Full {
    void* activity;
    Weapon* weapon = nullptr;
    float most = 0;
};

bool RaiseMost(void* context) {
    auto* full = static_cast<Full*>(context);
    if (!Cfg().ammoTypes || !director::Changing()) return false;
    auto* who = *reinterpret_cast<SDK::AReadyOrNotCharacter**>(static_cast<std::uint8_t*>(full->activity) +
                                                               kActivityCharacter);
    if (!game::IsAlive(who)) return false;
    Weapon* weapon = who->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || Shotgun(weapon) || !Owed(weapon)) return false;
    const float rounds = weapon->Magazines[weapon->MagIndex].Ammo;  // Owed: there is one in it
    if (rounds < weapon->AmmoMax) return false;
    full->weapon = weapon;
    full->most = weapon->AmmoMax;
    weapon->AmmoMax = rounds + 1;
    return true;
}

void __fastcall ReloadTickDetour(void* activity, float seconds) {
    Full full{activity};
    Guard(&RaiseMost, &full);
    g_reloadTick(activity, seconds);
    if (full.weapon) full.weapon->AmmoMax = full.most;
}

}  // namespace

void InstallHooks() {
    // The reload has to end in a changed magazine before one is asked for.
    if (!Hook(kReloadTickRva, kReloadTickBytes, reinterpret_cast<void*>(&ReloadTickDetour),
              reinterpret_cast<void**>(&g_reloadTick), "an AI's reload")) {
        return;
    }
    Hook(kSeeToGunRva, kSeeToGunBytes, reinterpret_cast<void*>(&SeeToGunDetour), reinterpret_cast<void**>(&g_seeToGun),
         "an officer's seeing to their gun");
}

void Reset() {
    g_wanted.clear();
    g_lead = {};
}

void Frame(const Roster& roster, double now, bool changing) {
    if (!changing || !Cfg().ammoTypes) return Reset();
    const Agent* player = nullptr;
    for (const Agent* agent : roster.All()) {
        if (agent->role == neoai::Role::Player && !agent->ai && agent->Active()) {
            player = agent;
            break;
        }
    }
    const Weapon* weapon = player ? player->actor->GetEquippedWeapon() : nullptr;
    if (!game::IsAlive(weapon)) return;
    if (g_lead.weapon != weapon || g_lead.index != weapon->Index) {
        g_lead = {weapon, weapon->Index, weapon->DesiredAmmoType, LoadedRow(weapon)};
        return;
    }
    if (weapon->DesiredAmmoType == g_lead.asked) return;
    g_lead.asked = weapon->DesiredAmmoType;
    const std::string row = Row(weapon, g_lead.asked);
    // The game also asks for the type already in the gun, which changes nothing.
    if (row.empty() || neoai::names::Is(row, g_lead.row)) return;
    g_lead.row = row;
    Log("ammo: you change to %s", row.c_str());
    if (Cfg().followAmmo) Follow(roster, row, now);
}

bool Prefer(SDK::ABaseMagazineWeapon* weapon) {
    if (!Cfg().ammoTypes) return false;
    const Wanted* wanted = WantedOf(weapon);
    const int type = wanted ? wanted->type : Loaded(weapon);
    if (type >= 0 && type < Types(weapon) && weapon->DesiredAmmoType != type) weapon->DesiredAmmoType = type;
    return Owed(weapon);
}

bool Due(const Roster& roster, const Agent& officer, double now) {
    if (!Cfg().ammoTypes || officer.role != neoai::Role::Swat || !officer.ai || !officer.Active()) return false;
    const Weapon* weapon = officer.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || weapon->bReloading || !Owed(weapon)) return false;
    if (now < WantedOf(weapon)->from || now - officer.threatAt < kQuietSeconds) return false;
    // Not with their hands at a door, in the middle of a clear, or on somebody.
    SDK::ACyberneticController* brain = BrainOf(officer);
    if (!brain) return false;
    const SDK::UBaseActivity* at = brain->CurrentActivity;
    if (game::IsAlive(at) && (game::IsA(at, SDK::UDoorInteractionActivity::StaticClass()) ||
                              game::IsA(at, SDK::UBreachAndClearActivity::StaticClass()) ||
                              game::IsA(at, SDK::UArrestTargetActivity::StaticClass()))) {
        return false;
    }
    // Half of those standing keep their guns up.
    int standing = 0, reloading = 0;
    for (const Agent* agent : roster.All()) {
        if (!agent->ai || agent->role != neoai::Role::Swat || !agent->Active()) continue;
        ++standing;
        if (agent != &officer && Reloads(*agent)) ++reloading;
    }
    return !Reloads(officer) && reloading < std::max(1, standing / 2);
}

std::string LoadedRow(const SDK::ABaseMagazineWeapon* weapon) { return Row(weapon, Loaded(weapon)); }

std::vector<std::string> Describe(const Agent& agent) {
    std::vector<std::string> out;
    const Weapon* held = agent.actor->GetEquippedWeapon();
    EachGun(agent, [&](Weapon* weapon) {
        const Wanted* wanted = WantedOf(weapon);
        std::string magazines, types;
        for (int i = 0; i < Magazines(weapon); ++i) {
            magazines += (i ? "," : "") + std::to_string(weapon->Magazines[i].AmmoType) + ":" +
                         std::to_string(weapon->Magazines[i].Ammo);
        }
        for (int i = 0; i < Types(weapon); ++i) types += (i ? "," : "") + Row(weapon, i);
        SDK::FName firing;
        std::memcpy(&firing, reinterpret_cast<const std::uint8_t*>(weapon) + kTypeName, sizeof firing);
        char line[512];
        snprintf(line, sizeof line,
                 "gun=%s held=%d shotgun=%d loaded=%s firing=%s asks=%d wanted=%s owed=%d current=%d most=%.0f "
                 "magazines=%s types=%s",
                 game::ClassName(weapon).c_str(), held == weapon ? 1 : 0, Shotgun(weapon) ? 1 : 0,
                 LoadedRow(weapon).empty() ? "none" : LoadedRow(weapon).c_str(), firing.ToString().c_str(),
                 weapon->DesiredAmmoType, wanted ? Row(weapon, wanted->type).c_str() : "none", Owed(weapon) ? 1 : 0,
                 weapon->MagIndex, weapon->AmmoMax, magazines.empty() ? "none" : magazines.c_str(),
                 types.empty() ? "none" : types.c_str());
        out.push_back(line);
    });
    return out;
}

bool PlayerSwitch(SDK::APlayerCharacter* player, const std::string& row) {
    using PicksFn = void(__fastcall*)(SDK::APlayerCharacter*, std::uint64_t);
    static const auto picks = reinterpret_cast<PicksFn>(Code(kPlayerPicksRva, kPlayerPicksBytes, "the player's change of type"));
    Weapon* weapon = player->GetEquippedWeapon();
    if (!picks || !game::IsAlive(weapon)) return false;
    for (int i = 0; i < Types(weapon); ++i) {
        if (!neoai::names::Is(Row(weapon, i), row)) continue;
        struct Pick {
            SDK::APlayerCharacter* player;
            std::uint64_t name;
        } pick{player, 0};
        static_assert(sizeof(SDK::FName) == sizeof pick.name);
        std::memcpy(&pick.name, &weapon->AmmunitionTypes[i], sizeof pick.name);
        AsTheGame([](void* context) {
            const auto* p = static_cast<Pick*>(context);
            picks(p->player, p->name);
        }, &pick);
        return true;
    }
    return false;
}

}  // namespace mod::ammotypes
