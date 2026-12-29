#include "body.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "game.h"
#include "log.h"
#include "perf.h"

namespace mod::body {
namespace {

constexpr float kRadians = 0.017453292f;

enum Bone {
    kHead, kNeck, kSpine3, kSpine2, kSpine1, kPelvis, kThighL, kThighR, kUpperArmL, kUpperArmR,
    kLowerArmL, kLowerArmR, kHandL, kHandR, kCalfL, kCalfR, kFootL, kFootR, kBoneCount
};
// The game's own skeleton (read off a running character), not the Unreal mannequin's.
const wchar_t* const kBoneNames[kBoneCount] = {
    L"head",        L"neck_1",      L"spine_3",     L"spine_2",     L"spine_1",     L"pelvis",
    L"thigh_LE",    L"thigh_RI",    L"upperarm_LE", L"upperarm_RI", L"lowerarm_LE", L"lowerarm_RI",
    L"hand_LE",     L"hand_RI",     L"calf_LE",     L"calf_RI",     L"foot_LE",     L"foot_RI"};

// A point to look for: between two bones, moved `side` across the line of sight and `up`.
// A side of +-1 stands for half the width the torso shows from here.
struct Sample {
    neoai::BodyPart part;
    Bone from, to;
    float blend, side, up;
};
using neoai::BodyPart;
const Sample kPoints[kSamples] = {
    {BodyPart::Head, kHead, kHead, 0, -6, 8},       {BodyPart::Head, kHead, kHead, 0, 6, 8},
    {BodyPart::Head, kHead, kHead, 0, 0, 15},
    {BodyPart::Torso, kSpine3, kNeck, 0.5f, -1, 0}, {BodyPart::Torso, kSpine3, kNeck, 0.5f, 1, 0},
    {BodyPart::Torso, kSpine2, kSpine2, 0, -1, 0},  {BodyPart::Torso, kSpine2, kSpine2, 0, 1, 0},
    {BodyPart::Torso, kSpine1, kSpine1, 0, -1, 0},  {BodyPart::Torso, kSpine1, kSpine1, 0, 1, 0},
    // Down the middle too, or a gap that shows only the middle of a chest reads as hidden.
    {BodyPart::Torso, kSpine3, kNeck, 0.5f, 0, 0},  {BodyPart::Torso, kSpine2, kSpine2, 0, 0, 0},
    {BodyPart::Torso, kSpine1, kSpine1, 0, 0, 0},
    {BodyPart::Pelvis, kPelvis, kPelvis, 0, 0, 0},  {BodyPart::Pelvis, kThighL, kThighL, 0, 0, 0},
    {BodyPart::Pelvis, kThighR, kThighR, 0, 0, 0},
    {BodyPart::LeftArm, kUpperArmL, kUpperArmL, 0, 0, 0},
    {BodyPart::LeftArm, kLowerArmL, kLowerArmL, 0, 0, 0},
    {BodyPart::LeftArm, kHandL, kHandL, 0, 0, 0},
    {BodyPart::RightArm, kUpperArmR, kUpperArmR, 0, 0, 0},
    {BodyPart::RightArm, kLowerArmR, kLowerArmR, 0, 0, 0},
    {BodyPart::RightArm, kHandR, kHandR, 0, 0, 0},
    {BodyPart::LeftLeg, kThighL, kCalfL, 0.5f, 0, 0}, {BodyPart::LeftLeg, kCalfL, kCalfL, 0, 0, 0},
    {BodyPart::LeftLeg, kFootL, kFootL, 0, 0, 0},
    {BodyPart::RightLeg, kThighR, kCalfR, 0.5f, 0, 0}, {BodyPart::RightLeg, kCalfR, kCalfR, 0, 0, 0},
    {BodyPart::RightLeg, kFootR, kFootR, 0, 0, 0},
};

const SDK::FName& Name(int bone) {
    static SDK::FName names[kBoneCount];
    static const bool made = [] {
        for (int i = 0; i < kBoneCount; ++i) names[i] = game::MakeName(kBoneNames[i]);
        return true;
    }();
    (void)made;
    return names[bone];
}

// Which of the bones this kind of character has: asked once, since a missing socket would
// quietly answer with the mesh's own position.
unsigned BonesOf(const SDK::AReadyOrNotCharacter* target, const SDK::USkeletalMeshComponent* mesh) {
    static std::unordered_map<const SDK::UClass*, unsigned> known;
    if (const auto entry = known.find(target->Class); entry != known.end()) return entry->second;
    unsigned bones = 0;
    std::string missing;
    for (int i = 0; i < kBoneCount; ++i) {
        if (mesh->DoesSocketExist(Name(i))) {
            bones |= 1u << i;
        } else {
            missing += ' ';
            for (const wchar_t* c = kBoneNames[i]; *c; ++c) missing += static_cast<char>(*c);
        }
    }
    if (!missing.empty()) Log("%s has no bone:%s", game::ClassName(target).c_str(), missing.c_str());
    known[target->Class] = bones;
    return bones;
}

}  // namespace

neoai::BodyView Measure(SDK::UWorld* world, SDK::AReadyOrNotCharacter* shooter, SDK::AReadyOrNotCharacter* target,
                        const neoai::Vec3& eyes, const neoai::Vec3& muzzle, const neoai::Vec3& chest,
                        float facingDegrees, std::vector<Seen>* seen) {
    neoai::BodyView view;
    auto* mesh = target->Mesh;
    if (!game::IsAlive(mesh)) return view;
    view.measured = true;

    const unsigned bones = BonesOf(target, mesh);
    neoai::Vec3 at[kBoneCount];
    for (int i = 0; i < kBoneCount; ++i) {
        if (bones & (1u << i)) at[i] = game::ToCore(mesh->GetSocketLocation(Name(i)));
    }

    const float yaw = std::atan2(chest.y - eyes.y, chest.x - eyes.x);
    const neoai::Vec3 across{-std::sin(yaw), std::cos(yaw), 0};  // the shooter's right
    const float halfWidth = 6.0f + 7.0f * std::fabs(std::cos(facingDegrees * kRadians));
    SDK::AActor* mine = shooter->GetEquippedWeapon();
    SDK::AActor* theirs = target->GetEquippedWeapon();
    if (!game::IsAlive(mine)) mine = nullptr;
    if (!game::IsAlive(theirs)) theirs = nullptr;
    const bool apart = game::Distance(eyes, muzzle) > 5.0f;

    struct Sum {
        int total = 0, clear = 0;
        float right = 0, up = 0;
    } sums[neoai::kBodyParts];

    for (const Sample& sample : kPoints) {
        if (!(bones & (1u << sample.from)) || !(bones & (1u << sample.to))) continue;
        const neoai::Vec3 &a = at[sample.from], &b = at[sample.to];
        const float side = std::fabs(sample.side) == 1.0f ? sample.side * halfWidth : sample.side;
        const neoai::Vec3 point{a.x + (b.x - a.x) * sample.blend + across.x * side,
                                a.y + (b.y - a.y) * sample.blend + across.y * side,
                                a.z + (b.z - a.z) * sample.blend + sample.up};
        Sum& sum = sums[static_cast<int>(sample.part)];
        ++sum.total;
        const bool clear = game::ClearLine(world, eyes, point, shooter, target, mine, theirs) &&
                           (!apart || game::ClearLine(world, muzzle, point, shooter, target, mine, theirs));
        const float right = (point.x - chest.x) * across.x + (point.y - chest.y) * across.y;
        if (seen) seen->push_back({sample.part, right, point.z - chest.z, clear});
        if (!clear) continue;
        ++sum.clear;
        sum.right += right;
        sum.up += point.z - chest.z;
    }

    for (int i = 0; i < neoai::kBodyParts; ++i) {
        const Sum& sum = sums[i];
        if (!sum.clear) continue;
        neoai::PartView& part = view.parts[static_cast<std::size_t>(i)];
        part.visible = static_cast<float>(sum.clear) / static_cast<float>(sum.total);
        part.placed = true;
        part.right = sum.right / static_cast<float>(sum.clear);
        part.up = sum.up / static_cast<float>(sum.clear);
    }
    return view;
}

float Clearance(SDK::UWorld* world, SDK::AReadyOrNotCharacter* shooter, const neoai::Vec3& eyes,
                const neoai::Vec3& direction, float blockedCm) {
    constexpr float kProbeRadius = 9.0f;  // as the player's low-ready trace
    const float reach = std::max(300.0f, blockedCm + 50.0f);
    const neoai::Vec3 end{eyes.x + direction.x * reach, eyes.y + direction.y * reach, eyes.z + direction.z * reach};

    SDK::AActor* ignored[2] = {shooter, shooter->GetEquippedWeapon()};
    const int count = game::IsAlive(ignored[1]) ? 2 : 1;
    const SDK::TArray<SDK::AActor*> ignore(ignored, count, 2);
    // World geometry and movable things, not people.
    SDK::EObjectTypeQuery types[2] = {SDK::EObjectTypeQuery::ObjectTypeQuery1,
                                      SDK::EObjectTypeQuery::ObjectTypeQuery2};
    const SDK::TArray<SDK::EObjectTypeQuery> objects(types, 2, 2);
    SDK::FHitResult hit{};
    SDK::FLinearColor none{};
    perf::CountTrace();
    if (!SDK::UKismetSystemLibrary::SphereTraceSingleForObjects(
            world, game::ToGame(eyes), game::ToGame(end), kProbeRadius, objects, false, ignore,
            SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f)) {
        return 0.0f;
    }
    // A probe that begins against something has met what is beside the eyes, not what is ahead:
    // leaning round a corner or on a door frame puts them there with the whole way clear. A line
    // then says what is ahead.
    if (hit.bStartPenetrating) {
        hit = {};
        perf::CountTrace();
        if (!SDK::UKismetSystemLibrary::LineTraceSingleForObjects(world, game::ToGame(eyes), game::ToGame(end), objects,
                                                                  false, ignore, SDK::EDrawDebugTrace::None, &hit, true,
                                                                  none, none, 0.0f)) {
            return 0.0f;
        }
    }
    SDK::UPrimitiveComponent* component = hit.Component.Get();
    SDK::AActor* actor = game::IsAlive(component) ? component->GetOwner() : nullptr;
    if (game::IsAlive(actor)) {
        static const SDK::FName doNotRaise = game::MakeName(L"DoNotRaiseGun");
        static const SDK::FName forceLow = game::MakeName(L"ForceLowReady");
        for (int i = 0; i < std::min(actor->Tags.Num(), 16); ++i) {
            if (actor->Tags[i] == doNotRaise) return 0.0f;
            if (actor->Tags[i] == forceLow) return 1.0f;
        }
    }
    return std::max(game::Distance(eyes, game::ToCore(hit.ImpactPoint)), 1.0f);
}

const char* Describe(const neoai::BodyView& view, char* buffer, int size) {
    static const char* const names[neoai::kBodyParts] = {"head", "torso", "pelvis", "L.arm",
                                                         "R.arm", "L.leg", "R.leg"};
    int length = 0;
    buffer[0] = '\0';
    for (int i = 0; i < neoai::kBodyParts; ++i) {
        if (view.parts[static_cast<std::size_t>(i)].visible <= 0 || length >= size - 1) continue;
        length += std::snprintf(buffer + length, static_cast<std::size_t>(size - length), "%s%s", length ? " " : "",
                                names[i]);
    }
    if (!length) std::snprintf(buffer, static_cast<std::size_t>(size), "nothing");
    return buffer;
}

}  // namespace mod::body
