#include "game.h"

#include <cmath>

namespace mod::game {
namespace {

// EInternalObjectFlags bits that mean the object is on its way out.
constexpr std::int32_t kDoomed = (1 << 21) | (1 << 28) | (1 << 29);  // Garbage, Unreachable, PendingKill
constexpr float kPi = 3.14159265f;

}  // namespace

bool IsAlive(const SDK::UObject* object, int index) {
    const auto address = reinterpret_cast<std::uintptr_t>(object);
    if (address < 0x10000 || address > 0x7FFFFFFFFFFF || (address & 7)) return false;
    auto* objects = SDK::UObject::GObjects.GetTypedPtr();
    if (index < 0 || index >= objects->Num()) return false;
    const SDK::FUObjectItem* chunk = objects->GetDecrytedObjPtr()[index / SDK::TUObjectArray::ElementsPerChunk];
    if (!chunk) return false;
    const SDK::FUObjectItem& item = chunk[index % SDK::TUObjectArray::ElementsPerChunk];
    if (item.Object != object) return false;
    const auto flags = *reinterpret_cast<const std::int32_t*>(reinterpret_cast<const std::uint8_t*>(&item) + 8);
    return (flags & kDoomed) == 0;
}

bool IsAlive(const SDK::UObject* object) {
    const auto address = reinterpret_cast<std::uintptr_t>(object);
    if (address < 0x10000 || address > 0x7FFFFFFFFFFF || (address & 7)) return false;
    return IsAlive(object, object->Index);
}

bool IsA(const SDK::UObject* object, const SDK::UClass* type) {
    return object && type && object->IsA(type);
}

std::string Name(const SDK::UObject* object) {
    return object ? object->GetName() : std::string("none");
}

std::string ClassName(const SDK::UObject* object) {
    return object && object->Class ? object->Class->GetName() : std::string("none");
}

SDK::FName MakeName(const wchar_t* text) {
    return SDK::UKismetStringLibrary::Conv_StringToName(SDK::FString(text));
}

SDK::UWorld* World() {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    return IsAlive(world) ? world : nullptr;
}

SDK::AReadyOrNotGameState* GameState(SDK::UWorld* world) {
    if (!world) return nullptr;
    auto* state = world->GameState;
    if (!IsAlive(state) || !IsA(state, SDK::AReadyOrNotGameState::StaticClass())) return nullptr;
    return static_cast<SDK::AReadyOrNotGameState*>(state);
}

bool HasAuthority(SDK::UWorld* world) {
    return world && world->AuthorityGameMode != nullptr;
}

double Time(SDK::UWorld* world) {
    return SDK::UGameplayStatics::GetTimeSeconds(world);
}

neoai::Vec3 ToCore(const SDK::FVector& v) {
    return {static_cast<float>(v.X), static_cast<float>(v.Y), static_cast<float>(v.Z)};
}

SDK::FVector ToGame(const neoai::Vec3& v) {
    SDK::FVector out;
    out.X = v.x;
    out.Y = v.y;
    out.Z = v.z;
    return out;
}

neoai::Vec3 Location(const SDK::AActor* actor) {
    return ToCore(actor->K2_GetActorLocation());
}

neoai::Vec3 Forward(const SDK::AActor* actor) {
    return ToCore(actor->GetActorForwardVector());
}

neoai::Vec3 Velocity(const SDK::AActor* actor) {
    return ToCore(actor->GetVelocity());
}

float Distance(const neoai::Vec3& a, const neoai::Vec3& b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

float BearingDegrees(const neoai::Vec3& facing, const neoai::Vec3& from, const neoai::Vec3& to) {
    const float x = to.x - from.x, y = to.y - from.y;
    const float length = std::sqrt(x * x + y * y);
    const float facingLength = std::sqrt(facing.x * facing.x + facing.y * facing.y);
    if (length < 1.0f || facingLength < 0.001f) return 0.0f;
    float dot = (x * facing.x + y * facing.y) / (length * facingLength);
    if (dot > 1.0f) dot = 1.0f;
    if (dot < -1.0f) dot = -1.0f;
    return std::acos(dot) * 180.0f / kPi;
}

neoai::Vec3 Eyes(const SDK::AActor* character) {
    SDK::FVector location{};
    SDK::FRotator rotation{};
    character->GetActorEyesViewPoint(&location, &rotation);
    return ToCore(location);
}

namespace {

// Visibility-channel line trace. Returns true when something is in the way.
bool Trace(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, SDK::AActor* ignoreA,
           SDK::AActor* ignoreB, SDK::FHitResult& hit) {
    SDK::AActor* ignored[2] = {ignoreA, ignoreB};
    const int count = (ignoreA ? 1 : 0) + (ignoreB ? 1 : 0);
    if (!ignoreA) ignored[0] = ignoreB;
    const SDK::TArray<SDK::AActor*> ignore(ignored, count, 2);
    SDK::FLinearColor none{};
    return SDK::UKismetSystemLibrary::LineTraceSingle(
        world, ToGame(from), ToGame(to), SDK::ETraceTypeQuery::TraceTypeQuery1, true, ignore,
        SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f);
}

}  // namespace

bool ClearLine(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to,
               SDK::AActor* ignoreA, SDK::AActor* ignoreB) {
    SDK::FHitResult hit{};
    return !Trace(world, from, to, ignoreA, ignoreB, hit);
}

std::string Blocker(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to,
                    SDK::AActor* ignoreA, SDK::AActor* ignoreB) {
    SDK::FHitResult hit{};
    if (!Trace(world, from, to, ignoreA, ignoreB, hit)) return "clear";
    SDK::UPrimitiveComponent* component = hit.Component.Get();
    if (!IsAlive(component)) return "unknown";
    return ClassName(component->GetOwner()) + "/" + Name(component) + " at " +
           std::to_string(static_cast<int>(Distance(from, ToCore(hit.ImpactPoint)))) + " cm";
}

float VisibleFraction(SDK::UWorld* world, const neoai::Vec3& from, SDK::AActor* viewer,
                      SDK::AReadyOrNotCharacter* target, neoai::Vec3* aim) {
    static const SDK::FName kBones[] = {MakeName(L"head"),       MakeName(L"spine_03"), MakeName(L"pelvis"),
                                        MakeName(L"upperarm_l"), MakeName(L"upperarm_r"),
                                        MakeName(L"foot_l"),     MakeName(L"foot_r")};
    // Share of a standing body that each sample stands for.
    static constexpr float kWeight[] = {0.10f, 0.30f, 0.20f, 0.10f, 0.10f, 0.10f, 0.10f};

    auto* mesh = target->Mesh;
    if (!IsAlive(mesh)) return 0.0f;
    float seen = 0.0f;
    neoai::Vec3 middle;
    for (int i = 0; i < 7; ++i) {
        const neoai::Vec3 point = ToCore(mesh->GetSocketLocation(kBones[i]));
        if (ClearLine(world, from, point, viewer, target)) {
            seen += kWeight[i];
            middle.x += point.x * kWeight[i];
            middle.y += point.y * kWeight[i];
            middle.z += point.z * kWeight[i];
        }
        // Most pairs are fully hidden: head, chest and pelvis settle it.
        if (i == 2 && seen == 0.0f) return 0.0f;
    }
    if (aim && seen > 0.0f) *aim = {middle.x / seen, middle.y / seen, middle.z / seen};
    return seen;
}

}  // namespace mod::game
