// The game decides dead, incapacitated or fighting from health alone: at or under half of
// full whoever can be is incapacitated, at none they are dead, wherever and with what
// they were hit. A round's damage is worked out in AReadyOrNotCharacter::TakeDamage (armour,
// then the ammunition's multiplier for the part of the body) and taken off by
// DecreaseHealth. NeoAI notes what hit whom in the first and changes the amount in the
// second, so that armour, damage over range and everything else stay the game's. Apart from
// health, a round can open an artery, which kills some seconds later whatever the health.
#include "wounds.h"

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>

#include <neoai/wounds.h>

#include "charge.h"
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

// FScoreBonus* AScoringManager::(UScoringComponent*, const FText&), by what it does: the entry
// the manager counts for one score of one character, unlike the component's own.
constexpr std::uintptr_t kEntryRva = 0x4DB9D70;
constexpr const char* kEntryBytes = "41 54 41 56 48 83 EC 38 4D 8B F0 4C 8B E2 48 85 D2";

// void AReadyOrNotCharacter::OpenArtery(const FHitResult&, AActor* causer), by what it does (no
// symbol): when the ammunition's ArteryHitChance comes up and the round struck near one of the
// arteries in the character's UBloodData, they die that artery's DeathTime later.
constexpr std::uintptr_t kArteryRva = 0x4E7F560;
constexpr const char* kArteryBytes = "40 55 53 57 41 56 48 8D AC 24 38 FE FF FF 48 81 EC C8 02 00 00";
// Of a character: the timer that is to do it, zero when there is none.
constexpr std::ptrdiff_t kBleedTimerOffset = 0x17E0;

constexpr std::ptrdiff_t kBoneOffset = 0x108;     // of a point damage event
// Of a weapon: its ammunition's row name (SetAmmoType writes it). None: no multipliers.
constexpr std::ptrdiff_t kAmmoRowOffset = 0xE68;
constexpr int kPointDamage = 1;                     // FPointDamageEvent::ClassID

using TakeDamageFn = float(__fastcall*)(SDK::AReadyOrNotCharacter*, float, const void*, SDK::AController*,
                                        SDK::AActor*);
using DecreaseFn = void(__fastcall*)(SDK::AReadyOrNotCharacter*, float);
using EntryFn = SDK::FScoreBonus*(__fastcall*)(SDK::AScoringManager*, SDK::UScoringComponent*, const SDK::FText*);
using ArteryFn = void(__fastcall*)(SDK::AReadyOrNotCharacter*, const void*, SDK::AActor*);
using SuspectsFn = void(__fastcall*)(std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*);
using CiviliansFn = void(__fastcall*)(std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*, std::int32_t*);
TakeDamageFn g_takeDamage = nullptr;
DecreaseFn g_decrease = nullptr;
EntryFn g_entry = nullptr;
ArteryFn g_artery = nullptr;
bool g_arteriesLogged = false;
SuspectsFn g_suspects = nullptr;
CiviliansFn g_civilians = nullptr;
bool g_hooked = false;
int g_logged = 0;

// The blow TakeDamage is in the middle of. Game thread.
struct Pending {
    SDK::AReadyOrNotCharacter* victim = nullptr;
    const std::uint8_t* event = nullptr;
    SDK::AActor* causer = nullptr;
    bool weighed = false;  // the health has been taken off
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
    int rounds = 0, limbRounds = 0;  // of a round that counts towards the kill
    float roll = -1;
};

struct Credit {
    SDK::AReadyOrNotCharacter* actor = nullptr;
    bool suspect = false;
};
// The armour-piercing and hollow point rounds somebody has taken, and the one that last struck them.
struct Struck {
    int rounds = 0, limbRounds = 0;
    const SDK::AActor* weapon = nullptr;
    std::uint32_t shot = 0;
    bool limbFirst = false;
    float roll = 1, dealt = 0, taken = 0;  // of that round: see neoai::wounds::Hit
};
// The last trigger pull of a weapon.
struct Shots {
    std::uint32_t shot = 0;
    double when = 0;
};
// A round is hitscan: what it does comes at once. Damage a weapon does later than this is a
// blow with the weapon itself, not a round.
constexpr double kShotSeconds = 0.25;
std::unordered_map<int, Struck> g_struck;    // object index of whoever was struck
std::unordered_map<int, Shots> g_shots;      // object index of the weapon
std::uint32_t g_shot = 0;
std::mt19937 g_random{std::random_device{}()};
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

// Which part was hit, and what the game multiplied the round by for it: the first list the
// bone is on decides, in the order its body part function looks.
void Classify(Blow& blow, const SDK::FAmmoTypeData* ammo) {
    const SDK::AReadyOrNotCharacter* who = blow.victim;
    const float upper = ammo ? ammo->UpperBodyDamageMultiplier : 1, lower = ammo ? ammo->LowerBodyDamageMultiplier : 1,
                arm = ammo ? ammo->ArmDamageMultiplier : 1, leg = ammo ? ammo->LegDamageMultiplier : 1,
                hand = ammo ? ammo->HandDamageMultiplier : 1, foot = ammo ? ammo->FootDamageMultiplier : 1,
                head = ammo ? ammo->HeadDamageMultiplier : 1;
    const struct {
        const SDK::TArray<SDK::FName>& bones;
        Area area;
        float multiplier;
    } lists[] = {{who->HeadBones, Area::Head, head}, {who->UpperBody, Area::Torso, upper},
                 {who->LowerBody, Area::Torso, lower}, {who->L_Foot, Area::Foot, foot},
                 {who->R_Foot, Area::Foot, foot},      {who->R_Leg, Area::Leg, leg},
                 {who->L_Leg, Area::Leg, leg},         {who->L_Arm, Area::Arm, arm},
                 {who->L_Hand, Area::Hand, hand},      {who->R_Arm, Area::Arm, arm},
                 {who->R_Hand, Area::Hand, hand}};
    for (const auto& list : lists) {
        if (!Holds(list.bones, blow.bone)) continue;
        blow.area = list.area;
        if (ammo) blow.games = list.multiplier;
        return;
    }
}

float Roll() { return std::uniform_real_distribution<float>(0, 1)(g_random); }

// The outcome rules are for everybody: suspects, civilians, officers and the player, who all
// take their damage through the same two functions.
bool Person(const SDK::AReadyOrNotCharacter* who) {
    return game::IsA(who, SDK::ACyberneticCharacter::StaticClass()) ||
           game::IsA(who, SDK::APlayerCharacter::StaticClass());
}

// Those of them the game can leave incapacitated.
bool Ruled(SDK::AReadyOrNotCharacter* who) {
    SDK::UCharacterHealthComponent* health = who->CharacterHealth;
    return game::IsAlive(health) && health->bEnableIncapacitation && health->IncapacitationHealthMultiplier > 0 &&
           Person(who);
}

// The weapon that did it and the ammunition in it; nothing when the game applies none.
struct Shot {
    SDK::ABaseMagazineWeapon* weapon = nullptr;
    const SDK::FAmmoTypeData* ammo = nullptr;
    std::string row;
    Round round = Round::Other;
};

Shot ShotBy(SDK::AActor* causer) {
    Shot shot;
    if (!game::IsAlive(causer) || !game::IsA(causer, SDK::ABaseMagazineWeapon::StaticClass())) return shot;
    shot.weapon = static_cast<SDK::ABaseMagazineWeapon*>(causer);
    const auto& row =
        *reinterpret_cast<const SDK::FName*>(reinterpret_cast<const std::uint8_t*>(shot.weapon) + kAmmoRowOffset);
    if (!row.IsNone()) {
        shot.ammo = &shot.weapon->CurrentAmmoType;
        shot.row = row.ToString();
        shot.round = neoai::wounds::RoundOfRow(shot.row.c_str());
    }
    return shot;
}

// The counted round this hit is part of, counted against whoever took it: a new one,
// or another part of them struck by one already counted (`later`). Nothing when it is no
// round just fired or armour stopped it.
Struck* Strike(const Blow& blow, bool& later) {
    if (neoai::wounds::Stopped(blow.damage, blow.games)) return nullptr;
    const auto fired = g_shots.find(blow.causer->Index);
    if (fired == g_shots.end() || game::Time(game::World()) - fired->second.when > kShotSeconds) return nullptr;
    Struck& struck = g_struck[blow.victim->Index];
    later = struck.weapon == blow.causer && struck.shot == fired->second.shot;
    if (!later) {
        struck.weapon = blow.causer;
        struck.shot = fired->second.shot;
        struck.limbFirst = neoai::wounds::IsLimb(blow.area);
        ++struck.rounds;
        if (struck.limbFirst) ++struck.limbRounds;
        struck.roll = Roll();
        struck.dealt = struck.taken = 0;
    }
    return &struck;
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

    const Shot shot = ShotBy(blow.causer);
    SDK::ABaseMagazineWeapon* weapon = shot.weapon;
    const SDK::FAmmoTypeData* ammo = shot.ammo;
    blow.row = shot.row;
    blow.round = shot.round;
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
    const bool ruled = cfg.wounds && Ruled(victim);
    if (ruled || (cfg.wounds && blow.round != Round::Other && Person(victim))) {
        neoai::wounds::Hit hit;
        hit.round = blow.round;
        hit.area = blow.area;
        hit.health = blow.health;
        hit.full = blow.full;
        hit.damage = blow.applied;
        hit.downShare = ruled ? 1.0f / health->IncapacitationHealthMultiplier : 0;
        Struck* struck = nullptr;
        hit.rounds = 0;
        if (blow.round != Round::Other) {
            struck = Strike(blow, hit.later);
            // An armour-piercing round that armour stopped is the game's; a stopped hollow
            // point is not counted, and otherwise weighed as any.
            if (!struck && blow.round == Round::ArmourPiercing) return true;
        }
        if (struck) {
            blow.rounds = hit.rounds = struck->rounds;
            blow.limbRounds = hit.limbRounds = struck->limbRounds;
            blow.roll = hit.roll = struck->roll;
            hit.limbFirst = struck->limbFirst;
            hit.dealt = struck->dealt;
            hit.taken = struck->taken;
        }
        blow.applied = neoai::wounds::Damage(cfg.woundRules, hit);
        if (struck) {
            struck->dealt += hit.damage;
            struck->taken += blow.applied;
        }
    }
    return true;
}

bool Weighed(void* context) {
    const Blow& blow = *static_cast<const Blow*>(context);
    SDK::UCharacterHealthComponent* health = blow.victim->CharacterHealth;
    if (!game::IsAlive(health)) return false;
    const int now = StatusOf(health);
    if ((Cfg().trace || Cfg().stage) && g_logged < 1500) {
        ++g_logged;
        Log("wound: victim=%d weapon=%s row=%s bone=%s area=%s games=%.2f damage=%.1f applied=%.1f health=%.1f->%.1f "
            "of=%.0f status=%d->%d ap=%d limb=%d roll=%.4f",
            blow.victim->Index, game::IsAlive(blow.causer) ? game::ClassName(blow.causer).c_str() : "-",
            blow.row.empty() ? "-" : blow.row.c_str(), blow.bone.ToString().c_str(), AreaName(blow.area), blow.games,
            blow.damage, blow.applied, blow.health, health->Resource, blow.full, blow.status, now, blow.rounds,
            blow.limbRounds, blow.roll);
    }
    return true;
}

float __fastcall TakeDamageDetour(SDK::AReadyOrNotCharacter* self, float damage, const void* event,
                                  SDK::AController* by, SDK::AActor* causer) {
    charge::Dealt(self, causer);
    const Pending was = g_pending;
    g_pending = {self, static_cast<const std::uint8_t*>(event), causer};
    const float result = g_takeDamage(self, damage, event, by, causer);
    g_pending = was;
    return result;
}

void __fastcall DecreaseDetour(SDK::AReadyOrNotCharacter* self, float damage) {
    Blow blow;
    bool weighed = false;
    if (self && g_pending.victim == self && !g_pending.weighed) {
        blow.victim = self;
        blow.event = g_pending.event;
        blow.causer = g_pending.causer;
        blow.damage = damage;
        g_pending.weighed = true;  // once a blow
        weighed = Guard(&Weigh, &blow);
    }
    g_decrease(self, weighed ? blow.applied : damage);
    if (weighed) Guard(&Weighed, &blow);
}

struct Artery {
    SDK::AReadyOrNotCharacter* victim;
    const SDK::FHitResult* hit;
    SDK::AActor* causer;
    bool open = true;
};

bool WeighArtery(void* context) {
    Artery& artery = *static_cast<Artery*>(context);
    const Config& cfg = Cfg();
    if (!director::Changing() || !cfg.wounds || !artery.hit || !game::IsAlive(artery.victim) || !Person(artery.victim)) {
        return false;
    }
    Blow blow;
    blow.victim = artery.victim;
    blow.bone = artery.hit->BoneName;
    Classify(blow, nullptr);
    artery.open = neoai::wounds::OpensArtery(cfg.woundRules, ShotBy(artery.causer).round, blow.area, Roll());
    return true;
}

// What the game has for this character's arteries, once, and what became of this round.
bool NoteArtery(void* context) {
    const Artery& artery = *static_cast<const Artery*>(context);
    if (!game::IsAlive(artery.victim)) return false;
    const SDK::UBloodData* blood = artery.victim->Blood;
    if (!g_arteriesLogged && game::IsAlive(blood)) {
        g_arteriesLogged = true;
        for (int i = 0; i < blood->Arteries.Num(); ++i) {
            const SDK::FArteryData& a = blood->Arteries[i];
            Log("wound: artery table bone=%s zone=%.1f offset=%.1f death=%.1f", a.BoneName.ToString().c_str(),
                a.ZoneSize, a.ZoneOffset, a.DeathTime);
        }
    }
    const Shot shot = ShotBy(artery.causer);
    const bool bleeding = *reinterpret_cast<const std::uint64_t*>(
                              reinterpret_cast<const std::uint8_t*>(artery.victim) + kBleedTimerOffset) != 0;
    Log("wound: artery victim=%d row=%s chance=%.2f spared=%d bleeding=%d", artery.victim->Index,
        shot.row.empty() ? "-" : shot.row.c_str(), shot.ammo ? shot.ammo->ArteryHitChance : -1.0f, !artery.open,
        bleeding);
    return true;
}

void __fastcall ArteryDetour(SDK::AReadyOrNotCharacter* self, const void* hit, SDK::AActor* causer) {
    Artery artery{self, static_cast<const SDK::FHitResult*>(hit), causer};
    if (self) Guard(&WeighArtery, &artery);
    if (artery.open) g_artery(self, hit, causer);
    if (self && (Cfg().trace || Cfg().stage) && g_logged < 1500) {
        ++g_logged;
        Guard(&NoteArtery, &artery);
    }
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

// The "Arrest" score of one character: the game does not give it when your zipcuffs go on a
// body on the floor, incapacitated ones included. (Giving it twice counts once, and the
// component's own bGiven stays unset either way.) Taken back on the manager's entry itself:
// the game's TakeScore leaves a score given unless it disables it too, which would take it
// out of what there is to score.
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
        if (give) {
            manager->GiveScore(component, bonuses[i].ScoreName, true, bonuses[i].ScoreName, 0.0f, 0);
            return true;
        }
        SDK::FScoreBonus* entry = g_entry ? g_entry(manager, component, &bonuses[i].ScoreName) : nullptr;
        if (entry) entry->bGiven = entry->bWasDisplayedOnHUD = false;
        return entry != nullptr;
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
    if (g_hooked) {
        Hook(kArteryRva, kArteryBytes, reinterpret_cast<void*>(&ArteryDetour), reinterpret_cast<void**>(&g_artery),
             "OpenArtery");
    }
    g_entry = reinterpret_cast<EntryFn>(Code(kEntryRva, kEntryBytes, "the manager's score entry"));
    Hook(kSuspectsRva, kSuspectsBytes, reinterpret_cast<void*>(&SuspectsDetour), reinterpret_cast<void**>(&g_suspects),
         "GetSuspectCount");
    Hook(kCiviliansRva, kCiviliansBytes, reinterpret_cast<void*>(&CiviliansDetour),
         reinterpret_cast<void**>(&g_civilians), "GetCivilianCount");
}

bool Hooked() { return g_hooked; }

float Deal(SDK::AReadyOrNotCharacter* who, float damage, const void* event, SDK::AController* by, SDK::AActor* causer) {
    return TakeDamageDetour(who, damage, event, by, causer);
}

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
        const auto credited = g_credited.find(actor->Index);
        if (credited != g_credited.end()) {
            if (status != kDead) continue;
            Score(actor, false);  // killed after all
            g_credited.erase(credited);
        } else if (director::Changing() && cfg.incapArrest &&
                   neoai::wounds::CountsAsArrest(down, actor->bArrestComplete, actor->bArrestedAsRagdoll,
                                                 cfg.incapArrestNeedsCuffs)) {
            if (Score(actor, true)) {
                g_credited[actor->Index] = {actor, suspect};
                Log("wounds: %s %d, incapacitated%s, counts as arrested", suspect ? "suspect" : "civilian",
                    agent->index, actor->bArrestComplete ? " and restrained" : "");
            }
        }
    }
}

void Fired(const SDK::AActor* weapon, double now) {
    if (weapon) g_shots[weapon->Index] = {++g_shot, now};
}

void Reset() {
    g_struck.clear();
    g_shots.clear();
    g_credited.clear();
    g_seenStatus.clear();
    g_logged = 0;
}

}  // namespace mod::wounds
