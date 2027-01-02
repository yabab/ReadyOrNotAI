#include "walls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <vector>

#include <neoai/names.h>
#include <neoai/walls.h>

#include "config.h"
#include "game.h"
#include "perf.h"
#include "rooms.h"

namespace mod::walls {
namespace {

using neoai::Vec3;

constexpr double kKeep = 1.5;           // s that a count stands for...
constexpr float kSameLine = 75.0f;      // ...while both its ends are within this of where they were, cm
constexpr double kKeepClear = 0.25;     // the same for a clear line, where that is allowed
constexpr float kSameClear = 30.0f;
constexpr double kKeepOld = 10.0;       // with no traces left, a count this old is better than a guess
constexpr float kSameOld = 200.0f;
constexpr std::size_t kRemembered = 32;  // lines for each listener
constexpr int kMostTraces = 24;         // for one line: past so much clutter the rest is let be

struct Known {
    neoai::WallCount count;
    Vec3 eyes, from;
    double at = -1000;       // when it was begun
    bool clear = false;
    int traces = 0;
    std::optional<bool> outside;  // whether one end is indoors and the other not, once asked
};
std::map<neoai::ActorId, std::vector<Known>> g_known;

struct Tally {
    int lines = 0, clear = 0, reused = 0, counted = 0, traces = 0, guessed = 0, most = 0;
} g_tally;

bool Near(const Known& known, const Vec3& eyes, const Vec3& from, float within) {
    return game::Distance(known.eyes, eyes) <= within && game::Distance(known.from, from) <= within;
}

Known* Find(std::vector<Known>& all, const Vec3& eyes, const Vec3& from, double now, double seconds, float within) {
    Known* best = nullptr;
    for (Known& known : all) {
        const double age = now - known.at;
        if (age < 0 || age > seconds || !Near(known, eyes, from, within)) continue;
        if (!best || known.at > best->at) best = &known;
    }
    return best;
}

Known& Take(std::vector<Known>& all) {
    if (all.size() < kRemembered) return all.emplace_back();
    Known& oldest = *std::min_element(all.begin(), all.end(), [](const Known& a, const Known& b) { return a.at < b.at; });
    oldest = {};
    return oldest;
}

bool Hit(SDK::UWorld* world, const Vec3& from, const Vec3& to, const Agent& self, const Line& line,
         SDK::FHitResult& hit) {
    SDK::AActor* ignored[3];
    int count = 0;
    for (SDK::AActor* actor : {static_cast<SDK::AActor*>(self.actor), line.maker, line.thing}) {
        if (actor) ignored[count++] = actor;
    }
    const SDK::TArray<SDK::AActor*> ignore(ignored, count, 3);
    perf::CountTrace();
    ++g_tally.traces;
    SDK::FLinearColor none{};
    return SDK::UKismetSystemLibrary::LineTraceSingle(world, game::ToGame(from), game::ToGame(to),
                                                      SDK::ETraceTypeQuery::TraceTypeQuery1, true, ignore,
                                                      SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f);
}

// What sound passes as if it were not there, or bends round: glass, cloth, leaves, bodies, cars.
bool Soft(SDK::EPhysicalSurface surface) {
    switch (static_cast<int>(surface)) {
        case 15:  // Fabric_Thin
        case 16:  // Flesh
        case 18:  // Glass_Plate
        case 19:  // Glass_Windshield
        case 25:  // Leaves
        case 49:  // Shield
        case 50:  // Cloth
        case 51:  // Vehicle
        case 52:  // Bulletproof_Glass
            return true;
        default: return false;
    }
}

// How big the whole thing is, however it is turned: its own box, or the one round it in the world.
void Size(const SDK::UPrimitiveComponent* component, int item, neoai::Obstacle& out) {
    if (game::IsA(component, SDK::UStaticMeshComponent::StaticClass())) {
        const SDK::UStaticMesh* mesh = static_cast<const SDK::UStaticMeshComponent*>(component)->StaticMesh;
        if (game::IsAlive(mesh)) {
            SDK::FTransform placed = component->K2_GetComponentToWorld();
            if (item >= 0 && game::IsA(component, SDK::UInstancedStaticMeshComponent::StaticClass())) {
                static_cast<const SDK::UInstancedStaticMeshComponent*>(component)->GetInstanceTransform(item, &placed,
                                                                                                         true);
            }
            const SDK::FVector& half = mesh->ExtendedBounds.BoxExtent;
            const SDK::FQuat& q = placed.Rotation;
            const auto side = [](double x, double y, double z, double by) {
                return Vec3{static_cast<float>(x * by), static_cast<float>(y * by), static_cast<float>(z * by)};
            };
            out.Measure(side(1 - 2 * (q.Y * q.Y + q.Z * q.Z), 2 * (q.X * q.Y + q.W * q.Z), 2 * (q.X * q.Z - q.W * q.Y),
                             half.X * placed.Scale3D.X),
                        side(2 * (q.X * q.Y - q.W * q.Z), 1 - 2 * (q.X * q.X + q.Z * q.Z), 2 * (q.Y * q.Z + q.W * q.X),
                             half.Y * placed.Scale3D.Y),
                        side(2 * (q.X * q.Z + q.W * q.Y), 2 * (q.Y * q.Z - q.W * q.X), 1 - 2 * (q.X * q.X + q.Y * q.Y),
                             half.Z * placed.Scale3D.Z));
            return;
        }
    }
    SDK::FVector origin{}, half{};
    float radius = 0;
    SDK::UKismetSystemLibrary::GetComponentBounds(component, &origin, &half, &radius);
    out.Measure({static_cast<float>(half.X), 0, 0}, {0, static_cast<float>(half.Y), 0}, {0, 0, static_cast<float>(half.Z)});
}

neoai::Obstacle What(const SDK::FHitResult& hit, const neoai::WallCount& count) {
    neoai::Obstacle out;
    out.along = game::Distance(count.At(0), game::ToCore(hit.ImpactPoint));
    out.normal = game::ToCore(hit.ImpactNormal);
    out.building = false;
    const SDK::UPrimitiveComponent* component = hit.Component.Get();
    if (!game::IsAlive(component)) return out;
    const SDK::AActor* owner = component->GetOwner();
    if (game::IsAlive(owner)) {
        if (game::IsA(owner, SDK::ADoor::StaticClass())) {
            const auto* door = static_cast<const SDK::ADoor*>(owner);
            out.shutDoor = !door->IsOpen() && !door->IsDoorBroken() && !door->IsDoorwayOnly();
            return out;
        }
        if (game::IsA(owner, SDK::APawn::StaticClass()) || game::IsA(owner, SDK::ABaseItem::StaticClass()) ||
            game::IsA(owner, SDK::AVolume::StaticClass())) {
            return out;
        }
    }
    if (neoai::names::Has(game::ClassName(component), "Landscape")) {
        out.building = out.ground = true;
        return out;
    }
    if (Soft(SDK::UGameplayStatics::GetSurfaceType(hit))) return out;
    out.building = true;
    Size(component, hit.Item, out);
    return out;
}

void Put(const neoai::WallCount& count, neoai::SoundPath& path) {
    path.walls = count.Walls();
    path.doors = count.Doors();
    path.floors = count.Floors();
}

}  // namespace

void Measure(SDK::UWorld* world, const Agent& self, const Line& line, neoai::SoundPath& path,
             const std::function<bool(const neoai::SoundPath&)>& lost) {
    const double now = game::Time(world);
    const Vec3 eyes = game::Eyes(self.actor);
    std::vector<Known>& all = g_known[self.id];
    ++g_tally.lines;

    SDK::FHitResult hit{};
    bool fresh = false;  // `hit` is what the line meets first
    Known* known = line.again ? Find(all, eyes, line.from, now, kKeepClear, kSameClear) : nullptr;
    if (known) {
        path.clear = known->clear;
    } else {
        path.clear = !Hit(world, eyes, line.from, self, line, hit);
        fresh = !path.clear;
    }
    if (path.clear) {
        ++g_tally.clear;
        if (line.again && !known) {
            Known& one = Take(all);
            one.eyes = eyes;
            one.from = line.from;
            one.at = now;
            one.clear = true;
        }
        return;
    }

    if (!known) known = Find(all, eyes, line.from, now, kKeep, kSameLine);
    if (known && known->clear) known = nullptr;
    if (known) {
        ++g_tally.reused;
    } else {
        ++g_tally.counted;
        known = &Take(all);
        known->count = neoai::WallCount(eyes, line.from);
        known->eyes = eyes;
        known->from = line.from;
        known->at = now;
        known->traces = 1;
        if (!fresh) known->traces = 0;
    }
    path.otherFloor = rooms::OtherFloor(self.location, line.at);
    if (!known->outside) {
        const auto here = rooms::Outside(world, self.location), there = rooms::Outside(world, line.at);
        known->outside = here && there && *here != *there;
    }
    path.outside = *known->outside;

    neoai::WallCount& count = known->count;
    const float end = count.Length() - line.own;
    bool first = fresh && known->traces == 1 && count.Along() == 0;
    Put(count, path);
    while (!count.Done() && !lost(path)) {
        if (!first) {
            if (!perf::HasTraces(1, Cfg().traceBudget)) {
                // Never "heard in full" for want of a count.
                ++g_tally.guessed;
                path.guessed = true;
                const Known* old = nullptr;
                for (const Known& other : all) {
                    if (&other != known && !other.clear && other.count.Done() && now - other.at <= kKeepOld &&
                        Near(other, eyes, line.from, kSameOld) && (!old || other.at > old->at)) {
                        old = &other;
                    }
                }
                if (old) {
                    path.walls = std::max(path.walls, old->count.Walls());
                    path.doors = std::max(path.doors, old->count.Doors());
                    path.floors = std::max(path.floors, old->count.Floors());
                } else {
                    if (path.otherFloor) path.floors = std::max(path.floors, 1);
                    path.walls = std::max(path.walls, neoai::WallsExpected(path.distance) - path.floors - path.doors);
                }
                return;
            }
            if (known->traces >= kMostTraces) {
                count.Free();
                break;
            }
            ++known->traces;
            hit = {};
            if (!Hit(world, count.At(count.Along()), known->from, self, line, hit)) {
                count.Free();
                break;
            }
        }
        first = false;
        const neoai::Obstacle met = What(hit, count);
        if (met.along >= end) {
            count.Free();
            break;
        }
        count.Meet(met);
        Put(count, path);
    }
    path.more = !count.Done();
    g_tally.most = std::max(g_tally.most, known->traces);
    // Nothing on it but the other leaf of the very door that makes the noise.
    if (line.own > 0 && neoai::WallsBetween(path) == 0 && count.Done()) path.clear = true;
}

std::string Between(const neoai::SoundPath& path) {
    if (path.clear) return "nothing in between";
    const int parts[] = {path.walls, path.doors, path.floors};
    static const char* const kOne[] = {"1 wall", "1 shut door", "1 floor"};
    static const char* const kMany[] = {"%d walls", "%d shut doors", "%d floors"};
    std::string text;
    for (int i = 0; i < 3; ++i) {
        if (parts[i] <= 0) continue;
        char one[32];
        if (parts[i] == 1) std::snprintf(one, sizeof one, "%s", kOne[i]);
        else std::snprintf(one, sizeof one, kMany[i], parts[i]);
        text += (text.empty() ? "" : ", ") + std::string(one);
    }
    if (text.empty()) text = "only furniture, glass or people";
    if (path.guessed) text += " (a guess)";
    else if (path.more) text += " or more";
    return text;
}

std::string Report() {
    if (g_tally.lines == 0) return {};
    char text[220];
    std::snprintf(text, sizeof text,
                  "walls: %d sounds asked about, %d with a clear line, %d counted afresh, %d known from just before, "
                  "%d guessed for want of traces; %d traces, most for one %d",
                  g_tally.lines, g_tally.clear, g_tally.counted, g_tally.reused, g_tally.guessed, g_tally.traces,
                  g_tally.most);
    return text;
}

void Reset() {
    g_known.clear();
    g_tally = {};
}

}  // namespace mod::walls
