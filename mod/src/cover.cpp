#include "cover.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "agents.h"
#include "game.h"
#include "perf.h"

namespace mod::cover {
namespace {

using neoai::Vec3;

constexpr int kSteps = 14;              // faces met one way before giving up
constexpr float kPastFace = 1.0f;       // cm on from a face before looking for the next
constexpr float kOutOfInside = 5.0f;    // ...and on when the trace began inside something
constexpr float kThinnest = 1.0f;       // cm: no solid is thinner than this
constexpr float kOneSided = 2.0f;       // a face with no second one met is taken to be this thick
constexpr float kSameFace = 0.5f;       // cm: nearer together, both ends saw the same face

struct Face {
    const SDK::UPrimitiveComponent* component = nullptr;
    float at = 0;           // cm from the muzzle
    float density = 1;
    int armour = 0;
    bool penetrable = true;
    std::string name;
};

std::map<int, SDK::FMaterialPenetration> g_materials;  // by physical surface

SDK::FMaterialPenetration MaterialOf(const SDK::FHitResult& hit) {
    const auto surface = SDK::UGameplayStatics::GetSurfaceType(hit);
    const auto found = g_materials.find(static_cast<int>(surface));
    if (found != g_materials.end()) return found->second;
    SDK::FMaterialPenetration material{};
    material.bIsPenetrable = true;
    material.PenetrationDensity = 1;
    SDK::UPenetrationData* data = SDK::UBpGameplayHelperLib::GetPenetrationData();
    if (!game::IsAlive(data)) return material;  // not loaded: ask again next time
    material = data->GetPenetrationData(surface);
    g_materials[static_cast<int>(surface)] = material;
    return material;
}

float Length(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

// Every face the line meets going from `from` to `to` that a bullet would have to get
// through, with its distance from `muzzle`.
void Walk(SDK::UWorld* world, const Vec3& from, const Vec3& to, const Vec3& muzzle,
          const SDK::TArray<SDK::AActor*>& ignore, std::vector<Face>& out, int& traces) {
    const Vec3 line{to.x - from.x, to.y - from.y, to.z - from.z};
    const float length = Length(line);
    if (length < 1) return;
    const Vec3 dir{line.x / length, line.y / length, line.z / length};
    float along = 0;
    for (int step = 0; step < kSteps && along < length - 1; ++step) {
        const Vec3 start{from.x + dir.x * along, from.y + dir.y * along, from.z + dir.z * along};
        SDK::FHitResult hit{};
        SDK::FLinearColor none{};
        perf::CountTrace();
        ++traces;
        if (!SDK::UKismetSystemLibrary::LineTraceSingle(world, game::ToGame(start), game::ToGame(to),
                                                        SDK::ETraceTypeQuery::TraceTypeQuery1, true, ignore,
                                                        SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f)) {
            break;
        }
        if (hit.bStartPenetrating) {
            along += kOutOfInside;
            continue;
        }
        const Vec3 at = game::ToCore(hit.ImpactPoint);
        const float met = std::max(game::Distance(from, at), along);
        along = met + kPastFace;
        SDK::UPrimitiveComponent* component = hit.Component.Get();
        if (!game::IsAlive(component) ||
            component->GetCollisionResponseToChannel(SDK::ECollisionChannel::ECC_GameTraceChannel1) !=
                SDK::ECollisionResponse::ECR_Block) {
            continue;  // bullets pass through it as if it were not there
        }
        const SDK::FMaterialPenetration material = MaterialOf(hit);
        Face face;
        face.component = component;
        face.at = game::Distance(muzzle, at);
        face.density = material.PenetrationDensity;
        face.armour = material.ArmourLevel;
        face.penetrable = material.bIsPenetrable;
        face.name = game::ClassName(component->GetOwner()) + "/" + game::Name(component);
        out.push_back(std::move(face));
    }
}

}  // namespace

Ammo AmmoOf(const SDK::ABaseMagazineWeapon* weapon) {
    Ammo ammo;
    if (!weapon) return ammo;
    ammo.distance = weapon->CurrentAmmoType.PenetrationDistance;
    if (!(ammo.distance > 0)) ammo.distance = weapon->PenetrationDistance;
    ammo.level = weapon->CurrentAmmoType.PenetrationLevel;
    ammo.damage = weapon->CurrentAmmoType.Damage;
    return ammo;
}

Probe Measure(SDK::UWorld* world, const Roster& roster, const Vec3& from, const Vec3& to, int ammoLevel) {
    Probe probe;
    std::vector<SDK::AActor*> ignored;
    ignored.reserve(roster.All().size() * 2);
    for (const Agent* agent : roster.All()) {
        ignored.push_back(agent->actor);
        SDK::ABaseItem* held = agent->actor->GetEquippedWeapon();
        if (game::IsAlive(held)) ignored.push_back(held);
    }
    const int count = static_cast<int>(ignored.size());
    const SDK::TArray<SDK::AActor*> ignore(ignored.data(), count, count);

    // Faces seen from each end. Whether a surface shows from behind as well or not, a solid
    // is what lies between the first and second place its own faces are met, the third and
    // fourth, and so on.
    std::vector<Face> faces;
    Walk(world, from, to, from, ignore, faces, probe.traces);
    Walk(world, to, from, from, ignore, faces, probe.traces);
    std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) {
        return a.component != b.component ? a.component < b.component : a.at < b.at;
    });
    faces.erase(std::unique(faces.begin(), faces.end(),
                            [](const Face& a, const Face& b) {
                                return a.component == b.component && b.at - a.at < kSameFace;
                            }),
                faces.end());

    struct Found {
        float at;
        neoai::Solid solid;
        std::string name;
    };
    std::vector<Found> found;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const Face& in = faces[i];
        const bool paired = i + 1 < faces.size() && faces[i + 1].component == in.component;
        const Face& out = paired ? faces[++i] : in;
        neoai::Solid solid;
        solid.thicknessCm = paired ? std::max(out.at - in.at, kThinnest) : kOneSided;
        solid.densityIn = in.density;
        solid.densityOut = out.density;
        solid.armourLevel = std::max(in.armour, out.armour);
        solid.penetrable = in.penetrable && out.penetrable;
        found.push_back({in.at, solid, in.name});
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.at < b.at; });
    for (const Found& one : found) {
        probe.solids.push_back(one.solid);
        probe.at.push_back(one.at);
        probe.names.push_back(one.name);
    }
    probe.path = neoai::MeasureCover(probe.solids.data(), static_cast<int>(probe.solids.size()), ammoLevel);
    return probe;
}

float Travels(SDK::UWorld* world, const Roster& roster, const Vec3& from, const Vec3& direction, float reach,
              const Ammo& ammo) {
    const Vec3 to{from.x + direction.x * reach, from.y + direction.y * reach, from.z + direction.z * reach};
    const Probe probe = Measure(world, roster, from, to, ammo.level);
    for (std::size_t i = 0; i < probe.solids.size(); ++i) {
        const neoai::CoverPath path = neoai::MeasureCover(probe.solids.data(), static_cast<int>(i) + 1, ammo.level);
        if (neoai::CoverFactor(ammo.distance, path) <= 0) return std::min(probe.at[i], reach);
    }
    return reach;
}

std::string Describe(const Probe& probe) {
    std::string text;
    char line[200];
    for (std::size_t i = 0; i < probe.solids.size(); ++i) {
        const neoai::Solid& solid = probe.solids[i];
        std::snprintf(line, sizeof line, "%s%.60s %.1fcm x%.2f%s%s", i ? ", " : "", probe.names[i].c_str(),
                      solid.thicknessCm, 0.5f * (solid.densityIn + solid.densityOut),
                      solid.armourLevel ? " armoured" : "", solid.penetrable ? "" : " impenetrable");
        text += line;
    }
    std::snprintf(line, sizeof line, "%sdepth %.1f%s", text.empty() ? "" : "; ", probe.path.depth,
                  probe.path.stopped ? ", stopped" : "");
    return text + line;
}

void Reset() {
    g_materials.clear();
}

}  // namespace mod::cover
