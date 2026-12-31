#include "neoai/throwing.h"

#include <algorithm>
#include <cmath>

#include "neoai/tuning.h"

namespace neoai::throwing {
namespace {

constexpr float kDegrees = 57.29578f;
// How the game has it fly (AThrownItem, docs/stock-ai/tactics.md, 4).
constexpr float kFrame = 1.0f / 30.0f;  // a slow one: the fewer frames, the longer it takes
constexpr float kStartSpeed = 1500.0f, kTopSpeed = 2500.0f, kGain = 2500.0f;
constexpr int kHandLegs = 12;           // points of the game's own path from the hand to the doorway
constexpr float kLeg = 100.0f;          // cm between the points of ours
constexpr int kFewestLegs = 3, kMostLegs = 10;
constexpr float kOverFloor = 25.0f;     // it is let fall from here
constexpr float kFallSeconds = 0.25f;
// How far an arc rises above the straight line, as a share of its length: flat, then over furniture.
constexpr float kLifts[] = {0.05f, 0.12f, 0.2f};
constexpr float kMostLift = 90.0f;
constexpr float kLeastDepth = 100.0f;   // straight in from the wall the door is in
// Places tried apart from the room's own: that far in, and that much to either side of straight.
constexpr float kFanDepths[] = {250.0f, 400.0f, 550.0f, 700.0f, 850.0f};
constexpr float kFanDegrees[] = {0.0f, 20.0f, -20.0f, 40.0f, -40.0f, 58.0f, -58.0f};
constexpr int kMostLooks = 60;
constexpr float kShort[] = {1.0f, 0.85f, 0.7f, 0.55f, 0.4f};  // of the way to where it is wanted

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

float Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

Vec3 Between(const Vec3& a, const Vec3& b, float share) {
    return {a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share, a.z + (b.z - a.z) * share};
}

float Depth(const Throw& t, const Vec3& at) {
    return (at.x - t.doorway.x) * t.inward.x + (at.y - t.doorway.y) * t.inward.y;
}

// Degrees between the way somebody faces and the doorway.
float Off(const Vec3& facing, const Vec3& from, const Vec3& to) {
    const float x = to.x - from.x, y = to.y - from.y;
    const float lengths = std::hypot(x, y) * std::hypot(facing.x, facing.y);
    if (lengths < 1e-3f) return 0;
    return std::acos(std::clamp((x * facing.x + y * facing.y) / lengths, -1.0f, 1.0f)) * kDegrees;
}

bool Within(const Throw& t, const Vec3& at) {
    const auto& n = GetTuning().throwing;
    const float far = Flat(t.doorway, at);
    return far >= n.nearestCm && far <= n.farthestCm && Depth(t, at) >= kLeastDepth;
}

bool OnFriends(const Throw& t, const Vec3& at) {
    return std::any_of(t.friends.begin(), t.friends.end(), [&](const Vec3& one) {
        return Depth(t, one) > 0 && Flat(one, at) < GetTuning().throwing.friendCm;
    });
}

std::vector<Vec3> Arc(const Vec3& from, const Vec3& spot, float lift) {
    const Vec3 to{spot.x, spot.y, spot.z + kOverFloor};
    const float length = Length({to.x - from.x, to.y - from.y, to.z - from.z});
    const float rise = std::min(length * lift, kMostLift);
    const int legs = std::clamp(static_cast<int>(std::lround(length / kLeg)), kFewestLegs, kMostLegs);
    std::vector<Vec3> flight;
    for (int i = 1; i <= legs; ++i) {
        const float share = static_cast<float>(i) / static_cast<float>(legs);
        Vec3 at = Between(from, to, share);
        at.z += 4.0f * rise * share * (1.0f - share);
        flight.push_back(at);
    }
    return flight;
}

bool Free(const World& world, const Vec3& from, const std::vector<Vec3>& flight) {
    Vec3 last = from;
    for (const Vec3& next : flight) {
        if (!world.clear(last, next)) return false;
        last = next;
    }
    return true;
}

// Everywhere worth a try, the nearest to where it is wanted first.
std::vector<Vec3> Places(const Throw& t, const Vec3& wanted) {
    const float farthest = GetTuning().throwing.farthestCm;
    std::vector<Vec3> places;
    const float far = std::max(Flat(t.doorway, wanted), 1.0f);
    for (const float share : kShort) places.push_back(Between(t.doorway, wanted, share * std::min(1.0f, farthest / far)));
    places.insert(places.end(), t.room.begin(), t.room.end());
    const Vec3 aside{-t.inward.y, t.inward.x, 0};
    for (const float depth : kFanDepths) {
        for (const float degrees : kFanDegrees) {
            const float in = depth * std::cos(degrees / kDegrees), off = depth * std::sin(degrees / kDegrees);
            places.push_back({t.doorway.x + t.inward.x * in + aside.x * off,
                              t.doorway.y + t.inward.y * in + aside.y * off, wanted.z});
        }
    }
    std::erase_if(places, [&](const Vec3& at) { return !Within(t, at); });
    std::stable_sort(places.begin(), places.end(),
                     [&](const Vec3& a, const Vec3& b) { return Flat(a, wanted) < Flat(b, wanted); });
    return places;
}

// The place nearest to `wanted`, no further off it than `within`, that a throw gets to.
bool Reach(const Throw& t, const World& world, const Vec3& wanted, float within, Plan& plan) {
    int looks = kMostLooks;
    int tries = static_cast<int>(GetTuning().throwing.tries);
    for (const Vec3& place : Places(t, wanted)) {
        if (Flat(place, wanted) > within || tries <= 0 || looks <= 0) break;
        if (OnFriends(t, place)) continue;
        const std::optional<Vec3> floor = world.floor(place);
        if (!floor || !Within(t, *floor) || Flat(*floor, wanted) > within || OnFriends(t, *floor)) continue;
        // Round a corner no arc gets there either, and one line is cheaper to ask for than three arcs.
        --looks;
        if (!world.clear(t.doorway, {floor->x, floor->y, t.doorway.z})) continue;
        --tries;
        for (const float lift : kLifts) {
            std::vector<Vec3> flight = Arc(t.doorway, *floor, lift);
            if (FlightSeconds(t.hand, t.doorway, flight) + kFallSeconds > t.fuse) break;
            if (!Free(world, t.doorway, flight)) continue;
            plan.ours = true;
            plan.spot = *floor;
            const Vec3& first = flight.front();
            const Vec3 way{first.x - t.doorway.x, first.y - t.doorway.y, first.z - t.doorway.z};
            const float length = std::max(Length(way), 1e-3f);
            plan.heading = {way.x / length, way.y / length, way.z / length};
            plan.flight = std::move(flight);
            return true;
        }
    }
    return false;
}

// Where most of those worth aiming at are together.
std::optional<Vec3> Suspects(const Throw& t) {
    const auto& n = GetTuning().throwing;
    const auto counts = [&](const Known& one) { return one.behind && one.doubt <= n.doubtCm; };
    std::optional<Vec3> best;
    float most = 0;
    for (const Known& middle : t.known) {
        if (!counts(middle)) continue;
        float weight = 0;
        Vec3 sum;
        for (const Known& other : t.known) {
            if (!counts(other) || Flat(middle.at, other.at) > n.togetherCm) continue;
            const float share = 1.0f - 0.5f * other.doubt / std::max(n.doubtCm, 1.0f);  // the surer, the more
            weight += share;
            sum = {sum.x + other.at.x * share, sum.y + other.at.y * share, sum.z + other.at.z * share};
        }
        if (weight > most) {
            most = weight;
            best = Vec3{sum.x / weight, sum.y / weight, sum.z / weight};
        }
    }
    return best;
}

}  // namespace

const char* Name(Grenade grenade) {
    switch (grenade) {
        case Grenade::Flash: return "flashbang";
        case Grenade::NineBang: return "9-bang";
        case Grenade::Stinger: return "stinger";
        case Grenade::Gas: return "CS gas";
        case Grenade::Other: break;
    }
    return "other grenade";
}

DoorView JudgeDoor(const Vec3& doorway, std::span<const float> looks, std::span<const Known> known) {
    const auto& n = GetTuning().throwing;
    // How long ago enough of what is by the door had been seen.
    std::vector<float> ages;
    for (const float look : looks) {
        if (look >= 0) ages.push_back(look);
    }
    std::sort(ages.begin(), ages.end());
    const auto enough = static_cast<std::size_t>(std::ceil(n.sweptShare * static_cast<float>(looks.size()) - 1e-3f));
    const bool swept = !looks.empty() && enough > 0 && ages.size() >= enough && ages[enough - 1] <= n.freshSeconds;

    bool doubtful = false;
    for (const Known& one : known) {
        const float off = Flat(one.at, doorway);
        if (one.seen && one.age <= n.freshSeconds) {
            if (!one.behind) continue;
            if (off <= n.holdingCm) return {Door::Held, "a suspect was seen near it"};
            if (one.facing && Off(*one.facing, one.at, doorway) <= n.watchingDegrees) {
                return {Door::Held, "a suspect was seen turned to it"};
            }
            continue;
        }
        // Heard, or seen long ago: they may be anywhere round that place. Had they been by the door at
        // the last look at it, they would have been seen there.
        if (off - one.doubt <= n.holdingCm && !(swept && ages[enough - 1] < one.age)) doubtful = true;
    }
    if (doubtful) return {Door::Unknown, "a suspect not in view may be by it"};
    if (!swept) return {Door::Unknown, "nobody has had a look at what is by it"};
    return {Door::Free, "seen, and nobody is holding it"};
}

float FlightSeconds(float hand, const Vec3& doorway, std::span<const Vec3> flight) {
    float seconds = 0, speed = kStartSpeed;
    const auto fly = [&](float length) {
        // A leg takes whole frames: it never flies past one point towards the next.
        do {
            speed = std::min(speed + kGain * kFrame, kTopSpeed);
            length -= speed * kFrame;
            seconds += kFrame;
        } while (length > 10.0f);
    };
    for (int i = 0; i < kHandLegs; ++i) fly(hand / kHandLegs);
    Vec3 last = doorway;
    for (const Vec3& next : flight) {
        fly(Length({next.x - last.x, next.y - last.y, next.z - last.z}));
        last = next;
    }
    return seconds;
}

Plan Choose(const Throw& t, const World& world) {
    const auto& n = GetTuning().throwing;
    Plan plan;
    plan.door = JudgeDoor(t.doorway, t.looks, t.known);
    const auto game = [&](const char* why) {
        plan.ours = false;
        plan.why = why;
        return plan;
    };
    if (t.grenade == Grenade::Other) return game("not a kind that is aimed");
    if (t.room.empty()) return game("the room behind the door is not known");
    const bool blinds = t.grenade == Grenade::Flash || t.grenade == Grenade::NineBang;
    if (blinds && plan.door.door != Door::Free) return game("stays by the door, which may be held");

    if (const std::optional<Vec3> wanted = Suspects(t)) {
        if (Flat(*wanted, t.doorway) < n.nearestCm) return game("the suspects are right by the door");
        if (Reach(t, world, *wanted, n.besideCm, plan)) {
            plan.atSuspects = true;
            plan.why = "near the suspects";
            return plan;
        }
    }
    Vec3 middle;
    for (const Vec3& place : t.room) middle = {middle.x + place.x, middle.y + place.y, middle.z + place.z};
    const auto count = static_cast<float>(t.room.size());
    middle = {middle.x / count, middle.y / count, middle.z / count};
    if (Reach(t, world, middle, 1e9f, plan)) {
        plan.why = "as near the middle of the room as it gets";
        return plan;
    }
    return game("nothing deeper in the room can be reached");
}

}  // namespace neoai::throwing
