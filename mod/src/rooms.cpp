#include "rooms.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "game.h"
#include "log.h"
#include "parts.h"

namespace mod::rooms {
namespace {

using neoai::Vec3;

constexpr float kFloorApart = 200.0f;   // cm: further up or down is another floor
constexpr float kFarthest = 1500.0f;    // cm: no point this near, no room

Building g_building;
bool g_gathered = false;

std::vector<SDK::AActor*> All(SDK::UWorld* world, SDK::UClass* type) {
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, type, &found);
    std::vector<SDK::AActor*> out;
    for (int i = 0; i < found.Num(); ++i) {
        if (game::IsAlive(found[i])) out.push_back(found[i]);
    }
    return out;
}

Vec3 Unit(const Vec3& v) {
    const float length = std::hypot(v.x, v.y);
    return length > 0.001f ? Vec3{v.x / length, v.y / length, 0} : Vec3{1, 0, 0};
}

void Gather(SDK::UWorld* world) {
    std::map<std::string, int> numbers;
    std::map<const SDK::UObject*, int> roomOfPoint;
    const auto points = All(world, SDK::AThreatAwarenessActor::StaticClass());
    for (SDK::AActor* actor : points) {
        const auto* point = static_cast<SDK::AThreatAwarenessActor*>(actor);
        if (point->OwningRoom.IsNone()) continue;
        const std::string name = point->OwningRoom.ToString();
        const auto [entry, added] = numbers.try_emplace(name, static_cast<int>(g_building.points.size()));
        if (added) {
            g_building.points.emplace_back();
            g_building.names.push_back(name);
        }
        g_building.points[static_cast<std::size_t>(entry->second)].push_back(game::Location(actor));
        roomOfPoint[actor] = entry->second;
    }
    auto room = [&](const SDK::AActor* point) {
        const auto found = roomOfPoint.find(point);
        return found == roomOfPoint.end() ? -1 : found->second;
    };
    auto joined = [&](int a, int b) {
        for (const neoai::Portal& portal : g_building.portals) {
            if ((portal.a == a && portal.b == b) || (portal.a == b && portal.b == a)) return true;
        }
        return false;
    };
    auto add = [&](const Way& way, int a, int b) {
        g_building.ways.push_back(way);
        g_building.portals.push_back({a, b, way.middle});
    };

    for (SDK::AActor* actor : All(world, SDK::ADoor::StaticClass())) {
        auto* door = static_cast<SDK::ADoor*>(actor);
        const SDK::AActor* front = door->FrontThreat;
        const SDK::AActor* back = door->BackThreat;
        if (!game::IsAlive(front) || !game::IsAlive(back)) continue;
        const int a = room(front), b = room(back);
        if (a < 0 || b < 0 || a == b) continue;
        Way way;
        way.door = door;
        way.doorIndex = door->Index;
        way.middle = game::ToCore(door->GetDoorMidLocation());
        way.normal = Unit(game::Forward(door));
        const Vec3 to = game::Location(front);
        if ((to.x - way.middle.x) * way.normal.x + (to.y - way.middle.y) * way.normal.y < 0) {
            way.normal = {-way.normal.x, -way.normal.y, 0};
        }
        add(way, a, b);
    }
    const int doors = static_cast<int>(g_building.ways.size());

    // Openings without a door: places in different rooms that lead straight to each other.
    for (SDK::AActor* actor : points) {
        const int a = room(actor);
        if (a < 0) continue;
        const auto* point = static_cast<SDK::AThreatAwarenessActor*>(actor);
        const int count = std::min(point->PathableThreatAwarenessActors.Num(), 64);
        for (int i = 0; i < count; ++i) {
            const SDK::AActor* other = point->PathableThreatAwarenessActors[i];
            if (!game::IsAlive(other)) continue;
            const int b = room(other);
            if (b < 0 || b == a || joined(a, b)) continue;
            const Vec3 here = game::Location(actor), there = game::Location(other);
            Way way;
            way.middle = {(here.x + there.x) / 2, (here.y + there.y) / 2, (here.z + there.z) / 2};
            way.normal = Unit({here.x - there.x, here.y - there.y, 0});
            add(way, a, b);
        }
    }
    Log("Rooms: %zu from %zu places, %d doors and %zu openings between them", g_building.points.size(), points.size(),
        doors, g_building.ways.size() - static_cast<std::size_t>(doors));
}

}  // namespace

const Building& Get(SDK::UWorld* world) {
    if (!g_gathered) {
        g_gathered = true;  // once a level, whether or not it works
        g_building = {};
        // A fault leaves no rooms: nobody moves between them, the rest goes on.
        if (!parts::Run(parts::Part::Rooms, "reading the level's rooms", [&] { Gather(world); })) g_building = {};
    }
    return g_building;
}

int RoomOf(SDK::UWorld* world, const Vec3& at) {
    const Building& building = Get(world);
    int best = -1;
    float nearest = kFarthest;
    for (std::size_t room = 0; room < building.points.size(); ++room) {
        for (const Vec3& point : building.points[room]) {
            if (std::fabs(point.z - at.z) > kFloorApart) continue;
            const float distance = std::hypot(point.x - at.x, point.y - at.y);
            if (distance < nearest) {
                nearest = distance;
                best = static_cast<int>(room);
            }
        }
    }
    return best;
}

Vec3 SideOf(const Building& building, int way, int room, float off) {
    const Way& w = building.ways[static_cast<std::size_t>(way)];
    const float sign = building.portals[static_cast<std::size_t>(way)].a == room ? 1.0f : -1.0f;
    return {w.middle.x + w.normal.x * sign * off, w.middle.y + w.normal.y * sign * off, w.middle.z};
}

void Reset() {
    g_building = {};
    g_gathered = false;
}

}  // namespace mod::rooms
