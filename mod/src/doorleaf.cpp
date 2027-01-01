#include "doorleaf.h"

#include <cmath>
#include <cstdint>

#include "game.h"
#include "sdk.h"

namespace mod::doorleaf {
namespace {

constexpr std::uintptr_t kTargetAngle = 0x87C;  // ADoor
constexpr float kMargin = 10.0f;                // cm beyond their capsule

// How far round the panel is, degrees, the way the level turns.
float Opened(SDK::ADoor* door) {
    const SDK::FVector scale = door->GetActorScale3D();
    const float open = static_cast<float>(door->DoorStatic->RelativeRotation.Yaw);
    return scale.X * scale.Y < 0 ? -open : open;  // a mirrored door turns the other way
}

neoai::Vec3 Turned(const neoai::Vec3& at, const neoai::Vec3& hinge, float degrees) {
    const float turn = degrees / 57.29578f;
    const float x = at.x - hinge.x, y = at.y - hinge.y;
    return {hinge.x + x * std::cos(turn) - y * std::sin(turn), hinge.y + x * std::sin(turn) + y * std::cos(turn),
            hinge.z};
}

}  // namespace

float& Target(SDK::ADoor* door) {
    return *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(door) + kTargetAngle);
}

bool TargetKnown(SDK::ADoor* door) {
    return std::fabs(Target(door) - door->GetTargetAngle()) <= 0.01f;
}

// Its mesh's, or the doorway's swung round with it where the panel has no mesh of its own to ask.
neoai::Vec3 PanelMiddle(SDK::ADoor* door) {
    SDK::UStaticMeshComponent* panel = door->DoorStatic;
    if (!game::IsAlive(panel)) return game::ToCore(door->GetDoorMidLocation());
    if (game::IsAlive(panel->StaticMesh)) {
        return game::ToCore(SDK::UKismetMathLibrary::TransformLocation(panel->K2_GetComponentToWorld(),
                                                                       panel->StaticMesh->GetBounds().Origin));
    }
    return Turned(game::ToCore(door->GetDoorMidLocation()), game::ToCore(panel->K2_GetComponentLocation()),
                  Opened(door));
}

// Hinged where the panel turns, and lying towards its middle once turned back by how far it is
// open.
neoai::door::Leaf LeafOf(SDK::ADoor* door, const neoai::Vec3& at) {
    SDK::UStaticMeshComponent* panel = door->DoorStatic;
    if (!game::IsAlive(panel)) return {};
    const neoai::Vec3 hinge = game::ToCore(panel->K2_GetComponentLocation());
    return neoai::door::MakeLeaf(hinge, Turned(PanelMiddle(door), hinge, -Opened(door)), at);
}

neoai::Vec3 WhenShut(SDK::ADoor* door, const neoai::Vec3& direction) {
    return game::IsAlive(door->DoorStatic) ? Turned(direction, {}, -Opened(door)) : direction;
}

float Room(const SDK::ACharacter* who) {
    const float radius = game::IsAlive(who->CapsuleComponent) ? who->CapsuleComponent->GetScaledCapsuleRadius() : 34.0f;
    return radius + kMargin;
}

}  // namespace mod::doorleaf
