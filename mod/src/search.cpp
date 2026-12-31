#include "search.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "activities.h"
#include "agents.h"
#include "config.h"
#include "game.h"
#include "hiding.h"
#include "lean.h"
#include "log.h"
#include "resolve.h"
#include "targeting.h"
#include "traps.h"

namespace mod::search {
namespace {

using neoai::Vec3;

constexpr double kDelaySeconds = 5.0;    // out of sight this long before they are gone after
constexpr double kWindowSeconds = 30.0;  // a loss older than this is history
constexpr double kBudgetSeconds = 45.0;  // the whole search
constexpr int kStops = 4;                // where they were thought to be, and three places round it
constexpr double kLookSeconds = 2.0;     // at each
constexpr double kCheckSeconds = 0.5;
constexpr int kYields = 2;               // moves of the game's sat out before giving up
constexpr float kArrived = 90.0f;
constexpr float kSameGoal = 100.0f;      // a path ends on the navmesh, not quite where asked
constexpr float kBodyMiddle = 90.0f;     // a character's place above the floor
constexpr float kShortOfDoor = 60.0f;    // stand this far this side of a doorway and look through
constexpr double kNewsSeconds = 1.0;     // knowledge this much newer is looked at
constexpr float kNewsFar = 200.0f;       // ...and redirects the search when it puts them this far off
constexpr int kLogLines = 60;            // per level without [Debug] Trace

struct Stats {
    long started = 0, stayed = 0, reached = 0, finished = 0, found = 0, yielded = 0, redirected = 0;
} g_stats;
int g_logged = 0;

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 Up(float z) { return {0, 0, z}; }
float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

SDK::AAIController* ControllerOf(const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::AAIController::StaticClass())) return nullptr;
    return static_cast<SDK::AAIController*>(controller);
}

const SDK::ACyberneticController* BrainOf(const Agent& agent) {
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<const SDK::ACyberneticController*>(controller);
}

bool Idle(SDK::AAIController* controller) {
    return controller->GetMoveStatus() == SDK::EPathFollowingStatus::Idle;
}

// Whether the move under way is still the one we asked for.
bool Ours(SDK::AAIController* controller, const Vec3& goal) {
    auto* path = controller->GetPathFollowingComponent();
    return game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), goal) < kSameGoal;
}

// Someone who could go and look: an armed suspect with their wits about them.
bool Able(const Agent& agent) {
    if (!agent.ai || !agent.Active() || agent.role != neoai::Role::Suspect || agent.Impairment() > 0.5f) return false;
    if (resolve::HandsOff(agent) || hiding::Owns(agent)) return false;
    auto* cybernetic = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    if (cybernetic->bIsFleeing || cybernetic->IsPlayingDead() || activities::TakingHostage(agent)) return false;
    return game::IsAlive(agent.actor->GetEquippedWeapon());
}

// An enemy is in view, or has just hit them: the time for looking is over.
bool Engaged(Roster& roster, const Agent& agent, double now) {
    if (now - agent.woundedAt < 2.0) return true;
    const SDK::ACyberneticController* brain = BrainOf(agent);
    for (const auto& [id, sight] : agent.sights) {
        const Agent* other = roster.ById(id);
        if (other && other->Active() && IsThreat(agent, *other) && targeting::Sees(agent, *other, brain, now)) {
            return true;
        }
    }
    return false;
}

// The newest thing known of an enemy still up: only one that has been seen can be lost.
std::optional<neoai::Contact> Newest(Roster& roster, const Agent& agent, double now, bool seenOnly) {
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        const Agent* other = roster.ById(contact.id);
        if (!other || other->down || !IsThreat(agent, *other)) continue;
        if (seenOnly && contact.lastSeen < 0) continue;
        return contact;
    }
    return std::nullopt;
}

double When(const neoai::Contact& contact) {
    return std::max(contact.lastSeen, contact.lastHeard);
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

void Note(const Agent& agent, const char* what, const Vec3& at) {
    if (!Cfg().trace && g_logged >= kLogLines) return;
    ++g_logged;
    Log("SEARCH %s: %s, %.0f cm off", game::Name(agent.actor).c_str(), what, Flat(agent.location, at));
}

void LookAt(Agent& agent, const Vec3& point) {
    State& s = agent.search;
    if (SDK::AAIController* controller = ControllerOf(agent)) {
        s.focus = point;
        s.focused = true;
        controller->K2_SetFocalPoint(game::ToGame(point));
    }
}

void Stop(Agent& agent, const char* why) {
    State& s = agent.search;
    if (s.phase == Phase::Idle) return;
    if (SDK::AAIController* controller = ControllerOf(agent)) {
        if (s.phase == Phase::Going && Ours(controller, s.goal)) controller->StopMovement();
        // Only ours to take back: the game sets its own when it has something to look at.
        if (s.focused && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 1) {
            controller->K2_ClearFocus();
        }
    }
    s.focused = false;
    s.phase = Phase::Idle;
    s.tried.clear();
    if (why) Note(agent, why, s.goal);
}

void Arrive(Agent& agent, double now, bool reached) {
    State& s = agent.search;
    s.tried.push_back(s.goal);
    ++s.stops;
    if (reached) ++g_stats.reached;
    s.phase = Phase::Looking;
    s.lookUntil = now + kLookSeconds;
    // Through the doorway they came to, else about where they are thought to have gone.
    if (s.opening) LookAt(agent, s.goal + s.across * 250.0f + Up(kBodyMiddle));
    else if (std::hypot(s.heading.x, s.heading.y) > 30) {
        const float length = std::hypot(s.heading.x, s.heading.y);
        LookAt(agent, agent.location + Vec3{s.heading.x / length, s.heading.y / length, 0} * 300.0f);
    }
}

// Sends them to s.goal. False when the game will not take the order.
bool Go(Agent& agent, double now) {
    State& s = agent.search;
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller) return false;
    // No partial paths: a place that cannot be reached is left out, not half walked to.
    if (controller->MoveToLocation(game::ToGame(s.goal), 30.0f, false, true, false, true, traps::Rules(agent, s.goal),
                                   false) ==
        SDK::EPathFollowingRequestResult::Failed) {
        return false;
    }
    s.phase = Phase::Going;
    s.slowAt = now;
    s.moveDeadline = now + 4.0 + Flat(agent.location, s.goal) / 100.0;
    lean::Want(agent, {});
    LookAt(agent, s.goal + Up(kBodyMiddle));
    return true;
}

// The next doorway or piece of cover round where they are thought to be.
bool Choose(SDK::UWorld* world, Agent& agent) {
    State& s = agent.search;
    std::vector<neoai::SearchPlace> places;
    std::vector<Vec3> across;
    const float radius = neoai::GetTuning().tactics.searchRadius;
    for (const placement::Doorway& door : placement::Doorways(world)) {
        if (Flat(door.middle, s.believed) > radius) continue;
        places.push_back({door.middle, true});
        across.push_back(door.across);
    }
    for (const Vec3& cover : placement::CoverPoints(world)) {
        if (Flat(cover, s.believed) > radius) continue;
        places.push_back({cover, false});
        across.push_back({});
    }
    while (true) {
        const int index = neoai::NextSearchPlace(places, s.tried, agent.location - Up(kBodyMiddle), s.believed,
                                                 s.heading);
        if (index < 0) return false;
        const neoai::SearchPlace& place = places[static_cast<std::size_t>(index)];
        Vec3 at = place.at;
        Vec3 beyond{};
        if (place.opening) {
            // Stop this side of it and look through.
            const Vec3 normal = across[static_cast<std::size_t>(index)];
            const Vec3 offset = agent.location - place.at;
            const float ours = offset.x * normal.x + offset.y * normal.y < 0 ? -1.0f : 1.0f;
            at = place.at + normal * (ours * kShortOfDoor);
            beyond = normal * -ours;
        }
        Vec3 floor;
        if (OnFloor(world, at, floor) && Flat(floor, at) <= 100) {
            s.goal = floor;
            s.opening = place.opening;
            s.across = beyond;
            return true;
        }
        s.tried.push_back(place.at);
    }
}

// Aims the search at `contact`: where they are thought to be first.
bool Redirect(SDK::UWorld* world, Agent& agent, const neoai::Contact& contact) {
    State& s = agent.search;
    Vec3 floor;
    if (!OnFloor(world, contact.believedLocation - Up(kBodyMiddle), floor)) return false;
    s.quarry = contact.id;
    s.informed = When(contact);
    s.believed = floor;
    const auto sight = agent.sights.find(contact.id);
    s.heading = sight != agent.sights.end() && contact.lastHeard <= contact.lastSeen ? sight->second.moving : Vec3{};
    s.goal = floor;
    s.opening = false;
    s.tried.clear();
    s.stops = 0;
    return true;
}

// Whether to set off, asked once for each time someone is lost.
void Consider(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.search;
    const std::optional<neoai::Contact> contact = Newest(roster, agent, now, true);
    if (!contact) return;
    const double age = now - contact->lastSeen;
    if (age < kDelaySeconds || age > kWindowSeconds || contact->lastSeen == s.lost) return;
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller || !Idle(controller) || std::hypot(agent.velocity.x, agent.velocity.y) > 40) return;
    if (Engaged(roster, agent, now)) return;

    s.lost = contact->lastSeen;
    if (!neoai::GoesLooking(agent.skill, agent.stress, agent.morale, neoai::MixSeed(agent.id, 0x6c6f6f6bull))) {
        ++g_stats.stayed;  // they wait instead (placement.cpp)
        return;
    }
    placement::Cancel(agent, now);
    s.startedAt = now;
    s.yields = 0;
    if (!Redirect(world, agent, *contact) || !Go(agent, now)) return;
    ++g_stats.started;
    Note(agent, "goes to look", s.goal);
}

void Drive(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.search;
    if (!Able(agent)) return Stop(agent, "can no longer");
    if (Engaged(roster, agent, now)) {
        ++g_stats.found;
        return Stop(agent, "has them in view");
    }
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller) return Stop(agent, nullptr);
    if (now - s.startedAt > kBudgetSeconds) {
        ++g_stats.finished;
        return Stop(agent, "gives up");
    }
    // Heard or seen something newer of one of them: that is where to look now.
    if (now >= s.nextCheck) {
        s.nextCheck = now + kCheckSeconds;
        const std::optional<neoai::Contact> news = Newest(roster, agent, now, false);
        if (news && When(*news) > s.informed + kNewsSeconds) {
            s.informed = When(*news);
            s.lost = std::max(s.lost, news->lastSeen);
            const bool moved = news->id != s.quarry ||
                               Flat(news->believedLocation, s.believed) > kNewsFar;
            if (moved && Redirect(world, agent, *news)) {
                ++g_stats.redirected;
                if (s.phase != Phase::Waiting && !Go(agent, now)) Arrive(agent, now, false);
                return;
            }
        }
    }

    switch (s.phase) {
        case Phase::Going: {
            const float speed = std::hypot(agent.velocity.x, agent.velocity.y);
            if (speed > 15) s.slowAt = now;
            if (Flat(agent.location, s.goal) < kArrived) return Arrive(agent, now, true);
            if (!Idle(controller) && !Ours(controller, s.goal)) {
                // The game has other plans for them: its move runs.
                ++g_stats.yielded;
                s.phase = Phase::Waiting;
                if (++s.yields > kYields) Stop(agent, "is taken elsewhere");
                return;
            }
            if (now - s.slowAt > 1.5 || now > s.moveDeadline) return Arrive(agent, now, false);
            break;
        }
        case Phase::Looking:
            if (now < s.lookUntil || !Idle(controller)) break;
            if (s.stops >= kStops || !Choose(world, agent)) {
                ++g_stats.finished;
                return Stop(agent, "finds nobody");
            }
            if (!Go(agent, now)) Arrive(agent, now, false);
            break;
        case Phase::Waiting:
            if (Idle(controller) && std::hypot(agent.velocity.x, agent.velocity.y) < 30 && !Go(agent, now)) {
                Arrive(agent, now, false);
            }
            break;
        default: break;
    }
}

}  // namespace

void Cancel(Agent& agent) {
    Stop(agent, nullptr);
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const Config& cfg = Cfg();
    const bool on = change && cfg.search && cfg.senses;
    for (Agent* agent : roster.All()) {
        State& s = agent->search;
        if (tactics::Busy(*agent) || ambush::Owns(*agent)) {
            if (s.phase != Phase::Idle) Stop(*agent, "has other things to do");
            continue;
        }
        if (s.phase != Phase::Idle) {
            if (!on) Stop(*agent, nullptr);
            else Drive(world, roster, *agent, now);
            continue;
        }
        if (!on || now < s.nextCheck) continue;
        s.nextCheck = now + kCheckSeconds;
        if (Able(*agent)) Consider(world, roster, *agent, now);
    }
}

std::string Describe(const Agent& agent) {
    const State& s = agent.search;
    if (s.phase == Phase::Idle) return {};
    char line[120];
    snprintf(line, sizeof line, "searching: %s %s, stop %d of %d",
             s.phase == Phase::Going     ? "walking to"
             : s.phase == Phase::Looking ? "looking round at"
                                         : "waiting to go on to",
             s.stops == 0 ? "where they were" : s.opening ? "a doorway" : "cover", s.stops + 1, kStops);
    return line;
}

std::string Report() {
    if (!g_stats.started && !g_stats.stayed) return {};
    char text[256];
    snprintf(text, sizeof text,
             "search: %ld set off, %ld waited instead, %ld places reached, %ld ran out, %ld found them, %ld moves "
             "of the game's sat out, %ld redirected by news",
             g_stats.started, g_stats.stayed, g_stats.reached, g_stats.finished, g_stats.found, g_stats.yielded,
             g_stats.redirected);
    g_stats = {};
    return text;
}

void Reset() {
    g_stats = {};
    g_logged = 0;
}

}  // namespace mod::search
