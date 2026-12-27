#include "pose.h"

#include "game.h"

namespace mod::pose {

void Keep(SDK::AReadyOrNotCharacter* actor, Kept& kept, Why why) {
    SDK::USkeletalMeshComponent* mesh = actor->Mesh;
    if (!game::IsAlive(mesh)) return;
    if (!kept.holders) {
        kept.tick = static_cast<std::uint8_t>(mesh->VisibilityBasedAnimTickOption);
        kept.rate = mesh->bEnableUpdateRateOptimizations;
        kept.ticking = mesh->IsComponentTickEnabled();
        kept.interval = mesh->GetComponentTickInterval();
    }
    kept.holders |= why;
    mesh->VisibilityBasedAnimTickOption = SDK::EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    mesh->bEnableUpdateRateOptimizations = false;
    mesh->bNoSkeletonUpdate = false;
    if (!mesh->IsComponentTickEnabled()) mesh->SetComponentTickEnabled(true);
    if (mesh->GetComponentTickInterval() > 0) mesh->SetComponentTickInterval(0);
}

void Release(SDK::AReadyOrNotCharacter* actor, Kept& kept, Why why) {
    if (!(kept.holders & why)) return;
    kept.holders &= ~static_cast<unsigned>(why);
    SDK::USkeletalMeshComponent* mesh = actor->Mesh;
    if (kept.holders || !game::IsAlive(mesh)) return;
    mesh->VisibilityBasedAnimTickOption = static_cast<SDK::EVisibilityBasedAnimTickOption>(kept.tick);
    mesh->bEnableUpdateRateOptimizations = kept.rate;
    // Stop it ticking again only if it was stopped and is still far from the player: the
    // game does not start it again by itself, so a near one is better left running.
    const auto* player = SDK::UGameplayStatics::GetPlayerPawn(actor, 0);
    if (!kept.ticking && player && game::Distance(game::Location(player), game::Location(actor)) > 3000) {
        mesh->SetComponentTickInterval(kept.interval);
        mesh->SetComponentTickEnabled(false);
    }
}

}  // namespace mod::pose
