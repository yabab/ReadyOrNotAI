#include "placement.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>

#include <neoai/tuning.h>

#include "activities.h"
#include "agents.h"
#include "body.h"
#include "civilian.h"
#include "config.h"
#include "game.h"
#include "hiding.h"
#include "log.h"
#include "perf.h"
#include "resolve.h"
#include "hunt.h"
#include "search.h"
#include "traps.h"

namespace mod::placement {
namespace {

using neoai::Lean;
using neoai::Vec3;

constexpr int kLeans = 7;  // none and the six directions, in the order of neoai::Lean
constexpr float kPi = 3.14159265f;
constexpr double kThreatSeconds = 10.0;  // how long a threat last known of is still peeked at
// Before contact: how long what was heard is worth watching for, how long someone who has
// heard nothing stands about before setting up, and how far off a way in may be.
constexpr double kHeardSeconds = 60.0;
constexpr double kWaitSeconds = 8.0;
constexpr double kStandSeconds = 1.5;
constexpr float kAlert = 0.25f;
constexpr float kApproachRange = 1500.0f;
constexpr float kTooClose = 250.0f;      // nearer than this it is a fight, not a peek
constexpr float kEdgeInset = 25.0f;      // behind an edge: enough to hide standing, to clear leaning
constexpr float kRelocate = 35.0f;       // less than this is staying put
constexpr float kRealCover = 0.35f;      // a spot worth walking to hides all but this, one way or another
constexpr float kWorthLeaning = 0.2f;    // a lean has to hide, or show, this much more than standing
constexpr double kAfterNothing = 3.0;    // before looking again when standing was as good as it gets
constexpr double kSearchEvery = 1.0, kReviewEvery = 2.5;
constexpr float kMoved = 50.0f;  // own or threat's movement that makes a decision stale
constexpr float kSameGoal = 75.0f;  // a path ends on the navmesh, not quite at the spot asked for
// Having moved, no further move for this long, unless the threat shifts this much.
constexpr double kStayPut = 8.0;
constexpr float kThreatShift = 200.0f;
constexpr int kLogLines = 60;    // decisions logged per level without [Debug] Trace
constexpr double kFollowed = 0.2;  // s after a lean stops, the body is there too
// Leaning is begun facing about the right way and all but standing, and given up only when well
// out of that: at one limit for both they went back and forth.
constexpr float kFacing = 45.0f, kFacingStill = 65.0f;    // degrees off the threat
constexpr float kStanding = 40.0f, kStandingStill = 80.0f;  // cm/s
constexpr float kElsewhere = 40.0f;  // cm: further off than this they are doing something else
constexpr float kSteady = 3.0f;    // cm of the head's way: not worth moving for
constexpr int kAdjustTraces = 39;  // the most one adjustment is likely to cost
constexpr double kNotAwaited = 0.5;  // s a look waits for the traces to work it out

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 Up(float z) { return {0, 0, z}; }
float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
float YawTo(const Vec3& from, const Vec3& to) { return std::atan2(to.y - from.y, to.x - from.x); }

// Where a threat is believed to be, as points to look for.
struct Belief {
    neoai::ActorId id = 0;
    Agent* actor = nullptr;
    bool seen = false;  // in view now: its own bones may be used
    Vec3 at;            // the middle of the body
    Vec3 eyes, head, chest;
    float spread = 0;  // cm of doubt about where
    bool approach = false;  // nobody: a way in that is watched
};

struct Spot {
    Vec3 at;    // the actor location there
    Vec3 goal;  // ...on the navmesh
    float travel = 0;
    const char* kind = "here";
    float lowerShown = 1;  // hips and knees, which a lean barely moves
    bool screened = false;
    std::array<neoai::PeekOption, kLeans> pose{};
    std::array<bool, kLeans> possible{};
};

struct Choice {
    int spot = -1, lean = 0;
};

struct Job {
    bool active = false;
    neoai::ActorId agent = 0;
    Belief belief;
    neoai::ShooterState shooter;
    std::vector<Spot> spots;
    int next = 0;  // the spot to screen
    std::array<Choice, 3> best{};  // the pose it is in, then the two best others
    int measured = -1;  // -1 screening, else how many of `best` have been measured
    bool review = false;  // only the spot held, to see whether it still serves
    float height = 90;    // actor location above the floor
};

struct Cover {
    Vec3 at;  // on the floor
};
struct Door {
    const SDK::ADoor* actor = nullptr;
    int index = -1;
    Vec3 hinge, along, normal;  // along the closed door from the hinge, and across it
    float width = 0;
};

Job g_job;
std::vector<Cover> g_cover;
std::vector<Door> g_doors;
bool g_gathered = false;
double g_gatherAt = 0;
int g_logged = 0;
int g_frameTraces = 0;
bool g_adjusted = false;  // somebody's lean has been worked out this frame
std::vector<Doorway> g_doorways;
std::vector<Vec3> g_coverFloor;
struct {
    int searches, reviews, moves, arrived, gaveUp, holds, stayed, traces, ambushes, looks, guessed;
} g_stats{};

bool Clear(SDK::UWorld* world, const Vec3& from, const Vec3& to, const Agent& self, const Belief& threat) {
    SDK::AActor* mine = self.actor->GetEquippedWeapon();
    SDK::AActor* theirs = threat.actor ? threat.actor->actor->GetEquippedWeapon() : nullptr;
    if (!game::IsAlive(mine)) mine = nullptr;
    if (!game::IsAlive(theirs)) theirs = nullptr;
    ++g_frameTraces;
    ++g_stats.traces;
    return game::ClearLine(world, from, to, self.actor, threat.actor ? threat.actor->actor : nullptr, mine, theirs);
}

// What we can see is held to both directions: a trace that starts inside something, or meets
// a one-sided surface from behind, passes where the eye would not.
bool Sees(SDK::UWorld* world, const Vec3& from, const Vec3& to, const Agent& self, const Belief& threat) {
    return Clear(world, from, to, self, threat) && Clear(world, to, from, self, threat);
}

void Gather(SDK::UWorld* world) {
    g_gathered = true;
    g_cover.clear();
    g_doors.clear();
    g_doorways.clear();
    g_coverFloor.clear();
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ACoverPoint::StaticClass(), &found);
    for (int i = 0; i < found.Num(); ++i) {
        if (game::IsAlive(found[i])) g_cover.push_back({game::Location(found[i])});
    }
    SDK::TArray<SDK::AActor*> doors;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ADoor::StaticClass(), &doors);
    for (int i = 0; i < doors.Num(); ++i) {
        if (!game::IsAlive(doors[i])) continue;
        auto* door = static_cast<SDK::ADoor*>(doors[i]);
        Door out;
        out.actor = door;
        out.index = door->Index;
        out.hinge = game::Location(door);
        const Vec3 right = game::ToCore(door->GetActorRightVector());
        out.normal = game::Forward(door);
        SDK::FVector origin{}, extent{};
        door->GetActorBounds(true, &origin, &extent, false);
        out.width = std::clamp(2.0f * static_cast<float>(std::max(extent.X, extent.Y)), 80.0f, 250.0f);
        // Which way along the actor's right axis the leaf lies.
        const Vec3 middle = game::ToCore(origin) - out.hinge;
        out.along = right * (middle.x * right.x + middle.y * right.y < -10 ? -1.0f : 1.0f);
        g_doors.push_back(out);
    }
    for (const Door& door : g_doors) {
        g_doorways.push_back({door.hinge + door.along * (door.width / 2), door.normal, door.width});
    }
    for (const Cover& cover : g_cover) g_coverFloor.push_back(cover.at);
    Log("Placement: %zu cover points, %zu doors", g_cover.size(), g_doors.size());
}

// How far the doors around `at` stand open, added up: a change means the lines have changed.
float DoorsAt(const Vec3& at) {
    float sum = 0;
    for (const Door& door : g_doors) {
        if (Flat(door.hinge, at) > 600 || !game::IsAlive(door.actor, door.index)) continue;
        sum += std::abs(door.actor->OpenCloseAmount);
    }
    return sum;
}

// Whether they have an enemy to answer. One lying in ambush has not until one is in view:
// what they only hear does not take their sights off the way they chose.
bool Knows(const Agent& agent, double now) {
    Vec3 watched;
    return now - agent.threatAt <= kThreatSeconds && !ambush::Watching(agent, watched);
}

// Where that one is, as far as this character knows.
Belief BeliefOf(const Agent& self, Agent& other, const neoai::Contact& contact, double now) {
    static const SDK::FName kHead = game::MakeName(L"head"), kChest = game::MakeName(L"spine_3");
    Belief out;
    out.actor = &other;
    out.id = contact.id;
    const auto sight = self.sights.find(contact.id);
    out.seen = sight != self.sights.end() && now - sight->second.last < 0.6 && game::IsAlive(other.actor->Mesh);
    if (out.seen) {
        out.at = other.location;
        out.eyes = game::Eyes(other.actor);
        out.head = game::ToCore(other.actor->Mesh->GetSocketLocation(kHead));
        out.chest = game::ToCore(other.actor->Mesh->GetSocketLocation(kChest));
    } else {
        out.at = contact.believedLocation;
        out.eyes = out.head = out.at + Up(65);
        out.chest = out.at + Up(30);
        out.spread = contact.uncertaintyRadius;
    }
    return out;
}

// A way in, watched for whoever may come through at `at`.
Belief WayIn(const Vec3& at) {
    Belief out;
    out.approach = true;
    out.at = at;
    out.eyes = out.head = at + Up(65);
    out.chest = at + Up(30);
    out.spread = 40;
    return out;
}

// The threat this character would watch: the nearest it knows of, freshest first.
bool Believe(Roster& roster, const Agent& self, double now, Belief& out) {
    float best = 1e9f;
    neoai::Contact chosen;
    Agent* actor = nullptr;
    for (const neoai::Contact& contact : self.memory.Contacts(now)) {
        Agent* other = roster.ById(contact.id);
        if (!other || other->down || !IsThreat(self, *other)) continue;
        const double age = now - std::max(contact.lastSeen, contact.lastHeard);
        if (age > kThreatSeconds) continue;
        const float distance = game::Distance(self.location, contact.believedLocation);
        if (distance > Cfg().peekRange) continue;
        const float score = distance + 200.0f * static_cast<float>(age);
        if (score >= best) continue;
        best = score;
        chosen = contact;
        actor = other;
    }
    if (!actor) return false;
    out = BeliefOf(self, *actor, chosen, now);
    return true;
}

// Whoever they are peeking at as they know of them now, or the way in they are watching.
bool StillKnown(Roster& roster, const Agent& self, double now, Belief& out) {
    if (self.place.approach) {
        out = WayIn(self.place.threatAt);
        return true;
    }
    Agent* other = roster.ById(self.place.threat);
    if (!other) return false;
    for (const neoai::Contact& contact : self.memory.Contacts(now)) {
        if (contact.id != self.place.threat) continue;
        out = BeliefOf(self, *other, contact, now);
        return true;
    }
    return false;
}

// Someone who could be waiting for whoever comes: an armed suspect on their feet.
bool MayAmbush(const Agent& agent, double now) {
    return Cfg().beforeContact && agent.ai && agent.Active() && agent.role == neoai::Role::Suspect &&
           agent.place.stillSince >= 0 && now - agent.place.stillSince >= kStandSeconds;
}

// The newest thing heard or seen of the other side, recent enough to wait for.
std::optional<Vec3> Heard(Roster& roster, const Agent& self, double now) {
    for (const neoai::Contact& contact : self.memory.Contacts(now)) {
        const Agent* other = roster.ById(contact.id);
        if (!other || other->down || !IsThreat(self, *other)) continue;
        if (now - std::max(contact.lastSeen, contact.lastHeard) > kHeardSeconds) continue;
        return contact.believedLocation;
    }
    return std::nullopt;
}

// Where someone not yet upon them would come from, for one who has heard something or is
// waiting: the point to watch. From nothing but what they heard and the doorways around.
bool Approach(SDK::UWorld* world, Roster& roster, const Agent& self, double now, Belief& out) {
    // Lying in ambush: the opening they chose, whatever has been heard since.
    Vec3 watched;
    const bool lying = ambush::Watching(self, watched);
    const std::optional<Vec3> heard = Heard(roster, self, now);
    if (!lying && !heard && self.memory.Alertness(now) < kAlert) {
        // Nothing to go on: some set up anyway, once they have stood about a while.
        if (!neoai::SetsUpWaiting(self.skill, neoai::MixSeed(self.id, 0x7761697400ull))) return false;
        const bool waiting = self.place.phase == Phase::Holding && self.place.approach;
        if (!waiting && now - self.place.stillSince < kWaitSeconds) return false;
    }

    Vec3 at = watched;
    bool found = lying;
    // Heard in this very room: that is where to look.
    if (!found && heard && game::Distance(self.location, *heard) <= Cfg().peekRange &&
        Flat(self.location, *heard) >= kTooClose &&
        game::ClearLine(world, game::Eyes(self.actor), *heard + Up(30), self.actor, nullptr)) {
        at = *heard;
        found = true;
    }
    if (!found) {
        std::vector<Vec3> openings;
        for (const Doorway& door : g_doorways) openings.push_back(door.middle);
        // Doorways are on the floor, and so is what they are measured against.
        const Vec3 feet = self.location - Up(90);
        std::optional<Vec3> from;
        if (heard) from = *heard - Up(90);
        const int index = neoai::ChooseApproach(feet, from, openings, kApproachRange);
        if (index < 0) return false;
        const Doorway& door = g_doorways[static_cast<std::size_t>(index)];
        const Vec3 offset = self.location - door.middle;
        const float ours = offset.x * door.across.x + offset.y * door.across.y < 0 ? -1.0f : 1.0f;
        // Just on our side of it, at the height of a body: whoever comes through appears there.
        at = door.middle + door.across * (ours * 30.0f) + Up(90);
    }
    out = WayIn(at);
    return true;
}

// Whether the character is in a state to place itself at all.
bool Able(const Agent& agent, const Gun& gun, double now) {
    if (!agent.ai || !agent.Active() || agent.Impairment() > 0.5f) return false;
    if (agent.rising || resolve::Shamming(agent) || hiding::Owns(agent)) return false;
    if (!civilian::MayPlace(agent)) return false;  // their state says where they go
    auto* cybernetic = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    if (cybernetic->bIsFleeing || cybernetic->IsPlayingDead() || activities::TakingHostage(agent)) return false;
    switch (agent.role) {
        case neoai::Role::Suspect:
            return gun.weapon != nullptr;  // a knife or bare hands close in instead
        case neoai::Role::Civilian:
            return agent.stress > 0.1f || now - agent.threatAt < 3.0;
        default:
            return gun.weapon != nullptr;
    }
}

float Search(const Agent& agent) {
    const Config& cfg = Cfg();
    switch (agent.role) {
        case neoai::Role::Suspect: return cfg.peekSearch;
        case neoai::Role::Civilian: return cfg.civilianSearch;
        default: return cfg.swatStep;
    }
}

// Somebody is there, or (with Yield) it is a doorway, where nobody is to stand.
bool Claimed(const Roster& roster, const Agent& self, const Vec3& at) {
    const bool yield = Cfg().yield;
    const float room = yield ? neoai::GetTuning().movement.spacing : 70.0f;
    for (const Agent* other : roster.All()) {
        if (other == &self || other->down) continue;
        if (Flat(other->location, at) < room) return true;
        if (other->place.phase != Phase::Idle && Flat(other->place.spot, at) < room) return true;
    }
    if (yield) {
        for (const Doorway& door : g_doorways) {
            if (neoai::InDoorway(at, door.middle, door.across, door.width)) return true;
        }
    }
    return false;
}

bool OnNavmesh(SDK::UWorld* world, const Vec3& floor, float reach, Vec3& out) {
    SDK::FVector projected{};
    SDK::FVector extent{};
    extent.X = reach, extent.Y = reach, extent.Z = 120;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(floor), &projected, nullptr, {},
                                                               extent)) {
        return false;
    }
    out = game::ToCore(projected);
    return Flat(out, floor) <= reach && std::abs(out.z - floor.z) <= 100;
}

// Adds a spot at `at` (an actor location) if it can be walked straight to.
void Consider(SDK::UWorld* world, const Roster& roster, const Agent& self, const Vec3& start, const Vec3& at,
              const char* kind) {
    const float travel = Flat(at, self.location);
    if (travel < kRelocate || travel > Search(self) + 1) return;
    // A civilian never moves towards what it is hiding from.
    if (self.role == neoai::Role::Civilian && Flat(at, g_job.belief.at) < Flat(self.location, g_job.belief.at) - 30) return;
    if (Flat(at, g_job.belief.at) < kTooClose) return;
    Vec3 goal;
    if (!OnNavmesh(world, at - Up(g_job.height), 45, goal)) return;
    SDK::FVector hit{};
    if (SDK::UNavigationSystemV1::NavigationRaycast(world, game::ToGame(start), game::ToGame(goal), &hit, {}, nullptr)) {
        return;
    }
    Spot spot;
    spot.goal = goal;
    spot.at = goal + Up(g_job.height);
    spot.travel = Flat(spot.at, self.location);
    spot.kind = kind;
    if (Claimed(roster, self, spot.at)) return;
    for (const Spot& other : g_job.spots) {
        if (Flat(other.at, spot.at) < 40) return;
    }
    g_job.spots.push_back(spot);
}

// Steps sideways from where the character stands until the line to the threat changes
// between hidden and open, narrows the edge down, and takes a place just behind it.
void EdgeSpot(SDK::UWorld* world, const Roster& roster, const Agent& self, const Vec3& start, const Vec3& eye,
              bool hidden, const Vec3& side) {
    const Belief& threat = g_job.belief;
    const float reach = std::min(Search(self) + kEdgeInset, 220.0f);
    const Vec3 waist = self.location;
    float inside = 0, outside = -1;  // offsets still as hidden as here, and no longer
    for (const float step : {60.0f, 120.0f, 220.0f}) {
        const float d = std::min(step, reach);
        if (!Clear(world, waist, waist + side * d, self, threat)) break;  // no way there
        const bool open = Clear(world, eye + side * d, threat.head, self, threat);
        if (open == hidden) {
            outside = d;
            break;
        }
        inside = d;
        if (d >= reach) break;
    }
    if (outside < 0) return;
    for (int i = 0; i < 3; ++i) {
        const float middle = (inside + outside) / 2;
        const bool open = Clear(world, eye + side * middle, threat.head, self, threat);
        if (open == hidden) outside = middle;
        else inside = middle;
    }
    // Hidden here: stop short of where it opens. In the open here: go past where it hides.
    const float offset = hidden ? inside - kEdgeInset : outside + kEdgeInset;
    if (offset > 0) Consider(world, roster, self, start, self.location + side * offset, "edge");
}

void Spots(SDK::UWorld* world, const Roster& roster, const Agent& self) {
    Spot here;
    here.at = self.location;
    here.goal = here.at - Up(g_job.height);
    g_job.spots.push_back(here);
    if (g_job.review || Search(self) < kRelocate) return;

    Vec3 start;
    if (!OnNavmesh(world, self.location - Up(g_job.height), 60, start)) return;
    g_job.height = self.location.z - start.z;
    const Belief& threat = g_job.belief;
    const float yaw = YawTo(self.location, threat.at);
    const Vec3 side{-std::sin(yaw), std::cos(yaw), 0};

    lean::Points upright;
    if (!lean::Leaned(self, Lean::None, upright)) return;
    const Vec3 eye = lean::ToWorld(upright.eye, self.location, yaw);
    const bool hidden = !Clear(world, eye, threat.head, self, threat);
    EdgeSpot(world, roster, self, start, eye, hidden, side);
    EdgeSpot(world, roster, self, start, eye, hidden, side * -1.0f);

    // The game's own cover points, nearest first: the two that hide at least low down.
    std::vector<std::pair<float, const Cover*>> nearby;
    const float floor = start.z;
    for (const Cover& cover : g_cover) {
        const float distance = Flat(cover.at, self.location);
        if (distance >= kRelocate && distance <= Search(self) && std::abs(cover.at.z - floor) < 100) {
            nearby.emplace_back(distance, &cover);
        }
    }
    std::sort(nearby.begin(), nearby.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    int taken = 0, tried = 0;
    for (const auto& [distance, cover] : nearby) {
        if (taken >= 2 || tried >= 6) break;
        ++tried;
        if (Clear(world, threat.eyes, cover->at + Up(55), self, threat)) continue;
        const std::size_t before = g_job.spots.size();
        Consider(world, roster, self, start, cover->at + Up(g_job.height), "cover");
        if (g_job.spots.size() > before) ++taken;
    }

    // Door frames: just past either jamb, on our side of the wall.
    const Door* closest = nullptr;
    float closestAt = Search(self) + 100;
    for (const Door& door : g_doors) {
        const Vec3 middle = door.hinge + door.along * (door.width / 2);
        const float distance = Flat(middle, self.location);
        if (distance < closestAt && std::abs(door.hinge.z - floor) < 150) closest = &door, closestAt = distance;
    }
    if (!closest) return;
    const Vec3 offset = self.location - closest->hinge;
    const float ours = offset.x * closest->normal.x + offset.y * closest->normal.y < 0 ? -1.0f : 1.0f;
    for (const float end : {0.0f, 1.0f}) {
        const Vec3 jamb = closest->hinge + closest->along * (closest->width * end) +
                          closest->along * (end > 0 ? 22.0f : -22.0f) + closest->normal * (ours * 50.0f);
        Consider(world, roster, self, start, {jamb.x, jamb.y, self.location.z}, "door");
    }
}

// Every pose at one spot, coarsely: head and chest each way.
void Screen(SDK::UWorld* world, const Agent& self, Spot& spot) {
    const Belief& threat = g_job.belief;
    const float yaw = YawTo(spot.at, threat.at);
    lean::Points upright;
    if (!lean::Leaned(self, Lean::None, upright)) return;
    const auto world_ = [&](const Vec3& local) { return lean::ToWorld(local, spot.at, yaw); };

    float lower = 0;
    for (const Vec3& point : {upright.pelvis, upright.kneeLeft, upright.kneeRight}) {
        if (Clear(world, threat.eyes, world_(point), self, threat)) lower += 1.0f / 3;
    }
    spot.lowerShown = lower;

    // Where the threat is in doubt, look for it a little to each side too.
    const float doubt = threat.spread > 60 ? std::min(threat.spread, 150.0f) : 0.0f;
    const Vec3 aside{-std::sin(yaw) * doubt, std::cos(yaw) * doubt, 0};

    for (int lean = 0; lean < kLeans; ++lean) {
        lean::Points p;
        if (!lean::Leaned(self, static_cast<Lean>(lean), p)) continue;
        const Vec3 eye = world_(p.eye);
        float sees = 0;
        if (Sees(world, eye, threat.head, self, threat)) sees += 0.5f;
        if (Sees(world, eye, threat.chest, self, threat)) sees += 0.5f;
        if (doubt > 0) {
            float wide = 0;
            if (Sees(world, eye, threat.chest + aside, self, threat)) wide += 0.5f;
            if (Sees(world, eye, threat.chest - aside, self, threat)) wide += 0.5f;
            sees = (sees + wide) / 2;
        }
        float shows = 0.35f * lower;
        if (Clear(world, threat.eyes, world_(p.head), self, threat)) shows += 0.2f;
        if (Clear(world, threat.eyes, world_(p.chest), self, threat)) shows += 0.45f;

        neoai::PeekOption& option = spot.pose[static_cast<std::size_t>(lean)];
        option.position = spot.at;
        option.stance = game::Crouched(self.actor) ? neoai::Stance::Crouched : neoai::Stance::Standing;
        option.lean = static_cast<Lean>(lean);
        option.targetVisible = sees;
        option.selfExposed = shows;
        option.travelDistance = spot.travel;
        spot.possible[static_cast<std::size_t>(lean)] = true;
    }
    spot.screened = true;
}

// Whether the body can get there: the head and chest must not go through anything.
bool CanLean(SDK::UWorld* world, const Agent& self, const Spot& spot, Lean lean) {
    if (lean == Lean::None) return true;
    const float yaw = YawTo(spot.at, g_job.belief.at);
    lean::Points upright, leaned;
    if (!lean::Leaned(self, Lean::None, upright) || !lean::Leaned(self, lean, leaned)) return false;
    return Clear(world, lean::ToWorld(upright.eye, spot.at, yaw), lean::ToWorld(leaned.eye, spot.at, yaw), self,
                 g_job.belief) &&
           Clear(world, lean::ToWorld(upright.chest, spot.at, yaw), lean::ToWorld(leaned.chest, spot.at, yaw), self,
                 g_job.belief);
}

// The share of a body posed like that, at `at` and facing `yaw`, that the threat can see.
float Shown(SDK::UWorld* world, const Agent& self, const Belief& threat, const lean::Points& p, const Vec3& at,
            float yaw, float lower) {
    const Vec3 shoulder{-std::sin(yaw) * 18, std::cos(yaw) * 18, 0};
    const Vec3 chest = lean::ToWorld(p.chest, at, yaw);
    float head = 0, upper = 0;
    if (Clear(world, threat.eyes, lean::ToWorld(p.head, at, yaw), self, threat)) head += 0.5f;
    if (Clear(world, threat.eyes, lean::ToWorld(p.eye, at, yaw), self, threat)) head += 0.5f;
    if (Clear(world, threat.eyes, chest, self, threat)) upper += 1.0f / 3;
    if (Clear(world, threat.eyes, chest + shoulder, self, threat)) upper += 1.0f / 3;
    if (Clear(world, threat.eyes, chest - shoulder, self, threat)) upper += 1.0f / 3;
    return 0.2f * head + 0.45f * upper + 0.35f * lower;
}

// One pose closely: every part of the threat from eyes and muzzle, more of ourselves from theirs.
void Measure(SDK::UWorld* world, const Agent& self, Spot& spot, Lean lean) {
    const Belief& threat = g_job.belief;
    neoai::PeekOption& option = spot.pose[static_cast<std::size_t>(lean)];
    if (!CanLean(world, self, spot, lean)) {
        spot.possible[static_cast<std::size_t>(lean)] = false;
        return;
    }
    const float yaw = YawTo(spot.at, threat.at);
    lean::Points p;
    lean::Leaned(self, lean, p);
    const auto world_ = [&](const Vec3& local) { return lean::ToWorld(local, spot.at, yaw); };
    const Vec3 eye = world_(p.eye), muzzle = world_(p.muzzle);

    float shootable = 0;
    if (threat.seen) {
        const float facing = game::BearingDegrees(game::Forward(threat.actor->actor), threat.at, spot.at);
        const neoai::BodyView view =
            body::Measure(world, self.actor, threat.actor->actor, eye, muzzle, threat.chest, facing);
        g_frameTraces += 2 * body::kSamples;
        g_stats.traces += 2 * body::kSamples;
        using neoai::BodyPart;
        shootable = 0.15f * view[BodyPart::Head].visible + 0.55f * view[BodyPart::Torso].visible +
                    0.15f * view[BodyPart::LeftArm].visible + 0.15f * view[BodyPart::RightArm].visible;
        if (shootable > 0 && !Clear(world, threat.head, eye, self, threat) &&
            !Clear(world, threat.chest, eye, self, threat)) {
            shootable = 0;
            option.targetVisible = 0;
        }
    } else {
        const Vec3 aside{-std::sin(yaw) * 18, std::cos(yaw) * 18, 0};
        const Vec3 points[] = {threat.head, threat.chest, threat.chest + aside, threat.chest - aside, threat.at};
        for (const Vec3& point : points) {
            if (Sees(world, eye, point, self, threat) && Clear(world, muzzle, point, self, threat)) shootable += 0.2f;
        }
    }
    option.muzzleBlocked = shootable <= 0 && option.targetVisible > 0;
    if (!option.muzzleBlocked) option.targetVisible = shootable;

    option.selfExposed = Shown(world, self, threat, p, spot.at, yaw, spot.lowerShown);
}

float LeastShown(const Spot& spot) {
    float least = 1;
    for (int lean = 0; lean < kLeans; ++lean) {
        if (spot.possible[static_cast<std::size_t>(lean)]) {
            least = std::min(least, spot.pose[static_cast<std::size_t>(lean)].selfExposed);
        }
    }
    return least;
}

// Walking away from the threat's sight is for someone who has nothing to shoot with; the
// others move only to where they will still see (or, hit a civilian, peek at) something.
bool Worthwhile(const Spot& spot, const neoai::PeekOption& pose) {
    if (spot.travel <= kRelocate) return true;
    const bool blind = g_job.shooter.roundsInMagazine <= 0 && !g_job.shooter.lookOnly;
    return LeastShown(spot) <= kRealCover && (blind || pose.targetVisible > 0);
}

// The pose the character is in or has chosen, the one others have to beat.
Lean CurrentPose(const Agent& agent) {
    return agent.place.phase == Phase::Holding ? agent.place.peek : g_job.shooter.lean;
}

// The poses worth a closer look: the current one, and the best two of the rest.
void Shortlist(const Agent& agent) {
    const neoai::ShooterState& shooter = g_job.shooter;
    const Lean current = CurrentPose(agent);
    std::array<float, 2> score{-1e9f, -1e9f};
    g_job.best = {};
    if (g_job.spots.front().possible[static_cast<std::size_t>(current)]) {
        g_job.best[0] = {0, static_cast<int>(current)};
    }
    for (int s = 0; s < static_cast<int>(g_job.spots.size()); ++s) {
        const Spot& spot = g_job.spots[static_cast<std::size_t>(s)];
        if (!spot.screened) continue;
        for (int lean = 0; lean < kLeans; ++lean) {
            if (!spot.possible[static_cast<std::size_t>(lean)] ||
                !Worthwhile(spot, spot.pose[static_cast<std::size_t>(lean)])) {
                continue;
            }
            if (s == 0 && static_cast<Lean>(lean) == current) continue;  // already there
            const float value = neoai::ScorePeek(spot.pose[static_cast<std::size_t>(lean)], shooter);
            if (value > score[0]) {
                score[1] = score[0], g_job.best[2] = g_job.best[1];
                score[0] = value, g_job.best[1] = {s, lean};
            } else if (value > score[1]) {
                score[1] = value, g_job.best[2] = {s, lean};
            }
        }
    }
}

// The pose at `spot` to draw back into: the one that shows least, if that differs enough.
Lean HideAt(const Spot& spot, const neoai::ShooterState& shooter) {
    neoai::ShooterState empty = shooter;
    empty.roundsInMagazine = 0;
    empty.lookOnly = false;
    empty.lean = Lean::None;
    std::vector<neoai::PeekOption> options;
    for (int lean = 0; lean < kLeans; ++lean) {
        if (!spot.possible[static_cast<std::size_t>(lean)]) continue;
        neoai::PeekOption option = spot.pose[static_cast<std::size_t>(lean)];
        option.travelDistance = 0;
        options.push_back(option);
    }
    const int chosen = neoai::ChoosePeek(options, empty);
    return chosen < 0 ? Lean::None : options[static_cast<std::size_t>(chosen)].lean;
}

double Span(const Agent& agent, double now, double least, double most) {
    const std::uint64_t seed = neoai::MixSeed(agent.id, static_cast<std::uint64_t>(now * 1000));
    return least + (most - least) * static_cast<double>(seed % 1000) / 1000.0;
}

SDK::AAIController* ControllerOf(const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::AAIController::StaticClass())) return nullptr;
    return static_cast<SDK::AAIController*>(controller);
}

void Stop(Agent& agent, double now, double again) {
    State& s = agent.place;
    if (s.phase == Phase::Idle) return;
    if (auto* controller = ControllerOf(agent)) {
        // A move of ours that another order has replaced is left to run.
        if (s.phase == Phase::Moving) {
            auto* path = controller->GetPathFollowingComponent();
            if (game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), s.goal) < kSameGoal) {
                controller->StopMovement();
            }
        }
        // Only ours to take back: the game sets its own when it has something to look at.
        if (s.focused && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 1) {
            controller->K2_ClearFocus();
        }
    }
    s.focused = false;
    lean::Want(agent, {});
    s.phase = Phase::Idle;
    s.approach = false;
    s.nextSearch = now + again;
}

void Hold(Agent& agent, double now) {
    State& s = agent.place;
    if (s.phase != Phase::Holding) s.eyesOff = s.muzzleOff = {};
    s.phase = Phase::Holding;
    s.checked = false;
    s.peeking = true;
    s.judged = false;
    s.switchAt = now + (s.civilian ? Span(agent, now, 0.6, 1.5) : Span(agent, now, 1.2, 3.0));
    s.nextSearch = now + kReviewEvery;
    ++g_stats.holds;
}

void Write(const Agent& agent, const char* what, const Spot& spot, float travel) {
    if (!Cfg().trace && g_logged >= kLogLines) return;
    ++g_logged;
    const State& s = agent.place;
    Log("PEEK %s: %s %s %.0f cm, %s %.0f cm%s: peek %s (sees %.0f%%, shows %.0f%%), hide %s (shows %.0f%%)",
        game::Name(agent.actor).c_str(), what, spot.kind, travel, g_job.belief.approach ? "way in" : "threat",
        game::Distance(spot.at, g_job.belief.at), g_job.belief.seen || g_job.belief.approach ? "" : " (believed)",
        lean::Name(s.peek), s.sees * 100, s.shows * 100, lean::Name(s.hide), s.hideShows * 100);
}

// The search is over: keep what we have, or take up the better pose.
void Decide(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.place;
    const neoai::ShooterState& shooter = g_job.shooter;
    const Lean current = CurrentPose(agent);

    std::vector<neoai::PeekOption> options;
    std::vector<Choice> from;
    for (const Choice& choice : g_job.best) {
        if (choice.spot < 0) continue;
        const Spot& spot = g_job.spots[static_cast<std::size_t>(choice.spot)];
        // Measured closely it may see less than the screening promised.
        if (!spot.possible[static_cast<std::size_t>(choice.lean)] ||
            !Worthwhile(spot, spot.pose[static_cast<std::size_t>(choice.lean)])) {
            continue;
        }
        options.push_back(spot.pose[static_cast<std::size_t>(choice.lean)]);
        from.push_back(choice);
    }
    // The first option is the current pose: ChoosePeek moves off it only for a clear gain.
    // (When that pose has turned out not to be possible, the best of the others it is.)
    const bool haveCurrent =
        !from.empty() && from.front().spot == 0 && from.front().lean == static_cast<int>(current);
    int chosen = neoai::ChoosePeek(options, shooter);
    if (haveCurrent && chosen == 0) chosen = -1;
    if (!haveCurrent && chosen < 0 && !from.empty()) chosen = 0;
    const Choice take = chosen >= 0 ? from[static_cast<std::size_t>(chosen)] : Choice{0, static_cast<int>(current)};
    const Spot& spot = g_job.spots[static_cast<std::size_t>(take.spot)];
    const bool relocate = spot.travel > kRelocate;

    const neoai::PeekOption& pose = spot.pose[static_cast<std::size_t>(take.lean)];
    Lean hide = HideAt(spot, shooter);
    if (!CanLean(world, agent, spot, hide)) hide = Lean::None;
    const float hideShows = spot.pose[static_cast<std::size_t>(hide)].selfExposed;
    Lean peek = static_cast<Lean>(take.lean);
    float sees = pose.targetVisible, shows = pose.selfExposed;
    // Nothing to be seen that way: there is only the hiding.
    if (sees < 0.05f) peek = hide, shows = hideShows, sees = spot.pose[static_cast<std::size_t>(hide)].targetVisible;
    // In the open a lean buys next to nothing over standing: then stand.
    const neoai::PeekOption& upright = spot.pose[static_cast<std::size_t>(Lean::None)];
    const auto idle = [&](Lean l) {
        const neoai::PeekOption& p = spot.pose[static_cast<std::size_t>(l)];
        return l != Lean::None && p.selfExposed > upright.selfExposed - kWorthLeaning &&
               p.targetVisible < upright.targetVisible + kWorthLeaning;
    };
    if (idle(peek)) peek = Lean::None, sees = upright.targetVisible, shows = upright.selfExposed;
    if (idle(hide)) hide = Lean::None;
    // Hiding no better than peeking: just watch.
    if (spot.pose[static_cast<std::size_t>(hide)].selfExposed > shows - kWorthLeaning) hide = peek;

    const bool keeping = chosen < 0 && s.phase == Phase::Holding;
    if (!keeping && !relocate && peek == Lean::None && hide == Lean::None) {
        // Standing upright is as good as it gets here.
        ++g_stats.stayed;
        // Longer still when neither side has moved since it last came to this.
        const bool same = Flat(agent.location, s.idleAt) < kMoved && Flat(g_job.belief.at, s.idleThreat) < kMoved;
        const double wait = same ? 2 * kAfterNothing : kAfterNothing;
        s.idleAt = agent.location;
        s.idleThreat = g_job.belief.at;
        Stop(agent, now, wait);
        s.nextSearch = now + wait;
        return;
    }
    if (g_job.belief.approach && !(s.phase == Phase::Holding && s.approach)) ++g_stats.ambushes;
    s.threat = g_job.belief.id;
    s.threatAt = g_job.belief.at;
    s.approach = g_job.belief.approach;
    s.decidedAt = now;
    s.doors = DoorsAt(spot.at);
    s.civilian = agent.role == neoai::Role::Civilian;
    if (s.peek != peek || s.hide != hide) s.judged = false;
    s.lower = spot.lowerShown;
    s.peek = peek;
    s.hide = hide;
    s.sees = sees;
    s.shows = shows;
    s.hideShows = hide == peek ? shows : hideShows;

    if (relocate) {
        auto* controller = ControllerOf(agent);
        // Someone already on their way somewhere keeps going: the game's orders come first.
        if (!controller || controller->GetMoveStatus() != SDK::EPathFollowingStatus::Idle ||
            controller->MoveToLocation(game::ToGame(spot.goal), 20.0f, false, true, false, true,
                                       traps::Rules(agent, spot.goal), false) ==
                SDK::EPathFollowingRequestResult::Failed) {
            s.nextSearch = now + 3.0;
            return;
        }
        ++g_stats.moves;
        s.movedAt = now;
        s.movedThreat = g_job.belief.at;
        lean::Want(agent, {});
        s.phase = Phase::Moving;
        s.spot = spot.at;
        s.goal = spot.goal;
        s.slowAt = now;
        s.moveDistance = spot.travel;
        s.moveDeadline = now + 2.0 + spot.travel / 100.0;
        Write(agent, "moving to", spot, spot.travel);
        return;
    }
    if (keeping) {
        s.nextSearch = now + kReviewEvery;
        return;
    }
    s.spot = agent.location;
    const bool fresh = s.phase != Phase::Holding;
    Hold(agent, now);
    if (fresh || chosen >= 0) Write(agent, "holding", spot, 0);
}

// ---- How far to lean -----------------------------------------------------------

// A look begins, or they get back behind it: how they judge it this time. Getting back, one
// who judges it goes all the way, which shows the least there is to show.
void Judge(Agent& agent, double now) {
    State& s = agent.place;
    s.judged = true;
    s.judgedPeeking = s.peeking;
    s.draw = neoai::DrawLean(agent.traits, agent.Seed());
    s.fitted = false;
    s.lookAt = s.adjustAt = now;
    if (!s.peeking) s.hideAt = lean::Between({}, lean::Full(s.hide), s.draw.judges ? 1.0f : s.draw.guess);
}

// The body never ends up just where the leaning was to put it. By how much is noted, and goes
// into what is worked out next. False while it is still on its way.
bool Learn(Agent& agent, const Belief& threat, float yaw, double now) {
    State& s = agent.place;
    lean::Points expected;
    if (!lean::Settled(agent, now, kFollowed) || !lean::Leaned(agent, lean::Now(agent), expected)) return false;
    // Nobody stands quite still: what it comes to over a few looks, not where they are just now.
    const bool first = s.eyesOff.x == 0 && s.eyesOff.y == 0 && s.eyesOff.z == 0;
    const auto off = [&](const Vec3& really, const Vec3& foreseen, Vec3& out) {
        const Vec3 by = lean::ToLocal(really, agent.location, yaw) - foreseen;
        if (std::hypot(by.x, by.y, by.z) > kElsewhere) return false;
        out = first ? by : out + (by - out) * 0.5f;
        return true;
    };
    const Vec3 eyes = game::Eyes(agent.actor);
    if (Cfg().trace) {
        const Vec3 by = lean::ToLocal(eyes, agent.location, yaw) - expected.eye - s.eyesOff;
        Log("LEAN %s: at rest %.0f cm from where that was worked out to be%s", game::Name(agent.actor).c_str(),
            std::hypot(by.x, by.y, by.z), first ? ", first time" : "");
    }
    if (!off(eyes, expected.eye, s.eyesOff)) return false;
    const auto* weapon = agent.actor->GetEquippedWeapon();
    if (game::IsAlive(weapon) && game::IsAlive(weapon->BulletSpawn) &&
        game::AngleDegrees(game::WeaponDirection(agent.actor), threat.chest - eyes) < 15) {
        if (off(game::ToCore(weapon->BulletSpawn->K2_GetComponentLocation()), expected.muzzle, s.muzzleOff)) return true;
    }
    // The muzzle says nothing while the gun is down: then it goes with the eyes.
    s.muzzleOff = s.eyesOff;
    return true;
}

// The body at that lean, going by what it has been found to be off by.
bool BodyAt(const Agent& agent, const lean::Amount& amount, lean::Points& out) {
    if (!lean::Leaned(agent, amount, out)) return false;
    const State& s = agent.place;
    out.eye = out.eye + s.eyesOff;
    out.head = out.head + s.eyesOff;
    out.chest = out.chest + s.eyesOff;
    out.muzzle = out.muzzle + s.muzzleOff;
    return true;
}

// Works out how far they lean for this look, and again every so often while it lasts: the
// least that gives eyes and gun a line to what they are after, somewhere between the pose that
// hides them and the full lean that was chosen, and then as far past it as they misjudge it.
// Whoever does not judge it leans as they happen to, and thinks again only if that shows them
// nothing.
void Adjust(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.place;
    if (now < s.adjustAt) return;
    const double again = agent.traits.adjustSeconds;
    // Hiding no better than looking, they only watch: then they lean out from upright.
    const bool watches = s.hide == s.peek;
    const lean::Amount hide = watches ? lean::Amount{} : lean::Full(s.hide), peek = lean::Full(s.peek);
    const auto allTheWay = [&] {
        if (!s.fitted) {
            s.peekAt = lean::Between({}, peek, s.draw.judges ? 1.0f : s.draw.guess);
            s.enough = 1, s.past = 0;
        }
        s.fitted = true;
        s.adjustAt = now + again;
    };
    Belief threat;
    if (hide == peek || !StillKnown(roster, agent, now, threat)) return allTheWay();
    if (g_adjusted || !perf::HasTraces(kAdjustTraces, Cfg().traceBudget)) {
        if (!s.fitted && now - s.lookAt > kNotAwaited) allTheWay();
        return;
    }
    g_adjusted = true;

    const float yaw = YawTo(agent.location, threat.at);
    const bool learned = Learn(agent, threat, yaw, now);
    lean::Points hidden, out;
    if (!BodyAt(agent, hide, hidden) || !BodyAt(agent, peek, out)) return allTheWay();

    const auto world_ = [&](const Vec3& local) { return lean::ToWorld(local, agent.location, yaw); };
    const auto sees = [&](const lean::Points& p, const Vec3& point) {
        return Sees(world, world_(p.eye), point, agent, threat);
    };
    const auto reaches = [&](const lean::Points& p, const Vec3& point) {
        return Clear(world, world_(p.muzzle), point, agent, threat);
    };
    // What they are after: a shot at the chest, else at the head, else at the waist. Without a
    // gun, or where it gets to none of them, a look at one.
    const Vec3* point = nullptr;
    bool shoots = false;
    for (const Vec3* each : {&threat.chest, &threat.head, &threat.at}) {
        if (!sees(out, *each)) continue;
        const bool shot = !s.civilian && reaches(out, *each);
        if (!point || shot) point = each, shoots = shot;
        if (shot || s.civilian) break;
    }
    if (!point && s.fitted) {  // out of reach for now: no reason to come out further
        s.adjustAt = now + again;
        return;
    }
    const auto serves = [&](const lean::Amount& amount) {
        lean::Points p;
        if (!point || !BodyAt(agent, amount, p)) return false;
        return sees(p, *point) && (!shoots || reaches(p, *point));
    };
    // To one who does not judge it, seeing anything of them is good enough.
    const auto glimpses = [&](const lean::Amount& amount) {
        lean::Points p;
        return BodyAt(agent, amount, p) && (sees(p, threat.chest) || sees(p, threat.head));
    };

    // How far the head has gone from hiding, along the whole way.
    const Vec3 way = out.eye - hidden.eye;
    const float length = std::max(std::hypot(way.x, way.y, way.z), 1.0f);
    const auto gone = [&](const lean::Points& p) {
        const Vec3 by = p.eye - hidden.eye;
        return (by.x * way.x + by.y * way.y + by.z * way.z) / length;
    };
    const auto cmAt = [&](float share) {
        lean::Points p;
        return BodyAt(agent, lean::Between(hide, peek, share), p) ? gone(p) : share * length;
    };

    const bool serving = s.fitted && (s.draw.judges ? serves(s.peekAt) : glimpses(s.peekAt));
    const bool fresh = !s.fitted || (point && !serving);
    if (s.fitted && fresh) s.draw = neoai::DrawLean(agent.traits, agent.Seed());  // that was no good
    lean::Amount to = s.peekAt;
    if (fresh || s.draw.judges) {
        s.enough = 1;
        if (point && (s.draw.judges || Cfg().trace)) {
            float least = 0;
            for (int i = 0; i < 6; ++i) {
                const float middle = (least + s.enough) / 2;
                if (serves(lean::Between(hide, peek, middle))) s.enough = middle;
                else least = middle;
            }
        }
        // Guessing, they come out from upright, or up from where they were down.
        if (s.draw.judges) to = lean::Between(hide, peek, neoai::LeanTo(s.draw, s.enough, cmAt));
        else if (s.peek == Lean::None) to = lean::Between(hide, peek, s.draw.guess);
        else to = lean::Between({}, peek, s.draw.guess);
    }
    lean::Points there, was;
    if (!BodyAt(agent, to, there) || !BodyAt(agent, s.peekAt, was)) return allTheWay();
    if (serving && game::Distance(there.eye, was.eye) < kSteady) to = s.peekAt, there = was;

    s.shows = Shown(world, agent, threat, there, agent.location, yaw, s.lower);
    // Leaning can be what covers them: where all the way shows less, that is how far it takes.
    bool covers = false;
    if (point && s.draw.judges && s.enough < 1) {
        const float all = Shown(world, agent, threat, out, agent.location, yaw, s.lower);
        covers = all < s.shows - 0.05f;
        if (covers) to = peek, there = out, s.enough = 1, s.shows = all;
    }
    s.past = gone(there) - cmAt(s.enough);
    s.peekAt = to;
    s.fitted = true;
    // Nobody has moved and the body is where it was thought to be: no hurry.
    const bool still = learned && Flat(threat.at, s.fitThreat) < 3 && Flat(agent.location, s.fitFrom) < 3;
    s.fitThreat = threat.at;
    s.fitFrom = agent.location;
    s.adjustAt = now + (still ? std::max(again, 1.0) : again);
    if (!fresh) return;
    ++g_stats.looks;
    g_stats.guessed += !s.draw.judges;
    if (!Cfg().trace) return;
    Log("LEAN %s: %s, %s, %s: it takes %.0f%% for %s, goes to %.0f cm past that, shows %.0f%% (all the way %.0f%%)",
        game::Name(agent.actor).c_str(), neoai::SkillName(agent.skill), lean::Name(s.peek),
        s.draw.judges ? "judges it" : "guesses", s.enough * 100,
        !point ? "nothing" : covers ? "cover" : shoots ? "a shot" : "a look", s.past, s.shows * 100,
        Shown(world, agent, threat, out, agent.location, yaw, s.lower) * 100);
}

// Once per held spot: how far the eyes really are from where the choosing expected them.
void Check(Agent& agent, double now, const lean::Amount& wanted) {
    State& s = agent.place;
    if (s.checked || lean::Direction(wanted) == Lean::None || !lean::Settled(agent, now, kFollowed)) return;
    s.checked = true;
    lean::Points p;
    if ((!Cfg().trace && g_logged >= kLogLines) || !lean::Leaned(agent, wanted, p)) return;
    ++g_logged;
    const Vec3 expected = lean::ToWorld(p.eye, agent.location, YawTo(agent.location, s.threatAt));
    Log("PEEK %s: leaning %s %.0f%%, eyes %.0f cm from where expected", game::Name(agent.actor).c_str(),
        lean::Name(lean::Direction(wanted)), lean::Share(wanted) * 100,
        game::Distance(expected, game::Eyes(agent.actor)));
}

// Carries out the decision taken for one character.
void Drive(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.place;
    const Gun gun = ReadGun(agent, now);
    const Agent* threat = s.approach ? nullptr : roster.ById(s.threat);
    // A real threat ends the waiting: the ordinary rules then take over.
    Vec3 watched;
    const bool lying = ambush::Watching(agent, watched);
    const bool over = s.approach ? (!Cfg().beforeContact && !lying) || Knows(agent, now)
                                 : lying || !threat || threat->down || now - agent.threatAt > kThreatSeconds;
    if (!Able(agent, gun, now) || over) {
        Stop(agent, now, s.approach ? 0 : kSearchEvery);
        return;
    }
    const float speed = std::hypot(agent.velocity.x, agent.velocity.y);
    if (s.phase == Phase::Moving) {
        if (speed > 30) s.slowAt = now;
        const float left = Flat(agent.location, s.spot);
        if (left < 25 || (left < kRelocate + 10 && speed < 15)) {
            ++g_stats.arrived;
            Hold(agent, now);
            s.nextSearch = now + 0.7;  // look again from where it really stopped
            s.decidedAt = -100;
        } else if (now - s.slowAt > 0.8 || now > s.moveDeadline || left > s.moveDistance + 150) {
            // Stopped short, or the game has other plans.
            ++g_stats.gaveUp;
            if (Cfg().trace || g_logged < kLogLines) {
                ++g_logged;
                Log("PEEK %s: move given up, %.0f of %.0f cm to go (%s)", game::Name(agent.actor).c_str(), left,
                    s.moveDistance,
                    left > s.moveDistance + 150 ? "taken elsewhere"
                    : now > s.moveDeadline      ? "too slow"
                                                : "stopped");
            }
            Stop(agent, now, 3.0);
        }
        return;
    }
    // Something else has taken the character elsewhere, or the threat is upon it: where it
    // really is if it is in view, else where it is believed to be.
    const auto sight = agent.sights.find(s.threat);
    const Vec3 upon = threat && sight != agent.sights.end() && now - sight->second.last < 0.6 ? threat->location
                                                                                              : s.threatAt;
    if (Flat(agent.location, s.spot) > 70 || (!s.approach && Flat(agent.location, upon) < kTooClose)) {
        Stop(agent, now, 2.0);
        return;
    }
    const bool reloading = gun.weapon && gun.rounds == 0;
    const bool pinned = agent.suppression > 0.5f || now - agent.shotAtAt < 0.8;
    if (now >= s.switchAt) {
        // Someone waiting on a way in stays on it; the others, officers too, duck back between
        // looks.
        s.peeking = s.approach || !s.peeking;
        const double span = s.civilian ? (s.peeking ? Span(agent, now, 0.6, 1.5) : Span(agent, now, 2.0, 4.0))
                                       : (s.peeking ? Span(agent, now, 1.2, 3.0) : Span(agent, now, 0.6, 2.0));
        s.switchAt = now + span;
        // Keep the eyes on where the threat is believed to be.
        if (auto* controller = ControllerOf(agent)) {
            s.focus = s.threatAt + Up(30);
            s.focused = true;
            controller->K2_SetFocalPoint(game::ToGame(s.focus));
        }
    }
    if ((reloading || pinned) && s.peeking && s.hide != s.peek) {
        s.peeking = false;
        s.switchAt = now + Span(agent, now, 0.8, 1.8);
    }
    if (!s.judged || s.judgedPeeking != s.peeking) Judge(agent, now);
    // NeoAI has an officer's lean in hand all along, or the game leans them its own way in between.
    if (agent.role == neoai::Role::Swat) lean::Wake(agent, now + 0.5);
    // A lean is meant relative to the threat: hold it only while facing that way, standing.
    const bool out = lean::Now(agent) != lean::Amount{};
    const float off = game::BearingDegrees(game::Forward(agent.actor), agent.location, s.threatAt);
    lean::Amount wanted;
    if (off < (out ? kFacingStill : kFacing) && speed < (out ? kStandingStill : kStanding)) {
        if (s.peeking) Adjust(world, roster, agent, now);
        // Until it is known how far out to go they stay as they are.
        wanted = !s.peeking ? s.hideAt : s.fitted ? s.peekAt : lean::Now(agent);
    }
    lean::Want(agent, wanted);
    Check(agent, now, wanted);
}

// Has anything the decision rested on moved?
bool Stale(const Agent& agent, const Belief& threat) {
    const State& s = agent.place;
    return s.threat != threat.id || Flat(s.threatAt, threat.at) > kMoved || Flat(s.spot, agent.location) > kMoved ||
           std::abs(DoorsAt(agent.location) - s.doors) > 5;
}

// Picks whose turn it is and sets up the search.
bool Begin(SDK::UWorld* world, Roster& roster, double now) {
    Agent* next = nullptr;
    bool nextKnows = false;
    for (Agent* agent : roster.All()) {
        if (!agent->ai || !agent->Active() || agent->place.phase == Phase::Moving) continue;
        if (agent->search.phase != search::Phase::Idle || hunt::Walking(*agent)) continue;  // off looking for someone
        if (tactics::Busy(*agent)) continue;
        // Setting up an ambush: nothing until they are where they mean to wait.
        Vec3 watched;
        const bool lying = ambush::Watching(*agent, watched);
        if (ambush::Owns(*agent) && !lying && agent->ambush.phase != ambush::Phase::Sprung) continue;
        State& s = agent->place;
        const bool knows = Knows(*agent, now);
        if (!knows && !lying && !MayAmbush(*agent, now)) continue;
        // A holding character is looked at again early when what it rests on has moved.
        const bool due = now >= s.nextSearch || (s.phase == Phase::Holding && now - s.decidedAt > 0.5 &&
                                                 s.nextSearch - now > 0.2 && Flat(s.spot, agent->location) > kMoved);
        // Whoever has a threat to answer goes before whoever is only waiting.
        if (due && (!next || (knows && !nextKnows) || (knows == nextKnows && s.nextSearch < next->place.nextSearch))) {
            next = agent;
            nextKnows = knows;
        }
    }
    if (!next) return false;

    Agent& agent = *next;
    State& s = agent.place;
    s.nextSearch = now + kSearchEvery;
    const Gun gun = ReadGun(agent, now);
    Belief belief;
    const float speed = std::hypot(agent.velocity.x, agent.velocity.y);
    const bool known = Knows(agent, now);
    if (!g_gathered) Gather(world);
    if (!Able(agent, gun, now) || speed > 60 ||
        !(known ? Believe(roster, agent, now, belief) : Approach(world, roster, agent, now, belief)) ||
        (!belief.approach && Flat(agent.location, belief.at) < kTooClose)) {
        Stop(agent, now, known ? kSearchEvery : kAfterNothing);
        return false;
    }
    // SWAT hold what they were ordered to: they only work an angle on someone they can see.
    if (agent.role == neoai::Role::Swat && !belief.seen && s.phase == Phase::Idle) return false;
    // A stopped skeleton says nothing of how it stands now: have it posed, then look.
    const bool posed = lean::Posed(agent, now);
    lean::Wake(agent, now + 1.5);
    if (!posed) {
        s.nextSearch = now + 0.4;
        return false;
    }
    lean::Look(agent, now, true);
    lean::Points points;
    if (!lean::Leaned(agent, Lean::None, points)) {
        Stop(agent, now, 0.5);  // never yet seen upright in this stance: straighten first
        return false;
    }
    if (s.phase == Phase::Holding && !Stale(agent, belief) && now - s.decidedAt < 6.0) {
        s.nextSearch = now + kReviewEvery;
        return false;
    }

    g_job = {};
    g_job.active = true;
    g_job.agent = agent.id;
    g_job.belief = belief;
    g_job.shooter = ShooterOf(agent, gun, now);
    g_job.shooter.lookOnly = agent.role == neoai::Role::Civilian;
    // What another pose has to beat is the look they have chosen, however far into it they are.
    if (s.phase == Phase::Holding) g_job.shooter.lean = s.peek;
    g_job.height = static_cast<float>(agent.actor->CapsuleComponent->GetScaledCapsuleHalfHeight());
    // While a held spot still looks sound, or it has only just moved, only the poses where
    // it stands are judged: no shuffling to and fro.
    const bool settling = now - s.movedAt < kStayPut && Flat(s.movedThreat, belief.at) < kThreatShift;
    g_job.review = settling || (s.phase == Phase::Holding && !Stale(agent, belief));
    ++(g_job.review ? g_stats.reviews : g_stats.searches);
    return true;
}

// One step of the search in hand; false when it cannot be taken this frame.
bool Step(SDK::UWorld* world, Roster& roster, double now) {
    Agent* agent = roster.ById(g_job.agent);
    Belief& belief = g_job.belief;
    belief.actor = belief.approach ? nullptr : roster.ById(belief.id);
    const bool gone = belief.approach ? !agent || Knows(*agent, now)
                                      : !belief.actor || belief.actor->down;
    if (!agent || !agent->Active() || gone || agent->search.phase != search::Phase::Idle || tactics::Busy(*agent) ||
        ambush::Going(*agent) ||
        !civilian::MayPlace(*agent) || (agent->place.phase == Phase::Moving)) {
        g_job.active = false;
        return true;
    }
    if (belief.seen && !game::IsAlive(belief.actor->actor->Mesh)) belief.seen = false;

    // Each step's likely cost, against the frame's allowances.
    const int cost = g_job.spots.empty() ? 30 : g_job.measured < 0 ? 55 : 2 * body::kSamples + 16;
    const Config& cfg = Cfg();
    if (!perf::HasTraces(cost, cfg.traceBudget) || (g_frameTraces > 0 && g_frameTraces + cost > cfg.peekTraces)) {
        return false;
    }

    if (g_job.spots.empty()) {
        Spots(world, roster, *agent);
    } else if (g_job.measured < 0) {
        if (g_job.next < static_cast<int>(g_job.spots.size())) {
            Screen(world, *agent, g_job.spots[static_cast<std::size_t>(g_job.next++)]);
        } else {
            Shortlist(*agent);
            g_job.measured = 0;
        }
    } else if (g_job.measured < static_cast<int>(g_job.best.size())) {
        const Choice choice = g_job.best[static_cast<std::size_t>(g_job.measured++)];
        if (choice.spot >= 0) {
            Measure(world, *agent, g_job.spots[static_cast<std::size_t>(choice.spot)], static_cast<Lean>(choice.lean));
        }
    } else {
        Decide(world, *agent, now);
        g_job.active = false;
    }
    return true;
}

}  // namespace

const std::vector<Doorway>& Doorways(SDK::UWorld* world) {
    if (!g_gathered) Gather(world);
    return g_doorways;
}

const std::vector<Vec3>& CoverPoints(SDK::UWorld* world) {
    if (!g_gathered) Gather(world);
    return g_coverFloor;
}

void Cancel(Agent& agent, double now) {
    Stop(agent, now, kSearchEvery);
    if (g_job.active && g_job.agent == agent.id) g_job.active = false;
}

void Reset() {
    g_job = {};
    g_cover.clear();
    g_doors.clear();
    g_doorways.clear();
    g_coverFloor.clear();
    g_gathered = false;
    g_logged = 0;
    g_stats = {};
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const Config& cfg = Cfg();
    const bool on = change && cfg.placement && cfg.lean;
    g_adjusted = false;
    for (Agent* agent : roster.All()) {
        // How long they have been standing: what someone waiting does.
        const float speed = std::hypot(agent->velocity.x, agent->velocity.y);
        if (speed > 15) agent->place.stillSince = -1;
        else if (agent->place.stillSince < 0 || agent->place.stillSince > now) agent->place.stillSince = now;
        if (agent->place.phase == Phase::Idle) continue;
        if (!on || tactics::Busy(*agent) || ambush::Going(*agent) || !civilian::MayPlace(*agent)) Stop(*agent, now, 0);
        else Drive(world, roster, *agent, now);
    }
    if (!on) {
        g_job.active = false;
        return;
    }
    // Those who might soon lean need their upright shape remembered while they still stand.
    for (Agent* agent : roster.All()) {
        if (agent->ai && agent->Active() && now - agent->threatAt < kThreatSeconds) lean::Look(*agent, now);
    }
    g_frameTraces = 0;
    for (int i = 0; i < 4; ++i) {
        if (!g_job.active && !Begin(world, roster, now)) break;
        if (!Step(world, roster, now)) break;
        if (g_frameTraces >= cfg.peekTraces) break;
    }
}

std::string Describe(const Agent& agent) {
    const State& s = agent.place;
    char line[160];
    if (s.phase == Phase::Moving) {
        snprintf(line, sizeof line, "placing: walking %.0f cm to %s", Flat(agent.location, s.spot),
                 lean::Name(s.peek));
    } else if (s.phase == Phase::Holding) {
        const lean::Amount amount = s.peeking ? s.peekAt : s.hideAt;
        snprintf(line, sizeof line, "placing: %s%s %s %.0f%% (sees %.0f%%, shows %.0f%% / %.0f%%)",
                 s.approach ? "on a way in, " : "", s.peeking ? "peeking" : "hiding",
                 lean::Name(lean::Direction(amount)), lean::Share(amount) * 100, s.sees * 100, s.shows * 100,
                 s.hideShows * 100);
    } else {
        return {};
    }
    return line;
}

std::string Report() {
    if (!g_stats.searches && !g_stats.reviews) return {};
    char text[256];
    snprintf(text, sizeof text,
             "placement: %d searches, %d reviews, %d moves (%d arrived, %d gave up), %d holds, %d stayed upright, "
             "%d traces, %d positions on a way in, %d leans judged and %d guessed",
             g_stats.searches, g_stats.reviews, g_stats.moves, g_stats.arrived, g_stats.gaveUp, g_stats.holds,
             g_stats.stayed, g_stats.traces, g_stats.ambushes, g_stats.looks - g_stats.guessed, g_stats.guessed);
    g_stats = {};
    return text;
}

}  // namespace mod::placement
