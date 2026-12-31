#include "breachthrow.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <neoai/throwing.h>
#include <neoai/tuning.h>

#include "config.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "rooms.h"

namespace mod::breachthrow {
namespace {

namespace rules = neoai::throwing;
using neoai::Vec3;
using parts::Part;

// ---- The game's own, build 5.3.2 (v1.6.1); docs/stock-ai/hooks.md -------------------------------

// ABaseGrenade, virtual slot 228: a grenade leaves the hand of an AI. Two tables hold it, those of
// ABaseGrenade and ABaseGasGrenade, and nothing calls it directly (scripts/research/check_breach_throw.py).
constexpr std::uintptr_t kReleaseRva = 0x49A9350;
constexpr const char* kReleaseBytes = "40 55 56 41 54 41 55 48 8D 6C 24 98 48 81 EC 68 01 00 00";
using ReleaseFn = void(__fastcall*)(SDK::ABaseGrenade* item, void* from, SDK::FVector* ahead, SDK::FVector* through,
                                    std::uint8_t steep);
ReleaseFn g_release = nullptr;

constexpr std::size_t kThroughPoint = 0x308;   // UThrowItemThroughDoorActivity: the middle of the doorway
constexpr std::size_t kMirroring = 0x2C8;      // UMirrorUnderDoorActivity: the mirror is under the door
constexpr std::size_t kTeamState = 0x248;      // UTeamBaseActivity: its order's data
constexpr std::size_t kOrderThrow = 0xE8;      // the order's data: the activity of whoever throws
constexpr std::size_t kOrderBreach = 0x108;    // ...EDoorBreachType

// A TArray as it lies in memory.
struct Points {
    SDK::FVector* data;
    std::int32_t num, max;
};
static_assert(sizeof(SDK::FVector) == 24);

template <class T>
T Read(const void* object, std::size_t at) {
    T value;
    std::memcpy(&value, static_cast<const std::uint8_t*>(object) + at, sizeof value);
    return value;
}

// ---- What the team has seen -----------------------------------------------------------------------

constexpr double kLookEvery = 0.25;     // s between looks of the same eyes at the same thing
constexpr float kNearDoor = 600.0f;     // cm: from further off nobody looks into the room behind a door
constexpr float kHalfView = 50.0f;      // degrees either side of where they look
constexpr float kHalfWand = 40.0f;
constexpr float kHalfMirror = 90.0f;    // it is turned from side to side
constexpr float kFarthestSeen = 3000.0f;
constexpr int kDoorTraces = 8, kPeopleTraces = 14;
constexpr int kLooksPerFrame = 3;
constexpr float kAjar = 5.0f;           // degrees
constexpr float kJustInside = 45.0f;    // cm beyond the middle of the doorway
constexpr float kMirrorDown = 60.0f;    // cm below that middle: the mirror's place, as the game traces from it
constexpr float kOffWall = 35.0f;
// Round from straight in, for the places by the door that have to be looked at.
constexpr float kRound[] = {-85.0f, -55.0f, -22.0f, 22.0f, 55.0f, 85.0f};

enum class With { Eyes, Wand, Mirror };
struct Look {
    With with = With::Eyes;
    neoai::ActorId who = 0;
    int way = -1;  // the door looked through; -1: at whoever is in view
};
struct View {
    Vec3 from, ahead;
    float half = 0;
    SDK::AActor* past = nullptr;  // the door it is held under
};
struct Beyond {  // the places by one side of a door, and when somebody last saw each
    std::vector<Vec3> at;
    std::vector<double> seen;
};
struct Spotted {
    Vec3 at, facing;
    double when = -100;
};

Roster* g_roster = nullptr;
SDK::UWorld* g_world = nullptr;
bool g_change = false;
std::vector<Look> g_looks;
double g_nextLooks = 0;
std::map<std::pair<int, int>, Beyond> g_beyond;       // by way and room
std::map<neoai::ActorId, Spotted> g_spotted;          // by you, by your wand and by officers' mirrors

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// The room on the other side of a way from `at`.
int RoomBeyond(const rooms::Building& building, int way, const Vec3& at) {
    const rooms::Way& w = building.ways[static_cast<std::size_t>(way)];
    const neoai::Portal& portal = building.portals[static_cast<std::size_t>(way)];
    const bool inA = (at.x - w.middle.x) * w.normal.x + (at.y - w.middle.y) * w.normal.y > 0;
    return inA ? portal.b : portal.a;
}

Vec3 Inward(const rooms::Building& building, int way, int room) {
    const rooms::Way& w = building.ways[static_cast<std::size_t>(way)];
    const float sign = building.portals[static_cast<std::size_t>(way)].a == room ? 1.0f : -1.0f;
    return {w.normal.x * sign, w.normal.y * sign, 0};
}

SDK::ADoor* DoorOf(const rooms::Building& building, int way) {
    const rooms::Way& w = building.ways[static_cast<std::size_t>(way)];
    return w.door && game::IsAlive(w.door, w.doorIndex) ? w.door : nullptr;
}

int WayOf(const rooms::Building& building, const SDK::ADoor* door) {
    const SDK::ADoor* other = game::IsAlive(door->DriveSubDoor) ? door->DriveSubDoor : nullptr;
    int beside = -1;  // the other leaf of a double door may be the one that knows its rooms
    for (std::size_t i = 0; i < building.ways.size(); ++i) {
        const SDK::ADoor* here = building.ways[i].door;
        if (here == door) return static_cast<int>(i);
        if (here && here == other) beside = static_cast<int>(i);
    }
    return beside;
}

bool SeenThrough(SDK::ADoor* door) {
    const auto open = [](SDK::ADoor* leaf) {
        return game::IsAlive(leaf) && (std::fabs(leaf->OpenCloseAmount) > kAjar || leaf->IsDoorBroken());
    };
    return open(door) || open(door->DriveSubDoor);
}

// What is by the door on that side: along the wall to either hand, and round to straight in, each
// as far as the room goes or as a suspect there would count as holding the door.
Beyond& PlacesBeyond(SDK::UWorld* world, const rooms::Building& building, int way, int room) {
    Beyond& beyond = g_beyond[{way, room}];
    if (!beyond.at.empty()) return beyond;
    SDK::ADoor* door = DoorOf(building, way);
    const Vec3 inside = rooms::SideOf(building, way, room, kJustInside);
    const Vec3 in = Inward(building, way, room);
    const float reach = neoai::GetTuning().throwing.holdingCm;
    for (const float degrees : kRound) {
        const float angle = degrees / 57.29578f;
        const Vec3 to{in.x * std::cos(angle) - in.y * std::sin(angle), in.x * std::sin(angle) + in.y * std::cos(angle), 0};
        const Vec3 end{inside.x + to.x * reach, inside.y + to.y * reach, inside.z};
        float length = reach;
        SDK::FHitResult hit{};
        if (game::LineHit(world, inside, end, door, door ? door->DriveSubDoor : nullptr, hit)) {
            length = Flat(inside, game::ToCore(hit.ImpactPoint));
        }
        length -= kOffWall;
        const auto add = [&](float off) { beyond.at.push_back({inside.x + to.x * off, inside.y + to.y * off, inside.z}); };
        add(std::max(length, 0.0f));
        if (std::fabs(degrees) > 80.0f && length > 200.0f) add(length / 2);
    }
    beyond.seen.assign(beyond.at.size(), -1.0);
    return beyond;
}

SDK::ASWATController* ControllerOf(const Agent& agent) {
    if (!agent.ai || agent.role != neoai::Role::Swat || !game::IsAlive(agent.actor, agent.index)) return nullptr;
    auto* controller = agent.actor->Controller;
    return game::IsAlive(controller) && game::IsA(controller, SDK::ASWATController::StaticClass())
               ? static_cast<SDK::ASWATController*>(controller)
               : nullptr;
}

// The door an officer has a mirror under now, looking for people and not only for a trap on it.
SDK::ADoor* Mirrored(const Agent& agent) {
    SDK::ASWATController* controller = ControllerOf(agent);
    if (!controller) return nullptr;
    const SDK::UMirrorUnderDoorActivity* mirror = controller->MirrorUnderDoorActivity;
    if (!game::IsAlive(mirror) || controller->CurrentActivity != mirror || !Read<bool>(mirror, kMirroring)) return nullptr;
    const auto kind = static_cast<int>(mirror->MirrorContactType);
    return (kind == 0 || kind == 3) && game::IsAlive(mirror->Door) ? mirror->Door : nullptr;
}

const SDK::AOptiwand* WandOf(const Agent& agent) {
    const SDK::ABaseItem* held = agent.actor->GetEquippedItem();
    if (!game::IsAlive(held) || !game::IsA(held, SDK::AOptiwand::StaticClass())) return nullptr;
    const auto* wand = static_cast<const SDK::AOptiwand*>(held);
    const bool under = (wand->bMirorring || wand->bRepMirroring) && game::IsAlive(wand->LastUsedDoor);
    return under && game::IsAlive(wand->SceneCapture2D) ? wand : nullptr;
}

std::optional<View> ViewOf(const Look& look, const Agent& agent) {
    View view;
    if (look.with == With::Wand) {
        const SDK::AOptiwand* wand = WandOf(agent);
        if (!wand) return std::nullopt;
        view.from = game::ToCore(wand->SceneCapture2D->K2_GetComponentLocation());
        view.ahead = game::ToCore(wand->SceneCapture2D->GetForwardVector());
        view.half = kHalfWand;
        view.past = wand->LastUsedDoor;
        return view;
    }
    if (look.with == With::Mirror) {
        SDK::ADoor* door = Mirrored(agent);
        const rooms::Building& building = rooms::Get(g_world);
        const int way = door ? WayOf(building, door) : -1;
        if (way < 0) return std::nullopt;
        const int room = RoomBeyond(building, way, agent.location);
        view.from = rooms::SideOf(building, way, room, kJustInside);
        view.from.z -= kMirrorDown;
        view.ahead = Inward(building, way, room);
        view.half = kHalfMirror;
        view.past = door;
        return view;
    }
    if (agent.Blinded()) return std::nullopt;
    view.from = game::Eyes(agent.actor);
    view.ahead = game::ViewDirection(agent.actor);
    view.half = kHalfView;
    return view;
}

// Who looks at what for the next round: officers and you through the doors near by, you at whoever
// is in view (the officers' own sight is in their memory), and a mirror at both.
void Plan(SDK::UWorld* world, const Roster& roster) {
    const rooms::Building& building = rooms::Get(world);
    bool officers = false;
    for (const Agent* agent : roster.All()) officers |= agent->ai && agent->role == neoai::Role::Swat && agent->Active();
    if (!officers) return;
    for (const Agent* agent : roster.All()) {
        const bool officer = agent->ai && agent->role == neoai::Role::Swat;
        if (!(officer || agent->role == neoai::Role::Player) || !agent->Active()) continue;
        if (!game::IsAlive(agent->actor, agent->index)) continue;
        for (std::size_t i = 0; i < building.ways.size(); ++i) {
            const rooms::Way& way = building.ways[i];
            if (!way.door || Flat(way.middle, agent->location) > kNearDoor) continue;
            if (rooms::OtherFloor(way.middle, agent->location)) continue;
            SDK::ADoor* door = DoorOf(building, static_cast<int>(i));
            if (door && SeenThrough(door)) g_looks.push_back({With::Eyes, agent->id, static_cast<int>(i)});
        }
        if (!officer) g_looks.push_back({With::Eyes, agent->id, -1});
        const SDK::AOptiwand* wand = officer ? nullptr : WandOf(*agent);
        const SDK::ADoor* under = officer ? Mirrored(*agent) : wand ? wand->LastUsedDoor : nullptr;
        const int way = under ? WayOf(building, under) : -1;
        if (way < 0) continue;
        const With with = officer ? With::Mirror : With::Wand;
        g_looks.push_back({with, agent->id, way});
        g_looks.push_back({with, agent->id, -1});
    }
}

void Take(SDK::UWorld* world, const Roster& roster, const Look& look, double now) {
    Agent* agent = roster.ById(look.who);
    if (!agent || !agent->Active() || !game::IsAlive(agent->actor, agent->index)) return;
    const std::optional<View> view = ViewOf(look, *agent);
    if (!view) return;
    if (look.way >= 0) {
        const rooms::Building& building = rooms::Get(world);
        const int room = RoomBeyond(building, look.way, agent->location);
        Beyond& beyond = PlacesBeyond(world, building, look.way, room);
        for (std::size_t i = 0; i < beyond.at.size(); ++i) {
            if (game::BearingDegrees(view->ahead, view->from, beyond.at[i]) > view->half) continue;
            if (game::ClearLine(world, view->from, beyond.at[i], agent->actor, view->past)) beyond.seen[i] = now;
        }
        return;
    }
    for (Agent* other : roster.All()) {
        if (other->down || !IsThreat(*agent, *other) || !game::IsAlive(other->actor, other->index)) continue;
        if (game::Distance(view->from, other->location) > kFarthestSeen) continue;
        if (game::BearingDegrees(view->ahead, view->from, other->location) > view->half) continue;
        if (game::VisibleFraction(world, view->from, agent->actor, other->actor) <= 0.05f) continue;
        g_spotted[other->id] = {other->location, game::Forward(other->actor), now};
    }
}

// ---- The throw ------------------------------------------------------------------------------------

struct Thrown {  // for the log, until it goes off
    const SDK::UObject* item = nullptr;
    std::string who, kind;
    Vec3 doorway, inward, spot;
    bool ours = false;
};
std::vector<Thrown> g_thrown;

constexpr float kGrenadeRadius = 6.0f;
constexpr float kNearestFloor = 80.0f;  // cm from the place asked about

rules::Grenade KindOf(const SDK::ABaseGrenade* item) {
    switch (item->Type) {
        case SDK::EGrenadeType::Flashbang: return rules::Grenade::Flash;
        case SDK::EGrenadeType::NineBang: return rules::Grenade::NineBang;
        case SDK::EGrenadeType::Stinger: return rules::Grenade::Stinger;
        case SDK::EGrenadeType::Gas: return rules::Grenade::Gas;
        default: return rules::Grenade::Other;
    }
}

struct Thrower {
    Agent* agent = nullptr;
    SDK::UThrowGrenadeThroughDoorActivity* activity = nullptr;
};

// The officer who is throwing this grenade through a door: the item is the one that activity took out,
// and it goes through the point that activity set. A throw at a place shares neither.
Thrower ThrowerOf(const SDK::ABaseGrenade* item, const Vec3& through) {
    for (Agent* agent : g_roster->All()) {
        const SDK::ASWATController* controller = ControllerOf(*agent);
        if (!controller) continue;
        SDK::UThrowGrenadeThroughDoorActivity* activity = controller->ThrowGrenadeThroughDoorActivity;
        if (!game::IsAlive(activity) || activity->ThrownItem != item || !game::IsAlive(activity->Door)) continue;
        if (game::Distance(game::ToCore(Read<SDK::FVector>(activity, kThroughPoint)), through) > 5.0f) {
            Log("Breach throw: %s throws at something else than the doorway; left to the game", game::Name(agent->actor).c_str());
            continue;
        }
        return {agent, activity};
    }
    return {};
}

// All the officers know between them, with what you and the mirrors have seen: the newest of each.
std::vector<rules::Known> Known(SDK::UWorld* world, const Agent& thrower, const rooms::Building& building, int way,
                                int room, double now, std::string* said) {
    std::map<neoai::ActorId, rules::Known> all;
    const auto add = [&](neoai::ActorId id, const rules::Known& one) {
        const auto [entry, fresh] = all.try_emplace(id, one);
        if (!fresh && one.age < entry->second.age) entry->second = one;
    };
    for (const Agent* officer : g_roster->All()) {
        if (!officer->ai || officer->role != neoai::Role::Swat || !officer->Active()) continue;
        for (const neoai::Contact& contact : officer->memory.Contacts(now)) {
            rules::Known one;
            one.at = contact.believedLocation;
            one.doubt = contact.uncertaintyRadius;
            one.seen = !contact.byEar && contact.lastSeen >= 0;
            const double when = one.seen ? contact.lastSeen : std::max({contact.lastSeen, contact.lastHeard, contact.lastReported});
            one.age = static_cast<float>(now - when);
            const auto sight = officer->sights.find(contact.id);
            if (one.seen && sight != officer->sights.end()) one.facing = sight->second.facing;
            add(contact.id, one);
        }
    }
    const auto& memory = neoai::GetTuning().memory;
    for (const auto& [id, spotted] : g_spotted) {
        rules::Known one;
        one.at = spotted.at;
        one.age = static_cast<float>(now - spotted.when);
        one.doubt = memory.sightRadius + memory.uncertaintyGrowth * one.age;
        one.seen = true;
        one.facing = spotted.facing;
        add(id, one);
    }
    const Vec3 inside = rooms::SideOf(building, way, room, kJustInside), in = Inward(building, way, room);
    // The room's places are few and far between: by the door, being in sight of it says it as well.
    const auto behind = [&](const Vec3& at) {
        if (rooms::OtherFloor(at, inside)) return false;
        if (rooms::RoomOf(world, at) == room) return true;
        return Flat(at, inside) <= neoai::GetTuning().throwing.holdingCm &&
               (at.x - inside.x) * in.x + (at.y - inside.y) * in.y > -kJustInside &&
               game::ClearLine(world, inside, at, building.ways[static_cast<std::size_t>(way)].door, nullptr);
    };
    std::vector<rules::Known> known;
    for (auto& [id, one] : all) {
        const Agent* other = g_roster->ById(id);
        if (!other || other->down || other->compliant || !IsThreat(thrower, *other)) continue;
        one.behind = behind(one.at);
        known.push_back(one);
        if (said && one.behind) {
            char text[160];
            snprintf(text, sizeof text, "%s%s %s %.1f s ago, within %.0f cm", said->empty() ? "" : "; ",
                     game::Name(other->actor).c_str(), one.seen ? "seen" : "heard", one.age, one.doubt);
            *said += text;
        }
    }
    return known;
}

// Whether a grenade gets from one point to the other. It passes people by: nothing stops it in flight.
bool Flies(SDK::UWorld* world, const Vec3& from, const Vec3& to, SDK::AActor* thrower, SDK::AActor* item) {
    SDK::AActor* ignored = item;
    for (int i = 0; i < 3; ++i) {
        SDK::FHitResult hit{};
        if (!game::SphereHit(world, from, to, kGrenadeRadius, thrower, ignored, hit)) return true;
        SDK::UPrimitiveComponent* part = hit.Component.Get();
        SDK::AActor* owner = game::IsAlive(part) ? part->GetOwner() : nullptr;
        if (!game::IsAlive(owner) || owner == ignored || !game::IsA(owner, SDK::AReadyOrNotCharacter::StaticClass())) return false;
        ignored = owner;
    }
    return false;
}

std::string OrderOf(const Thrower& thrower) {
    static constexpr const char* kNames[] = {"no", "open", "move and clear", "kick", "shotgun", "ram", "C2", "leader", "custom"};
    std::string text = static_cast<SDK::AReadyOrNotCharacter*>(thrower.agent->actor)->GetTeam() ==
                               SDK::ETeamType::TT_SERT_RED ? "red team" : "blue team";
    for (const Agent* agent : g_roster->All()) {
        const SDK::ASWATController* controller = ControllerOf(*agent);
        const SDK::UObject* breach = controller ? controller->BreachAndClearActivity : nullptr;
        if (!game::IsAlive(breach)) continue;
        const auto* data = Read<const std::uint8_t*>(breach, kTeamState);
        if (!data || Read<const void*>(data, kOrderThrow) != thrower.activity) continue;
        const std::uint8_t type = data[kOrderBreach];
        return text + ", " + (type < std::size(kNames) ? kNames[type] : "unknown") + " order";
    }
    return text + ", order not found";
}

bool On() { return g_change && Cfg().grenadesDeeper; }

// What is to become of a grenade leaving somebody's hand. Nothing when it is no breach throw.
std::optional<rules::Plan> Decide(SDK::ABaseGrenade* item, const Vec3& through) {
    if (!g_roster || !g_world || !game::IsAlive(item)) return std::nullopt;
    if (!On() && !Cfg().log) return std::nullopt;
    const perf::Scope timed;
    const Thrower thrower = ThrowerOf(item, through);
    if (!thrower.agent) return std::nullopt;
    const double now = game::Time(g_world);
    SDK::ADoor* door = thrower.activity->Door;
    const rooms::Building& building = rooms::Get(g_world);
    const int way = WayOf(building, door);

    rules::Throw t;
    t.grenade = KindOf(item);
    t.doorway = through;
    t.fuse = item->DetonationTime;
    if (game::IsAlive(item->ItemMesh)) t.hand = game::Distance(game::ToCore(item->ItemMesh->K2_GetComponentLocation()), through);

    rules::Plan plan;
    std::string known;
    if (way < 0) {
        plan.why = "the level does not say which rooms this door is between";
        t.inward = {through.x - thrower.agent->location.x, through.y - thrower.agent->location.y, 0};
        const float length = std::max(std::hypot(t.inward.x, t.inward.y), 1.0f);
        t.inward = {t.inward.x / length, t.inward.y / length, 0};
    } else {
        const int room = RoomBeyond(building, way, thrower.agent->location);
        t.inward = Inward(building, way, room);
        for (const Vec3& place : building.points[static_cast<std::size_t>(room)]) {
            if (!rooms::OtherFloor(place, through)) t.room.push_back(place);
        }
        t.known = Known(g_world, *thrower.agent, building, way, room, now, Cfg().log ? &known : nullptr);
        if (const auto found = g_beyond.find({way, room}); found != g_beyond.end()) {
            for (const double seen : found->second.seen) t.looks.push_back(seen < 0 ? -1.0f : static_cast<float>(now - seen));
        }
        for (const Agent* agent : g_roster->All()) {
            if (agent == thrower.agent || (agent->role != neoai::Role::Swat && agent->role != neoai::Role::Player)) continue;
            if (rooms::RoomOf(g_world, agent->location) == room) t.friends.push_back(agent->location);
        }
        rules::World ask;
        ask.floor = [&](const Vec3& at) -> std::optional<Vec3> {
            SDK::FVector projected{}, extent{};
            extent.X = extent.Y = kNearestFloor, extent.Z = 220;
            if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(g_world, game::ToGame(at), &projected, nullptr, {},
                                                                       extent)) {
                return std::nullopt;
            }
            const Vec3 floor = game::ToCore(projected);
            if (rooms::OtherFloor(floor, through) || rooms::RoomOf(g_world, floor) != room) return std::nullopt;
            return floor;
        };
        ask.clear = [&](const Vec3& from, const Vec3& to) { return Flies(g_world, from, to, thrower.agent->actor, item); };
        if (On()) {
            parts::At("choosing the spot");
            plan = rules::Choose(t, ask);
        } else {
            plan.door = rules::JudgeDoor(t.doorway, t.looks, t.known);
            plan.why = "NeoAI's part in it is switched off";
        }
    }

    if (Cfg().log) {
        const std::string who = game::Name(thrower.agent->actor);
        static constexpr const char* kDoor[] = {"not known to be free", "held", "free"};
        char where[160];
        if (plan.ours) {
            snprintf(where, sizeof where, "aimed at %.0f %.0f %.0f, %.0f cm from the doorway: %s", plan.spot.x, plan.spot.y,
                     plan.spot.z, Flat(plan.spot, through), plan.why);
        } else {
            snprintf(where, sizeof where, "left to the game: %s", plan.why);
        }
        Log("Breach throw: %s throws a %s through %s (%s). Known behind it: %s. The door is %s (%s). %s; %.1f s to the bang",
            who.c_str(), rules::Name(t.grenade), game::Name(door).c_str(), OrderOf(thrower).c_str(),
            known.empty() ? "nobody" : known.c_str(), kDoor[static_cast<int>(plan.door.door)],
            *plan.door.why ? plan.door.why : "not asked", where, t.fuse);
        if (g_thrown.size() >= 16) g_thrown.erase(g_thrown.begin());
        g_thrown.push_back({item, who, rules::Name(t.grenade), through, t.inward, plan.spot, plan.ours});
    }
    return plan;
}

// Carries the flight on from the doorway, in the room the game has already made for more points. The
// last is there twice: the game throws it on along its last leg, and this one has no length.
bool Extend(SDK::ABaseGrenade* item, const Vec3& through, const rules::Plan& plan) {
    SDK::AThrownItem* thrown = item->Thrown;
    if (!game::IsAlive(thrown)) return false;
    auto* path = reinterpret_cast<Points*>(&thrown->CompletePath);
    static_assert(sizeof thrown->CompletePath == sizeof(Points));
    const int more = static_cast<int>(plan.flight.size()) + 1;
    if (!path->data || path->num < 2 || path->num > path->max || path->max - path->num < more || path->max > 256) return false;
    if (game::Distance(game::ToCore(path->data[path->num - 1]), through) > 5.0f) return false;
    for (const Vec3& point : plan.flight) path->data[path->num++] = game::ToGame(point);
    path->data[path->num++] = game::ToGame(plan.flight.back());
    return true;
}

void __fastcall ReleaseDetour(SDK::ABaseGrenade* item, void* from, SDK::FVector* ahead, SDK::FVector* through,
                              std::uint8_t steep) {
    std::optional<rules::Plan> plan;
    Vec3 point;
    if (!Disabled() && ahead && through) {
        point = game::ToCore(*through);
        parts::Run(Part::BreachThrow, "a grenade through a door", [&] { plan = Decide(item, point); });
    }
    const bool ours = plan && plan->ours && !plan->flight.empty() && parts::On(Part::BreachThrow);
    // The game bends the way from the hand so that it is through the doorway in this direction.
    SDK::FVector heading = ours ? game::ToGame(plan->heading) : SDK::FVector{};
    g_release(item, from, ours ? &heading : ahead, through, steep);
    if (!ours) return;
    bool done = false;
    parts::Run(Part::BreachThrow, "carrying a grenade's flight on", [&] { done = Extend(item, point, *plan); });
    if (!done) Log("Breach throw: the game's path could not be carried on; it lands where the game has it");
}

}  // namespace

void InstallHooks() {
    Hook(kReleaseRva, kReleaseBytes, reinterpret_cast<void*>(&ReleaseDetour), reinterpret_cast<void**>(&g_release),
         "a grenade leaving an AI's hand");
}

void Frame(SDK::UWorld* world, Roster& roster, double now, bool change) {
    g_world = world;
    g_roster = &roster;
    g_change = change;
    if (!g_release || (!On() && !Cfg().log)) return;
    if (g_looks.empty() && (now >= g_nextLooks || g_nextLooks > now + 10)) {
        g_nextLooks = now + kLookEvery;
        Plan(world, roster);
    }
    for (int i = 0; i < kLooksPerFrame && !g_looks.empty(); ++i) {
        const Look look = g_looks.back();
        if (!perf::HasTraces(look.way >= 0 ? kDoorTraces : kPeopleTraces, Cfg().traceBudget)) {
            perf::CountDeferred();
            break;
        }
        g_looks.pop_back();
        Take(world, roster, look, now);
    }
}

void WentOff(const SDK::AActor* grenade, const Vec3& at) {
    const auto found = std::find_if(g_thrown.begin(), g_thrown.end(), [&](const Thrown& one) { return one.item == grenade; });
    if (found == g_thrown.end()) return;
    const Thrown one = *found;
    g_thrown.erase(found);
    const float in = (at.x - one.doorway.x) * one.inward.x + (at.y - one.doorway.y) * one.inward.y;
    char aim[80] = "the game's own throw";
    if (one.ours) snprintf(aim, sizeof aim, "%.0f cm from where it was aimed", Flat(at, one.spot));
    Log("Breach throw: the %s of %s went off %.0f cm from the doorway, %.0f cm in: %s", one.kind.c_str(), one.who.c_str(),
        Flat(at, one.doorway), in, aim);
}

void Reset() {
    g_roster = nullptr;
    g_world = nullptr;
    g_looks.clear();
    g_nextLooks = 0;
    g_beyond.clear();
    g_spotted.clear();
    g_thrown.clear();
}

}  // namespace mod::breachthrow
