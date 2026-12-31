#include "hiding.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "duel.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "placement.h"
#include "search.h"
#include "tactics.h"

namespace mod::hiding {
namespace {

using neoai::ComesOut;
using neoai::Vec3;

// UTakeCoverAtLandmarkActivity's own flags (docs/stock-ai/hooks.md).
constexpr std::size_t kFlags = 0x275;
constexpr std::uint8_t kIn = 0x01, kMayExit = 0x02, kMayExitAbruptly = 0x10;

constexpr double kLookEvery = 0.1;
constexpr double kStarts = 1.5;        // s the game has to take up what it was given
constexpr double kGetThere = 25.0;     // ...and they have to be in the spot
constexpr float kSeenFrom = 2500.0f;   // cm an officer can be off and still find them
constexpr float kEyeAbove = 60.0f;     // eyes over the middle of a body
constexpr double kStillKnown = 5.0;
constexpr std::size_t kSpotsWeighed = 8;

struct Counts {
    int sent = 0, hid = 0, found = 0, hadEnough = 0, quiet = 0;
} g_counts;

bool g_on = false;      // NeoAI says who comes out
bool g_hooked = false;
std::vector<std::pair<const SDK::UObject*, int>> g_sent;  // activities of NeoAI's, for the start's check

bool Police(const Agent& other) {
    return other.role == neoai::Role::Swat || other.role == neoai::Role::Player;
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    if (!agent.ai) return nullptr;
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

std::uint8_t& Flags(const SDK::UObject* activity) {
    return *(reinterpret_cast<std::uint8_t*>(const_cast<SDK::UObject*>(activity)) + kFlags);
}

SDK::UTakeCoverAtLandmarkActivity* At(const Agent& agent) {
    const auto* brain = BrainOf(agent);
    if (!brain || !game::IsAlive(brain->CurrentActivity) ||
        !game::IsA(brain->CurrentActivity, SDK::UTakeCoverAtLandmarkActivity::StaticClass())) {
        return nullptr;
    }
    return static_cast<SDK::UTakeCoverAtLandmarkActivity*>(brain->CurrentActivity);
}

// ---- Choosing a spot --------------------------------------------------------------

bool Usable(const SDK::ACoverLandmark* spot, const SDK::AController* who) {
    return game::IsAlive(spot) && spot->bEnabled && !game::IsAlive(spot->OccupiedByController) &&
           spot->EntryPoints.Num() > 0 && spot->ExitPoints.Num() > 0 && game::IsAlive(spot->IdlePoint) &&
           !spot->IsCooldownActiveFor(who);
}

float Nearest(const Vec3& point, const Vec3& a, const Vec3& b) {
    const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const float along = length > 0 ? std::clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / length, 0.0f, 1.0f) : 0;
    return std::hypot(point.x - a.x - along * dx, point.y - a.y - along * dy);
}

// The way to one of its entries, and what whoever is at `from` would see of it.
neoai::SpotInput Weigh(SDK::UWorld* world, const Agent& agent, const SDK::ACoverLandmark* spot, const Vec3& from) {
    neoai::SpotInput input;
    const float half = game::IsAlive(agent.actor->CapsuleComponent)
                           ? static_cast<float>(agent.actor->CapsuleComponent->GetScaledCapsuleHalfHeight())
                           : 90.0f;
    const Vec3 start{agent.location.x, agent.location.y, agent.location.z - half};
    input.toDanger = std::hypot(from.x - start.x, from.y - start.y);
    SDK::FVector extent{};
    extent.X = 100, extent.Y = 100, extent.Z = 150;
    for (int i = 0; i < std::min(spot->EntryPoints.Num(), 4); ++i) {
        const SDK::ACoverLandmarkProxy* entry = spot->EntryPoints[i];
        if (!game::IsAlive(entry)) continue;
        SDK::FVector floor{};
        if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, entry->K2_GetActorLocation(), &floor, nullptr,
                                                                   {}, extent)) {
            continue;
        }
        SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
            world, game::ToGame(start), floor, agent.actor, {});
        if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 1 || path->PathPoints.Num() > 64) {
            continue;
        }
        float walk = 0, closest = input.toDanger;
        for (int k = 1; k < path->PathPoints.Num(); ++k) {
            const Vec3 a = game::ToCore(path->PathPoints[k - 1]), b = game::ToCore(path->PathPoints[k]);
            walk += game::Distance(a, b);
            closest = std::min(closest, Nearest(from, a, b));
        }
        if (input.walk >= 0 && walk >= input.walk) continue;
        input.walk = walk;
        input.closest = closest;
        const Vec3 there = game::ToCore(floor);
        input.inSight = game::ClearLine(world, {from.x, from.y, from.z + kEyeAbove}, {there.x, there.y, there.z + 120.0f},
                                        agent.actor, nullptr);
    }
    return input;
}

// ---- Coming out -------------------------------------------------------------------

// Whether an officer sees them, or, where there is no door to it, has a gun on them.
void Look(SDK::UWorld* world, const Roster& roster, const Agent& agent, const SDK::ACoverLandmark* spot,
          neoai::HidingInput& input, std::string& finder) {
    const auto& t = neoai::GetTuning().hiding;
    SDK::AActor* cover = spot->CoverObject.Get();
    if (!game::IsAlive(cover)) cover = nullptr;
    SDK::AActor* mesh = spot->IgnoredMeshActors.Num() > 0 ? spot->IgnoredMeshActors[0].Get() : nullptr;
    if (!game::IsAlive(mesh)) mesh = nullptr;
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || !other->Active() || !game::IsAlive(other->actor, other->index)) continue;
        const float distance = game::Distance(other->location, agent.location);
        if (distance > kSeenFrom) continue;
        const Vec3 eyes = game::Eyes(other->actor);
        const Vec3 to{agent.location.x - eyes.x, agent.location.y - eyes.y, agent.location.z - eyes.z};
        if (game::AngleDegrees(game::ViewDirection(other->actor), to) <= t.lookDegrees &&
            (game::VisibleFraction(world, eyes, other->actor, agent.actor) > 0 ||
             game::Glimpsed(world, eyes, other->actor, agent.actor))) {
            input.seen = true;
        } else if (!input.door && distance <= t.gunCm && duel::GunOnThem(*other, agent) &&
                   game::ClearLine(world, eyes, agent.location, other->actor, agent.actor, cover, mesh)) {
            input.gunOnThem = true;
        } else {
            continue;
        }
        finder = game::Name(other->actor);
        return;
    }
}

// When they last heard or saw somebody who is not one of theirs.
double LastNoise(const Agent& agent, double now) {
    double last = std::max(agent.threatAt, agent.bangAt);
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        if (contact.role == agent.role) continue;
        last = std::max({last, static_cast<double>(contact.lastSeen), static_cast<double>(contact.lastHeard)});
    }
    return last;
}

void Watch(SDK::UWorld* world, const Roster& roster, Agent& agent, SDK::UTakeCoverAtLandmarkActivity* activity,
           double now) {
    State& s = agent.hide;
    const SDK::ACoverLandmark* spot = activity->CoverLandmark;
    if (!game::IsAlive(spot)) return;
    std::uint8_t& flags = Flags(activity);
    if (!(flags & kIn)) return;  // on the way there, or on the way out
    if (!s.in) {
        s.in = true;
        s.since = now;
        s.times = neoai::DrawHiding(agent.Seed());
        ++g_counts.hid;
        Log("HIDES %s (%s): in %s, for %.0f s at most, or %.0f s of quiet", game::Name(agent.actor).c_str(),
            agent.archetype.c_str(), game::Name(spot).c_str(), s.times.stay, s.times.quiet);
    }
    if (s.out == ComesOut::No) {
        if (flags & (kMayExit | kMayExitAbruptly)) return;  // the game has them out: hit, or shot at
        if (now - s.lookedAt < kLookEvery || !perf::HasTraces(8, Cfg().traceBudget)) return;
        s.lookedAt = now;
        neoai::HidingInput input;
        input.door = spot->Type == SDK::ECoverLandmarkType::Closet;
        input.hidden = static_cast<float>(now - s.since);
        input.sinceNoise = static_cast<float>(now - std::max(LastNoise(agent, now), s.since));
        input.times = s.times;
        Look(world, roster, agent, spot, input, s.finder);
        s.out = neoai::Leaves(input);
        if (s.out == ComesOut::No) return;
        g_counts.found += s.out == ComesOut::Found;
        g_counts.hadEnough += s.out == ComesOut::HadEnough;
        g_counts.quiet += s.out == ComesOut::Quiet;
        agent.Decide(now, std::string("COMES OUT: ") + neoai::ComesOutName(s.out));
        Log("COMES OUT %s of %s after %.0f s: %s%s%s%s", game::Name(agent.actor).c_str(), game::Name(spot).c_str(),
            input.hidden, neoai::ComesOutName(s.out), s.finder.empty() ? "" : " by ", s.finder.c_str(),
            input.seen ? ", seen" : input.gunOnThem ? ", a gun on them" : "");
    }
    // The way out is the game's own: at once where the spot allows it, else by its animation.
    flags |= s.out == ComesOut::Found && spot->bAllowAbruptExit ? kMayExitAbruptly : kMayExit;
}

// ---- The game's side ----------------------------------------------------------------

using StartFn = std::uint64_t(__fastcall*)(void* activity, void* controller);
constexpr std::uintptr_t kStartRva = 0x4D5D4F0;
constexpr const char* kStartBytes =
    "48 89 54 24 10 48 89 4C 24 08 55 53 57 41 55 41 56 48 8D 6C 24 C9 48 81 EC B0 00 00 00";
StartFn g_start = nullptr;

using YellFn = std::uint64_t(__fastcall*)(void* activity, void* shouter, std::uint8_t sees);
constexpr std::uintptr_t kYellRva = 0x4D4CB90;
constexpr const char* kYellBytes = "48 89 5C 24 10 48 89 74 24 18 55 41 56 41 57 48 8D 6C 24 B9 48 81 EC A0 00 00 00";
YellFn g_yell = nullptr;

using WaitFn = void(__fastcall*)(void* activity, float seconds, float waited);
constexpr std::uintptr_t kWaitRva = 0x4D64C80;
constexpr const char* kWaitBytes = "4C 8B DC 55 56 49 8D AB ?? ?? ?? ?? 48 81 EC 28 03 00 00";
WaitFn g_wait = nullptr;

struct RawArray {
    const void* data;
    std::int32_t count, room;
};
static_assert(sizeof(RawArray) == sizeof(SDK::TArray<SDK::ETeamType>));

bool Steering() { return g_on && !Disabled(); }

// A spot is made for some teams and not others; NeoAI sends whoever needs one. Only the list
// the game looks at as they set off is another, and only while it does.
std::uint64_t __fastcall StartDetour(void* activity, void* controller) {
    static constexpr std::uint8_t kEverybody[] = {1, 2, 3, 4, 5};
    const auto* object = static_cast<const SDK::UObject*>(activity);
    const bool ours = Steering() && std::any_of(g_sent.begin(), g_sent.end(), [&](const auto& one) {
                          return one.first == object && object->Index == one.second;
                      });
    auto* spot = ours ? static_cast<SDK::UTakeCoverAtLandmarkActivity*>(activity)->CoverLandmark : nullptr;
    if (!spot) return g_start(activity, controller);
    auto* teams = reinterpret_cast<RawArray*>(&spot->AllowedTeamsForCover);
    const RawArray kept = *teams;
    *teams = {kEverybody, 5, 5};
    const std::uint64_t result = g_start(activity, controller);
    *teams = kept;
    return result;
}

// Yelling brings nobody out: being found does.
std::uint64_t __fastcall YellDetour(void* activity, void* shouter, std::uint8_t sees) {
    return Steering() ? 0 : g_yell(activity, shouter, sees);
}

// The game lets them out when any officer has a clear line to them, looking or not.
void __fastcall WaitDetour(void* activity, float seconds, float waited) {
    const std::uint8_t before = activity ? *(static_cast<std::uint8_t*>(activity) + kFlags) : 0;
    g_wait(activity, seconds, waited);
    if (!activity || !Steering() || (before & kMayExitAbruptly)) return;
    *(static_cast<std::uint8_t*>(activity) + kFlags) &= static_cast<std::uint8_t>(~kMayExitAbruptly);
}

}  // namespace

bool Send(SDK::UWorld* world, const Roster& roster, Agent& agent, const Vec3& from, double now) {
    // A civilian is sent by the game, or by a test.
    const bool can = agent.role == neoai::Role::Civilian ? agent.ai && agent.Active() && !agent.gaveUp
                                                         : tactics::Eligible(agent);
    if (!Cfg().hiding || !g_hooked || Owns(agent) || !can) return false;
    const auto* brain = BrainOf(agent);
    const auto* state = game::GameState(world);
    if (!brain || !game::IsAlive(state)) return false;
    bool sent = false;
    parts::Run(parts::Part::Hiding, "choosing a hiding spot", [&] {
        const float radius = neoai::GetTuning().hiding.radiusCm;
        std::vector<std::pair<float, SDK::ACoverLandmark*>> nearby;
        for (int i = 0; i < std::min(state->AllCoverLandmarks.Num(), 512); ++i) {
            SDK::ACoverLandmark* spot = state->AllCoverLandmarks[i];
            if (!game::IsAlive(spot)) continue;
            const float distance = game::Distance(game::Location(spot), agent.location);
            if (distance > radius || !Usable(spot, brain)) continue;
            const bool taken = std::any_of(roster.All().begin(), roster.All().end(), [&](const Agent* other) {
                return other != &agent && other->hide.spot == spot && Owns(*other);
            });
            if (!taken) nearby.emplace_back(distance, spot);
        }
        std::sort(nearby.begin(), nearby.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (nearby.size() > kSpotsWeighed) nearby.resize(kSpotsWeighed);
        SDK::ACoverLandmark* best = nullptr;
        float worth = -1, walk = 0;
        for (const auto& [distance, spot] : nearby) {
            const neoai::SpotInput input = Weigh(world, agent, spot, from);
            const float one = neoai::SpotWorth(input);
            if (one <= worth) continue;
            worth = one;
            walk = input.walk;
            best = spot;
        }
        if (!best) return;
        tactics::Release(agent, "going to hide");
        placement::Cancel(agent, now);
        search::Cancel(agent);
        State& s = agent.hide;
        s = {};
        s.sent = activities::Hide(world, agent, best);
        if (!s.sent.Any()) return;
        s.sentAt = now;
        s.spot = best;
        std::erase_if(g_sent, [](const auto& one) { return !game::IsAlive(one.first, one.second); });
        g_sent.emplace_back(s.sent.activity, s.sent.index);
        ++g_counts.sent;
        sent = true;
        agent.Decide(now, "GOES TO HIDE");
        Log("GOES TO HIDE %s (%s): %s, %.0f cm on foot, of %zu near", game::Name(agent.actor).c_str(),
            agent.archetype.c_str(), game::Name(best).c_str(), walk, nearby.size());
    });
    return sent;
}

bool Owns(const Agent& agent) { return agent.hide.activity != nullptr || agent.hide.sent.Any(); }

bool Hidden(const Agent& agent) { return agent.hide.in; }

void CallOff(Agent& agent, const char* why) {
    State& s = agent.hide;
    if (s.in || !s.sent.Any()) return;  // one the game sent is the game's to stop
    Log("%s does not get to hide: %s", game::Name(agent.actor).c_str(), why);
    activities::Finish(agent, s.sent);
    s = {};
}

void Update(SDK::UWorld* world, const Roster& roster, double now, bool change) {
    g_on = change && Cfg().hiding && g_hooked && parts::On(parts::Part::Hiding);
    for (Agent* agent : roster.All()) {
        State& s = agent->hide;
        if (!g_on || !agent->ai || Police(*agent) || agent->down) {
            s = {};
            continue;
        }
        parts::Run(parts::Part::Hiding, "somebody hiding", [&] {
            SDK::UTakeCoverAtLandmarkActivity* activity = At(*agent);
            if (!activity) {
                if (s.activity) {  // done with it
                    if (Cfg().trace) Log("%s is out of hiding", game::Name(agent->actor).c_str());
                    s = {};
                } else if (s.sent.Any() && (now - s.sentAt > kStarts || activities::Done(s.sent))) {
                    CallOff(*agent, "the game would not take them there");
                }
                return;
            }
            if (activity != s.activity || activity->Index != s.index) {
                const State before = s;
                s = {};
                s.activity = activity;
                s.index = activity->Index;
                s.spot = activity->CoverLandmark;
                if (before.sent.activity == activity) {
                    s.sent = before.sent;
                    s.sentAt = before.sentAt;
                }
            }
            if (!s.in && s.sent.Any() && now - s.sentAt > kGetThere) return CallOff(*agent, "too long on the way");
            Watch(world, roster, *agent, activity, now);
        });
    }
}

void InstallHooks() {
    // All or none: with only some, people would get in and not out.
    const bool wait = Hook(kWaitRva, kWaitBytes, reinterpret_cast<void*>(&WaitDetour), reinterpret_cast<void**>(&g_wait),
                           "the wait in a hiding spot");
    const bool yell = wait && Hook(kYellRva, kYellBytes, reinterpret_cast<void*>(&YellDetour),
                                   reinterpret_cast<void**>(&g_yell), "a yell at a hiding spot");
    g_hooked = yell && Hook(kStartRva, kStartBytes, reinterpret_cast<void*>(&StartDetour),
                            reinterpret_cast<void**>(&g_start), "going to a hiding spot");
    if (!g_hooked) Log("Hiding stays the game's own");
}

bool Hooked() { return g_hooked; }

std::string Describe(const Agent& agent, double now) {
    const State& s = agent.hide;
    if (!Owns(agent)) return {};
    if (!s.in) return "going to hide";
    char text[80];
    snprintf(text, sizeof text, "hidden %.0f of %.0f s%s", now - s.since, s.times.stay,
             s.out == ComesOut::No ? "" : ", coming out");
    return text;
}

std::string Report() {
    if (!g_counts.sent && !g_counts.hid) return {};
    char text[160];
    snprintf(text, sizeof text, "hiding: %d sent, %d hid; %d found, %d had enough, %d heard nobody", g_counts.sent,
             g_counts.hid, g_counts.found, g_counts.hadEnough, g_counts.quiet);
    return text;
}

void Reset() {
    g_on = false;
    g_sent.clear();
    g_counts = {};
}

}  // namespace mod::hiding
