#include "tactics.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <map>

#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "cover.h"
#include "doorforce.h"
#include "doorleaf.h"
#include "doorpull.h"
#include "doors.h"
#include "fire.h"
#include "game.h"
#include "hiding.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "resolve.h"
#include "rooms.h"
#include "traps.h"
#include "unseen.h"
#include "walls.h"
#include <neoai/names.h>

namespace mod::tactics {
namespace {

using neoai::Posture;
using neoai::Vec3;
using parts::Part;

constexpr double kThinkEvery = 0.5;
constexpr double kWallsAgain = 0.25;     // s between counts of the walls before a string that is under way
constexpr float kOfficerStill = 60.0f;    // cm/s: an officer slower than this may fire through cover
constexpr double kLately = 10.0;          // friends seen and enemies heard of within this count
constexpr float kClose = 500.0f;          // an enemy newly in view this near ends a commitment
constexpr float kArrived = 100.0f;
constexpr float kSameDeadEnd = 250.0f;    // a spot this near a walk that failed is not tried next
constexpr float kShortOf = 450.0f;        // an advance stops this far short of where they are thought to be
constexpr float kDoorSide = 100.0f;       // where to stand to take a door
constexpr float kWaitBack = 200.0f;       // ...and this much further back while someone else does
constexpr float kBodyHeight = 90.0f;      // an actor's location above the floor it stands on
constexpr float kSameFloor = 200.0f;      // cm up or down: a floor further off than this is another storey's
constexpr float kStepBackGain = 150.0f;   // backing off has to gain this much on them
constexpr float kMoved = 300.0f;          // the enemy thought this much elsewhere: plan again
constexpr float kLeaderMoved = 150.0f;
constexpr float kFacing = 0.7f;           // cosine: facing the way in, near enough
constexpr double kDoorWait = 8.0;         // for whoever got to the door first
constexpr double kPeekSeconds = 1.2, kShootSeconds = 9.0;
constexpr double kAskSeconds = 2.0, kEquipSeconds = 4.0, kReleaseSeconds = 2.0, kRecoverSeconds = 0.8, kBangSeconds = 3.0;
constexpr double kSquadEvery = 1.0;
// A charge: what they make for is this near whoever it is, and near enough is this near. With a
// gun, and with nothing but what they swing.
constexpr float kChargeTo[] = {150.0f, 40.0f}, kChargeUpon[] = {300.0f, 160.0f};
constexpr double kChargeLost = 1.0;       // s out of view after which there is nobody to run at
constexpr double kMeeting = 2.0;          // s after noticing somebody that they may still set off
constexpr int kProbesPerFrame = 2;        // cover measurements
constexpr int kLogLines = 80;             // without [Debug] Trace, per level

struct Tally {
    int advance = 0, flank = 0, fallBack = 0, follow = 0, hold = 0;
    int doors = 0, open = 0, peek = 0, kick = 0, shot = 0, flash = 0, doorHold = 0, disarmed = 0;
    int throws = 0, thrown = 0, lost = 0, launches = 0;
    int probes = 0, cover = 0, stopped = 0, unreachable = 0, charges = 0;
} g_tally;
int g_logged = 0, g_probes = 0;
double g_nextSquad = 0, g_lastUpdate = -1;
std::map<const SDK::UClass*, Move> g_kinds;

void Note(const Agent& agent, const char* format, ...) {
    if (!Cfg().trace && g_logged >= kLogLines) return;
    ++g_logged;
    char text[300];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    Log("TACTICS %s: %s", game::Name(agent.actor).c_str(), text);
}

Vec3 Up(const Vec3& v, float by) { return {v.x, v.y, v.z + by}; }
float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
Vec3 Floor(const Vec3& body) { return Up(body, -kBodyHeight); }

SDK::ACyberneticCharacter* CharacterOf(const Agent& agent) {
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

SDK::ACyberneticController* ControllerOf(const Agent& agent) {
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

SDK::UInventoryComponent* InventoryOf(const Agent& agent) {
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    return game::IsAlive(inventory) ? inventory : nullptr;
}

bool OnFloor(SDK::UWorld* world, const Vec3& point, Vec3& out) {
    SDK::FVector projected{};
    SDK::FVector extent{};
    extent.X = 150, extent.Y = 150, extent.Z = 200;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(point), &projected, nullptr, {},
                                                               extent)) {
        return false;
    }
    out = game::ToCore(projected);
    return true;
}

// ---- What they know -----------------------------------------------------------

struct Known {
    bool any = false;
    neoai::Contact contact;     // the newest thing known of an enemy still up
    double age = 0;             // seconds since it was seen or heard
    bool visible = false;       // one is in view now
    float nearestVisible = 1e9f;
    int threats = 0;            // enemies seen or heard of lately
    bool clustered = false;     // another near that one
};

Known Recall(Roster& roster, const Agent& agent, double now) {
    Known known;
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        const Agent* other = roster.ById(contact.id);
        if (!other || other->down || !IsThreat(agent, *other)) continue;
        const double when = std::max(contact.lastSeen, contact.lastHeard);
        if (when < 0) continue;
        if (now - when <= kLately) ++known.threats;
        if (!known.any) {
            known.any = true;
            known.contact = contact;
            known.age = now - when;
        } else if (game::Distance(contact.believedLocation, known.contact.believedLocation) <
                   neoai::GetTuning().maneuver.clusterCm) {
            known.clustered = true;
        }
        const auto sight = agent.sights.find(contact.id);
        if (sight != agent.sights.end() && sight->second.visible > 0 && now - sight->second.last < 0.5) {
            known.visible = true;
            known.nearestVisible = std::min(known.nearestVisible, game::Distance(agent.location, contact.believedLocation));
        }
    }
    return known;
}

int FriendsSeen(const Agent& agent, double now) {
    int count = 0;
    for (const auto& [id, seen] : agent.others) {
        if (seen.role == neoai::Role::Suspect && seen.armed && seen.active && now - seen.last <= kLately) ++count;
    }
    return count;
}

// Friends and civilians seen lately near `point`.
bool SomeoneNear(const Agent& agent, const Vec3& point, float within, double now) {
    return std::any_of(agent.others.begin(), agent.others.end(), [&](const auto& entry) {
        return now - entry.second.last <= kLately && game::Distance(entry.second.location, point) < within;
    });
}

neoai::ActorId Buddy(const Agent& agent, double now, int& number) {
    std::vector<neoai::BuddyCandidate> friends;
    for (const auto& [id, seen] : agent.others) {
        if (seen.role != neoai::Role::Suspect) continue;
        neoai::BuddyCandidate candidate;
        candidate.id = id;
        candidate.lastSeen = seen.last;
        candidate.distance = game::Distance(agent.location, seen.location);
        candidate.armed = seen.armed;
        candidate.active = seen.active;
        // Who else we saw keeping close to them.
        for (const auto& [otherId, other] : agent.others) {
            if (otherId == id || other.role != neoai::Role::Suspect || now - other.last > kLately) continue;
            if (game::Distance(other.location, seen.location) < 300.0f) ++candidate.followers;
        }
        friends.push_back(candidate);
    }
    const neoai::ActorId buddy = neoai::PickBuddy(agent.skill, agent.id, friends, now);
    number = 0;
    for (const neoai::BuddyCandidate& candidate : friends) {
        if (candidate.id == buddy) number = candidate.followers;
    }
    return buddy;
}

// ---- What they carry ----------------------------------------------------------

struct Carried {
    SDK::ABaseItem* grenade = nullptr;
    SDK::ABaseItem* launcher = nullptr;
};

Carried Carries(const Agent& agent) {
    Carried carried;
    const SDK::UInventoryComponent* inventory = InventoryOf(agent);
    if (!inventory) return carried;
    // Read in place: a list returned by the game would be memory we cannot give back.
    const SDK::TArray<SDK::ABaseItem*>& items = inventory->InventoryItems;
    const int count = std::min(items.Num(), 32);
    for (int i = 0; i < count; ++i) {
        SDK::ABaseItem* item = items[i];
        if (!game::IsAlive(item)) continue;
        if (game::IsA(item, SDK::ABaseGrenade::StaticClass())) {
            const auto* grenade = static_cast<const SDK::ABaseGrenade*>(item);
            const auto type = grenade->Type;
            if (!grenade->bUsed && (type == SDK::EGrenadeType::Flashbang || type == SDK::EGrenadeType::NineBang ||
                                    type == SDK::EGrenadeType::Stinger || type == SDK::EGrenadeType::Gas ||
                                    type == SDK::EGrenadeType::Frag)) {
                carried.grenade = item;
            }
        } else if (game::IsA(item, SDK::AGrenadeLauncher::StaticClass())) {
            const auto* weapon = static_cast<const SDK::ABaseMagazineWeapon*>(item);
            if (weapon->MagIndex >= 0 && weapon->MagIndex < weapon->Magazines.Num() &&
                weapon->Magazines[weapon->MagIndex].Ammo > 0) {
                carried.launcher = item;
            }
        }
    }
    return carried;
}

// Three straight lines up and over: what a thrown thing would meet.
bool ArcClear(SDK::UWorld* world, const Agent& agent, const Vec3& to) {
    const Vec3 from = game::Eyes(agent.actor);
    const float raise = std::min(120.0f, 0.1f * game::Distance(from, to));
    auto along = [&](float share) {
        return Vec3{from.x + (to.x - from.x) * share, from.y + (to.y - from.y) * share,
                    from.z + (to.z + 30.0f - from.z) * share + raise};
    };
    const Vec3 first = along(1.0f / 3), second = along(2.0f / 3), end = Up(to, 30);
    SDK::AActor* held = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(held)) held = nullptr;
    return game::ClearLine(world, from, first, agent.actor, held) &&
           game::ClearLine(world, first, second, agent.actor, held) &&
           game::ClearLine(world, second, end, agent.actor, held);
}

// ---- Walking ------------------------------------------------------------------

void Focus(const Agent& agent, State& s, const Vec3& point) {
    if (auto* controller = ControllerOf(agent)) {
        s.focused = true;
        s.focus = point;
        controller->K2_SetFocalPoint(game::ToGame(point));
    }
}

void Unfocus(const Agent& agent, State& s) {
    if (!s.focused) return;
    s.focused = false;
    auto* controller = ControllerOf(agent);
    if (controller && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 1) controller->K2_ClearFocus();
}

void StopWalk(Agent& agent) {
    State& s = agent.tactic;
    if (!s.walking) return;
    s.walking = false;
    activities::Finish(agent, s.walk);
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    auto* path = controller->GetPathFollowingComponent();
    if (game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), s.walkTo) < 75.0f) controller->StopMovement();
}

void Order(SDK::UWorld* world, Agent& agent, bool plain) {
    State& s = agent.tactic;
    if (Cfg().useActivities && !plain) {
        s.walk = activities::MoveTo(world, agent, s.walkTo);
        if (s.walk.Any()) return;
    }
    if (auto* controller = ControllerOf(agent)) {
        controller->MoveToLocation(game::ToGame(s.walkTo), 30.0f, false, true, false, true,
                                   traps::Rules(agent, s.walkTo), false);
    }
}

void StartWalk(SDK::UWorld* world, Agent& agent, const Vec3& to, double now) {
    parts::At("starting to walk");
    State& s = agent.tactic;
    activities::Mend(agent);
    StopWalk(agent);
    placement::Cancel(agent, now);
    search::Cancel(agent);
    Unfocus(agent, s);
    // A combat move of the game's under way would pull the other way.
    if (auto* controller = ControllerOf(agent)) {
        SDK::UBaseCombatActivity* combat = controller->CombatActivity;
        if (game::IsAlive(combat) && game::IsAlive(combat->CombatMoveActivity)) combat->FinishCombatMove(false);
    }
    s.walking = true;
    s.walkTo = to;
    s.walkFrom = agent.location;
    s.walkStarted = s.movedAt = now;
    s.walkDeadline = now + 8.0 + Flat(agent.location, to) / 120.0;
    s.reissues = 0;
    Order(world, agent, false);
}

enum class Walked { Going, There, Failed };

Walked Walking(SDK::UWorld* world, Agent& agent, double now) {
    parts::At("watching them walk");
    State& s = agent.tactic;
    if (Flat(agent.location, s.walkTo) < kArrived && std::fabs(agent.location.z - kBodyHeight - s.walkTo.z) < 150) {
        s.walkFails = 0;
        return Walked::There;
    }
    if (std::hypot(agent.velocity.x, agent.velocity.y) > 20) s.movedAt = now;
    if (now > s.walkDeadline) return Walked::Failed;
    const bool stopped = now - s.movedAt > 2.0;
    const bool taken = s.walk.Any() && now - s.walkStarted > 1.0 && !activities::Ours(agent, s.walk);
    if (!stopped && !taken) return Walked::Going;
    if (s.reissues++ >= 1) return Walked::Failed;
    s.movedAt = s.walkStarted = now;
    activities::Finish(agent, s.walk);
    Order(world, agent, true);  // the game's activity did not get them there
    return Walked::Going;
}

// ---- Planning -----------------------------------------------------------------

struct Ways {
    int mine = -1, theirs = -1;
    neoai::Route direct, round;
    bool flank = false;         // the way round is another, and not much longer
    bool trapped = false;       // no way but through a trap of their own that they leave on
    int farther = -1;
};

// `pressing`: going at the enemy, for which they may take a trap off a door.
Ways Look(SDK::UWorld* world, const Agent& agent, const Vec3& enemy, bool pressing = true) {
    Ways ways;
    if (!Cfg().roomMoves) return ways;
    const rooms::Building& building = rooms::Get(world);
    ways.mine = rooms::RoomOf(world, agent.location);
    ways.theirs = rooms::RoomOf(world, enemy);
    if (ways.mine < 0 || ways.theirs < 0) return ways;
    const std::vector<float> tolls = traps::Tolls(agent, building, pressing, agent.tactic.decision.drive);
    ways.direct = neoai::FindRoute(building.portals, ways.mine, agent.location, ways.theirs, enemy, -1, tolls);
    ways.trapped = !ways.direct.found && !tolls.empty() &&
                   neoai::FindRoute(building.portals, ways.mine, agent.location, ways.theirs, enemy).found;
    if (ways.direct.found && !ways.direct.portals.empty()) {
        const int last = ways.direct.portals.back();
        ways.round = neoai::FindRoute(building.portals, ways.mine, agent.location, ways.theirs, enemy, last, tolls);
        ways.flank = ways.round.found && !ways.round.portals.empty() && ways.round.portals.back() != last &&
                     ways.round.length <= neoai::GetTuning().maneuver.flankPathRatio * ways.direct.length;
    }
    ways.farther = neoai::FartherRoom(building.portals, ways.mine, agent.location, ways.theirs,
                                      tolls.empty() ? tolls : traps::Tolls(agent, building, false, 0));
    return ways;
}

// The steps of a route from `room`, then `goal`.
void Lay(SDK::UWorld* world, State& s, const neoai::Route& route, int room, const Vec3& goal) {
    const rooms::Building& building = rooms::Get(world);
    for (int index : route.portals) {
        const neoai::Portal& portal = building.portals[static_cast<std::size_t>(index)];
        const rooms::Way& way = building.ways[static_cast<std::size_t>(index)];
        Step step;
        step.at = Floor(way.middle);
        step.fromRoom = room;
        if (way.door) {
            step.way = index;
            step.at = Floor(rooms::SideOf(building, index, room, kDoorSide));
        }
        Vec3 floor;
        if (OnFloor(world, step.at, floor)) step.at = floor;
        s.path.push_back(step);
        room = portal.a == room ? portal.b : portal.a;
    }
    Step last;
    last.fromRoom = room;
    if (!OnFloor(world, goal, last.at)) last.at = goal;
    s.path.push_back(last);
}

// `off` cm short of `to`, coming from `from`; `from` itself when that near already.
Vec3 ShortOf(const Vec3& from, const Vec3& to, float off) {
    const float distance = Flat(from, to);
    if (distance <= off) return from;
    const float share = (distance - off) / distance;
    return {from.x + (to.x - from.x) * share, from.y + (to.y - from.y) * share, from.z + (to.z - from.z) * share};
}

// Sets out the path for a posture that moves. False when there is nowhere to go.
bool Plan(SDK::UWorld* world, Agent& agent, Posture posture, const Known& known, double now) {
    parts::At("planning a move");
    State& s = agent.tactic;
    s.path.clear();
    s.step = 0;
    s.purpose = posture;
    s.plannedAt = now;
    s.unreachable = false;
    s.enemyAt = known.contact.believedLocation;
    const Vec3 enemy = known.contact.believedLocation;
    switch (posture) {
        case Posture::Advance:
        case Posture::Flank: {
            const Ways ways = Look(world, agent, enemy);
            if (ways.trapped) {
                if (Cfg().trace) {
                    Log("tactics: their own trap is on the only way for %s; stays", game::Name(agent.actor).c_str());
                }
                return false;
            }
            const bool round = posture == Posture::Flank && ways.flank;
            const neoai::Route& route = round ? ways.round : ways.direct;
            if (route.found && !route.portals.empty()) {
                const rooms::Building& building = rooms::Get(world);
                const Vec3 in = rooms::SideOf(building, route.portals.back(), ways.theirs, kDoorSide);
                Lay(world, s, route, ways.mine, Floor(ShortOf(in, enemy, kShortOf)));
            } else {
                const Vec3 goal = ShortOf(agent.location, enemy, kShortOf);
                if (Flat(goal, agent.location) < kArrived) return false;
                Lay(world, s, {}, -1, Floor(goal));
            }
            s.urgency = Urgency::Hurry;
            break;
        }
        case Posture::FallBack: {
            const Ways ways = Look(world, agent, enemy);
            if (ways.farther < 0) return false;
            const rooms::Building& building = rooms::Get(world);
            const auto& points = building.points[static_cast<std::size_t>(ways.farther)];
            const Vec3* best = nullptr;
            for (const Vec3& point : points) {
                if (s.walkFails > 0 && Flat(point, s.deadEnd) < kSameDeadEnd) continue;
                if (!best || game::Distance(point, enemy) > game::Distance(*best, enemy)) best = &point;
            }
            if (!best) return false;
            const neoai::Route route =
                neoai::FindRoute(building.portals, ways.mine, agent.location, ways.farther, *best, -1,
                                 traps::Tolls(agent, building, false, 0));
            if (!route.found) return false;
            Lay(world, s, route, ways.mine, Floor(*best));
            s.urgency = Urgency::Run;
            break;
        }
        case Posture::Follow: {
            const auto leader = agent.others.find(s.buddy);
            if (leader == agent.others.end()) return false;
            const Seen& seen = leader->second;
            const bool going = std::hypot(seen.moving.x, seen.moving.y) > 50;
            const Vec3 point = neoai::FollowPoint(seen.location, going ? seen.moving : seen.facing, s.number);
            s.leaderAt = seen.location;
            if (Flat(point, agent.location) < kArrived + 60) return false;
            const int mine = Cfg().roomMoves ? rooms::RoomOf(world, agent.location) : -1;
            const int theirs = mine >= 0 ? rooms::RoomOf(world, seen.location) : -1;
            neoai::Route route;
            if (theirs >= 0) {
                const rooms::Building& building = rooms::Get(world);
                route = neoai::FindRoute(building.portals, mine, agent.location, theirs, point, -1,
                                         traps::Tolls(agent, building, false, 0));
            }
            Lay(world, s, route, mine, Floor(point));
            s.urgency = std::hypot(seen.moving.x, seen.moving.y) > 250 ? Urgency::Run : Urgency::Walk;
            break;
        }
        default: return false;
    }
    return !s.path.empty();
}

void EndTask(Agent& agent) {
    State& s = agent.tactic;
    activities::Finish(agent, s.doorJob);
    traps::Stop(agent);
    s.task = Task::None;
}

void GiveUp(Agent& agent, const char* why) {
    State& s = agent.tactic;
    StopWalk(agent);
    EndTask(agent);
    s.path.clear();
    s.unreachable = true;
    ++g_tally.unreachable;
    Note(agent, "gives up going: %s", why);
}

// A walk that did not arrive. A choice made again at once would send them into the same
// thing, so the next is put off, longer each time in a row, and goes somewhere else.
void CannotWalk(SDK::UWorld* world, Agent& agent, const char* why, double now) {
    State& s = agent.tactic;
    if (!game::Awake(world, agent.actor)) {
        // Put to sleep by the game for being far off: nothing was wrong with the walk.
        StopWalk(agent);
        EndTask(agent);
        s.path.clear();
        return;
    }
    auto* controller = ControllerOf(agent);
    const SDK::UObject* doing = controller ? controller->CurrentActivity : nullptr;
    const float got = Flat(s.walkFrom, agent.location), wanted = Flat(s.walkFrom, s.walkTo);
    s.deadEnd = s.walkTo;
    s.noWalkUntil = now + std::min(40.0, 4.0 * static_cast<double>(1 << std::min(s.walkFails, 4)));
    ++s.walkFails;
    if (Cfg().trace) {
        Log("tactics: walk failed %s: moved %.0f of %.0f cm, move status %d, activity %s, next try in %.0f s",
            game::Name(agent.actor).c_str(), got, wanted,
            controller ? static_cast<int>(controller->GetMoveStatus()) : -1,
            game::IsAlive(doing) ? game::ClassName(doing).c_str() : "-", s.noWalkUntil - now);
    }
    GiveUp(agent, why);
}

// On to the step after the one reached.
void Onward(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.tactic;
    EndTask(agent);
    if (++s.step >= s.path.size()) {
        StopWalk(agent);
        s.path.clear();
        if (s.purpose == Posture::Advance || s.purpose == Posture::Flank) Focus(agent, s, s.enemyAt);
        return;
    }
    s.task = Task::Move;
    StartWalk(world, agent, s.path[s.step].at, now);
}

void Begin(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.tactic;
    s.task = Task::Move;
    s.step = 0;
    StartWalk(world, agent, s.path.front().at, now);
}

// ---- Throwing -----------------------------------------------------------------

neoai::ThrowInput ThrowFacts(const Agent& agent, const Known& known, const Vec3& point, bool launcher, double now) {
    neoai::ThrowInput input;
    input.skill = agent.skill;
    input.seed = neoai::MixSeed(agent.id, static_cast<std::uint64_t>(now * 2));
    input.now = now;
    input.lastThrow = agent.tactic.lastThrow;
    input.contactAge = known.any ? known.age : -1;
    input.uncertaintyRadius = known.any ? known.contact.uncertaintyRadius : 0;
    input.distance = game::Distance(agent.location, point);
    input.launcher = launcher;
    input.enemyVisible = known.visible;
    input.clustered = known.clustered;
    input.friendNear = SomeoneNear(agent, point, neoai::GetTuning().maneuver.friendBlastCm, now);
    return input;
}

bool BeginThrow(SDK::UWorld*, Agent& agent, SDK::ABaseItem* item, bool launcher, const Vec3& at, double now,
                bool resumeDoor) {
    State& s = agent.tactic;
    SDK::UInventoryComponent* inventory = InventoryOf(agent);
    if (!inventory || !game::IsAlive(item)) return false;
    parts::At("taking it out");
    if (!resumeDoor) {
        StopWalk(agent);
        EndTask(agent);
        s.path.clear();
    }
    s.task = Task::Throw;
    s.throwStage = ThrowStage::Equip;
    s.item = item;
    s.itemIndex = item->Index;
    s.throwPoint = at;
    s.launcher = launcher;
    s.resumeDoor = resumeDoor;
    s.throwAt = s.askedAt = s.lastThrow = now;
    ++g_tally.throws;
    Focus(agent, s, Up(at, 60));
    if (inventory->GetEquippedItem() != item) {
        // Of several alike, the one the game takes out is the one to watch.
        SDK::ABaseItem* taken = inventory->EquipItemOfClass(item->Class, false);
        if (game::IsAlive(taken)) {
            s.item = taken;
            s.itemIndex = taken->Index;
        }
    }
    Note(agent, "%s at %.0f %.0f %.0f", launcher ? "fires a launcher" : "throws", at.x, at.y, at.z);
    return true;
}

// Puts the gun back and goes on with what was being done.
void EndThrow(Agent& agent, double now, const char* failed) {
    parts::At("putting it away");
    State& s = agent.tactic;
    SDK::UInventoryComponent* inventory = InventoryOf(agent);
    auto* character = CharacterOf(agent);
    if (s.item && character->PendingThrownItem == s.item) character->PendingThrownItem = nullptr;
    if (inventory) inventory->EquipLastEquippedWeapon(false, true);
    Unfocus(agent, s);
    if (failed) {
        ++g_tally.lost;
        Note(agent, "does not get it away: %s", failed);
    }
    s.item = nullptr;
    if (s.resumeDoor && s.step < s.path.size()) {
        s.task = Task::Door;
        s.doorStage = DoorStage::Bang;
        s.stageAt = now;
    } else {
        s.task = Task::None;
    }
    s.forced = false;
}

void DriveThrow(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.tactic;
    SDK::UInventoryComponent* inventory = InventoryOf(agent);
    if (!inventory || !game::IsAlive(s.item, s.itemIndex)) {
        if (s.throwStage == ThrowStage::Equip) return EndThrow(agent, now, "it is gone");
        if (s.throwStage == ThrowStage::Release) ++g_tally.thrown;
        return EndThrow(agent, now, nullptr);
    }
    auto* character = CharacterOf(agent);
    switch (s.throwStage) {
        case ThrowStage::Equip: {
            parts::At("getting it in hand");
            const bool inHand = inventory->GetEquippedItem() == s.item && !inventory->IsEquippingItem();
            if (!inHand) {
                if (now - s.throwAt > kEquipSeconds) {
                    Note(agent, "holds %s, drawing %d, may equip %d, busy %d",
                         game::ClassName(inventory->GetEquippedItem()).c_str(),
                         static_cast<int>(inventory->IsEquippingItem()), static_cast<int>(inventory->CanEquip(s.item)),
                         static_cast<int>(inventory->IsAnyBlockingAnimationPlaying()));
                    return EndThrow(agent, now, "could not get it out");
                }
                // The game's own combat code draws the gun again over it: asked for once more,
                // and after a while put there, unless something being played on them is in the way.
                if (!inventory->IsEquippingItem() && now - s.askedAt > 0.6) {
                    s.askedAt = now;
                    if (now - s.throwAt > kAskSeconds && !inventory->IsAnyBlockingAnimationPlaying()) {
                        inventory->PutItemInHands(s.item, false, true, false);
                    } else if (SDK::ABaseItem* taken = inventory->EquipItemOfClass(s.item->Class, false);
                               game::IsAlive(taken)) {
                        s.item = taken;
                        s.itemIndex = taken->Index;
                    }
                }
                return;
            }
            if (now - s.throwAt < 0.3) return;
            s.throwAt = now;
            s.throwStage = ThrowStage::Release;
            if (s.launcher) {
                parts::At("firing the launcher");
                const Gun gun = ReadGun(agent, now);
                neoai::ShooterState shooter = ShooterOf(agent, gun, now);
                shooter.aimingDownSights = true;
                shooter.sightsUp = 1;
                const Vec3 aim = Up(s.throwPoint, 40);
                if (!fire::StartBlind(agent, aim, 1, neoai::CoverFire::Aimed, shooter, true, now,
                                      "a launcher's round, at a place open to them")) {
                    EndThrow(agent, now, "the launcher will not fire");
                }
                return;
            }
            parts::At("throwing");
            character->PendingThrownItem = s.item;
            character->PendingThrowFocalPoint = game::ToGame(Up(s.throwPoint, 30));
            // The throwing animation is what lets go: the game starts the fuse as it releases.
            // Thrown straight from the hand a grenade flies and never goes off (P5).
            static const SDK::FName montage = game::MakeName(L"tp_throw_grenade");
            if (!character->PlayMontageFromTableWithFocalPoint(montage, game::ToGame(Up(s.throwPoint, 30)))) {
                character->PendingThrownItem = nullptr;
                return EndThrow(agent, now, "they have no throwing animation");
            }
            break;
        }
        case ThrowStage::Release: {
            parts::At("seeing it leave the hand");
            if (s.launcher) {
                if (agent.blind.active) return;
                if (!agent.blind.fired) return EndThrow(agent, now, "the launcher did not fire (P8)");
                ++g_tally.launches;
                Note(agent, "the launcher fired");
                s.throwStage = ThrowStage::Recover;
                s.throwAt = now;
                break;
            }
            const auto* grenade = static_cast<const SDK::ABaseGrenade*>(s.item);
            if (grenade->bUsed || grenade->ThrownBy || inventory->GetEquippedItem() != s.item) {
                ++g_tally.thrown;
                Note(agent, "it is away");
                s.throwStage = ThrowStage::Recover;
                s.throwAt = now;
            } else if (now - s.throwAt > kReleaseSeconds) {
                EndThrow(agent, now, "the throw never let go");
            }
            break;
        }
        case ThrowStage::Recover:
            if (now - s.throwAt > kRecoverSeconds) EndThrow(agent, now, nullptr);
            break;
    }
}

// ---- Doors --------------------------------------------------------------------

// Someone else is at this door already, doing something about it.
bool Claimed(const Roster& roster, const Agent& agent, int way) {
    for (const Agent* other : roster.All()) {
        if (other == &agent) continue;
        const State& s = other->tactic;
        if ((s.task == Task::Door || (s.task == Task::Throw && s.resumeDoor)) && s.step < s.path.size() &&
            s.path[s.step].way == way && s.doorStage != DoorStage::Approach && s.doorStage != DoorStage::Wait) {
            return true;
        }
    }
    return false;
}

// Standing open, and no trap of their own in it.
bool Passable(const Agent& agent, const SDK::ADoor* door) {
    return (door->IsOpen() || door->IsDoorBroken()) && !traps::Bars(agent, door);
}

void HoldAtDoor(Agent& agent, const rooms::Way& way, double now) {
    State& s = agent.tactic;
    StopWalk(agent);
    EndTask(agent);
    s.path.clear();
    s.posture.posture = Posture::Hold;
    s.posture.until = now + neoai::GetTuning().maneuver.commitSeconds[static_cast<int>(agent.skill)];
    s.decision.posture = Posture::Hold;
    s.decision.reason = "holding the door";
    Focus(agent, s, Up(way.middle, 40));
    ++g_tally.doorHold;
}

// The gun back in hand after a throw that went wrong.
void PutAway(Agent& agent) {
    parts::Cleanup(Part::Throwing, "putting it away", [&] {
        if (auto* inventory = InventoryOf(agent)) inventory->EquipLastEquippedWeapon(false, true);
    });
}

// At a door with a trap of their own side's on it. Those going at the enemy may take it off;
// anybody else, and they too if they would rather not, leaves the door alone.
void AtTrap(Agent& agent, SDK::ADoor* door, const rooms::Way& way, double now) {
    State& s = agent.tactic;
    parts::At("at a trapped door");
    const bool pressing = (s.purpose == Posture::Advance || s.purpose == Posture::Flank) && !s.charging;
    if (!pressing) return GiveUp(agent, "their own trap is on the door");
    StopWalk(agent);
    if ((!s.forced && traps::Toll(agent, door, true, s.decision.drive) < 0) || !traps::Begin(agent, door, now)) {
        Note(agent, "their own trap is on the door; holds it");
        return HoldAtDoor(agent, way, now);
    }
    s.task = Task::Door;
    s.doorStage = DoorStage::Disarm;
    s.stageAt = now;
    Note(agent, "takes their own trap off a door");
    Vec3 at;
    if (traps::LookAt(agent, at)) Focus(agent, s, at);
}

void ChooseEntry(SDK::UWorld* world, Roster& roster, Agent& agent, SDK::ADoor* door, const rooms::Way& way,
                 double now) {
    if (traps::Bars(agent, door)) return AtTrap(agent, door, way, now);
    State& s = agent.tactic;
    const Config& cfg = Cfg();
    const Known known = Recall(roster, agent, now);
    const rooms::Building& building = rooms::Get(world);
    const Step& step = s.path[s.step];
    const Vec3 side = Floor(rooms::SideOf(building, step.way, step.fromRoom, kDoorSide));

    // Behind the door: where they are thought to be if that is through it, else just inside.
    Vec3 behind = Floor(rooms::SideOf(building, step.way, step.fromRoom, -200.0f));
    if (known.any && rooms::RoomOf(world, known.contact.believedLocation) != step.fromRoom &&
        game::Distance(known.contact.believedLocation, way.middle) < 1000.0f) {
        behind = Floor(known.contact.believedLocation);
    }
    const bool attacking = s.purpose == Posture::Advance || s.purpose == Posture::Flank;

    neoai::EntryInput input;
    input.skill = agent.skill;
    input.drive = s.decision.drive;
    input.locked = door->IsLocked();
    input.kicker = Listed(cfg.kickers, agent.archetype);
    SDK::ABaseMagazineWeapon* held = agent.actor->GetEquippedWeapon();
    input.shooter = cfg.kickActivity && Listed(cfg.shooters, agent.archetype) &&
                    game::IsA(held, SDK::AShotgun::StaticClass());
    input.contactAge = known.any ? known.age : -1;
    Carried carried;
    if (attacking && cfg.throwables) {
        parts::Run(Part::Throwing, "weighing a flash through a door", [&] {
            carried = Carries(agent);
            if (!carried.grenade) return;
            neoai::ThrowInput facts = ThrowFacts(agent, known, behind, false, now);
            facts.throughDoor = true;
            facts.seed = neoai::MixSeed(agent.id, static_cast<std::uint64_t>(way.doorIndex));
            const neoai::ThrowDecision flash = neoai::DecideThrow(facts);
            input.canThrow = flash.use;
            if (cfg.trace) {
                Log("tactics: flash at a door %s: %s (%s; contact %.1f s old, +-%.0f cm, %.0f cm off, friend near %d)",
                    game::Name(agent.actor).c_str(), flash.use ? "yes" : "no", flash.reason, facts.contactAge,
                    facts.uncertaintyRadius, facts.distance, static_cast<int>(facts.friendNear));
            }
        });
    }
    // Following or giving ground, a door is only something to get through.
    const neoai::Entry entry = attacking ? neoai::DecideEntry(input)
                               : input.locked ? neoai::Entry::Hold
                                              : neoai::Entry::Open;
    s.entry = entry;
    s.task = Task::Door;
    s.stageAt = now;
    s.doorTries = 0;
    s.pulled = false;
    s.banged = false;
    ++g_tally.doors;
    Note(agent, "at a door: %s", neoai::EntryName(entry));
    StopWalk(agent);
    Focus(agent, s, Up(way.middle, 40));

    switch (entry) {
        case neoai::Entry::Hold: return HoldAtDoor(agent, way, now);
        case neoai::Entry::Peek:
            parts::At("peeking at a door");
            ++g_tally.peek;
            s.doorStage = DoorStage::Peek;
            s.pulled = doorpull::Wanted(roster, agent, door, true, now) && doorpull::Begin(agent, door, doorpull::Kind::Ajar);
            if (s.pulled) Note(agent, "pulls it ajar");
            else door->PeekDoor(agent.actor, 25.0f, true);
            return;
        case neoai::Entry::Kick:
            parts::At("kicking a door");
            ++g_tally.kick;
            s.doorStage = DoorStage::Act;
            s.doorJob = cfg.kickActivity ? activities::Kick(world, agent, door, side) : activities::Given{};
            if (!s.doorJob.Any()) door->KickDoor(agent.actor, true, false);
            return;
        case neoai::Entry::Shoot:
            parts::At("shooting a lock out");
            ++g_tally.shot;
            s.doorStage = DoorStage::Act;
            s.doorJob = activities::Breach(world, agent, SDK::UShotgunDoorActivity::StaticClass(), door, side, held);
            if (!s.doorJob.Any()) {
                if (!input.kicker) return HoldAtDoor(agent, way, now);
                s.entry = neoai::Entry::Kick;
                door->KickDoor(agent.actor, true, false);
            }
            return;
        case neoai::Entry::FlashThenEnter:
            ++g_tally.flash;
            s.doorStage = DoorStage::Act;
            s.lastThrow = now;
            if (parts::Run(Part::Throwing, "throwing through a door", [&] {
                    // Open it and throw from here, then in after the bang. Not the game's
                    // throw-through-door activity: handed to a suspect it never lets go.
                    door->OpenDoor(agent.actor, false, true, false);
                    if (!BeginThrow(world, agent, carried.grenade, false, behind, now, true)) {
                        s.doorStage = DoorStage::Bang;
                    }
                })) {
                return;
            }
            // The throw faulted: the gun comes back and the door is only opened.
            PutAway(agent);
            s.entry = neoai::Entry::Open;
            s.task = Task::Door;
            s.doorStage = DoorStage::Act;
            s.resumeDoor = false;
            s.item = nullptr;
            parts::At("opening a door");
            door->OpenDoor(agent.actor, false, true, false);
            return;
        default:
            parts::At("opening a door");
            ++g_tally.open;
            s.doorStage = DoorStage::Act;
            s.pulled = attacking && doorpull::Wanted(roster, agent, door, false, now) &&
                       doorpull::Begin(agent, door, doorpull::Kind::Open);
            if (s.pulled) Note(agent, "pulls it open");
            else door->OpenDoor(agent.actor, false, true, false);
            return;
    }
}

void DriveDoor(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.tactic;
    const rooms::Building& building = rooms::Get(world);
    if (s.step >= s.path.size() || s.path[s.step].way < 0 ||
        static_cast<std::size_t>(s.path[s.step].way) >= building.ways.size()) {
        return EndTask(agent);
    }
    const Step& step = s.path[s.step];
    const rooms::Way& way = building.ways[static_cast<std::size_t>(step.way)];
    if (!game::IsAlive(way.door, way.doorIndex)) return Onward(world, agent, now);
    SDK::ADoor* door = way.door;

    switch (s.doorStage) {
        case DoorStage::Approach: {
            if (s.walking) {
                const Walked walked = Walking(world, agent, now);
                if (walked == Walked::Failed) return CannotWalk(world, agent, "cannot get to the door", now);
                if (walked == Walked::Going) return;
                StopWalk(agent);
            }
            if (doorforce::Busy(door)) return;  // held shut, and they are seeing to it
            if (Passable(agent, door)) return Onward(world, agent, now);
            if (Claimed(roster, agent, step.way)) {
                // Someone is on it: stand back and go in behind them.
                s.doorStage = DoorStage::Wait;
                s.stageAt = now;
                Vec3 back = Floor(rooms::SideOf(building, step.way, step.fromRoom, kDoorSide + kWaitBack));
                Vec3 floor;
                if (OnFloor(world, back, floor)) StartWalk(world, agent, floor, now);
                return;
            }
            return ChooseEntry(world, roster, agent, door, way, now);
        }
        case DoorStage::Wait:
            if (s.walking && Walking(world, agent, now) != Walked::Going) {
                StopWalk(agent);
                Focus(agent, s, Up(way.middle, 40));
            }
            if (Passable(agent, door)) return Onward(world, agent, now);
            if (!Claimed(roster, agent, step.way) || now - s.stageAt > kDoorWait) {
                s.doorStage = DoorStage::Approach;
                StartWalk(world, agent, step.at, now);
            }
            return;
        case DoorStage::Disarm: {
            parts::At("taking a trap off a door");
            // Not with an enemy there: the trap stays on, and they see to that first.
            if (!s.forced && (Recall(roster, agent, now).visible || now - agent.woundedAt < 1.0)) {
                return GiveUp(agent, "leaves the trap for an enemy");
            }
            const traps::Work work = traps::Drive(agent, now);
            if (work == traps::Work::Going) return;
            if (work == traps::Work::Failed) return HoldAtDoor(agent, way, now);
            ++g_tally.disarmed;
            // It stood wide open: in. Ajar from their reaching round it, or shut: taken as any other.
            if (Passable(agent, door) &&
                std::fabs(doorleaf::Target(door)) > std::fabs(door->IncrementAngle) + doorleaf::kShut) {
                return Onward(world, agent, now);
            }
            return ChooseEntry(world, roster, agent, door, way, now);
        }
        case DoorStage::Peek:
            parts::At("opening a peeked door");
            if (now - s.stageAt < kPeekSeconds || doorpull::Busy(door) || doorforce::Busy(door)) return;
            // Standing ajar towards them it comes the rest of the way. Otherwise, a pull that did
            // not come off among it, they open it as ever.
            s.pulled = s.pulled && doors::PulledAjar(door) && doorpull::Begin(agent, door, doorpull::Kind::Open);
            if (!s.pulled) {
                door->OpenDoor(agent.actor, false, true, false);
            }
            s.doorStage = DoorStage::Act;
            s.stageAt = now;
            return;
        case DoorStage::Bang:
            parts::At("going in after a bang");
            if (!s.banged && now - s.stageAt < kBangSeconds) return;
            if (!Passable(agent, door) && !door->IsLocked()) door->OpenDoor(agent.actor, false, true, false);
            return Onward(world, agent, now);
        case DoorStage::Act: break;
    }
    parts::At("going through an opened door");
    // Not into the leaf as it comes, nor while they are getting the better of who holds it shut.
    if (doorpull::Busy(door) || doorforce::Busy(door)) return;
    if (s.pulled && !Passable(agent, door)) {
        // It had no room to come, or not enough: pushed after all.
        Note(agent, "cannot pull it; pushes");
        s.pulled = false;
        s.stageAt = now;
        door->OpenDoor(agent.actor, false, true, false);
        return;
    }

    // In after the kick or the door swinging, at once.
    if (Passable(agent, door)) return Onward(world, agent, now);
    const bool forced = s.entry == neoai::Entry::Kick || s.entry == neoai::Entry::Shoot;
    const bool over = forced && s.doorJob.Any() && activities::Done(s.doorJob) && now - s.stageAt > 1.0;
    const double allowed = s.entry == neoai::Entry::Shoot ? kShootSeconds : forced ? 6.0 : 2.5;
    if (!over && now - s.stageAt < allowed) return;
    if (Cfg().trace) {
        const Vec3 leaf = game::Location(door);
        Log("tactics: %s still at a shut door after %.1f s (%s, try %d, activity %s): %.0f cm off, locked %d, "
            "kick chance %.2f, never %d",
            game::Name(agent.actor).c_str(), now - s.stageAt, neoai::EntryName(s.entry), s.doorTries,
            s.doorJob.Any() ? "given" : "none", game::Distance(agent.location, leaf),
            static_cast<int>(door->IsLocked()), door->DoorKickSuccessChance,
            static_cast<int>(door->bKickAlwaysFails));
    }
    activities::Finish(agent, s.doorJob);
    if (!door->IsLocked()) {
        if (++s.doorTries > 2) return GiveUp(agent, "the door will not open");
        door->OpenDoor(agent.actor, false, true, false);
    } else {
        if (++s.doorTries > 2 || !Listed(Cfg().kickers, agent.archetype)) return HoldAtDoor(agent, way, now);
        door->KickDoor(agent.actor, true, false);
    }
    s.stageAt = now;
}

void DriveMove(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.tactic;
    if (s.step >= s.path.size() || !s.walking) {
        s.path.clear();
        return EndTask(agent);
    }
    const Walked walked = Walking(world, agent, now);
    if (walked == Walked::Failed) return CannotWalk(world, agent, "cannot get there", now);
    const Step& step = s.path[s.step];
    const rooms::Building& building = rooms::Get(world);
    if (step.way >= 0 && static_cast<std::size_t>(step.way) < building.ways.size() && walked == Walked::There) {
        const rooms::Way& way = building.ways[static_cast<std::size_t>(step.way)];
        parts::At("reaching a door");
        if (game::IsAlive(way.door, way.doorIndex) && !Passable(agent, way.door)) {
            StopWalk(agent);
            s.task = Task::Door;
            s.doorStage = DoorStage::Approach;
            return;
        }
    }
    if (walked == Walked::There) Onward(world, agent, now);
}

// ---- Deciding -----------------------------------------------------------------

void Calm(Agent& agent);

// Who must not be hit, as far as the shooter has it. An officer answers for every one of them, so
// for an officer it is where they really are.
std::vector<Vec3> NotToHit(Roster& roster, const Agent& agent, double lately, double now) {
    std::vector<Vec3> out;
    if (agent.role != neoai::Role::Swat) {
        for (const auto& [id, seen] : agent.others) {
            if (now - seen.last <= lately) out.push_back(seen.location);
        }
        return out;
    }
    for (const Agent* other : roster.All()) {
        if (other != &agent && other->role != neoai::Role::Suspect && game::IsAlive(other->actor, other->index)) {
            out.push_back(other->location);
        }
    }
    return out;
}

// On their way somewhere and free to stop: not once they are at work on a door.
bool OnTheWay(const State& s) {
    if (s.task == Task::Door) return s.doorStage == DoorStage::Wait || (s.doorStage == DoorStage::Approach && s.walking);
    return s.task == Task::Move || (s.task == Task::None && s.walking);
}

void ThinkCoverFire(SDK::UWorld* world, Roster& roster, Agent& agent, const Known& known, double now) {
    State& s = agent.tactic;
    const Config& cfg = Cfg();
    const bool officer = agent.role == neoai::Role::Swat;
    const bool onTheWay = OnTheWay(s);
    if (!(officer ? cfg.officerCoverFire : cfg.coverFire) || !CanString() || agent.blind.active ||
        agent.volley.active || (s.task != Task::None && !onTheWay) || !known.any || known.visible ||
        g_probes >= kProbesPerFrame) {
        return;
    }
    const Gun gun = ReadGun(agent, now);
    if (!gun.weapon || !gun.profile.lethal || gun.weapon->bReloading ||
        game::IsA(gun.weapon, SDK::AGrenadeLauncher::StaticClass()) || !game::IsAlive(gun.weapon->BulletSpawn)) {
        return;
    }
    const cover::Ammo ammo = cover::AmmoOf(gun.weapon);
    neoai::CoverFireInput input;
    input.shooter = ShooterOf(agent, gun, now);
    input.shooter.aimingDownSights = true;
    input.shooter.sightsUp = 1;
    input.shooter.secondsOnTarget = 1;
    input.seed = neoai::MixSeed(agent.id, known.contact.id);
    input.now = now;
    const neoai::CoverSpot spot =
        neoai::WhereToFire(known.contact, rooms::OtherFloor(agent.location, known.contact.believedLocation),
                           rooms::OtherFloor(agent.location, known.contact.seenLocation), now);
    input.lastSeen = known.contact.lastSeen;
    input.lastHeard = spot.lastHeard;
    input.uncertaintyRadius = spot.uncertaintyRadius;
    input.byEar = spot.byEar;
    input.placed = spot.placed;
    input.otherFloor = spot.otherFloor;
    input.lastString = s.lastString;
    input.ammoPenetrationDistance = ammo.distance;
    input.ammoLevel = ammo.level;
    input.damage = ammo.damage;
    input.suspectCap = !officer && SuspectCoverCapped();
    input.officer = officer;
    if (onTheWay) {
        // Settled once for each time they lose them, not at every thought.
        const double lost = known.contact.lastSeen >= 0 ? known.contact.lastSeen * 10 : known.contact.lastHeard / 4;
        if (!neoai::BreaksOffToFire(agent.skill, s.posture.posture == Posture::FallBack,
                                    neoai::MixSeed(input.seed, static_cast<std::uint64_t>(lost)))) {
            return;
        }
    }
    if (!neoai::CoverFireDue(input) || !perf::HasTraces(40, cfg.traceBudget)) return;

    parts::At("probing the cover");
    ++g_probes;
    ++g_tally.probes;
    input.muzzle = game::ToCore(gun.weapon->BulletSpawn->K2_GetComponentLocation());
    input.aim = neoai::CoverAimPoint(spot.at, input.uncertaintyRadius,
                                     neoai::MixSeed(input.seed, static_cast<std::uint64_t>(now)));
    std::optional<float> floor;
    if (Vec3 found; spot.byEar && OnFloor(world, Floor(spot.at), found) &&
                    std::fabs(found.z - Floor(agent.location).z) < kSameFloor) {
        floor = found.z;
    }
    input.aim.z = neoai::CoverAimHeight(spot.byEar, spot.at.z, floor, Floor(agent.location).z);
    // They may have moved since: what is between them and that place is counted from where they are.
    walls::Line line;
    line.at = line.from = input.aim;
    neoai::SoundPath between;
    between.distance = game::Distance(agent.location, input.aim);
    walls::Measure(world, agent, line, between, [](const neoai::SoundPath& path) { return path.floors > 0; });
    if (between.guessed) return;  // no traces left to find out: another time
    input.wallsBetween = between.walls + between.doors;
    input.floorsBetween = between.floors;
    const cover::Probe probe = cover::Measure(world, roster, input.muzzle, input.aim, ammo.level);
    input.path = probe.path;
    input.friends = NotToHit(roster, agent, kLately, now);
    const neoai::CoverFireDecision decision = neoai::DecideCoverFire(input);
    if (cfg.trace) {
        Log("through cover %s: %s (%s), factor %.2f chance %.2f; %s", game::Name(agent.actor).c_str(),
            neoai::CoverFireName(decision.kind), decision.reason, decision.factor, decision.chance,
            cover::Describe(probe).c_str());
    }
    if (decision.kind == neoai::CoverFire::None || decision.rounds <= 0) return;
    parts::At("starting the string");
    if (onTheWay) {
        Calm(agent);
        s.plannedAt = now - 3.0;  // on with it, by a way worked out anew, once the string is over
        ++g_tally.stopped;
    }
    // A place seen that they would no longer shoot at but for a sound from there goes by the sound.
    const bool bySound = spot.byEar || input.lastSeen < 0 ||
                         now - input.lastSeen > neoai::GetTuning().cover.window[static_cast<int>(neoai::FiringSkill(input.shooter))];
    std::string about;
    if (cfg.log) {
        const Agent* other = roster.ById(known.contact.id);
        about = std::string(neoai::CoverFireName(decision.kind)) + " cover fire (" + decision.reason + ") at " +
                (other ? game::Name(other->actor) : "nobody") + ": " +
                unseen::Cause(agent, known.contact, bySound, now) + ", give or take " +
                std::to_string(static_cast<int>(input.uncertaintyRadius)) + " cm";
    }
    if (fire::StartBlind(agent, input.aim, decision.rounds, decision.kind, input.shooter, false, now, about)) {
        agent.blind.bySound = spot.byEar;
        agent.blind.wallsAt = now;
        s.lastString = now;
        ++g_tally.cover;
        Note(agent, "%s through cover, %d rounds (%s), at where they %s them", neoai::CoverFireName(decision.kind),
             decision.rounds, decision.reason, bySound ? "heard" : "saw");
    }
}

// A string through cover ends when the enemy shows, or someone of theirs comes near the line.
void CheckCoverFire(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    if (!agent.blind.active || agent.tactic.forced || agent.blind.launcher) return;
    if (Recall(roster, agent, now).visible) return fire::EndBlind(agent, "they show");
    // Up to seconds go by before the first round, and they may be on the move: what is in between is
    // counted again from where they are by now. Strings at the way in have a rule of their own (ambush.cpp).
    if (agent.blind.wallsAt >= 0 && now - agent.blind.wallsAt >= kWallsAgain) {
        agent.blind.wallsAt = now;
        const neoai::Skill skill = neoai::FiringSkill(agent.blind.shooter);
        const auto tooMany = [&](const neoai::SoundPath& path) {
            return !neoai::MayFireThroughWalls(agent.blind.bySound, skill, path.walls + path.doors, path.floors);
        };
        walls::Line line;
        line.at = line.from = agent.blind.aim;
        neoai::SoundPath between;
        between.distance = game::Distance(agent.location, agent.blind.aim);
        walls::Measure(world, agent, line, between, tooMany);
        if (!between.guessed && tooMany(between)) return fire::EndBlind(agent, "too much in the way by now");
    }
    // The green and the drugged do not look who else is there.
    if (!neoai::Practised(agent.skill) || agent.traits.drugged) return;
    const auto* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || !game::IsAlive(weapon->BulletSpawn)) return;
    const Vec3 muzzle = game::ToCore(weapon->BulletSpawn->K2_GetComponentLocation());
    const auto& cover = neoai::GetTuning().cover;
    const bool officer = agent.role == neoai::Role::Swat;
    for (const Vec3& at : NotToHit(roster, agent, 2.0, now)) {
        if (officer ? neoai::TooNearForOfficer(muzzle, agent.blind.aim, cover.pastTargetCm, at, cover.officerMarginCm)
                    : neoai::DistanceToLine(muzzle, agent.blind.aim, cover.pastTargetCm, at) < cover.friendMarginCm) {
            return fire::EndBlind(agent, "a friend near the line");
        }
    }
}

// An officer goes where they are ordered: what is weighed here is only a string through cover,
// from where they stand, at whom they had just seen and might shoot.
void OfficerCoverFire(SDK::UWorld* world, Roster& roster, Agent& agent, bool on, double now) {
    State& s = agent.tactic;
    if (!on || !game::IsAlive(agent.actor, agent.index) || !agent.Active() || agent.Impairment() > 0.5f) {
        return fire::EndBlind(agent, "out of the fight");
    }
    const float speed = std::hypot(agent.velocity.x, agent.velocity.y);
    if (agent.blind.active) {
        if (s.forced) return;
        const Known known = Recall(roster, agent, now);
        if (speed > 2 * kOfficerStill) return fire::EndBlind(agent, "moved on");
        if (!known.any || !fire::MayFireThrough(roster, agent, known.contact.id, known.contact.lastSeen, now)) {
            return fire::EndBlind(agent, "not allowed any more");
        }
        return CheckCoverFire(world, roster, agent, now);
    }
    s.forced = false;
    if (now < s.nextThink) return;
    s.nextThink = now + kThinkEvery;
    if (!neoai::Practised(agent.skill) || speed > kOfficerStill) return;
    const Known known = Recall(roster, agent, now);
    if (!known.any || known.visible ||
        !fire::MayFireThrough(roster, agent, known.contact.id, known.contact.lastSeen, now)) {
        return;
    }
    ThinkCoverFire(world, roster, agent, known, now);
}

bool ThinkThrow(SDK::UWorld* world, Agent& agent, const Known& known, double now) {
    State& s = agent.tactic;
    const Config& cfg = Cfg();
    if (!cfg.throwables || agent.blind.active || !known.any || (s.task != Task::None && s.task != Task::Move)) {
        return false;
    }
    if (now - s.lastThrow < neoai::GetTuning().maneuver.throwCooldown) return false;
    const Carried carried = Carries(agent);
    SDK::ABaseItem* launcher = cfg.launchers ? carried.launcher : nullptr;
    if (!carried.grenade && !launcher) return false;
    Vec3 floor = Floor(known.contact.believedLocation);
    Vec3 projected;
    if (OnFloor(world, floor, projected) && Flat(projected, floor) < 100) floor = projected;
    const Vec3 point = neoai::ThrowPoint(floor, known.contact.uncertaintyRadius,
                                         neoai::MixSeed(agent.id, static_cast<std::uint64_t>(now / 4)));
    neoai::ThrowInput input = ThrowFacts(agent, known, point, launcher != nullptr, now);
    const Gun gun = ReadGun(agent, now);
    if (gun.weapon && s.mostRounds > 0) input.ammoFraction = static_cast<float>(gun.total) / s.mostRounds;
    const neoai::ThrowDecision decision = neoai::DecideThrow(input);
    s.throwWhy = decision.reason;
    if (!decision.use || !ArcClear(world, agent, point)) return false;
    return BeginThrow(world, agent, launcher ? launcher : carried.grenade, launcher != nullptr, point, now, false);
}

bool Moving(Posture posture) {
    return posture == Posture::Advance || posture == Posture::Flank || posture == Posture::FallBack ||
           posture == Posture::Follow;
}

void Calm(Agent& agent) {
    State& s = agent.tactic;
    StopWalk(agent);
    EndTask(agent);
    s.path.clear();
    Unfocus(agent, s);
}

void ThinkPosture(SDK::UWorld* world, Roster& roster, Agent& agent, const Known& known, double now) {
    State& s = agent.tactic;
    const Config& cfg = Cfg();
    // Nobody walks off in the middle of a string through cover.
    if (!cfg.tactics || s.task == Task::Throw || agent.blind.active) return;
    const Gun gun = ReadGun(agent, now);
    s.mostRounds = std::max(s.mostRounds, static_cast<float>(gun.total));

    neoai::PostureInput input;
    input.skill = agent.skill;
    input.seed = neoai::MixSeed(agent.id, 0x74616374ull);
    input.morale = agent.morale;
    input.stress = agent.stress;
    input.suppression = agent.suppression;
    input.health = agent.health;
    input.friendsSeen = FriendsSeen(agent, now);
    input.threats = known.threats;
    input.ammoFraction = gun.weapon && s.mostRounds > 0 ? gun.total / s.mostRounds : 1.0f;
    input.firearm = gun.weapon != nullptr;
    if (known.any) {
        input.contactAge = known.age;
        input.enemyDistance = game::Distance(agent.location, known.contact.believedLocation);
    }
    int number = 0;
    const neoai::ActorId buddy = Buddy(agent, now, number);
    // Whoever was chosen is kept while they can be followed.
    if (buddy != s.buddy) {
        s.buddy = buddy;
        s.number = number;
    }
    input.buddy = s.buddy != 0;

    const bool close = known.visible && known.nearestVisible < kClose;
    const bool newlyClose = close && !s.closeSeen;
    s.closeSeen = close;
    const bool hit = agent.woundedAt > s.woundedSeen && now - agent.woundedAt < 3.0;
    if (hit) s.woundedSeen = agent.woundedAt;
    input.interrupted = newlyClose || hit || s.unreachable;
    input.shotThroughCover = hit && !known.visible;

    // Where there is to go, worked out only when a choice is about to be made.
    const bool fresh = known.any && known.age <= neoai::GetTuning().maneuver.contactAge[static_cast<int>(agent.skill)];
    if (fresh && (now >= s.posture.until || input.interrupted || input.shotThroughCover)) {
        parts::At("looking for a way");
        const Ways ways = Look(world, agent, known.contact.believedLocation);
        input.flankRoute = ways.flank;
        input.fartherRoom = ways.farther >= 0;
        if (ways.flank && !ways.direct.portals.empty()) {
            const Vec3 door = rooms::Get(world).ways[static_cast<std::size_t>(ways.direct.portals.back())].middle;
            const auto sight = agent.sights.find(known.contact.id);
            if (sight != agent.sights.end() && now - sight->second.last <= kLately) {
                const Vec3 to{door.x - known.contact.believedLocation.x, door.y - known.contact.believedLocation.y, 0};
                const float length = std::hypot(to.x, to.y);
                input.enemyWatchingWay = length > 1 && (sight->second.facing.x * to.x + sight->second.facing.y * to.y) /
                                                               length >
                                                           kFacing;
            }
        }
    } else {
        input.flankRoute = s.posture.posture == Posture::Flank;
        input.fartherRoom = s.posture.posture == Posture::FallBack;
    }

    // Taking a door is finished unless something happens.
    if (s.task == Task::Door && !input.interrupted && !input.shotThroughCover) return;

    const neoai::PostureDecision decision = neoai::DecidePosture(input, s.posture, now);
    s.decision = decision;
    s.unreachable = false;
    const Posture posture = decision.posture;
    if (decision.changed) {
        Note(agent, "%s (%s, drive %.2f, contact %.1f s)", neoai::PostureName(posture), decision.reason, decision.drive,
             input.contactAge);
        Calm(agent);
        switch (posture) {
            case Posture::Advance: ++g_tally.advance; break;
            case Posture::Flank: ++g_tally.flank; break;
            case Posture::FallBack: ++g_tally.fallBack; break;
            case Posture::Follow: ++g_tally.follow; break;
            case Posture::Hold: ++g_tally.hold; break;
            default: break;
        }
    }

    if (posture == Posture::Hold && known.any) {
        parts::At("holding and watching");
        // Cover the way they would come.
        const Ways ways = Look(world, agent, known.contact.believedLocation);
        Vec3 watch = known.contact.believedLocation;
        if (ways.direct.found && !ways.direct.portals.empty()) {
            watch = Up(rooms::Get(world).ways[static_cast<std::size_t>(ways.direct.portals.front())].middle, 40);
        }
        if (!s.focused || game::Distance(watch, s.focus) > 100) Focus(agent, s, watch);
        return;
    }
    if (!Moving(posture) || s.task == Task::Door) return;

    // ...or one was broken off (a throw, a door given up) with the posture still standing.
    bool plan = decision.changed || (s.task == Task::None && s.path.empty() && now - s.plannedAt > 3.0);
    if (!plan && posture == Posture::Follow) {
        const auto leader = agent.others.find(s.buddy);
        plan = leader != agent.others.end() && game::Distance(leader->second.location, s.leaderAt) > kLeaderMoved &&
               now - s.plannedAt > 1.0;
    }
    if (!plan && (posture == Posture::Advance || posture == Posture::Flank) && known.any) {
        plan = Flat(known.contact.believedLocation, s.enemyAt) > kMoved && now - s.plannedAt > 1.0;
    }
    if (!plan || (posture != Posture::Follow && !known.any) || now < s.noWalkUntil) return;
    if (!game::Awake(world, agent.actor)) return;  // the game would not walk them
    Calm(agent);
    if (Plan(world, agent, posture, known, now)) {
        Begin(world, agent, now);
    } else if (posture == Posture::Advance || posture == Posture::Flank) {
        Focus(agent, s, known.contact.believedLocation);  // there already, or no way: watch it
    }
}

// A squad about to breach does not flash on knowledge its leader does not have.
void TellSquads(Roster& roster, double now) {
    if (now < g_nextSquad) return;
    g_nextSquad = now + kSquadEvery;
    if (!Cfg().tactics) return;
    // Found through their members: a list asked of the game would be memory not given back.
    std::vector<const SDK::ASquadManager*> squads;
    for (const Agent* agent : roster.All()) {
        if (!agent->ai || agent->role != neoai::Role::Suspect) continue;
        const SDK::ASquadManager* squad = CharacterOf(*agent)->SquadManager;
        if (game::IsAlive(squad) && std::find(squads.begin(), squads.end(), squad) == squads.end()) {
            squads.push_back(squad);
        }
    }
    for (const SDK::ASquadManager* squad : squads) {
        if (squad->SquadMembers.Num() == 0) continue;
        const Agent* leader = roster.Find(squad->SquadMembers[0]);
        if (!leader || Recall(roster, *leader, now).any) continue;
        const int count = std::min(squad->SquadActivities.Num(), 16);
        for (int a = 0; a < count; ++a) {
            SDK::UObject* activity = squad->SquadActivities[a];
            if (game::IsAlive(activity) && game::IsA(activity, SDK::UBreachAndClearSquadsActivity::StaticClass())) {
                static_cast<SDK::UBreachAndClearSquadsActivity*>(activity)->SetUseGrenade(false);
            }
        }
    }
}

Move Classify(const SDK::FAIActionData& action) {
    using A = SDK::EAIAction;
    switch (action.ActionType) {
        case A::HardCover:
        case A::MoveToCover:
        case A::Hide:
        case A::Rush:
        case A::Flank:
        case A::Duel:
        case A::Push:
        case A::Reposition:
        case A::TraverseHole:
        case A::Investigate: return Move::Movement;
        case A::Custom: break;
        default: return Move::Other;
    }
    const SDK::UClass* type = action.CustomActionClass;
    if (!type) return Move::Other;
    const auto found = g_kinds.find(type);
    if (found != g_kinds.end()) return found->second;
    const std::string name = game::Name(type);
    auto has = [&](const char* part) { return neoai::names::Has(name, part); };
    Move move = Move::Other;
    if (has("AdvancetoEnemy") || has("KickDoorToTarget")) move = Move::Borrowed;
    else if (has("AdvanceToZone") || has("FallbackToZone") || has("MoveToCover") || has("Roam") ||
             has("ReturnToSpawn") || has("SeekPlayer") || has("MoveToPlayerSpawn") || has("KickDoor") ||
             has("CheckDoors")) {
        move = Move::Movement;
    }
    g_kinds[type] = move;
    return move;
}

bool Vetted(const Agent& agent, Move move, double now) {
    if (!Eligible(agent)) return true;
    const State& s = agent.tactic;
    if (Cfg().vetoStockMoves && (s.walking || s.task != Task::None)) return false;
    if (move != Move::Borrowed) return true;
    // Going to where a squadmate knows someone to be: only with something of their own.
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        if (contact.role != neoai::Role::Swat && contact.role != neoai::Role::Player) continue;
        if (contact.lastSeen >= 0 || contact.lastHeard >= 0) return true;
    }
    return false;
}

// ---- What a faulted part leaves behind ------------------------------------------

// Sets them running at `enemy`, as far as serves what they hold.
bool RunAt(SDK::UWorld* world, Agent& agent, const Vec3& enemy, bool gun, double now) {
    State& s = agent.tactic;
    const float stop = kChargeTo[gun ? 0 : 1];
    if (Flat(agent.location, enemy) <= kChargeUpon[gun ? 0 : 1]) return false;
    StopWalk(agent);
    EndTask(agent);
    s.path.clear();
    s.step = 0;
    s.purpose = Posture::Advance;
    s.plannedAt = now;
    s.unreachable = false;
    s.enemyAt = enemy;
    s.urgency = Urgency::Run;
    const Ways ways = Look(world, agent, enemy, false);  // not one to stop for a trap
    if (ways.direct.found && !ways.direct.portals.empty()) {
        const Vec3 in = rooms::SideOf(rooms::Get(world), ways.direct.portals.back(), ways.theirs, kDoorSide);
        Lay(world, s, ways.direct, ways.mine, Floor(ShortOf(in, enemy, stop)));
    } else {
        Lay(world, s, {}, -1, Floor(ShortOf(agent.location, enemy, stop)));
    }
    if (s.path.empty()) return false;
    Begin(world, agent, now);
    return true;
}

void EndCharge(Agent& agent, const char* why) {
    State& s = agent.tactic;
    if (!s.charging) return;
    Note(agent, "stops charging: %s", why);
    s.charging = 0;
    s.chargeUntil = -100;
    s.forced = false;
    s.nextThink = 0;
    if (s.task != Task::Throw) Calm(agent);
}

// Drugged, they may run straight at whoever they have just met instead of taking cover: drawn
// once for each meeting. With a gun up to where they cannot miss, else all the way.
void Charge(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.tactic;
    const auto inView = [&](neoai::ActorId id) {
        const auto sight = agent.sights.find(id);
        return sight != agent.sights.end() && sight->second.visible > 0 && now - sight->second.last < kChargeLost;
    };
    if (s.charging) {
        const Agent* them = roster.ById(s.charging);
        if (!Cfg().drugged || !Cfg().tactics) return EndCharge(agent, "switched off");
        if (!them || them->down || them->compliant) return EndCharge(agent, "nobody left to run at");
        if (now >= s.chargeUntil) return EndCharge(agent, "it has worn off");
        if (s.unreachable) return EndCharge(agent, "could not get to them");
        if (!inView(them->id)) return EndCharge(agent, "lost sight of them");
        const bool gun = ReadGun(agent, now).weapon != nullptr;
        if (Flat(agent.location, them->location) <= kChargeUpon[gun ? 0 : 1]) return EndCharge(agent, "upon them");
        const bool moved = Flat(them->location, s.enemyAt) > 100 && now - s.plannedAt > 0.4;
        if ((moved || !s.walking) && !RunAt(world, agent, them->location, gun, now)) EndCharge(agent, "no way to them");
        return;
    }
    if (!Cfg().drugged || !Cfg().tactics || !agent.traits.drugged || s.metAt == agent.noticedAt) return;
    if (now - agent.noticedAt < agent.noticeSeconds) return;
    if (now - agent.noticedAt > kMeeting) {
        s.metAt = agent.noticedAt;  // heard of, and never seen in time
        return;
    }
    if (s.forced || s.task == Task::Throw || agent.blind.active || resolve::Standing(agent, now)) return;
    const Agent* nearest = nullptr;
    for (const auto& [id, sight] : agent.sights) {
        const Agent* other = inView(id) ? roster.ById(id) : nullptr;
        if (!other || !other->Active() || !IsThreat(agent, *other)) continue;
        if (!nearest || Flat(agent.location, other->location) < Flat(agent.location, nearest->location)) nearest = other;
    }
    if (!nearest) return;
    s.metAt = agent.noticedAt;
    if (!neoai::Charges(agent.traits, agent.Seed())) return;
    ambush::Release(agent, "charging");
    const float gap = Flat(agent.location, nearest->location);
    if (!RunAt(world, agent, nearest->location, ReadGun(agent, now).weapon != nullptr, now)) return;
    s.charging = nearest->id;
    s.chargeUntil = now + neoai::GetTuning().drugged.rushSeconds;
    s.nextThink = s.chargeUntil;
    s.forced = true;
    ++g_tally.charges;
    agent.Decide(now, "CHARGES");
    Note(agent, "drugged, charges %s from %.0f cm off", game::Name(nearest->actor).c_str(), gap);
}

// A throw or a launcher shot under way is over; a door it was for is not gone back to.
void DropThrow(Agent& agent, double now) {
    State& s = agent.tactic;
    if (agent.blind.active && agent.blind.launcher) fire::EndBlind(agent, "switched off after a fault");
    if (s.task != Task::Throw) return;
    parts::Cleanup(Part::Throwing, "putting it away", [&] {
        s.resumeDoor = false;
        EndThrow(agent, now, nullptr);
    });
    s.task = Task::None;
    s.item = nullptr;
    s.forced = false;
}

// Stops what they were walking to or doing at a door, and forgets the plan. Also for the
// tactics switched off in the settings.
void DropMoves(Agent& agent) {
    State& s = agent.tactic;
    if (s.task == Task::Throw) {  // that is finished first
        s.resumeDoor = false;
        return;
    }
    if (!s.walking && s.task == Task::None && !s.focused && s.path.empty() && s.posture.posture == Posture::Stock) {
        return;
    }
    parts::Cleanup(Part::Tactics, "standing down", [&] { Calm(agent); });
    s.walking = s.focused = false;
    s.walk = s.doorJob = {};
    s.task = Task::None;
    s.path.clear();
    s.posture = {};
    s.decision = {};
}

}  // namespace

bool Eligible(const Agent& agent) {
    if (!agent.ai || agent.role != neoai::Role::Suspect || !agent.Active()) return false;
    if (resolve::HandsOff(agent) || hiding::Owns(agent) || agent.Impairment() > 0.5f) return false;
    // Complying already, even before the game counts them as surrendered: nothing of ours moves them.
    if (const auto* controller = ControllerOf(agent);
        controller && game::IsAlive(controller->CurrentActivity) &&
        game::IsA(controller->CurrentActivity, SDK::UCompliantActivity::StaticClass())) {
        return false;
    }
    const auto* character = CharacterOf(agent);
    return !character->bIsFleeing && !character->IsPlayingDead() && !activities::TakingHostage(agent);
}

Move KindOf(const SDK::FAIActionData& action) {
    Move move = Move::Other;  // with the tactics off, nothing of the game's is held back
    parts::Run(Part::Tactics, "reading a stock action", [&] { move = Classify(action); });
    return move;
}

bool ActionWanted(const Agent& agent, Move move, double now) {
    bool wanted = true;
    parts::Run(Part::Tactics, "vetting a stock action", [&] { wanted = Vetted(agent, move, now); });
    return wanted;
}

void Release(Agent& agent, const char* why) {
    State& s = agent.tactic;
    if (!s.walking && s.task == Task::None && s.posture.posture == Posture::Stock && !agent.blind.active) return;
    Note(agent, "let be: %s", why);
    fire::EndBlind(agent, why);
    if (s.task == Task::Throw && agent.Active()) {
        parts::Cleanup(Part::Throwing, "putting it away", [&] {
            s.resumeDoor = false;
            EndThrow(agent, 0, nullptr);
        });
    }
    s.task = s.task == Task::Throw ? Task::None : s.task;
    parts::Cleanup(Part::Tactics, "letting them be", [&] { Calm(agent); });
    // Forgotten whether or not the game could be told.
    s.walking = s.focused = false;
    s.walk = s.doorJob = {};
    s.task = Task::None;
    s.path.clear();
    s.posture = {};
    s.decision = {};
    s.buddy = 0;
    s.forced = false;
    s.charging = 0;
    s.chargeUntil = -100;
}

bool Charging(const Agent& agent, double now) { return agent.tactic.charging != 0 && now < agent.tactic.chargeUntil; }

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const Config& cfg = Cfg();
    const bool on = change && cfg.senses && SensesHooked() && (cfg.tactics || cfg.coverFire || cfg.throwables);
    g_probes = 0;
    g_lastUpdate = now;
    int order = 0;
    for (Agent* agent : roster.All()) {
        State& s = agent->tactic;
        ++order;
        if (agent->ai && agent->role == neoai::Role::Swat) {
            parts::Run(Part::CoverFire, "an officer's fire through cover", [&] {
                OfficerCoverFire(world, roster, *agent,
                                 change && cfg.senses && SensesHooked() && cfg.officerCoverFire && cfg.ownTrigger, now);
            });
            continue;
        }
        if (!agent->ai || agent->role != neoai::Role::Suspect) continue;
        // A throw lets go on an event in its animation, which never comes to a frozen skeleton.
        if (game::IsAlive(agent->actor, agent->index)) {
            if (s.task == Task::Throw) pose::Keep(agent->actor, agent->pose, pose::Throwing);
            else pose::Release(agent->actor, agent->pose, pose::Throwing);
        }
        if (!Eligible(*agent) || !change || (!s.forced && !on)) {
            Release(*agent, !change ? "NeoAI switched off" : !on ? "feature off" : "out of the fight");
            continue;
        }
        parts::Run(Part::Tactics, "charging", [&] { Charge(world, roster, *agent, now); });
        if (!parts::On(Part::Tactics)) s.charging = 0;
        // Setting up an ambush, or lying in one: that has their feet.
        if (!s.forced && s.task != Task::Throw && ambush::Owns(*agent)) {
            Release(*agent, "setting an ambush");
            continue;
        }
        // A part that has faulted leaves nothing of its own under way.
        if (!parts::On(Part::Throwing)) DropThrow(*agent, now);
        if (!parts::On(Part::Tactics)) DropMoves(*agent);
        if (s.task == Task::Throw) {
            parts::Run(Part::Throwing, "throwing", [&] { DriveThrow(world, *agent, now); });
        } else if (s.task == Task::Door) {
            parts::Run(Part::Tactics, "at a door", [&] { DriveDoor(world, roster, *agent, now); });
        } else if (s.task == Task::Move) {
            parts::Run(Part::Tactics, "walking", [&] { DriveMove(world, roster, *agent, now); });
        }
        parts::Run(Part::CoverFire, "watching a string through cover", [&] { CheckCoverFire(world, roster, *agent, now); });
        if (s.charging) continue;  // Charge says when it is over
        if (s.forced) {
            if (s.task == Task::None && !agent->blind.active) s.forced = false;
            continue;
        }
        if (!cfg.tactics && s.posture.posture != Posture::Stock && s.task != Task::Throw) DropMoves(*agent);
        if (now < s.nextThink) continue;
        // Spread the thinking over the frames.
        s.nextThink = now + kThinkEvery + (s.nextThink <= 0 ? (order % 8) * 0.06 : 0);
        bool threw = false;
        parts::Run(Part::Throwing, "weighing a throw", [&] {
            threw = ThinkThrow(world, *agent, Recall(roster, *agent, now), now);
        });
        if (threw) continue;
        parts::Run(Part::CoverFire, "weighing fire through cover", [&] {
            ThinkCoverFire(world, roster, *agent, Recall(roster, *agent, now), now);
        });
        parts::Run(Part::Tactics, "deciding where to go", [&] {
            ThinkPosture(world, roster, *agent, Recall(roster, *agent, now), now);
        });
    }
    if (on) parts::Run(Part::Tactics, "telling squads", [&] { TellSquads(roster, now); });
}

bool Busy(const Agent& agent) {
    return agent.tactic.task != Task::None || agent.tactic.walking || agent.blind.active;
}

void OnDetonation(Agent& thrower, double) {
    if (thrower.tactic.task == Task::Door || thrower.tactic.task == Task::Throw) thrower.tactic.banged = true;
}

bool RequestOf(const Agent& agent, Request& out) {
    const State& s = agent.tactic;
    if (!s.walking) return false;
    out.goal = s.walkTo;
    out.posture = s.purpose;
    out.urgency = s.urgency;
    return true;
}

std::string Describe(const Agent& agent) {
    const State& s = agent.tactic;
    if (s.posture.posture == Posture::Stock && s.task == Task::None && !agent.blind.active) return {};
    static constexpr const char* kTasks[] = {"", "walking", "at a door", "throwing"};
    char line[200];
    std::snprintf(line, sizeof line, "tactics: %s (%s), drive %.2f%s%s%s%s", neoai::PostureName(s.posture.posture),
                  s.decision.reason, s.decision.drive, s.task == Task::None ? "" : ", ",
                  kTasks[static_cast<int>(s.task)], agent.blind.active ? ", firing through cover" : "",
                  s.task == Task::Door ? neoai::EntryName(s.entry) : "");
    return line;
}

std::string Status(Roster& roster, const Agent& agent, double now) {
    const State& s = agent.tactic;
    const Known known = Recall(roster, agent, now);
    const Carried carried = Carries(agent);
    static constexpr const char* kTasks[] = {"none", "move", "door", "throw"};
    char line[500];
    std::snprintf(line, sizeof line,
                  "posture=%s reason=\"%s\" drive=%.2f task=%s entry=%s walking=%d goal=%.0f,%.0f,%.0f buddy=%llu "
                  "contact=%.1f believed=%.0f,%.0f,%.0f visible=%d blind=%d grenade=%d launcher=%d throwWhy=\"%s\" "
                  "eligible=%d",
                  neoai::PostureName(s.posture.posture), s.decision.reason, s.decision.drive,
                  kTasks[static_cast<int>(s.task)], neoai::EntryName(s.entry), s.walking ? 1 : 0, s.walkTo.x,
                  s.walkTo.y, s.walkTo.z, static_cast<unsigned long long>(s.buddy), known.any ? known.age : -1.0,
                  known.contact.believedLocation.x, known.contact.believedLocation.y, known.contact.believedLocation.z,
                  known.visible ? 1 : 0, agent.blind.active ? 1 : 0, carried.grenade ? 1 : 0, carried.launcher ? 1 : 0,
                  s.throwWhy, Eligible(agent) ? 1 : 0);
    // Replies are split at spaces.
    std::string text = line;
    bool quoted = false;
    for (char& c : text) {
        if (c == '"') quoted = !quoted;
        else if (c == ' ' && quoted) c = '_';
    }
    text.erase(std::remove(text.begin(), text.end(), '"'), text.end());
    return text;
}

std::string Report() {
    const Tally& t = g_tally;
    if (!t.advance && !t.flank && !t.fallBack && !t.follow && !t.hold && !t.doors && !t.throws && !t.probes) return {};
    char text[480];
    std::snprintf(text, sizeof text,
                  "tactics: %d advanced, %d went round, %d gave ground, %d followed, %d held; %d doors (%d opened, "
                  "%d peeked, %d kicked, %d shot open, %d flashed, %d held at, %d rid of a trap); %d throws (%d away, "
                  "%d lost, %d launched); "
                  "%d cover probes, %d strings, %d of them stopping for it; %d times unreachable; %d charged",
                  t.advance, t.flank, t.fallBack, t.follow, t.hold, t.doors, t.open, t.peek, t.kick, t.shot, t.flash,
                  t.doorHold, t.disarmed, t.throws, t.thrown, t.lost, t.launches, t.probes, t.cover, t.stopped, t.unreachable,
                  t.charges);
    return text;
}

void Reset() {
    g_tally = {};
    g_logged = 0;
    g_nextSquad = 0;
    g_kinds.clear();  // classes belong to the level
}

namespace {

// Where there is no room further off to go to: the far side of this one, or a few steps away.
bool StepBack(SDK::UWorld* world, Agent& agent, const Vec3& from, double now) {
    State& s = agent.tactic;
    s.path.clear();
    s.step = 0;
    s.purpose = Posture::FallBack;
    s.plannedAt = now;
    s.unreachable = false;
    s.enemyAt = from;
    s.urgency = Urgency::Run;
    const float gap = Flat(agent.location, from);
    const Vec3 feet = Floor(agent.location);
    const Vec3 chest = Up(agent.location, 20);
    Vec3 best;
    float gain = kStepBackGain;
    const auto weigh = [&](const Vec3& point) {
        const float further = Flat(point, from) - gap;
        if (further <= gain || std::fabs(point.z - feet.z) > 150) return;
        // Straight there: no walking round past the officer to get to it.
        if (!game::ClearLine(world, chest, Up(point, kBodyHeight + 20), agent.actor, nullptr)) return;
        best = point;
        gain = further;
    };
    const float away = std::atan2(feet.y - from.y, feet.x - from.x);
    for (const float turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f}) {
        for (const float reach : {600.0f, 350.0f}) {
            Vec3 floor;
            const Vec3 point{feet.x + std::cos(away + turn) * reach, feet.y + std::sin(away + turn) * reach, feet.z};
            if (OnFloor(world, point, floor)) weigh(floor);
        }
    }
    if (gain <= kStepBackGain) return false;
    s.path.push_back(Step{best});
    return true;
}

}  // namespace

bool GiveGround(SDK::UWorld* world, Agent& agent, const Vec3& from, double until, double now) {
    State& s = agent.tactic;
    if (!Eligible(agent) || s.task == Task::Throw || agent.blind.active) return false;
    Known known;
    known.any = true;
    known.contact.believedLocation = from;
    bool begun = false;
    parts::Run(Part::Tactics, "giving ground", [&] {
        StopWalk(agent);
        EndTask(agent);
        if (!Plan(world, agent, Posture::FallBack, known, now) && !StepBack(world, agent, from, now)) return;
        Begin(world, agent, now);
        begun = true;
    });
    if (!begun) return false;
    s.forced = true;
    s.nextThink = until;
    ++g_tally.fallBack;
    return true;
}

bool Withdraw(SDK::UWorld* world, Agent& agent, const Vec3& spot, const Vec3& from, double until, double now) {
    State& s = agent.tactic;
    if (!Eligible(agent) || s.task == Task::Throw || agent.blind.active) return false;
    bool begun = false;
    parts::Run(Part::Tactics, "getting out of sight", [&] {
        const Ways ways = Look(world, agent, Up(spot, kBodyHeight), false);
        if (ways.trapped) return;
        StopWalk(agent);
        EndTask(agent);
        s.path.clear();
        s.step = 0;
        s.purpose = Posture::FallBack;
        s.plannedAt = now;
        s.unreachable = false;
        s.enemyAt = from;
        s.urgency = Urgency::Run;
        Lay(world, s, ways.direct.found ? ways.direct : neoai::Route{}, ways.direct.found ? ways.mine : -1, spot);
        Begin(world, agent, now);
        begun = true;
    });
    if (!begun) return false;
    s.forced = true;
    s.nextThink = until;
    ++g_tally.fallBack;
    return true;
}

bool WayIn(SDK::UWorld* world, const Agent& agent, const Vec3& from, Vec3& at) {
    bool found = false;
    parts::Run(Part::Tactics, "the way in", [&] {
        const Ways ways = Look(world, agent, from, false);
        if (!ways.direct.found || ways.direct.portals.empty()) return;
        const Vec3 middle = rooms::Get(world).ways[static_cast<std::size_t>(ways.direct.portals.front())].middle;
        at = {middle.x, middle.y, agent.location.z + 30};
        found = true;
    });
    return found;
}

bool ForceThrow(SDK::UWorld* world, Agent& agent, const Vec3& at, bool launcherOnly, double now, std::string& why) {
    if (!Eligible(agent)) return why = "not someone who can", false;
    const Carried carried = Carries(agent);
    SDK::ABaseItem* item = carried.grenade && !launcherOnly ? carried.grenade : carried.launcher;
    if (!item) return why = "carries nothing to throw", false;
    bool begun = false;
    parts::Run(Part::Throwing, "a staged throw",
               [&] { begun = BeginThrow(world, agent, item, item == carried.launcher, at, now, false); });
    if (!begun) return why = parts::On(Part::Throwing) ? "cannot" : "throwing is off after a fault", false;
    agent.tactic.forced = true;
    return true;
}

bool ForceThrough(SDK::UWorld* world, Agent& agent, SDK::ADoor* door, double now, std::string& why) {
    if (!Eligible(agent)) return why = "not someone who can", false;
    const rooms::Building& building = rooms::Get(world);
    int index = -1;
    for (std::size_t i = 0; i < building.ways.size() && index < 0; ++i) {
        const SDK::ADoor* one = building.ways[i].door;
        if (one && (one == door || door->DriveSubDoor == one)) index = static_cast<int>(i);
    }
    if (index < 0) return why = "no way through the building by that door", false;
    const rooms::Way& way = building.ways[static_cast<std::size_t>(index)];
    const neoai::Portal& portal = building.portals[static_cast<std::size_t>(index)];
    const float side = (agent.location.x - way.middle.x) * way.normal.x + (agent.location.y - way.middle.y) * way.normal.y;
    const int room = side > 0 ? portal.a : portal.b;
    bool begun = false;
    parts::Run(Part::Tactics, "a staged way through a door", [&] {
        State& s = agent.tactic;
        Calm(agent);
        s.step = 0;
        s.purpose = Posture::Advance;
        s.plannedAt = now;
        neoai::Route route;
        route.found = true;
        route.portals = {index};
        Lay(world, s, route, room, Floor(rooms::SideOf(building, index, room, -250.0f)));
        Begin(world, agent, now);
        s.forced = begun = true;
    });
    if (!begun) why = "the tactics are off after a fault";
    return begun;
}

bool ForceFire(SDK::UWorld*, Agent& agent, const Vec3& at, int rounds, double now, std::string& why) {
    const Gun gun = ReadGun(agent, now);
    if (!gun.weapon) return why = "no gun in hand", false;
    if (!CanString()) return why = "the trigger cannot be driven", false;
    neoai::ShooterState shooter = ShooterOf(agent, gun, now);
    shooter.aimingDownSights = true;
    shooter.sightsUp = 1;
    shooter.secondsOnTarget = 1;
    bool begun = false;
    parts::Run(Part::CoverFire, "a staged string",
               [&] { begun = fire::StartBlind(agent, at, rounds, neoai::CoverFire::Aimed, shooter, false, now); });
    if (!begun) {
        return why = parts::On(Part::CoverFire) ? "the game would not start it" : "cover fire is off after a fault", false;
    }
    agent.blind.exact = true;  // a staged string shows what the cover does, not how they aim
    agent.tactic.forced = true;
    return true;
}

}  // namespace mod::tactics
