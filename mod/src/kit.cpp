#include "kit.h"

#include <algorithm>
#include <cstdint>

#include <neoai/core.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "weapons.h"

namespace mod::kit {
namespace {

constexpr std::uint64_t kRoll = 0x6772656e616465;  // a draw of its own, apart from every other
constexpr std::uint64_t kLauncherRoll = 0x6c61756e636865;

int g_launchers = 0;  // given out this mission

// True when this draw of theirs comes up.
bool Drawn(const Agent& agent, std::uint64_t which, float chance) {
    return static_cast<double>(neoai::MixSeed(agent.id, which) >> 11) * 0x1.0p-53 < chance;
}

// Whether every one the spawn point might have sent out is on the list.
bool AllListed(const std::vector<std::string>& list, const std::vector<std::string>& rows) {
    return !rows.empty() && std::all_of(rows.begin(), rows.end(), [&](const std::string& row) {
        return std::any_of(list.begin(), list.end(),
                           [&](const std::string& entry) { return _stricmp(entry.c_str(), row.c_str()) == 0; });
    });
}

// Anything they could throw already, spent or not.
bool HasGrenade(const SDK::UInventoryComponent* inventory) {
    const SDK::TArray<SDK::ABaseItem*>& items = inventory->InventoryItems;
    for (int i = 0; i < std::min(items.Num(), 32); ++i) {
        if (game::IsAlive(items[i]) && game::IsA(items[i], SDK::ABaseGrenade::StaticClass())) return true;
    }
    return false;
}

// A launcher for one of the soldiers, in place of their long gun unless KeepLongGun, and a
// pistol to fall back on whatever happens.
bool GiveLauncher(SDK::UWorld* world, Agent& agent, SDK::UInventoryComponent* inventory, const std::string& row) {
    const Config& cfg = Cfg();
    SDK::ABaseItem* pistol = nullptr;
    std::vector<SDK::ABaseItem*> longGuns;
    const SDK::TArray<SDK::ABaseItem*>& items = inventory->InventoryItems;
    for (int i = 0; i < std::min(items.Num(), 32); ++i) {
        SDK::ABaseItem* item = items[i];
        if (!game::IsAlive(item) || !game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) continue;
        if (game::IsA(item, SDK::AGrenadeLauncher::StaticClass())) return false;  // has one already
        const WeaponKind kind = weapons::KindOf(static_cast<const SDK::ABaseMagazineWeapon*>(item));
        if (kind == WeaponKind::Pistol) pistol = item;
        else if (kind != WeaponKind::LessLethal) longGuns.push_back(item);
    }

    std::string why;
    auto spawn = [&](const std::string& name) -> SDK::ABaseItem* {
        SDK::AActor* actor = SpawnItem(world, agent.actor, "revised", name, why);
        if (!actor || !game::IsA(actor, SDK::ABaseMagazineWeapon::StaticClass())) {
            Log("launchers: cannot give %s: %s", name.c_str(), actor ? "not a weapon" : why.c_str());
            return nullptr;
        }
        auto* item = static_cast<SDK::ABaseItem*>(actor);
        inventory->AddInventoryItem(item);
        Refill(static_cast<SDK::ABaseMagazineWeapon*>(actor));
        return item;
    };

    // The pistol first: without one they keep what they have.
    if (!pistol) pistol = spawn(cfg.sidearmItem);
    if (!pistol) return false;
    SDK::ABaseItem* launcher = spawn(cfg.launcherItem);
    if (!launcher) return false;

    int removed = 0;
    if (!cfg.launcherKeepsLongGun && !longGuns.empty()) {
        // Never take the gun out of their hands unless the pistol has gone into them.
        if (inventory->PutItemInHands(pistol, true, true, false)) {
            for (SDK::ABaseItem* gun : longGuns) removed += inventory->DestroyInventoryItem(gun) ? 1 : 0;
        }
    }
    Log("launchers: %s (%s) carries %s with %s to fall back on, long guns taken %d of %zu",
        game::Name(agent.actor).c_str(), row.c_str(), game::ClassName(launcher).c_str(),
        game::ClassName(pistol).c_str(), removed, longGuns.size());
    return true;
}

}  // namespace

// A thrown one's actor goes along with it when you or a suspect throw it, but an officer's flies as an
// object of its own (49A9350) and leaves the actor at the map's origin (498AEE0 has it go off).
neoai::Vec3 PlaceOf(const SDK::AActor* grenade) {
    if (game::IsA(grenade, SDK::ABaseGrenade::StaticClass())) {
        const auto* thrown = static_cast<const SDK::ABaseGrenade*>(grenade);
        if (const auto* mesh = thrown->ItemMesh; game::IsAlive(mesh)) return game::ToCore(mesh->K2_GetComponentLocation());
        if (game::IsAlive(thrown->Thrown)) return game::Location(thrown->Thrown);
    } else if (game::IsA(grenade, SDK::ABulletProjectile::StaticClass())) {
        const auto* round = static_cast<const SDK::ABulletProjectile*>(grenade);
        if (const auto* mesh = round->BulletMesh; game::IsAlive(mesh)) return game::ToCore(mesh->K2_GetComponentLocation());
    }
    return game::Location(grenade);
}

int Refill(SDK::ABaseMagazineWeapon* weapon) {
    int magazines = 0;
    const int count = std::clamp(weapon->Magazines.Num(), 0, 32);
    for (int i = 0; i < count; ++i) {
        weapon->Magazines[i].Ammo = static_cast<std::uint16_t>(std::max(weapon->AmmoMax, 1.0f));
        ++magazines;
    }
    return magazines;
}

void Reset() { g_launchers = 0; }

SDK::AActor* SpawnItem(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                       const std::string& name, std::string& why) {
    const std::wstring asset(name.begin(), name.end());
    const std::wstring path = L"/Game/Blueprints/Items/" +
                              std::wstring(folder == "suspect"    ? L"WeaponsSuspect/"
                                           : folder == "facewear" ? L"ArmorRevised/Facewear/"
                                           : folder == "equip"    ? L"Pickups/EquipOnly/"  // shields
                                                               : L"WeaponsRevised/") +
                              asset + L"." + asset + L"_C";
    const SDK::FSoftClassPath soft = SDK::UKismetSystemLibrary::MakeSoftClassPath(SDK::FString(path.c_str()));
    const auto reference = SDK::UKismetSystemLibrary::Conv_SoftClassPathToSoftClassRef(soft);
    SDK::UClass* type = SDK::UKismetSystemLibrary::LoadClassAsset_Blocking(reference);
    if (!type) {
        why = "no such item class";
        return nullptr;
    }
    SDK::FTransform transform{};
    const SDK::FVector at = who->K2_GetActorLocation();
    transform.Rotation.W = 1;
    transform.Translation = at;
    transform.Scale3D.X = transform.Scale3D.Y = transform.Scale3D.Z = 1;
    SDK::AActor* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
        world, type, transform, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, who,
        SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (actor) actor = SDK::UGameplayStatics::FinishSpawningActor(actor, transform, SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (!game::IsA(actor, SDK::ABaseItem::StaticClass())) {
        why = "spawn failed";
        return nullptr;
    }
    actor->SetOwner(who);
    return actor;
}

std::vector<std::string> RosterRows(const Agent& agent) {
    std::vector<std::string> rows;
    if (!agent.ai) return rows;
    const SDK::AAISpawn* spawner = static_cast<const SDK::ACyberneticCharacter*>(agent.actor)->SpawnedFromSpawner;
    if (!game::IsAlive(spawner)) return rows;
    for (int i = 0; i < std::min(spawner->SpawnArray.Num(), 16); ++i) {
        const SDK::FName row = spawner->SpawnArray[i].SpawnedAI.RowName;
        if (!row.IsNone()) rows.push_back(row.ToString());
    }
    return rows;
}

void Issue(SDK::UWorld* world, Agent& agent) {
    if (agent.issued || !agent.ai || agent.role != neoai::Role::Suspect || agent.down || agent.compliant) return;
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory) || !game::IsAlive(agent.actor->GetEquippedWeapon())) return;  // not kitted out yet
    agent.issued = true;

    const Config& cfg = Cfg();
    // A spawn point that might have sent out someone not on a list arms nobody from it.
    const std::vector<std::string> rows = RosterRows(agent);
    if (g_launchers < cfg.launcherMax && AllListed(cfg.launcherRows, rows) &&
        Drawn(agent, kLauncherRoll, cfg.launcherChance) && GiveLauncher(world, agent, inventory, rows.front())) {
        ++g_launchers;
        return;  // one or the other
    }
    if (!AllListed(cfg.grenadeRows, rows) || !Drawn(agent, kRoll, cfg.grenadeChance) || HasGrenade(inventory)) return;

    std::string why;
    SDK::AActor* item = SpawnItem(world, agent.actor, "revised", cfg.grenadeItem, why);
    if (!item) {
        Log("grenades: cannot give %s: %s", cfg.grenadeItem.c_str(), why.c_str());
        return;
    }
    inventory->AddInventoryItem(static_cast<SDK::ABaseItem*>(item));
    Log("grenades: %s (%s) carries %s", game::Name(agent.actor).c_str(), rows.front().c_str(), cfg.grenadeItem.c_str());
}

}  // namespace mod::kit
