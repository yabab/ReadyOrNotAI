#include "activities.h"

#include <algorithm>
#include <map>
#include <string>

#include <neoai/names.h>

#include "agents.h"
#include "game.h"
#include "log.h"

namespace mod::activities {
namespace {

SDK::ACyberneticController* ControllerOf(const Agent& agent) {
    if (!agent.ai) return nullptr;
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

SDK::UBaseActivity* Create(SDK::UWorld* world, SDK::UClass* type, const wchar_t* doing) {
    // Each name made once: the engine keeps its own count of references.
    static std::map<const wchar_t*, SDK::FText> names;
    if (!type) return nullptr;
    auto name = names.find(doing);
    if (name == names.end()) {
        name = names.emplace(doing, SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(doing))).first;
    }
    SDK::UBaseActivity* activity = SDK::UActivityManager::CreateActivity(world, type, name->second, 0.0f);
    return game::IsAlive(activity) && activity->IsA(type) ? activity : nullptr;
}

Given Hand(const Agent& agent, SDK::UBaseActivity* activity) {
    Mend(agent);
    auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    if (!SDK::UActivityManager::GiveActivityTo(activity, character, true, false)) return {};
    return {activity, activity->Index};
}

void DoorFields(SDK::UDoorInteractionActivity* activity, const Agent& agent, SDK::ADoor* door,
                const neoai::Vec3& from) {
    activity->Door = door;
    activity->CommandLocation = game::ToGame(from);
    activity->OriginalLocation = game::ToGame(agent.location);
    // Stay where the job leaves them, and leave the door to the player as well.
    activity->bReturnToPositionAfterInteraction = false;
    activity->bDisablePlayerDoorInteraction = false;
}

}  // namespace

Given MoveTo(SDK::UWorld* world, const Agent& agent, const neoai::Vec3& point, const wchar_t* doing) {
    if (!ControllerOf(agent)) return {};
    SDK::UBaseActivity* activity = Create(world, SDK::UMoveToActivity::StaticClass(), doing);
    if (!activity) return {};
    SDK::FVector extent{};
    extent.X = 100, extent.Y = 100, extent.Z = 150;
    activity->SetLocation(game::ToGame(point), true, extent);
    return Hand(agent, activity);
}

Given Kick(SDK::UWorld* world, const Agent& agent, SDK::ADoor* door, const neoai::Vec3& from) {
    if (!ControllerOf(agent) || !game::IsAlive(door)) return {};
    SDK::UBaseActivity* activity = Create(world, SDK::UKickDoorActivity::StaticClass(), L"Kicking Door");
    if (!activity) return {};
    DoorFields(static_cast<SDK::UDoorInteractionActivity*>(activity), agent, door, from);
    return Hand(agent, activity);
}

SDK::UAnimMontage* KickMontage() {
    static constexpr const wchar_t* kPath =
        L"/ReadyOrNotDLC4/Animation/TP/WorldActions/Protest/montages/tp_protester_kick_01_Montage."
        L"tp_protester_kick_01_Montage";
    const auto soft = SDK::UKismetSystemLibrary::MakeSoftObjectPath(SDK::FString(kPath));
    SDK::UObject* asset = SDK::UKismetSystemLibrary::LoadAsset_Blocking(
        SDK::UKismetSystemLibrary::Conv_SoftObjPathToSoftObjRef(soft));
    return game::IsA(asset, SDK::UAnimMontage::StaticClass()) ? static_cast<SDK::UAnimMontage*>(asset) : nullptr;
}

Given ThrowThrough(SDK::UWorld* world, const Agent& agent, SDK::ADoor* door, const neoai::Vec3& from,
                   SDK::UClass* itemClass) {
    if (!ControllerOf(agent) || !game::IsAlive(door) || !itemClass) return {};
    SDK::UBaseActivity* activity = Create(world, SDK::UThrowGrenadeThroughDoorActivity::StaticClass(), L"Throwing Grenade");
    if (!activity) return {};
    auto* thrown = static_cast<SDK::UThrowGrenadeThroughDoorActivity*>(activity);
    DoorFields(thrown, agent, door, from);
    thrown->ThrowItemClass = itemClass;
    return Hand(agent, activity);
}

Given Breach(SDK::UWorld* world, const Agent& agent, SDK::UClass* type, SDK::ADoor* door, const neoai::Vec3& from,
             SDK::ABaseItem* item) {
    if (!ControllerOf(agent) || !game::IsAlive(door) || !game::IsAlive(item)) return {};
    SDK::UBaseActivity* activity = Create(world, type, L"Breaching Door");
    if (!activity || !game::IsA(activity, SDK::UDoorBreachActivity::StaticClass())) return {};
    auto* breach = static_cast<SDK::UDoorBreachActivity*>(activity);
    DoorFields(breach, agent, door, from);
    breach->BreachItem = item;
    return Hand(agent, activity);
}

Given Hide(SDK::UWorld* world, const Agent& agent, SDK::ACoverLandmark* spot) {
    if (!ControllerOf(agent) || !game::IsAlive(spot)) return {};
    SDK::UBaseActivity* activity = Create(world, SDK::UTakeCoverAtLandmarkActivity::StaticClass(), L"Hiding");
    if (!activity) return {};
    static_cast<SDK::UTakeCoverAtLandmarkActivity*>(activity)->CoverLandmark = spot;
    return Hand(agent, activity);
}

Given TakeHostage(SDK::UWorld* world, const Agent& agent, const Agent& civilian, float seconds) {
    if (!ControllerOf(agent) || !game::IsA(civilian.actor, SDK::ACyberneticCharacter::StaticClass())) return {};
    SDK::UBaseActivity* activity = Create(world, SDK::UTakeHostageActivity::StaticClass(), L"Taking Hostage");
    if (!activity) return {};
    auto* taking = static_cast<SDK::UTakeHostageActivity*>(activity);
    taking->Hostage = static_cast<SDK::ACyberneticCharacter*>(civilian.actor);
    taking->TimeToSurrenderHostage = seconds;
    Mend(agent);
    // As the game's own action does: in place of all else they had to do.
    if (!SDK::UActivityManager::GiveActivityTo(activity, static_cast<SDK::ACyberneticCharacter*>(agent.actor), true, true)) {
        return {};
    }
    return {activity, activity->Index};
}

bool TakingHostage(const Agent& agent) {
    const SDK::ACyberneticController* controller = ControllerOf(agent);
    const SDK::UBaseActivity* current = controller ? controller->CurrentActivity : nullptr;
    return game::IsAlive(current) && game::IsA(current, SDK::UTakeHostageActivity::StaticClass()) &&
           current->ActivityStatus != SDK::EActivityStatus::Complete;
}

void DropHostage(const Agent& agent) {
    if (!TakingHostage(agent) || static_cast<SDK::ACyberneticCharacter*>(agent.actor)->IsTakingHostage()) return;
    Mend(agent);
    SDK::ACyberneticController* controller = ControllerOf(agent);
    controller->FinishActivity(controller->CurrentActivity, false, true);
    controller->StopMovement();
}

bool EndHesitation(const Agent& agent) {
    SDK::ACyberneticController* controller = ControllerOf(agent);
    if (!controller) return false;
    // Each gives its reason while it runs, and takes it back when it ends.
    if (!game::IsA(agent.actor, SDK::ACyberneticCharacter::StaticClass())) return false;
    const auto* body = static_cast<const SDK::ACyberneticCharacter*>(agent.actor);
    const bool stands = body->ReasonsToStandStill.Num() > 0;
    const bool walks = body->ReasonsToWalk.Num() > 0;
    bool ended = false;
    for (int i = 0; (stands || walks) && i < std::min(controller->CustomActions.Num(), 64); ++i) {
        SDK::UAIAction* action = controller->CustomActions[i];
        if (!game::IsAlive(action)) continue;
        const std::string name = game::ClassName(action);
        if (!(stands && neoai::names::Has(name, "HesitateStationary")) &&
            !(walks && neoai::names::Has(name, "HesitateMove"))) {
            continue;
        }
        action->AbortAction();
        ended = true;
    }
    return ended;
}

void Mend(const Agent& agent) {
    SDK::ACyberneticController* controller = ControllerOf(agent);
    if (!controller) return;
    auto mend = [&agent](SDK::UBaseActivity* activity) {
        if (!game::IsAlive(activity) || !game::IsA(activity, SDK::URegroupActivity::StaticClass())) return;
        auto* regroup = static_cast<SDK::URegroupActivity*>(activity);
        if (game::IsAlive(regroup->Target)) return;
        regroup->Target = agent.actor;
        Log("%s: a regroup job with nobody to regroup on, pointed back at its owner", game::Name(agent.actor).c_str());
    };
    mend(controller->CurrentActivity);
    for (int i = 0; i < std::min(controller->ActivityQueue.Num(), 32); ++i) mend(controller->ActivityQueue[i]);
}

bool Ours(const Agent& agent, const Given& given) {
    if (!given.activity || !game::IsAlive(given.activity, given.index)) return false;
    const SDK::ACyberneticController* controller = ControllerOf(agent);
    if (!controller) return false;
    if (controller->CurrentActivity == given.activity) return true;
    const int count = std::min(controller->ActivityQueue.Num(), 32);
    for (int i = 0; i < count; ++i) {
        if (controller->ActivityQueue[i] == given.activity) return true;
    }
    return false;
}

bool Done(const Given& given) {
    if (!given.activity || !game::IsAlive(given.activity, given.index)) return true;
    return static_cast<const SDK::UBaseActivity*>(given.activity)->ActivityStatus == SDK::EActivityStatus::Complete;
}

void Finish(const Agent& agent, Given& given) {
    if (Ours(agent, given)) {
        auto* activity = const_cast<SDK::UBaseActivity*>(static_cast<const SDK::UBaseActivity*>(given.activity));
        Mend(agent);
        ControllerOf(agent)->FinishActivity(activity, false, true);
    }
    given = {};
}

}  // namespace mod::activities
