#include "game.h"

#include <cmath>

#include "perf.h"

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

SDK::UDifficultySubsystem* Difficulties() {
    auto* subsystem = static_cast<SDK::UDifficultySubsystem*>(
        SDK::USubsystemBlueprintLibrary::GetEngineSubsystem(SDK::UDifficultySubsystem::StaticClass()));
    return IsAlive(subsystem) ? subsystem : nullptr;
}

std::string DifficultyTag() {
    const SDK::UDifficultySubsystem* subsystem = Difficulties();
    if (!subsystem || subsystem->CurrentDifficulty.TagName.IsNone()) return {};
    return subsystem->CurrentDifficulty.TagName.ToString();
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

bool Crouched(const SDK::AReadyOrNotCharacter* character) {
    return character->bIsCrouching || character->bIsCrouched;
}

neoai::Vec3 Eyes(const SDK::AActor* character) {
    SDK::FVector location{};
    SDK::FRotator rotation{};
    character->GetActorEyesViewPoint(&location, &rotation);
    return ToCore(location);
}

neoai::Vec3 ViewDirection(const SDK::AActor* character) {
    SDK::FVector location{};
    SDK::FRotator rotation{};
    character->GetActorEyesViewPoint(&location, &rotation);
    constexpr float kRadians = kPi / 180.0f;
    const float pitch = static_cast<float>(rotation.Pitch) * kRadians;
    const float yaw = static_cast<float>(rotation.Yaw) * kRadians;
    return {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
}

neoai::Vec3 WeaponDirection(const SDK::AReadyOrNotCharacter* character) {
    const SDK::ABaseMagazineWeapon* weapon = character->GetEquippedWeapon();
    if (IsAlive(weapon) && IsAlive(weapon->BulletSpawn)) return ToCore(weapon->BulletSpawn->GetForwardVector());
    return ViewDirection(character);
}

float AngleDegrees(const neoai::Vec3& a, const neoai::Vec3& b) {
    const float lengths = std::sqrt((a.x * a.x + a.y * a.y + a.z * a.z) * (b.x * b.x + b.y * b.y + b.z * b.z));
    if (lengths < 1e-6f) return 0.0f;
    float dot = (a.x * b.x + a.y * b.y + a.z * b.z) / lengths;
    if (dot > 1.0f) dot = 1.0f;
    if (dot < -1.0f) dot = -1.0f;
    return std::acos(dot) * 180.0f / kPi;
}

namespace {

// Visibility-channel line trace. Returns true when something is in the way.
bool Trace(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, SDK::AActor* ignoreA,
           SDK::AActor* ignoreB, SDK::FHitResult& hit, SDK::AActor* ignoreC = nullptr,
           SDK::AActor* ignoreD = nullptr) {
    SDK::AActor* ignored[4];
    int count = 0;
    for (SDK::AActor* actor : {ignoreA, ignoreB, ignoreC, ignoreD}) {
        if (actor) ignored[count++] = actor;
    }
    const SDK::TArray<SDK::AActor*> ignore(ignored, count, 4);
    perf::CountTrace();
    SDK::FLinearColor none{};
    return SDK::UKismetSystemLibrary::LineTraceSingle(
        world, ToGame(from), ToGame(to), SDK::ETraceTypeQuery::TraceTypeQuery1, true, ignore,
        SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f);
}

}  // namespace

bool LineHit(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, SDK::AActor* ignoreA,
             SDK::AActor* ignoreB, SDK::FHitResult& hit, SDK::AActor* ignoreC, SDK::AActor* ignoreD) {
    return Trace(world, from, to, ignoreA, ignoreB, hit, ignoreC, ignoreD);
}

bool SphereHit(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to, float radius,
               SDK::AActor* ignoreA, SDK::AActor* ignoreB, SDK::FHitResult& hit) {
    SDK::AActor* ignored[2];
    int count = 0;
    for (SDK::AActor* actor : {ignoreA, ignoreB}) {
        if (actor) ignored[count++] = actor;
    }
    const SDK::TArray<SDK::AActor*> ignore(ignored, count, 2);
    perf::CountTrace();
    SDK::FLinearColor none{};
    return SDK::UKismetSystemLibrary::SphereTraceSingle(world, ToGame(from), ToGame(to), radius,
                                                        SDK::ETraceTypeQuery::TraceTypeQuery1, false, ignore,
                                                        SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f);
}

bool ClearLine(SDK::UWorld* world, const neoai::Vec3& from, const neoai::Vec3& to,
               SDK::AActor* ignoreA, SDK::AActor* ignoreB, SDK::AActor* ignoreC, SDK::AActor* ignoreD) {
    SDK::FHitResult hit{};
    return !Trace(world, from, to, ignoreA, ignoreB, hit, ignoreC, ignoreD);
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
    static const SDK::FName kBones[] = {MakeName(L"head"),        MakeName(L"spine_3"), MakeName(L"pelvis"),
                                        MakeName(L"upperarm_LE"), MakeName(L"upperarm_RI"),
                                        MakeName(L"foot_LE"),     MakeName(L"foot_RI")};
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

bool Glimpsed(SDK::UWorld* world, const neoai::Vec3& from, SDK::AActor* viewer, SDK::AReadyOrNotCharacter* target) {
    static const SDK::FName kBones[] = {MakeName(L"head_end"), MakeName(L"lowerarm_LE"), MakeName(L"lowerarm_RI")};
    auto* mesh = target->Mesh;
    if (!IsAlive(mesh)) return false;
    for (const SDK::FName& bone : kBones) {
        if (mesh->DoesSocketExist(bone) && ClearLine(world, from, ToCore(mesh->GetSocketLocation(bone)), viewer, target)) {
            return true;
        }
    }
    return false;
}

bool Awake(SDK::UWorld* world, const SDK::AActor* actor) {
    const auto* manager = static_cast<const SDK::UReadyOrNotSignificanceManager*>(
        SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::UReadyOrNotSignificanceManager::StaticClass()));
    if (!IsAlive(manager)) return true;
    for (int i = 0; i < manager->ActorsMadeIrrelevant.Num(); ++i) {
        if (manager->ActorsMadeIrrelevant[i] == actor) return false;
    }
    return true;
}

}  // namespace mod::game
