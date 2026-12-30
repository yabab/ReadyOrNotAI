// Ways through a building: rooms joined by doors and openings.
#include <algorithm>
#include <cmath>
#include <map>
#include <queue>

#include "neoai/tactics.h"

namespace neoai {
namespace {

float Walk(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y) + std::fabs(a.z - b.z);
}

bool Touches(const Portal& portal, int room) { return portal.a == room || portal.b == room; }
int Beyond(const Portal& portal, int room) { return portal.a == room ? portal.b : portal.a; }

float TollOf(const std::vector<float>& tolls, std::size_t portal) { return portal < tolls.size() ? tolls[portal] : 0.0f; }

// Ways to each room from `start`, counted in portals passed; rooms not reached are absent.
// `closed`, when not -1, is a room that may not be entered.
std::map<int, int> Hops(const std::vector<Portal>& portals, int start, int closed, const std::vector<float>& tolls) {
    std::map<int, int> hops{{start, 0}};
    std::queue<int> next;
    next.push(start);
    while (!next.empty()) {
        const int room = next.front();
        next.pop();
        for (std::size_t i = 0; i < portals.size(); ++i) {
            const Portal& portal = portals[i];
            if (!Touches(portal, room) || TollOf(tolls, i) < 0) continue;
            const int other = Beyond(portal, room);
            if (other < 0 || other == closed || hops.count(other)) continue;
            hops[other] = hops[room] + 1;
            next.push(other);
        }
    }
    return hops;
}

}  // namespace

Route FindRoute(const std::vector<Portal>& portals, int fromRoom, const Vec3& from, int toRoom,
                const Vec3& to, int avoid, const std::vector<float>& tolls) {
    Route route;
    if (fromRoom < 0 || toRoom < 0) return route;
    if (fromRoom == toRoom) {
        route.found = true;
        route.length = Walk(from, to);
        return route;
    }
    // Shortest walk over portals: a node is a portal gone through into one of its rooms.
    struct Node {
        float cost;
        int portal, room, before;  // before: index into `reached`
        bool operator<(const Node& other) const { return cost > other.cost; }
    };
    std::priority_queue<Node> open;
    std::vector<Node> reached;
    std::map<std::pair<int, int>, float> best;
    auto offer = [&](int portal, int room, float cost, int before) {
        const auto key = std::make_pair(portal, room);
        const auto found = best.find(key);
        if (found != best.end() && found->second <= cost) return;
        best[key] = cost;
        open.push({cost, portal, room, before});
    };
    const int count = static_cast<int>(portals.size());
    for (int i = 0; i < count; ++i) {
        const Portal& portal = portals[static_cast<std::size_t>(i)];
        const float toll = TollOf(tolls, static_cast<std::size_t>(i));
        if (i != avoid && toll >= 0 && Touches(portal, fromRoom)) {
            offer(i, Beyond(portal, fromRoom), Walk(from, portal.middle) + toll, -1);
        }
    }
    float shortest = -1;
    int last = -1;
    while (!open.empty()) {
        const Node node = open.top();
        open.pop();
        if (shortest >= 0 && node.cost >= shortest) break;
        const auto key = std::make_pair(node.portal, node.room);
        if (node.cost > best[key]) continue;
        reached.push_back(node);
        const int here = static_cast<int>(reached.size()) - 1;
        const Vec3 at = portals[static_cast<std::size_t>(node.portal)].middle;
        if (node.room == toRoom) {
            const float total = node.cost + Walk(at, to);
            if (shortest < 0 || total < shortest) {
                shortest = total;
                last = here;
            }
            continue;
        }
        for (int i = 0; i < count; ++i) {
            const Portal& portal = portals[static_cast<std::size_t>(i)];
            const float toll = TollOf(tolls, static_cast<std::size_t>(i));
            if (i == avoid || i == node.portal || toll < 0 || !Touches(portal, node.room)) continue;
            offer(i, Beyond(portal, node.room), node.cost + Walk(at, portal.middle) + toll, here);
        }
    }
    if (last < 0) return route;
    route.found = true;
    route.length = shortest;
    for (int i = last; i >= 0; i = reached[static_cast<std::size_t>(i)].before) {
        route.portals.push_back(reached[static_cast<std::size_t>(i)].portal);
    }
    std::reverse(route.portals.begin(), route.portals.end());
    return route;
}

int FartherRoom(const std::vector<Portal>& portals, int self, const Vec3& from, int enemy,
                const std::vector<float>& tolls) {
    if (self < 0 || enemy < 0 || self == enemy) return -1;
    const std::map<int, int> fromEnemy = Hops(portals, enemy, -1, {});
    const std::map<int, int> ours = Hops(portals, self, enemy, tolls);
    const auto here = fromEnemy.find(self);
    if (here == fromEnemy.end()) return -1;
    int best = -1, bestHops = here->second, bestExits = 0;
    float bestWalk = 0;
    for (const auto& [room, unused] : ours) {
        const auto far = fromEnemy.find(room);
        if (far == fromEnemy.end() || far->second <= here->second) continue;
        int exits = 0;
        Vec3 way{};
        for (const Portal& portal : portals) {
            if (!Touches(portal, room)) continue;
            ++exits;
            way = portal.middle;
        }
        const float walk = Walk(from, way);
        const bool better = best < 0 || far->second > bestHops ||
                            (far->second == bestHops && (exits < bestExits || (exits == bestExits && walk < bestWalk)));
        if (better) {
            best = room;
            bestHops = far->second;
            bestExits = exits;
            bestWalk = walk;
        }
    }
    return best;
}

}  // namespace neoai
