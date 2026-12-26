// The game decides dead, incapacitated or fighting from health alone: at or under half of
// full a suspect or civilian is incapacitated, at none they are dead, wherever and with what
// they were hit. A round's damage is worked out in AReadyOrNotCharacter::TakeDamage (armour,
// then the ammunition's multiplier for the part of the body) and taken off by
// DecreaseHealth. NeoAI notes what hit whom in the first and changes the amount in the
// second, so that armour, damage over range and everything else stay the game's.
#include "wounds.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>

#include <neoai/wounds.h>

#include "config.h"
#include "director.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "sdk.h"
#include "weapons.h"

namespace mod::wounds {
namespace {

using neoai::wounds::Area;
using neoai::wounds::Round;

// float AReadyOrNotCharacter::TakeDamage(float, const FDamageEvent&, AController*, AActor*)
constexpr std::uintptr_t kTakeDamageRva = 0x4EB8630;
constexpr const char* kTakeDamageBytes = "40 53 55 56 41 54 41 55 41 56 48 81 EC 38 01 00 00";
// void AReadyOrNotCharacter::DecreaseHealth(float)
constexpr std::uintptr_t kDecreaseRva = 0x4E86DD0;
constexpr const char* kDecreaseBytes =
    "40 53 48 83 EC 40 48 83 B9 ?? ?? ?? ?? 00 48 8B D9 0F 29 74 24 30 0F 28 F1 0F 84";
// static void AScoringManager::GetSuspectCount(reported, arrested, killed, total) and
// GetCivilianCount(reported, injured, killed, arrested, total): somebody incapacitated counts
// as killed in both, restrained or not.
constexpr std::uintptr_t kSuspectsRva = 0x4DC2C50;
constexpr const char* kSuspectsBytes = "4C 8B DC 55 49 8D 6B A1 48 81 EC F0 00 00 00 48 8B 05";
constexpr std::uintptr_t kCiviliansRva = 0x4DB9FB0;
constexpr const char* kCiviliansBytes = "4C 8B DC 55 49 8D 6B A9 48 81 EC F0 00 00 00 48 8B 05";

constexpr std::ptrdiff_t kBoneOffset = 0x108;     // of a point damage event
// Of a weapon: its ammunition's row name (SetAmmoType writes it). None: no multipliers.
constexpr std::ptrdiff_t kAmmoRowOffset = 0xE68;
constexpr int kPointDamage = 1;                     // FPointDamageEvent::ClassID

using TakeDamageFn = float(__fastcall*)(SDK::AReadyOrNotCharacter*, float, const void*, SDK::AController*,
                                        SDK::AActor*);
using DecreaseFn = void(__fastcall*)(SDK::AReadyOrNotCharacter*, float);
using SuspectsFn = void(__fastcall*)(std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*);
using CiviliansFn = void(__fastcall*)(std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*);
TakeDamageFn g_takeDamage = nullptr;
DecreaseFn g_decrease = nullptr;
SuspectsFn g_suspects = nullptr;
CiviliansFn g_civilians = nullptr;
bool g_hooked = false;
int g_logged = 0;

// The blow TakeDamage is in the middle of. Game thread.
struct Pending {
    SDK::AReadyOrNotCharacter* victim = nullptr;
    const std::uint8_t* event = nullptr;
    SDK::AActor* causer = nullptr;
};
thread_local Pending g_pending;

struct Blow {
    SDK::AReadyOrNotCharacter* victim = nullptr;
    const std::uint8_t* event = nullptr;
    SDK::AActor* causer = nullptr;
    float damage = 0, applied = 0, health = 0, full = 0, games = 1;
    int status = 0;
    Area area = Area::Other;
    Round round = Round::Other;
    SDK::FName bone{};
    std::string row;
};

struct Credit {
    SDK::AReadyOrNotCharacter* actor = nullptr;
    bool suspect = false;
};
std::unordered_map<int, double> g_downAt;    // object index: when they went down
std::unordered_map<int, int> g_seenStatus;   // object index: for the log of what no round did
std::unordered_map<int, Credit> g_credited;  // object index: whose arrest NeoAI gave

const char* AreaName(Area area) {
    constexpr const char* kNames[] = {"other", "head", "torso", "arm", "leg", "hand", "foot"};
    return kNames[static_cast<int>(area)];
}

int StatusOf(const SDK::UCharacterHealthComponent* health) { return static_cast<int>(health->HealthStatus); }
constexpr int kIncapacitated = static_cast<int>(SDK::EPlayerHealthStatus::HS_Incapacitated);
constexpr int kDead = static_cast<int>(SDK::EPlayerHealthStatus::HS_Dead);

bool Holds(const SDK::TArray<SDK::FName>& bones, const SDK::FName& bone) {
    for (int i = 0; i < bones.Num(); ++i) {
        if (bones[i] == bone) return true;
    }
    return false;
}

// Which part was hit, and what the game multiplied the round by for it: by every list the
// bone is on, as its body part function does.
void Classify(Blow& blow, const SDK::FAmmoTypeData* ammo) {
    const SDK::AReadyOrNotCharacter* who = blow.victim;
    const auto on = [&](const SDK::TArray<SDK::FName>& bones, Area area, float multiplier) {
        if (!Holds(bones, blow.bone)) return;
        blow.area = area;  // later lists are further out, and the head last of all
        if (ammo) blow.games *= multiplier;
    };
    const float upper = ammo ? ammo->UpperBodyDamageMultiplier : 1, lower = ammo ? ammo->LowerBodyDamageMultiplier : 1,
                arm = ammo ? ammo->ArmDamageMultiplier : 1, leg = ammo ? ammo->LegDamageMultiplier : 1,
                hand = ammo ? ammo->HandDamageMultiplier : 1, foot = ammo ? ammo->FootDamageMultiplier : 1,
                head = ammo ? ammo->HeadDamageMultiplier : 1;
    on(who->UpperBody, Area::Torso, upper);
    on(who->LowerBody, Area::Torso, lower);
    on(who->L_Arm, Area::Arm, arm);
    on(who->R_Arm, Area::Arm, arm);
    on(who->L_Leg, Area::Leg, leg);
    on(who->R_Leg, Area::Leg, leg);
    on(who->L_Hand, Area::Hand, hand);
    on(who->R_Hand, Area::Hand, hand);
    on(who->L_Foot, Area::Foot, foot);
    on(who->R_Foot, Area::Foot, foot);
    on(who->HeadBones, Area::Head, head);
}

bool Weigh(void* context) {
    Blow& blow = *static_cast<Blow*>(context);
    SDK::AReadyOrNotCharacter* victim = blow.victim;
    SDK::UCharacterHealthComponent* health = victim->CharacterHealth;
    if (!game::IsAlive(health) || !blow.event) return false;
    using IsOfTypeFn = bool(__fastcall*)(const void*, int);
    const auto isOfType = reinterpret_cast<IsOfTypeFn>((*reinterpret_cast<void* const* const*>(blow.event))[2]);
    if (!isOfType(blow.event, kPointDamage)) return false;  // blasts and the like are the game's
    blow.bone = *reinterpret_cast<const SDK::FName*>(blow.event + kBoneOffset);

    SDK::ABaseMagazineWeapon* weapon = nullptr;
    if (game::IsAlive(blow.causer) && game::IsA(blow.causer, SDK::ABaseMagazineWeapon::StaticClass())) {
        weapon = static_cast<SDK::ABaseMagazineWeapon*>(blow.causer);
    }
    const SDK::FAmmoTypeData* ammo = nullptr;
    if (weapon) {
        const auto& row = *reinterpret_cast<const SDK::FName*>(reinterpret_cast<const std::uint8_t*>(weapon) +
                                                               kAmmoRowOffset);
        if (!row.IsNone()) {
            ammo = &weapon->CurrentAmmoType;
            blow.row = row.ToString();
            blow.round = neoai::wounds::RoundOfRow(blow.row.c_str());
        }
    }
    Classify(blow, ammo);
    blow.health = health->Resource;
    blow.full = health->MaxResource;
    blow.status = StatusOf(health);
    blow.applied = blow.damage;
    if (!director::Changing() || !weapon) return true;

    const Config& cfg = Cfg();
    if (cfg.battleRifleLimbs && ammo && weapons::KindOf(weapon) == WeaponKind::BattleRifle) {
        blow.applied = neoai::wounds::BattleRifleDamage(cfg.limbs, blow.area, blow.games, blow.applied);
    }
    // Only for those the game can leave incapacitated; the player has rules of their own.
    if (cfg.wounds && health->bEnableIncapacitation && health->IncapacitationHealthMultiplier > 0 &&
        !game::IsA(victim, SDK::APlayerCharacter::StaticClass())) {
        neoai::wounds::Hit hit;
        hit.round = blow.round;
        hit.area = blow.area;
        hit.health = blow.health;
        hit.full = blow.full;
        hit.damage = blow.applied;
        hit.down = blow.status == kIncapacitated;
        if (const auto when = g_downAt.find(victim->Index); hit.down && when != g_downAt.end()) {
            hit.downFor = static_cast<float>(game::Time(game::World()) - when->second);
        }
        blow.applied = neoai::wounds::Damage(cfg.woundRules, hit);
    }
    return true;
}

bool Weighed(void* context) {
    const Blow& blow = *static_cast<const Blow*>(context);
    SDK::UCharacterHealthComponent* health = blow.victim->CharacterHealth;
    if (!game::IsAlive(health)) return false;
    const int now = StatusOf(health);
    if (now == kIncapacitated && blow.status != kIncapacitated) {
        g_downAt[blow.victim->Index] = game::Time(game::World());
    }
    if ((Cfg().trace || Cfg().stage) && g_logged < 1500) {
        ++g_logged;
        Log("wound: victim=%d weapon=%s row=%s bone=%s area=%s games=%.2f damage=%.1f applied=%.1f health=%.1f->%.1f "
            "of=%.0f status=%d->%d",
            blow.victim->Index, game::IsAlive(blow.causer) ? game::ClassName(blow.causer).c_str() : "-",
            blow.row.empty() ? "-" : blow.row.c_str(), blow.bone.ToString().c_str(), AreaName(blow.area), blow.games,
            blow.damage, blow.applied, blow.health, health->Resource, blow.full, blow.status, now);
    }
    return true;
}

float __fastcall TakeDamageDetour(SDK::AReadyOrNotCharacter* self, float damage, const void* event,
                                  SDK::AController* by, SDK::AActor* causer) {
    const Pending was = g_pending;
    g_pending = {self, static_cast<const std::uint8_t*>(event), causer};
    const float result = g_takeDamage(self, damage, event, by, causer);
    g_pending = was;
    return result;
}

void __fastcall DecreaseDetour(SDK::AReadyOrNotCharacter* self, float damage) {
    Blow blow;
    bool weighed = false;
    if (self && g_pending.victim == self) {
        blow.victim = self;
        blow.event = g_pending.event;
        blow.causer = g_pending.causer;
        blow.damage = damage;
        g_pending.victim = nullptr;  // once a blow
        weighed = Guard(&Weigh, &blow);
    }
    g_decrease(self, weighed ? blow.applied : damage);
    if (weighed) Guard(&Weighed, &blow);
}

// The game's counts with those whose arrest NeoAI credited moved from killed to arrested.
struct Counts {
    std::int32_t* killed;
    std::int32_t* arrested;
    bool suspects;
};

bool Recount(void* context) {
    const Counts& counts = *static_cast<const Counts*>(context);
    for (const auto& [index, credit] : g_credited) {
        if (credit.suspect != counts.suspects || !game::IsAlive(credit.actor, index)) continue;
        SDK::UCharacterHealthComponent* health = credit.actor->CharacterHealth;
        if (!game::IsAlive(health) || StatusOf(health) != kIncapacitated || *counts.killed <= 0) continue;
        --*counts.killed;
        ++*counts.arrested;
    }
    return true;
}

void __fastcall SuspectsDetour(std::int32_t* reported, std::int32_t* arrested, std::int32_t* killed,
                               std::int32_t* total) {
    g_suspects(reported, arrested, killed, total);
    Counts counts{killed, arrested, true};
    Guard(&Recount, &counts);
}

void __fastcall CiviliansDetour(std::int32_t* reported, std::int32_t* injured, std::int32_t* killed,
                                std::int32_t* arrested, std::int32_t* total) {
    g_civilians(reported, injured, killed, arrested, total);
    Counts counts{killed, arrested, false};
    Guard(&Recount, &counts);
}

// The "Arrest" score of one character: the game never gives it for a body it lifted off the
// floor, incapacitated ones included.
bool Score(SDK::AReadyOrNotCharacter* actor, bool give) {
    if (!game::IsA(actor, SDK::ACyberneticCharacter::StaticClass())) return false;
    SDK::UScoringComponent* component = static_cast<SDK::ACyberneticCharacter*>(actor)->ScoringComponent;
    SDK::AScoringManager* manager = SDK::AScoringManager::Get();
    if (!game::IsAlive(component) || !game::IsAlive(manager)) return false;
    static const SDK::FName table = game::MakeName(L"ScoringTable");
    const SDK::FText name = SDK::UKismetTextLibrary::TextFromStringTable(table, SDK::FString(L"Arrest"));
    auto& bonuses = component->ScoringData.Bonuses;
    for (int i = 0; i < bonuses.Num(); ++i) {
        if (!SDK::UKismetTextLibrary::EqualEqual_TextText(bonuses[i].ScoreName, name)) continue;
        if (static_cast<bool>(bonuses[i].bGiven) == give) return give;
        if (give) manager->GiveScore(component, bonuses[i].ScoreName, true, bonuses[i].ScoreName, 0.0f, 0);
        else manager->TakeScore(component, bonuses[i].ScoreName, bonuses[i].ScoreName, false, false);
        return true;
    }
    return false;
}

}  // namespace

void Install() {
    const bool take = Hook(kTakeDamageRva, kTakeDamageBytes, reinterpret_cast<void*>(&TakeDamageDetour),
                           reinterpret_cast<void**>(&g_takeDamage), "TakeDamage");
    g_hooked = take && Hook(kDecreaseRva, kDecreaseBytes, reinterpret_cast<void*>(&DecreaseDetour),
                            reinterpret_cast<void**>(&g_decrease), "DecreaseHealth");
    if (!g_hooked) Log("Wounds stay as the game has them");
    Hook(kSuspectsRva, kSuspectsBytes, reinterpret_cast<void*>(&SuspectsDetour), reinterpret_cast<void**>(&g_suspects),
         "GetSuspectCount");
    Hook(kCiviliansRva, kCiviliansBytes, reinterpret_cast<void*>(&CiviliansDetour),
         reinterpret_cast<void**>(&g_civilians), "GetCivilianCount");
}

bool Hooked() { return g_hooked; }

void Tick(Roster& roster, double now) {
    const Config& cfg = Cfg();
    for (Agent* agent : roster.All()) {
        const bool suspect = agent->role == neoai::Role::Suspect;
        if (!suspect && agent->role != neoai::Role::Civilian) continue;
        SDK::AReadyOrNotCharacter* actor = agent->actor;
        if (!game::IsAlive(actor)) continue;
        SDK::UCharacterHealthComponent* health = actor->CharacterHealth;
        if (!game::IsAlive(health)) continue;
        const int status = StatusOf(health);
        const bool down = status == kIncapacitated;
        if (cfg.trace || cfg.stage) {
            const auto [seen, first] = g_seenStatus.try_emplace(actor->Index, status);
            if (!first && seen->second != status) {
                Log("wounds: %d status %d->%d health=%.1f", agent->index, seen->second, status, health->Resource);
                seen->second = status;
            }
        }
        if (down) g_downAt.try_emplace(actor->Index, now);
        const auto credited = g_credited.find(actor->Index);
        if (credited != g_credited.end()) {
            if (status != kDead) continue;
            Score(actor, false);  // killed after all
            g_credited.erase(credited);
        } else if (director::Changing() && cfg.incapArrest &&
                   neoai::wounds::CountsAsArrest(down, actor->bArrestComplete, cfg.incapArrestNeedsCuffs)) {
            if (Score(actor, true)) {
                g_credited[actor->Index] = {actor, suspect};
                Log("wounds: %s %d, incapacitated%s, counts as arrested", suspect ? "suspect" : "civilian",
                    agent->index, actor->bArrestComplete ? " and restrained" : "");
            }
        }
    }
}

void Reset() {
    g_downAt.clear();
    g_credited.clear();
    g_seenStatus.clear();
    g_logged = 0;
}

}  // namespace mod::wounds
