// How AI move, in the game. Three things, each with its own switch in [Features]:
//
//   Movement         the move style component's speed multiplier, so that nobody outruns
//                    what the player can do (and fire.cpp holds the gun while they run)
//   CrouchUnderFire  what can be seen of getting down: see "Getting down" below
//   Yield            a speed multiplier of 0 to wait, a short walk of the game's own move
//                    activity to get out of the way; neither cancels an order
//
// What was taken is remembered and given back: the game's own multiplier, and only a crouch
// NeoAI itself set.
#include "movement.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <neoai/tuning.h>

#include "agents.h"
#include "body.h"
#include "config.h"
#include "crouch.h"
#include "game.h"
#include "hiding.h"
#include "log.h"
#include "natives.h"
#include "placement.h"
#include "resolve.h"
#include "rooms.h"
#include "tactics.h"
#include "traps.h"
#include <neoai/names.h>

namespace mod::movement {
namespace {

using neoai::Urgency;
using neoai::Vec3;

// URoNMoveStyleComponent: the gait's own speed, and what it is multiplied by. The setter's
// code names both (checked before either is read).
constexpr std::size_t kGaitSpeed = 0x1AC, kMultiplier = 0x1B4;
constexpr double kThinkEvery = 0.1;
constexpr double kStepEvery = 1.0;
constexpr double kStepTimeout = 3.0;
constexpr double kStepGiveUp = 20.0;  // before another try for someone who did not budge
constexpr double kCowerAgain = 2.0;   // the montage is not restarted more often than this
constexpr double kWaitRefresh = 0.25;
constexpr double kGaitRefresh = 0.5;  // a forced gait holds for 1 s
constexpr double kEngagedSeconds = 1.5;
constexpr double kShotLineSeconds = 1.0;
constexpr float kArrived = 40.0f;
constexpr float kMovingSpeed = 30.0f;
constexpr float kDoorAimReach = 150.0f;  // aiming this near a doorway is aiming through it
constexpr float kThere = 150.0f;         // this near an order's end, they have arrived
constexpr float kShuffle = 200.0f;       // a move of the game's to make room goes no farther than this
constexpr double kNewOrder = 1.5;        // s after an order, what an officer does is what was asked
constexpr double kStalled = 3.0;         // a walk stopped this long is asked for again
constexpr int kPushes = 4;               // ...and after being moved aside, this often for one order
constexpr double kNoPlace = 6.0;         // a team Move that has given someone no place by now will not

struct Line {
    const Agent* shooter;
    Vec3 from, to;
    bool player;
};

struct PlayerView {
    const Agent* agent = nullptr;
    Vec3 heading;
    float speed = 0;
    bool way = false;  // on their way somewhere, or looking through a door
};

struct Tally {
    int aside = 0, doorways = 0, waits = 0, behind = 0, ducked = 0, resumed = 0;
} g_tally;

neoai::PlayerPace g_pace;
double g_paceAt = -100;
double g_roomAt = -100;
PlayerView g_player;
std::vector<Line> g_lines;
std::unordered_map<const SDK::UClass*, bool> g_jobs;  // activity classes that are a job
struct {
    int team = 0;
    Vec3 at{};  // 0,0,0: none yet on this level
} g_moved;      // the last Move To given to the squad or a team
// Officers given an order, and when it was first seen (-1: not yet).
std::unordered_map<const void*, double> g_ordered;

bool SpeedCodeOk() {
    static const bool ok = Code(0x4AFAA90, "48 8B 01 F3 0F 11 89 B4 01 00 00 F3 0F 10 89 AC 01 00 00",
                                "SetCharacterSpeedMultiplier") != nullptr;
    return ok;
}

Vec3 Level(const Vec3& v) { return {v.x, v.y, 0}; }
float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
float Speed2d(const Vec3& v) { return std::hypot(v.x, v.y); }

Vec3 Unit(const Vec3& v) {
    const float length = Speed2d(v);
    return length > 1e-3f ? Vec3{v.x / length, v.y / length, 0} : Vec3{};
}

SDK::ACyberneticCharacter* Cybernetic(const Agent& agent) {
    if (!agent.ai || !game::IsA(agent.actor, SDK::ACyberneticCharacter::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

SDK::AAIController* ControllerOf(const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::AAIController::StaticClass())) return nullptr;
    return static_cast<SDK::AAIController*>(controller);
}

float Half(const Agent& agent) {
    auto* capsule = agent.actor->CapsuleComponent;
    return game::IsAlive(capsule) ? static_cast<float>(capsule->GetScaledCapsuleHalfHeight()) : 90.0f;
}

// Whether their legs are theirs: not down, given up, or in somebody's hands. A civilian who
// gave up stays the player's to order: a step, a crouch or a speed of NeoAI's would take the
// order off them.
bool Free(const Agent& agent) {
    if (!agent.ai || !agent.Active() || agent.gaveUp || agent.rising || resolve::Shamming(agent) || hiding::Owns(agent)) {
        return false;
    }
    auto* actor = agent.actor;
    if (actor->IsBeingArrested() || actor->IsBeingCarried() || actor->IsEscorted()) return false;
    if (auto* cybernetic = Cybernetic(agent)) {
        if (cybernetic->IsPlayingDead() || cybernetic->IsBeingTakenHostage() ||
            game::IsAlive(cybernetic->TakenHostageBy)) {
            return false;
        }
    }
    return true;
}

// The gun up and someone to use it on.
bool Engaged(const Agent& agent, double now) {
    if (agent.role == neoai::Role::Civilian || !game::IsAlive(agent.actor->GetEquippedWeapon())) return false;
    return now - agent.seenAt < kEngagedSeconds || now - agent.targetSeen < kEngagedSeconds ||
           now - agent.lastShot < kEngagedSeconds || now < agent.aimUntil;
}

// A civilian with nothing to hurry about.
bool Calm(const Agent& agent, double now) {
    if (agent.role != neoai::Role::Civilian) return false;
    const auto state = agent.civ.decision.state;
    const bool settled = state == neoai::CivilianState::Stock || state == neoai::CivilianState::Watch ||
                         state == neoai::CivilianState::Shaken || state == neoai::CivilianState::Alert;
    if (!settled || agent.stress >= 0.3f || now - agent.bangAt < 10.0) return false;
    auto* cybernetic = Cybernetic(agent);
    return !cybernetic || !cybernetic->bIsFleeing;
}

// ---- Speed ----------------------------------------------------------------------

SDK::URoNMoveStyleComponent* StyleOf(const Agent& agent) {
    if (!SpeedCodeOk()) return nullptr;
    auto* cybernetic = Cybernetic(agent);
    if (!cybernetic) return nullptr;
    SDK::URoNMoveStyleComponent* style = cybernetic->MoveStyle;
    return game::IsAlive(style) ? style : nullptr;
}

float Read(const SDK::UObject* style, std::size_t offset) {
    float value = 0;
    std::memcpy(&value, reinterpret_cast<const std::uint8_t*>(style) + offset, sizeof value);
    return value;
}

// The multiplier in force, taking it for the game's own unless it is the one NeoAI put.
float Sense(State& s, const SDK::URoNMoveStyleComponent* style) {
    const float current = Read(style, kMultiplier);
    if (s.written < 0 || std::fabs(current - s.written) > 0.001f) {
        s.base = current;
        s.written = -1;
    }
    return current;
}

void GiveBack(Agent& agent) {
    State& s = agent.move;
    s.cap = 0;
    s.urgency = Urgency::None;
    if (s.written < 0 || s.forced) return;
    if (auto* style = StyleOf(agent)) {
        // Unless the game has since put its own there.
        if (std::fabs(Read(style, kMultiplier) - s.written) <= 0.001f) style->SetCharacterSpeedMultiplier(s.base);
    }
    s.written = -1;
}

Urgency Asked(const Agent& agent, bool movement, bool civilians) {
    if (civilians && agent.civ.urgency != Urgency::None) return agent.civ.urgency;
    if (movement && ambush::Going(agent)) return Urgency::Hurry;
    tactics::Request request;
    if (!movement || !tactics::RequestOf(agent, request)) return Urgency::None;
    switch (request.urgency) {
        case tactics::Urgency::Walk: return Urgency::Walk;
        case tactics::Urgency::Hurry: return Urgency::Hurry;
        case tactics::Urgency::Run: return Urgency::Run;
    }
    return Urgency::None;
}

void SetSpeed(Agent& agent, double now, bool change, bool free) {
    State& s = agent.move;
    if (s.forced) return;
    const Config& cfg = Cfg();
    const bool still = now < s.waitUntil || (cfg.civilians && agent.civ.still);
    const bool wanted = cfg.movement || still;
    const Urgency urgency = change && free ? Asked(agent, cfg.movement, cfg.civilians) : Urgency::None;
    auto* style = StyleOf(agent);
    // Running is a gait, not only a speed: ask again before the last asking lapses.
    if (urgency == Urgency::Run && style && now - s.gaitAt > kGaitRefresh) {
        static const SDK::FName sprint = game::MakeName(L"sprint");
        s.gaitAt = now;
        style->SetMovementGaitByName(sprint, true);
    }
    if (!change || !wanted || !free || !style) {
        GiveBack(agent);
        return;
    }
    const float current = Sense(s, style);
    if (!(current >= 0 && current < 10)) return;  // not a multiplier: leave it alone
    float value = s.base;
    s.urgency = urgency;
    s.cap = 0;
    if (still) {
        value = 0;
    } else {
        neoai::Going going;
        going.role = agent.role;
        going.urgency = urgency;
        going.engaged = Engaged(agent, now);
        going.crouched = game::Crouched(agent.actor);
        going.escorting = game::IsAlive(agent.actor->EscortedCharacter);
        going.calm = Calm(agent, now);
        s.cap = neoai::SpeedCap(going, g_pace);
        const float gait = Read(style, kGaitSpeed);
        if (gait > 1 && gait < 2000) value = neoai::SpeedMultiplier(s.base, s.cap, gait);
    }
    if (std::fabs(current - value) > 0.001f) style->SetCharacterSpeedMultiplier(value);
    s.written = std::fabs(value - s.base) > 0.001f ? value : -1.0f;
}

// ---- Getting down ---------------------------------------------------------------
//
// What shows depends on who it is. Your officers have the player's animations, which crouch.
// A civilian cowers with the montage the game has for that. The suspects' own flag only swaps
// in their crouched hit reactions; they are put into a crouched move style the game ships and
// does not use (crouch.h), or bent down where that cannot be had (lean.h).

const SDK::FName& Cower() {
    static const SDK::FName name = game::MakeName(L"tp_civ_cower");
    return name;
}

// Those whose own animation crouches.
bool Officer(const Agent& agent) {
    return agent.role == neoai::Role::Swat || (agent.role == neoai::Role::Suspect && lean::GameAnimated(agent));
}
bool Suspect(const Agent& agent) { return agent.role == neoai::Role::Suspect && !lean::GameAnimated(agent); }

// Nobody crouches at a run: it is to get somewhere, and there is no such thing as a crouched one.
bool Running(const Agent& agent) {
    const Config& cfg = Cfg();
    if (Asked(agent, cfg.movement, cfg.civilians) == Urgency::Run) return true;
    static const SDK::FName sprint = game::MakeName(L"sprint");
    const auto* style = StyleOf(agent);
    return style && style->ActiveGaitName == sprint && Speed2d(agent.velocity) > neoai::GetTuning().movement.stillSpeed;
}

// Whether there would be anything to see: not for a civilian who is going somewhere, whom the
// montage would drag along.
bool CanGetDown(const Agent& agent) {
    if (Officer(agent)) return true;
    if (Suspect(agent)) return !crouch::Taken(agent);
    if (agent.role != neoai::Role::Civilian || !agent.actor->DoesMontageFromTableExist(Cower())) return false;
    if (Speed2d(agent.velocity) > neoai::GetTuning().movement.stillSpeed) return false;
    auto* controller = ControllerOf(agent);
    return !controller || controller->GetMoveStatus() != SDK::EPathFollowingStatus::Moving;
}

bool DownAlready(const Agent& agent) {  // by someone else's doing
    if (Officer(agent)) return agent.actor->bIsCrouching || agent.actor->bIsCrouched;
    if (Suspect(agent)) return false;
    return agent.actor->IsTableMontagePlayingByName(Cower());
}

void GoDown(Agent& agent, double now) {
    if (Officer(agent)) {
        agent.actor->bIsCrouching = true;  // what the game's own code reads
        if (!agent.actor->bIsCrouched) agent.actor->Crouch(false);  // what shows
    } else if (Suspect(agent)) {
        agent.actor->bIsCrouching = true;
        lean::Crouch(agent, true);
    } else if (now - agent.move.cowerAt >= kCowerAgain && !agent.actor->IsTableMontagePlayingByName(Cower())) {
        agent.actor->PlayMontageFromTableByName(Cower());
        agent.move.cowerAt = now;
    }
}

void GetUp(Agent& agent) {
    if (Officer(agent)) {
        agent.actor->bIsCrouching = false;
        agent.actor->UnCrouch(false);
    } else if (Suspect(agent) || agent.lean.low) {
        agent.actor->bIsCrouching = false;
        lean::Crouch(agent, false);
    } else {
        agent.actor->StopTPMontageFromTable(Cower(), 0.3f);
        agent.move.cowerAt = -100;
    }
}

void Duck(Agent& agent, double now, bool change, bool theirs) {
    State& s = agent.move;
    const Config& cfg = Cfg();
    // Dead, given up, flashed or stunned: their body is the game's, hands off but for taking
    // back what would play on.
    if (!agent.Active() || agent.Impairment() > 0) {
        if (s.down && !agent.down) GetUp(agent);
        s.down = false;
        return;
    }
    const bool free = change && theirs;
    // The pose holds a civilian to the spot: one told to go somewhere comes out of it,
    // whoever put them in it.
    if (free && cfg.civilians && agent.role == neoai::Role::Civilian && agent.civ.urgency != Urgency::None &&
        DownAlready(agent)) {
        GetUp(agent);
        s.down = false;
        return;
    }
    bool want = false;
    if (free && cfg.crouchUnderFire) {
        const auto& m = neoai::GetTuning().movement;
        if (agent.suppression >= m.riseBelow) s.hurtAt = now;
        want = neoai::CrouchUnderFire(agent.suppression, s.down, static_cast<float>(now - s.poseAt),
                                      static_cast<float>(now - s.hurtAt));
        if (want && !s.down && m.crouchOnMove < 0.5f && Speed2d(agent.velocity) > m.stillSpeed) want = false;
        if (want && Running(agent)) want = false;
    }
    if (free && cfg.civilians && agent.civ.crouch) want = true;
    if (want && !CanGetDown(agent)) want = false;
    if (want) {
        if (!s.down) {
            if (DownAlready(agent)) return;
            s.down = true;
            s.poseAt = now;
            ++g_tally.ducked;
        }
        GoDown(agent, now);
    } else if (s.down) {
        GetUp(agent);
        s.down = false;
        s.poseAt = now;
    }
}

// ---- Room for others ------------------------------------------------------------

bool OnAJob(const Agent& agent, bool doorsOnly) {
    auto* controller = ControllerOf(agent);
    if (!controller || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return false;
    const SDK::UObject* activity = static_cast<SDK::ACyberneticController*>(controller)->CurrentActivity;
    if (!game::IsAlive(activity)) return false;
    // Breaching, kicking, opening: hands on the door.
    if (game::IsA(activity, SDK::UDoorInteractionActivity::StaticClass())) return true;
    // Stacking up and clearing on your order: the order says where they go. Stepped out of your
    // way or held for your line of fire, the rest of the team waited behind in the doorways.
    if (game::IsA(activity, SDK::UTeamStackUpActivity::StaticClass()) ||
        game::IsA(activity, SDK::UBreachAndClearActivity::StaticClass())) {
        return true;
    }
    if (doorsOnly) return false;
    const auto found = g_jobs.find(activity->Class);
    if (found != g_jobs.end()) return found->second;
    const std::string name = game::Name(activity->Class);
    bool job = false;
    for (const char* part : {"Door", "Breach", "Stack", "Mirror", "Peek", "Wedge", "Lockpick", "Disarm",
                             "Trap", "Arrest", "Restrain", "Report", "Collect"}) {
        job = job || neoai::names::Has(name, part);
    }
    g_jobs[activity->Class] = job;
    return job;
}

// `at` as a place to step to: on the navmesh, straight to walk, out of every doorway and
// clear of everyone.
bool Place(SDK::UWorld* world, const Roster& roster, const Agent& self, const Vec3& at, Vec3& floor) {
    const float half = Half(self);
    const Vec3 start{self.location.x, self.location.y, self.location.z - half};
    const Vec3 under{at.x, at.y, start.z};
    SDK::FVector projected{};
    SDK::FVector extent{};
    extent.X = 50, extent.Y = 50, extent.Z = 120;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(under), &projected, nullptr, {},
                                                               extent)) {
        return false;
    }
    floor = game::ToCore(projected);
    if (Flat(floor, under) > 50 || std::fabs(floor.z - under.z) > 100) return false;
    const float spacing = neoai::GetTuning().movement.spacing;
    for (const Agent* other : roster.All()) {
        if (other == &self || other->down) continue;
        if (Flat(other->location, floor) < spacing && std::fabs(other->location.z - self.location.z) < 150) return false;
    }
    const Vec3 body{floor.x, floor.y, floor.z + half};
    for (const placement::Doorway& door : placement::Doorways(world)) {
        if (neoai::InDoorway(body, door.middle, door.across, door.width)) return false;
    }
    SDK::FVector hit{};
    return !SDK::UNavigationSystemV1::NavigationRaycast(world, game::ToGame(start), projected, &hit, {}, nullptr);
}

void EndStep(Agent& agent) {
    State& s = agent.move;
    if (!s.stepping) return;
    activities::Finish(agent, s.step);
    s.stepping = s.dodging = false;
}

void FollowStep(Agent& agent, double now, bool free) {
    State& s = agent.move;
    if (!s.stepping) return;
    const bool late = now - s.stepAt > kStepTimeout;
    if (!free || Flat(agent.location, s.stepTo) < kArrived || (s.step.Any() && activities::Done(s.step)) || late) {
        EndStep(agent);
        // Someone who cannot be moved is not asked again every few seconds.
        if (late && Flat(agent.location, s.stepFrom) < kArrived) s.stepAt = now + kStepGiveUp;
    }
}

bool Step(SDK::UWorld* world, const Roster& roster, Agent& agent, const std::vector<Vec3>& spots, double now,
          const char* why, const wchar_t* doing, bool dodge = false) {
    State& s = agent.move;
    if (s.stepping || (now - s.stepAt < kStepEvery && !dodge)) return false;
    s.stepAt = now;
    for (const Vec3& spot : spots) {
        Vec3 floor;
        if (!Place(world, roster, agent, spot, floor)) continue;
        s.waitUntil = -100;
        s.step = activities::MoveTo(world, agent, floor, doing);
        if (!s.step.Any()) {
            auto* controller = ControllerOf(agent);
            if (!controller || controller->MoveToLocation(game::ToGame(floor), 20.0f, false, true, false, true,
                                                          traps::Rules(agent, floor),
                                                          false) == SDK::EPathFollowingRequestResult::Failed) {
                return false;
            }
        }
        s.stepping = true;
        s.dodging = dodge;
        s.stepTo = floor;
        s.stepFrom = agent.location;
        s.note = why;
        s.noteAt = now;
        if (Cfg().trace) {
            Log("movement: %s steps to %.0f,%.0f (%s)", game::Name(agent.actor).c_str(), floor.x, floor.y, why);
        }
        return true;
    }
    return false;
}

// Where the player is going, and whose line of fire runs where.
void LookRoom(SDK::UWorld* world, const Roster& roster, double now) {
    g_player = {};
    g_lines.clear();
    const float reach = neoai::GetTuning().movement.lineLength;
    for (const Agent* agent : roster.All()) {
        const bool player = agent->role == neoai::Role::Player;
        if (!player && (agent->role != neoai::Role::Swat || !agent->ai)) continue;
        if (agent->down || !game::IsAlive(agent->actor, agent->index)) continue;
        const bool weapon = game::IsAlive(agent->actor->GetEquippedWeapon());
        if (player) {
            g_player.agent = agent;
            const Vec3 moving = Level(game::Velocity(agent->actor));
            g_player.speed = Speed2d(moving);
            if (g_player.speed > kMovingSpeed) {
                g_player.heading = moving;
                g_player.way = true;
            } else if (weapon && agent->actor->bAiming) {
                const Vec3 view = Level(game::ViewDirection(agent->actor));
                for (const placement::Doorway& door : placement::Doorways(world)) {
                    if (Flat(door.middle, agent->location) < kDoorAimReach &&
                        std::fabs(door.middle.z - agent->location.z) < 200) {
                        g_player.heading = view;
                        g_player.way = true;
                    }
                }
            }
        }
        const bool shooting = now - agent->lastShot < kShotLineSeconds;
        const bool aiming = player ? agent->actor->bAiming : now - agent->targetSeen < kShotLineSeconds;
        if (!weapon || (!shooting && !aiming)) continue;
        const Vec3 from = game::Eyes(agent->actor);
        const Vec3 along = game::WeaponDirection(agent->actor);
        const float wall = body::Clearance(world, agent->actor, from, along, std::max(reach - 50.0f, 300.0f));
        const float length = wall > 0 ? wall : reach;
        g_lines.push_back({agent, from, {from.x + along.x * length, from.y + along.y * length,
                                         from.z + along.z * length}, player});
    }
}

// The move an officer's order has them on: the team's Move, also while the game has them on a
// detour of its own on the way; else the plain move under way (one officer's "Move... Here").
// Null when they have neither.
const SDK::UBaseActivity* MoveOrder(const SDK::ACyberneticController* brain) {
    const SDK::UBaseActivity* activity = brain->CurrentActivity;
    if (!game::IsAlive(activity)) return nullptr;
    if (game::IsA(activity, SDK::UMoveActivity::StaticClass())) return activity;
    for (int i = 0; i < std::min(brain->ActivityQueue.Num(), 32); ++i) {
        const SDK::UBaseActivity* queued = brain->ActivityQueue[i];
        if (game::IsAlive(queued) && game::IsA(queued, SDK::UMoveActivity::StaticClass())) return queued;
    }
    return game::IsA(activity, SDK::UMoveToActivity::StaticClass()) ? activity : nullptr;
}

// The game's own make-way: a short move that no order asked for. It can take the order with it
// (the team's Move may still be queued behind, or be gone already).
bool MakingWay(const SDK::ACyberneticController* brain, const Vec3& at) {
    const SDK::UBaseActivity* activity = brain->CurrentActivity;
    return game::IsAlive(activity) && game::IsA(activity, SDK::UMoveToActivity::StaticClass()) &&
           Flat(at, game::ToCore(activity->Location)) <= kShuffle;
}

// Still on the way an order sends them: a step aside would take the order's place.
bool OnTheirWay(const Agent& agent) {
    auto* controller = ControllerOf(agent);
    if (agent.role != neoai::Role::Swat || agent.move.stepping || !controller ||
        !game::IsA(controller, SDK::ACyberneticController::StaticClass())) {
        return false;
    }
    const SDK::UBaseActivity* order = MoveOrder(static_cast<SDK::ACyberneticController*>(controller));
    return order && Flat(agent.location, game::ToCore(order->Location)) > kThere;
}

// Waits for, or gets out of, somebody's line of fire. True when that is what they are doing.
bool LineOfFire(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.move;
    const auto& m = neoai::GetTuning().movement;
    const bool engaged = Engaged(agent, now);
    const Vec3 moving = Level(agent.velocity);
    const Vec3 way = Speed2d(moving) > kMovingSpeed ? Unit(moving) : s.lineSince >= 0 ? s.waitWay : Vec3{};
    const Vec3 ahead{agent.location.x + way.x * m.lineAhead, agent.location.y + way.y * m.lineAhead,
                     agent.location.z};
    const Line* standing = nullptr;
    const Line* crossing = nullptr;
    for (const Line& line : g_lines) {
        if (line.shooter == &agent || (engaged && !line.player)) continue;
        const Vec3 along = Unit({line.to.x - line.from.x, line.to.y - line.from.y, 0});
        // Behind the muzzle is nobody's line.
        const float forward = (agent.location.x - line.from.x) * along.x + (agent.location.y - line.from.y) * along.y;
        if (forward < 30) continue;
        if (neoai::CrossesLine(agent.location, agent.location, line.from, line.to)) standing = &line;
        else if ((way.x != 0 || way.y != 0) && neoai::CrossesLine(agent.location, ahead, line.from, line.to)) {
            crossing = &line;
        }
    }
    if (standing) {
        s.lineSince = -1;
        s.waitUntil = -100;
        const Vec3 along{standing->to.x - standing->from.x, standing->to.y - standing->from.y, 0};
        if (Step(world, roster, agent, neoai::SidestepCandidates(agent.location, standing->from, along), now,
                 "out of a line of fire", L"Leaving Line of Fire")) {
            ++g_tally.aside;
        }
        return true;
    }
    if (!crossing) {
        s.lineSince = -1;
        return false;
    }
    if (s.lineSince < 0) {
        s.lineSince = now;
        s.waitWay = way;
        ++g_tally.waits;
        if (Cfg().trace) Log("movement: %s waits for a line of fire", game::Name(agent.actor).c_str());
    }
    if (now - s.lineSince < m.waitSeconds) {
        EndStep(agent);
        s.waitUntil = now + kWaitRefresh;
        s.note = "waiting for a line of fire";
        s.noteAt = now;
    } else {
        s.waitUntil = -100;
        s.lineSince = -1;
        if (!OnTheirWay(agent) && Step(world, roster, agent, {neoai::Behind(crossing->from, crossing->to)}, now,
                                       "going behind the shooter", L"Going Behind Shooter")) {
            ++g_tally.behind;
        }
    }
    return true;
}

// Out of the player's way.
bool PlayersWay(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    if (!g_player.way || !g_player.agent) return false;
    if (!neoai::AheadInCorridor(g_player.agent->location, g_player.heading, agent.location)) return false;
    const Vec3 heading = Unit(g_player.heading);
    const float along = agent.velocity.x * heading.x + agent.velocity.y * heading.y;
    // Already leaving as fast as they are coming.
    if (g_player.speed > kMovingSpeed && along >= g_player.speed - 30) return false;
    if (OnTheirWay(agent)) {
        static double told = -10;
        if (Cfg().trace && std::fabs(now - told) > 1) {
            told = now;
            auto* brain = static_cast<SDK::ACyberneticController*>(ControllerOf(agent));
            const SDK::UBaseActivity* order = MoveOrder(brain);
            Log("movement: %s stays in the player's way: on their way (now %s, order %s to %.0f,%.0f)",
                game::Name(agent.actor).c_str(), game::ClassName(brain->CurrentActivity).c_str(),
                game::ClassName(order).c_str(), order->Location.X, order->Location.Y);
        }
        return false;
    }
    if (Step(world, roster, agent,
             neoai::SidestepCandidates(agent.location, g_player.agent->location, g_player.heading), now,
             "out of your way", L"Making Way")) {
        ++g_tally.aside;
    }
    return true;
}

// Where their order takes an officer, remembered: it is over by the time they have got there,
// and the doorway they may have ended in still has a side they were sent to.
void Remember(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.move;
    auto* controller = ControllerOf(agent);
    if (s.stepping || agent.role != neoai::Role::Swat || !controller ||
        !game::IsA(controller, SDK::ACyberneticController::StaticClass())) {
        return;
    }
    const auto* cybernetic = static_cast<SDK::ACyberneticController*>(controller);
    // A new order: nothing of the one before stands.
    bool fresh = false;
    if (const auto given = g_ordered.find(agent.actor); given != g_ordered.end()) {
        if (given->second < 0 || given->second > now) {
            given->second = now;
            s.sent = {};
            s.pushed = false;
            s.pushes = 0;
        }
        fresh = now - given->second < kNewOrder;
        if (!fresh) g_ordered.erase(given);
    }
    if (!game::IsAlive(cybernetic->CurrentActivity)) return;  // nothing new: what they had stands
    const bool sent = s.sent.x != 0 || s.sent.y != 0;
    if (!fresh && sent && MakingWay(cybernetic, agent.location)) {  // where they were sent stands too
        if (!s.pushed) {
            s.pushed = true;
            ++s.pushes;
            if (Cfg().trace) {
                Log("movement: %s makes way, sent to %.0f,%.0f", game::Name(agent.actor).c_str(), s.sent.x, s.sent.y);
            }
        }
        return;
    }
    const SDK::UBaseActivity* order = MoveOrder(cybernetic);
    if (!order) {
        s.sent = {};
        s.pushed = false;
        s.pushes = 0;
        return;
    }
    const Vec3 end = game::ToCore(order->Location);
    // A plain move that ends in a doorway may be one of the game's detours, which names no side:
    // taken for theirs, it turned officers back through the door they had been sent through.
    // The team Move's own end counts even there: it says which side of the door they belong.
    if (!game::IsA(order, SDK::UMoveActivity::StaticClass())) {
        const Vec3 standing{end.x, end.y, end.z + Half(agent)};
        for (const placement::Doorway& door : placement::Doorways(world)) {
            if (neoai::InDoorway(standing, door.middle, door.across, door.width)) return;
        }
    }
    if (Flat(end, s.sent) > kArrived) {  // another order
        s.pushed = false;
        s.pushes = 0;
    }
    s.sent = end;
}

// An officer who has stopped short of where their order sends them, with nothing about to move
// them on. The game drops the walk when two of them run into each other and does not ask for it
// again; and its own make-way can take the whole order with it.
void Resume(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.move;
    auto* controller = ControllerOf(agent);
    Vec3 to{};
    bool stopped = false, orderGone = false, noPlace = false;
    if (agent.role == neoai::Role::Swat && !s.stepping && controller &&
        game::IsA(controller, SDK::ACyberneticController::StaticClass()) &&
        controller->GetMoveStatus() == SDK::EPathFollowingStatus::Idle &&
        Speed2d(agent.velocity) < neoai::GetTuning().movement.stillSpeed) {
        const auto* brain = static_cast<SDK::ACyberneticController*>(controller);
        const SDK::UBaseActivity* order = brain->CurrentActivity;
        if (game::IsAlive(order)) {
            if (game::IsA(order, SDK::UMoveActivity::StaticClass())) {
                to = game::ToCore(order->Location);
                if (to.x != 0 || to.y != 0) {
                    s.followed = false;
                    stopped = Flat(agent.location, to) > kThere;
                } else if (!s.followed && (g_moved.at.x != 0 || g_moved.at.y != 0) &&
                           (g_moved.team == static_cast<int>(SDK::ETeamType::TT_SQUAD) ||
                            g_moved.team == static_cast<int>(
                                                static_cast<SDK::AReadyOrNotCharacter*>(agent.actor)->GetTeam()))) {
                    // The game found them no place at the point: they go where the others went.
                    to = g_moved.at;
                    stopped = noPlace = Flat(agent.location, to) > kThere;
                }
            }
        } else if (s.pushed && s.pushes <= kPushes && brain->ActivityQueue.Num() == 0) {
            to = s.sent;
            // Nearer than "there": stopping a step short can still be the wrong side of a door,
            // and their own spot may be only just past it.
            const float off = Flat(agent.location, to);
            stopped = orderGone =
                off > kArrived * 1.5f ||
                (off > kArrived / 2 &&
                 rooms::RoomOf(world, agent.location) != rooms::RoomOf(world, {to.x, to.y, to.z + Half(agent)}));
        }
    }
    if (!stopped) {
        s.stalledSince = -1;
        return;
    }
    if (s.stalledSince < 0 || s.stalledSince > now) s.stalledSince = now;
    if (now - s.stalledSince < (orderGone ? kStalled / 2 : noPlace ? kNoPlace : kStalled)) return;
    s.stalledSince = now;  // and not again for as long
    s.pushed = false;
    s.followed = s.followed || noPlace;
    ++g_tally.resumed;
    // Onto the spot itself when a threshold may lie right beside it.
    controller->MoveToLocation(game::ToGame(to), noPlace ? kThere : orderGone ? 10.0f : 40.0f, false, true, false,
                               true, traps::Rules(agent, to), true);
    if (Cfg().trace) {
        Log("movement: %s %s, on to %.0f,%.0f", game::Name(agent.actor).c_str(),
            orderGone   ? "had stopped short of their order, which is gone"
            : noPlace   ? "was given no place by the order"
                        : "had stopped short of their order",
            to.x, to.y);
    }
}

// Nobody stands about in a doorway.
void Doorway(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.move;
    const auto& m = neoai::GetTuning().movement;
    const placement::Doorway* door = nullptr;
    if (Speed2d(agent.velocity) < m.stillSpeed) {
        const bool officer = agent.role == neoai::Role::Swat && (s.sent.x != 0 || s.sent.y != 0);
        for (const placement::Doorway& each : placement::Doorways(world)) {
            if (neoai::InDoorway(agent.location, each.middle, each.across, each.width) ||
                (officer && neoai::HeldAtJamb(agent.location, each.middle, each.across, each.width, s.sent))) {
                door = &each;
            }
        }
    }
    if (!door || Engaged(agent, now) || tactics::Busy(agent) || ambush::Owns(agent) || OnAJob(agent, false)) {
        s.doorSince = -1;
        return;
    }
    if (s.doorSince < 0 || s.doorSince > now) s.doorSince = now;
    if (now - s.doorSince < m.doorSeconds) return;
    // To the side they were making for, if anywhere.
    Vec3 goal = agent.location;
    if (auto* controller = ControllerOf(agent); controller && controller->GetMoveStatus() ==
                                                                  SDK::EPathFollowingStatus::Moving) {
        auto* path = controller->GetPathFollowingComponent();
        if (game::IsAlive(path)) goal = game::ToCore(path->GetPathDestination());
    }
    // An officer's order says which side, also while they wait behind someone and after they
    // have arrived: stepping back the way they came would undo a Move To.
    const bool ordered = s.sent.x != 0 || s.sent.y != 0;
    if (ordered) goal = s.sent;
    // A Hold given while they were in it would walk them straight back: it goes with them.
    SDK::UBaseActivity* held = nullptr;
    if (auto* controller = ControllerOf(agent);
        controller && game::IsA(controller, SDK::ACyberneticController::StaticClass())) {
        held = static_cast<SDK::ACyberneticController*>(controller)->CurrentActivity;
        if (!game::IsAlive(held) || !game::IsA(held, SDK::UHoldActivity::StaticClass())) held = nullptr;
    }
    if (Step(world, roster, agent,
             neoai::DoorwayCandidates(agent.location, door->middle, door->across, goal, ordered), now,
             "out of a doorway", L"Leaving Doorway")) {
        s.doorSince = -1;
        ++g_tally.doorways;
        if (held) {
            SDK::FVector extent{};
            extent.X = 100, extent.Y = 100, extent.Z = 150;
            held->SetLocation(game::ToGame(s.stepTo), true, extent);
        }
        if (Cfg().trace) {
            Log("movement: %s was at %.0f,%.0f in the doorway at %.0f,%.0f (through %.2f,%.2f), %s %.0f,%.0f",
                game::Name(agent.actor).c_str(), agent.location.x, agent.location.y, door->middle.x, door->middle.y,
                door->across.x, door->across.y, ordered ? "sent to" : "making for", goal.x, goal.y);
        }
    } else if (s.stepAt == now && Cfg().trace) {  // tried just now, and found no place
        Log("movement: %s stands in the doorway at %.0f,%.0f with nowhere free to step to",
            game::Name(agent.actor).c_str(), door->middle.x, door->middle.y);
    }
}

void Room(SDK::UWorld* world, const Roster& roster, Agent& agent, double now, bool free) {
    Remember(world, agent, now);
    // Their feet belong to someone else just now.
    if (!free || agent.Impairment() > 0 || agent.civ.still || OnAJob(agent, true) || tactics::Busy(agent) ||
        ambush::Owns(agent) ||
        game::IsAlive(agent.actor->EscortedCharacter)) {
        agent.move.doorSince = agent.move.lineSince = -1;
        agent.move.waitUntil = -100;
        return;
    }
    Resume(world, agent, now);
    if (agent.role == neoai::Role::Swat && LineOfFire(world, roster, agent, now)) return;
    // A civilian with something on their mind stays where that has them.
    if (agent.role == neoai::Role::Civilian && !Calm(agent, now)) {
        agent.move.doorSince = -1;
        return;
    }
    if (agent.role != neoai::Role::Suspect && PlayersWay(world, roster, agent, now)) return;
    Doorway(world, roster, agent, now);
}

}  // namespace

const neoai::PlayerPace& Pace() {
    return g_pace;
}

bool SpeedsAvailable() {
    return SpeedCodeOk();
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const Config& cfg = Cfg();
    if (now - g_paceAt > 5.0 || now < g_paceAt) {
        g_paceAt = now;
        for (const Agent* agent : roster.All()) {
            if (agent->role != neoai::Role::Player ||
                !game::IsA(agent->actor, SDK::APlayerCharacter::StaticClass())) {
                continue;
            }
            const auto* player = static_cast<const SDK::APlayerCharacter*>(agent->actor);
            g_pace = neoai::Sane({player->RunSpeed, player->SpeedModifier_Crouch, player->SpeedModifier_SprintMax});
        }
    }
    const bool yield = change && cfg.yield;
    const bool think = yield && (now - g_roomAt >= kThinkEvery || now < g_roomAt);
    if (think) {
        g_roomAt = now;
        LookRoom(world, roster, now);
    }
    for (Agent* agent : roster.All()) {
        if (!agent->ai || !game::IsAlive(agent->actor, agent->index)) continue;
        State& s = agent->move;
        const bool free = Free(*agent);
        if (!yield) {
            if (s.dodging && change) FollowStep(*agent, now, free);
            else EndStep(*agent);
            s.waitUntil = -100;
            s.lineSince = s.doorSince = -1;
        } else {
            FollowStep(*agent, now, free);
            if (think) Room(world, roster, *agent, now, free);
        }
        Duck(*agent, now, change, free);
        SetSpeed(*agent, now, change, free);
        if (neoai::Running(Speed2d(agent->velocity))) s.ranAt = now;
    }
}

void Tick(Roster& roster) {
    for (Agent* agent : roster.All()) {
        if (agent->move.down && agent->role != neoai::Role::Civilian && game::IsAlive(agent->actor, agent->index)) {
            agent->actor->bIsCrouching = true;
        }
    }
}

void Reset() {
    g_tally = {};
    g_paceAt = g_roomAt = -100;
    g_player = {};
    g_lines.clear();
    g_jobs.clear();
    g_moved = {};
    g_ordered.clear();
}

void Ordered(const void* officer) { g_ordered[officer] = -1; }

void TeamMoved(int team, const neoai::Vec3& at) {
    g_moved.team = team;
    g_moved.at = at;
}

bool MayStep(const Agent& agent, double now) {
    const State& s = agent.move;
    if (!Free(agent) || s.stepping || s.waitUntil > now || s.stepAt > now ||  // stepAt ahead: they did not budge
        Speed2d(agent.velocity) > 100 || OnAJob(agent, false) || tactics::Busy(agent) || ambush::Going(agent) ||
        agent.place.phase == placement::Phase::Moving || game::IsAlive(agent.actor->EscortedCharacter)) {
        return false;
    }
    if (agent.role != neoai::Role::Swat) return true;
    auto* controller = ControllerOf(agent);
    return controller && game::IsA(controller, SDK::ACyberneticController::StaticClass()) &&
           !MoveOrder(static_cast<SDK::ACyberneticController*>(controller));
}

bool StepAside(SDK::UWorld* world, const Roster& roster, Agent& agent, const std::vector<Vec3>& spots, double now) {
    return Step(world, roster, agent, spots, now, "out of their sights", L"Taking Cover", true);
}

bool MayFire(Agent& agent, double now) {
    if (!Cfg().movement) return true;
    const float speed = Speed2d(game::Velocity(agent.actor));
    if (neoai::Running(speed)) agent.move.ranAt = now;
    return neoai::MayFireAtSpeed(speed, static_cast<float>(now - agent.move.ranAt));
}

std::string Describe(const Agent& agent, double now) {
    const State& s = agent.move;
    std::string text;
    if (s.urgency != Urgency::None) text += std::string(neoai::UrgencyName(s.urgency)) + ", ";
    if (s.written >= 0 && s.cap > 0) {
        char cap[32];
        std::snprintf(cap, sizeof cap, "held to %.0f, ", s.cap);
        text += cap;
    }
    if (s.down) text += "down, ";
    if (now - s.noteAt < 2.0) text += std::string(s.note) + ", ";
    if (text.empty()) return {};
    text.resize(text.size() - 2);
    return "moving: " + text;
}

std::string Status(Agent& agent) {
    const State& s = agent.move;
    auto* style = StyleOf(agent);
    char line[400];
    std::snprintf(line, sizeof line,
                  "mult=%.3f base=%.3f gait=%.0f target=%.0f cap=%.0f speed=%.0f crouch=%d down=%d wait=%d step=%d "
                  "forced=%d urgency=%s run=%.0f note=%s",
                  style ? Read(style, kMultiplier) : -1.0f, s.written < 0 && style ? Read(style, kMultiplier) : s.base,
                  style ? Read(style, kGaitSpeed) : -1.0f, style ? style->GetCharacterTargetSpeed() : -1.0f, s.cap,
                  Speed2d(game::Velocity(agent.actor)), static_cast<int>(game::Crouched(agent.actor)),
                  static_cast<int>(s.down), static_cast<int>(s.waitUntil > 0 && s.lineSince >= 0),
                  static_cast<int>(s.stepping), static_cast<int>(s.forced), neoai::UrgencyName(s.urgency),
                  g_pace.runSpeed, *s.note ? s.note : "none");
    // Replies are split at spaces.
    std::string text = line;
    const auto note = text.find("note=");
    for (std::size_t i = note; i < text.size(); ++i) {
        if (text[i] == ' ') text[i] = '_';
    }
    return text;
}

bool Force(Agent& agent, float multiplier) {
    auto* style = StyleOf(agent);
    if (!style) return false;
    State& s = agent.move;
    if (!s.forced) Sense(s, style);
    if (multiplier < 0) {
        if (s.forced || s.written >= 0) style->SetCharacterSpeedMultiplier(s.base);
        s.forced = false;
        s.written = -1;
        return true;
    }
    style->SetCharacterSpeedMultiplier(multiplier);
    s.forced = true;
    s.written = multiplier;
    return true;
}

std::string Report() {
    if (!g_tally.aside && !g_tally.doorways && !g_tally.waits && !g_tally.behind && !g_tally.ducked &&
        !g_tally.resumed) {
        return {};
    }
    char text[240];
    std::snprintf(text, sizeof text,
                  "movement: %d stepped aside, %d out of doorways, %d waits for a line of fire, %d went behind, "
                  "%d got down, %d set walking again",
                  g_tally.aside, g_tally.doorways, g_tally.waits, g_tally.behind, g_tally.ducked, g_tally.resumed);
    g_tally = {};
    return text;
}

}  // namespace mod::movement
