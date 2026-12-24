#include "kit.h"

#include <algorithm>
#include <cstdint>

#include <neoai/core.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::kit {
namespace {

constexpr std::uint64_t kRoll = 0x6772656e616465;  // a draw of its own, apart from every other

bool Listed(const std::vector<std::string>& list, const std::string& name) {
    return std::any_of(list.begin(), list.end(),
                       [&](const std::string& entry) { return _stricmp(entry.c_str(), name.c_str()) == 0; });
}

// Anything they could throw already, spent or not.
bool HasGrenade(const SDK::UInventoryComponent* inventory) {
    const SDK::TArray<SDK::ABaseItem*>& items = inventory->InventoryItems;
    for (int i = 0; i < std::min(items.Num(), 32); ++i) {
        if (game::IsAlive(items[i]) && game::IsA(items[i], SDK::ABaseGrenade::StaticClass())) return true;
    }
    return false;
}

}  // namespace

SDK::AActor* SpawnItem(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                       const std::string& name, std::string& why) {
    const std::wstring asset(name.begin(), name.end());
    const std::wstring path = L"/Game/Blueprints/Items/" +
                              std::wstring(folder == "suspect" ? L"WeaponsSuspect/" : L"WeaponsRevised/") + asset +
                              L"." + asset + L"_C";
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
    const std::vector<std::string> rows = RosterRows(agent);
    // A spawn point that might have sent out someone not on the list arms nobody.
    if (rows.empty() || !std::all_of(rows.begin(), rows.end(),
                                     [&](const std::string& row) { return Listed(cfg.grenadeRows, row); })) {
        return;
    }
    const double roll = static_cast<double>(neoai::MixSeed(agent.id, kRoll) >> 11) * 0x1.0p-53;
    if (roll >= cfg.grenadeChance || HasGrenade(inventory)) return;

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
