// What civilians do, in the game. Everything that goes into a decision is something that
// civilian saw or heard: officers from their memory, gunmen from who they have looked at,
// shots from the bang they last heard, placed only as well as hearing places it.
#include "civilian.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <neoai/tactics.h>
#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "duel.h"
#include "game.h"
#include "halfup.h"
#include "hiding.h"
#include "kit.h"
#include "log.h"
#include "mind.h"
#include "placement.h"
#include "rooms.h"
#include "traps.h"
#include <neoai/names.h>

namespace mod::civilian {
namespace {

using neoai::CivilianState;
using neoai::Urgency;
using neoai::Vec3;

constexpr double kLookLasts = 0.6;        // s between two looks at the same officer
constexpr float kLookFor = 1.0f;          // s the game holds a look it is asked for, unless renewed
constexpr float kLookMoved = 30.0f;       // cm an officer goes before it is asked for anew
constexpr float kTurnSlack = 10.0f;       // degrees off that will do
constexpr double kRefusedEvery = 10.0;    // s between log lines on the game's own surrenders
constexpr float kGunmanDegrees = 10.0f;   // of a suspect's
constexpr float kArrived = 60.0f;
constexpr float kDangerMoved = 300.0f;    // a refuge is sought again when the danger has moved
constexpr float kDangerCloser = 150.0f;   // ...this much nearer to it,
constexpr double kSoughtEvery = 2.0;      // ...and not at once: a placed sound jumps about
constexpr double kRetrySeconds = 5.0;     // after finding none
constexpr float kEyeAbove = 60.0f;        // a gunman's eyes above where they are
constexpr float kSeenAt = 100.0f;         // the part of someone crouched-to-standing that shows
constexpr float kForgotten = 120.0f;      // s: older news is none
constexpr float kAtShutDoor = 150.0f;     // a door this near the one who has stopped is in their way
constexpr float kDoorSide = 100.0f;       // where to stand to kick a door
constexpr double kTurnSeconds = 0.7;      // ...after turning to face it
// Into the animation, when the door takes the boot. A fixed guess: the protester kick names no
// moment, and its bones could not be read to measure one.
constexpr double kKickLands = 1.2;
constexpr int kKicks = 3;                 // tries before giving it up
constexpr double kExitAgain = 10.0;       // before looking for a way out again
constexpr double kSpeakAgain = 4.0;       // s between what one who hesitates says, as the game has it
constexpr double kStepAgain = 0.6;        // ...and between steps back asked for
constexpr int kAwayTries = 4;            // places the game is asked for before there is none
constexpr float kNearerBy = 40.0f;        // cm: how much nearer to the officer the way there may bring them
constexpr float kBackRadius = 800.0f;     // cm: how far off to look for somewhere to back away to
constexpr float kDazed = 0.3f;            // this much flash, gas or taser, and they are at nothing else
constexpr double kGasEvery = 0.25;        // s between looks at how far the gas has got
constexpr float kGasFromSource = 700.0f;  // cm a grenade's gas gets from it, for want of anything better
constexpr double kWalkOnEvery = 0.4;      // s between tellings to go on, for one the gas has stopped

struct Tally {
    int froze = 0, cowered = 0, hid = 0, fled = 0, gassed = 0, nowhere = 0, gaveUp = 0, brokeOut = 0;
    int wouldNot = 0, refused = 0;
    std::array<int, neoai::kRefusals> instead{};
} g_tally;
std::size_t g_turn = 0;
struct Kind {
    bool moves = false, roams = false;
    bool givesUp = false, hesitates = false, argues = false;  // hands up for good, or half way; or not at all
};
std::unordered_map<const SDK::UClass*, Kind> g_kinds;
std::set<std::tuple<neoai::ActorId, int, const SDK::UClass*>> g_traced;

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
float Speed2d(const Vec3& v) { return std::hypot(v.x, v.y); }

SDK::ACyberneticCharacter* Cybernetic(const Agent& agent) {
    if (!game::IsA(agent.actor, SDK::ACyberneticCharacter::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

SDK::ACyberneticController* ControllerOf(const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

float Half(const Agent& agent) {
    auto* capsule = agent.actor->CapsuleComponent;
    return game::IsAlive(capsule) ? static_cast<float>(capsule->GetScaledCapsuleHalfHeight()) : 90.0f;
}

bool Police(neoai::Role role) { return role == neoai::Role::Swat || role == neoai::Role::Player; }

// Held by a suspect, or of a kind whose part the mission has written: the game's to have give up.
bool Scripted(const Agent& agent) {
    if (auto* cybernetic = Cybernetic(agent)) {
        if (cybernetic->IsBeingTakenHostage() || game::IsAlive(cybernetic->TakenHostageBy)) return true;
    }
    return neoai::names::Has(agent.archetype, "Prisoner") || neoai::names::Has(agent.archetype, "Training");
}

// Whether the game may have them give up. NeoAI's own does not ask.
bool MaySurrender(const Agent& agent) {
    if (!Cfg().civilians || !Cfg().senses || !agent.ai || !agent.Active()) return true;
    return agent.gaveUp || agent.surrenderLatched || Scripted(agent);
}

// Someone whose part is already written: given up, in somebody's hands, or a mission's.
bool Untouchable(const Agent& agent) {
    if (!agent.Active() || agent.surrenderLatched || agent.gaveUp || hiding::Owns(agent)) return true;
    auto* actor = agent.actor;
    if (actor->IsSurrendered() || actor->IsArrested() || actor->IsBeingArrested() || actor->IsBeingCarried() ||
        actor->IsEscorted()) {
        return true;
    }
    if (auto* cybernetic = Cybernetic(agent)) {
        if (cybernetic->IsPlayingDead() || cybernetic->IsTakingHostage()) return true;
    }
    return Scripted(agent);
}

// The tear gas in the air. The game fills a room with boxes and gasses whoever is in one (4DC7100):
// those, or the reach of what gives it off where it has none.
struct {
    neoai::GasCloud cloud;
    double at = -100;
} g_gas;

const neoai::GasCloud& Gas(SDK::UWorld* world, double now) {
    if (now >= g_gas.at && now - g_gas.at < kGasEvery) return g_gas.cloud;
    g_gas.at = now;
    neoai::GasCloud& cloud = g_gas.cloud;
    cloud = {};
    const SDK::UCSGasManager* manager = SDK::UCSGasManager::Get(world);
    if (!game::IsAlive(manager)) return cloud;
    for (const auto& given : manager->GasSourceToGasVolumesMap) {
        const auto& boxes = given.Value().GasVolumeComponents;
        for (int i = 0; i < std::min(boxes.Num(), 256); ++i) {
            if (game::IsAlive(boxes[i])) cloud.patches.push_back(game::ToCore(boxes[i]->K2_GetComponentLocation()));
        }
    }
    if (!cloud.patches.empty()) return cloud;
    cloud.reach = kGasFromSource;
    for (int i = 0; i < std::min(manager->GasSources.Num(), 32); ++i) {
        if (game::IsAlive(manager->GasSources[i])) cloud.patches.push_back(kit::PlaceOf(manager->GasSources[i]));
    }
    return cloud;
}

// Where a gun is pointed, and whether it is up enough to mean someone.
bool Points(const Agent& holder, const Vec3& from, const Vec3& at, float degrees) {
    if (!game::IsAlive(holder.actor->GetEquippedWeapon())) return false;
    const Vec3 along = game::WeaponDirection(holder.actor);
    return along.z > -0.5f && game::BearingDegrees(along, from, at) < degrees;
}

neoai::CivilianInputs Gather(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.civ;
    neoai::CivilianInputs in;
    in.temperament = s.temperament;
    in.untouchable = Untouchable(agent);
    in.stress = agent.stress;

    // Officers, seen or heard.
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        if (!Police(contact.role)) continue;
        const double sensed = std::max(contact.lastSeen, contact.lastHeard);
        if (sensed < 0 || now - sensed > kForgotten) continue;
        const float age = static_cast<float>(std::max(now - sensed, 0.0));
        const float distance = game::Distance(agent.location, contact.believedLocation);
        // The newest news; of news as new as that, the nearest.
        if (in.policeAge < 0 || age < in.policeAge - 0.5f ||
            (age < in.policeAge + 0.5f && distance < in.policeDistance)) {
            in.policeAge = age;
            in.policeDistance = distance;
            s.police = contact.believedLocation;
        }
    }
    // ...and whose gun is on them, of those in view.
    for (const auto& [id, sight] : agent.sights) {
        if (now - sight.last > 1.0) continue;
        const Agent* other = roster.ById(id);
        if (!other || !Police(other->role) || other->down || !game::IsAlive(other->actor, other->index)) continue;
        if (!duel::GunOnThem(*other, agent)) continue;  // a lowered gun is no gun on them
        const float distance = game::Distance(agent.location, other->location);
        if (!in.policeAiming || distance < in.policeDistance) {
            in.policeAiming = true;
            in.policeAge = static_cast<float>(std::max(now - sight.last, 0.0));
            in.policeDistance = distance;
            s.police = other->location;
        }
    }

    // A shout counts when an officer has been seen or heard about then.
    auto* cybernetic = Cybernetic(agent);
    if (cybernetic && cybernetic->WasRecentlyYelledAt(0.5f) && in.policeAge >= 0 && in.policeAge < 5.0f) {
        s.shoutedAt = now;
    }
    if (now >= s.shoutedAt && now - s.shoutedAt < kForgotten) in.shoutAge = static_cast<float>(now - s.shoutedAt);

    // Armed suspects they have looked at.
    Vec3 gunman{};
    for (const auto& [id, seen] : agent.others) {
        if (seen.role != neoai::Role::Suspect || !seen.armed || !seen.active) continue;
        const float age = static_cast<float>(std::max(now - seen.last, 0.0));
        if (age > kForgotten) continue;
        const float distance = game::Distance(agent.location, seen.location);
        const Agent* other = age < 1.1f ? roster.ById(id) : nullptr;
        const bool aiming = other && game::IsAlive(other->actor, other->index) &&
                            Points(*other, seen.location, agent.location, kGunmanDegrees);
        const bool better = in.gunmanAge < 0 || (aiming && !in.gunmanAiming) ||
                            (aiming == in.gunmanAiming &&
                             (age < in.gunmanAge - 0.5f ||
                              (age < in.gunmanAge + 0.5f && distance < in.gunmanDistance)));
        if (!better) continue;
        in.gunmanAge = age;
        in.gunmanDistance = distance;
        in.gunmanAiming = aiming;
        gunman = seen.location;
    }

    if (now >= agent.bangAt && now - agent.bangAt < kForgotten) {
        in.gunfireAge = static_cast<float>(now - agent.bangAt);
        in.gunfireDistance = game::Distance(agent.location, agent.bangPlace);
    }
    // Breathing gas, by the game's own count: from the first of it until they have had none for 2 s,
    // and never for one it does nothing to.
    float breathed = 0;
    if (cybernetic && cybernetic->GetStunExposureTime(SDK::EStunType::ST_Gassed, &breathed)) {
        if (s.gasPatience < 0) s.gasPatience = neoai::GasPatience(agent.Seed());
        in.gassed = std::max(breathed, 0.0f);
        in.gasPatience = s.gasPatience;
    } else {
        s.gasPatience = -1;
    }
    // Running from the police, until something stops them.
    const Answer& a = s.answer;
    in.bolting = a.refusing && a.refusal == neoai::Refusal::Bolt && now < a.refusesUntil &&
                 agent.stunnedAt <= a.refusedAt && agent.Impairment() <= kDazed;
    // The danger is wherever the newer of the two was.
    if (in.bolting) s.danger = a.boltFrom;
    else if (in.gunmanAge >= 0 && (in.gunfireAge < 0 || in.gunmanAge <= in.gunfireAge + 1.0f)) s.danger = gunman;
    else if (in.gunfireAge >= 0) s.danger = agent.bangPlace;
    if (in.gassed >= in.gasPatience) {  // the nearest of it
        const neoai::GasCloud& cloud = Gas(world, now);
        s.danger = agent.location;
        float nearest = -1;
        for (const Vec3& patch : cloud.patches) {
            const float distance = game::Distance(patch, agent.location);
            if (nearest >= 0 && distance >= nearest) continue;
            nearest = distance;
            s.danger = patch;
        }
    }
    return in;
}

void StopMoving(const Agent& agent) {
    if (auto* controller = ControllerOf(agent)) controller->StopMovement();
}

// Takes back the look asked of the game, if it is still ours.
void EndLook(Agent& agent) {
    Answer& a = agent.civ.answer;
    if (!a.turning) return;
    a.turning = false;
    auto* controller = ControllerOf(agent);
    SDK::UBaseCombatActivity* combat = controller ? controller->CombatActivity : nullptr;
    if (!game::IsAlive(combat)) return;
    const auto& look = combat->CurrentScriptedLookAt;
    if (look.TimeRemaining > 0 && game::Distance(game::ToCore(look.LookAtLocation), a.lookAt) < 1) combat->StopScriptedLook();
}

void Unfocus(Agent& agent) {
    State& s = agent.civ;
    EndLook(agent);
    if (!s.focused) return;
    s.focused = false;
    auto* controller = ControllerOf(agent);
    if (controller && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 1) controller->K2_ClearFocus();
}

// Sitting, leaning, at work on something: a pose of the game's that must not be spun about.
bool Posed(const SDK::ACyberneticController* controller) {
    const SDK::UObject* activity = controller->CurrentActivity;
    return game::IsAlive(activity) && game::IsA(activity, SDK::UWorldBuildingActivity::StaticClass());
}

// Every frame: round to the officer, eyes and body. A focal point does neither for one the game
// has standing about: it goes on looking where it likes, and never moves their feet.
void TurnRound(Agent& agent, double now) {
    State& s = agent.civ;
    Answer& a = s.answer;
    auto* controller = ControllerOf(agent);
    if (!controller || s.inputs.untouchable) return;
    if (s.decision.mayRun && Speed2d(agent.velocity) > 20) {
        EndLook(agent);
        return;
    }
    if (!a.turning) {
        a.turning = true;
        a.turnedAt = now;
        a.turnSpeed = neoai::TurnSpeed(agent.Seed());
    }
    if (SDK::UBaseCombatActivity* combat = controller->CombatActivity; game::IsAlive(combat)) {
        const auto& look = combat->CurrentScriptedLookAt;
        if (look.TimeRemaining < kLookFor / 2 || game::Distance(game::ToCore(look.LookAtLocation), s.police) > kLookMoved) {
            a.lookAt = s.police;
            combat->ScriptedLookAtLocation(game::ToGame(a.lookAt), kLookFor);
        }
    }
    const float passed = static_cast<float>(std::clamp(now - a.turnedAt, 0.0, 0.1));
    a.turnedAt = now;
    if (Posed(controller)) return;
    SDK::FRotator facing = agent.actor->K2_GetActorRotation();
    const float want = std::atan2(s.police.y - agent.location.y, s.police.x - agent.location.x) * 57.29578f;
    const float off = std::remainder(want - static_cast<float>(facing.Yaw), 360.0f);
    if (std::fabs(off) <= kTurnSlack) return;
    facing.Yaw += std::clamp(off, -a.turnSpeed * passed, a.turnSpeed * passed);
    agent.actor->K2_SetActorRotation(facing, false);
}

// `insist`: again, should the game have had them look elsewhere meanwhile.
void Focus(Agent& agent, const Vec3& at, bool insist = false) {
    State& s = agent.civ;
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    const bool there = s.focused && game::Distance(s.focus, at) < 30;
    if (there && (!insist || game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 50)) return;
    s.focus = at;
    s.focused = true;
    controller->K2_SetFocalPoint(game::ToGame(at));
}

void StopWalk(Agent& agent) {
    State& s = agent.civ;
    if (!s.walking) return;
    s.walking = false;
    activities::Finish(agent, s.walk);
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    auto* path = controller->GetPathFollowingComponent();
    if (game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), s.spot) < 75.0f) controller->StopMovement();
}

// The move by itself, with no activity around it.
void Walk(Agent& agent) {
    State& s = agent.civ;
    if (auto* controller = ControllerOf(agent)) {
        const auto result =
            controller->MoveToLocation(game::ToGame(s.spot), 30.0f, false, true, false, true, traps::Rules(agent, s.spot),
                                       true);
        if (Cfg().trace || Cfg().stage) {
            Log("civilian %s: told to move, result %d", game::Name(agent.actor).c_str(),
                static_cast<int>(result));
        }
    }
}

void Order(SDK::UWorld* world, Agent& agent) {
    State& s = agent.civ;
    // The activity takes the place of whatever of the game's they are at, which could walk
    // them elsewhere. It does not start a civilian walking: the move does.
    // Not in gas: each breath of it has the game drop whatever activity they are at (4B2AAC0), its own
    // as well, and ours would take the walk with it.
    if (s.decision.rule != neoai::kOutOfGas) s.walk = activities::MoveTo(world, agent, s.spot);
    s.toldToWalk = game::Time(world);
    Walk(agent);
}

void StartWalk(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.civ;
    StopWalk(agent);
    placement::Cancel(agent, now);
    Unfocus(agent);
    if (auto* controller = ControllerOf(agent)) {
        SDK::UBaseCombatActivity* combat = controller->CombatActivity;
        if (game::IsAlive(combat) && game::IsAlive(combat->CombatMoveActivity)) combat->FinishCombatMove(false);
    }
    s.walking = true;
    s.deadline = now + 6.0 + s.bestWalk / 120.0;
    s.movedAt = now;
    s.reissues = 0;
    s.toldAt = agent.location;
    Order(world, agent);
}

void Seek(Agent& agent) {
    State& s = agent.civ;
    StopWalk(agent);
    s.refuge = Refuge::Searching;
    s.soughtFrom = s.danger;
    s.soughtAt = -100;
    s.tries = 0;
    s.refused = {};
    s.best = -1;
}

// One spot for one civilian: a random place they can walk to, the way there, and whether it
// will do as a refuge from a danger sensed at `from`, or as a way out of the gas in `cloud`.
struct Spot {
    Vec3 end;
    float walk = 0, score = -1;
    bool hidden = false;
    neoai::RefugeRefusal refused = neoai::RefugeRefusal::NoWay;
    std::vector<Vec3> path;
};

Spot Weigh(SDK::UWorld* world, const Roster& roster, const Agent& agent, const Vec3& from,
           const neoai::RefugeLimits& limits, const neoai::GasCloud* cloud = nullptr) {
    Spot spot;
    const float half = Half(agent);
    const Vec3 start{agent.location.x, agent.location.y, agent.location.z - half};
    SDK::FVector out{};
    if (!SDK::UNavigationSystemV1::K2_GetRandomReachablePointInRadius(world, game::ToGame(start), &out,
                                                                      limits.maxWalk, nullptr, {})) {
        return spot;
    }
    spot.end = game::ToCore(out);
    SDK::UNavigationPath* path =
        SDK::UNavigationSystemV1::FindPathToLocationSynchronously(world, game::ToGame(start), out, agent.actor, {});
    if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 2 || path->PathPoints.Num() > 64) {
        return spot;
    }
    for (int i = 0; i < path->PathPoints.Num(); ++i) {
        spot.path.push_back(game::ToCore(path->PathPoints[i]));
        if (i) spot.walk += game::Distance(spot.path[i - 1], spot.path[i]);
    }
    const Vec3 end = spot.end;
    const Vec3 eye{from.x, from.y, from.z + kEyeAbove};
    if (!cloud) spot.hidden = !game::ClearLine(world, eye, {end.x, end.y, end.z + kSeenAt}, agent.actor, nullptr);
    const float spacing = neoai::GetTuning().movement.spacing;
    bool taken = false;
    for (const Agent* other : roster.All()) {
        if (other == &agent || other->down) continue;
        taken = taken || (Flat(other->location, end) < spacing && std::fabs(other->location.z - half - end.z) < 150);
        taken = taken || (other->civ.refuge == Refuge::Going && Flat(other->civ.spot, end) < spacing);
    }
    const Vec3 body{end.x, end.y, end.z + half};
    for (const placement::Doorway& door : placement::Doorways(world)) {
        taken = taken || neoai::InDoorway(body, door.middle, door.across, door.width);
    }
    if (cloud) {
        // The way is along the floor: at the height it is breathed.
        std::vector<Vec3> breathed = spot.path;
        for (Vec3& point : breathed) point.z += half;
        spot.score = neoai::WayOutScore(breathed, taken, *cloud, limits, &spot.refused);
        return spot;
    }
    const Vec3 danger{from.x, from.y, from.z - half};
    spot.score = neoai::RefugeScore(spot.path, spot.hidden, taken, danger, limits, &spot.refused);
    return spot;
}

// How many spots were passed over for each reason, in words.
std::string Tally(const std::array<int, neoai::kRefugeRefusals>& refused) {
    std::string text;
    for (int i = 1; i < neoai::kRefugeRefusals; ++i) {
        if (!refused[static_cast<std::size_t>(i)]) continue;
        if (!text.empty()) text += ", ";
        text += std::to_string(refused[static_cast<std::size_t>(i)]) + " " +
                neoai::RefugeRefusalName(static_cast<neoai::RefugeRefusal>(i));
    }
    return text;
}

// Weighs one spot a call; after enough of them the best is walked to.
void Sample(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.civ;
    ++s.tries;
    const bool gas = s.decision.rule == neoai::kOutOfGas;
    Spot spot =
        Weigh(world, roster, agent, s.soughtFrom, neoai::RefugeFor(s.decision), gas ? &Gas(world, now) : nullptr);
    // Nor does anybody hide from something else in a cloud of it.
    if (spot.score >= 0 && neoai::InGas(Gas(world, now), {spot.end.x, spot.end.y, spot.end.z + Half(agent)})) {
        spot.score = -1;
        spot.refused = neoai::RefugeRefusal::InGas;
    }
    ++s.refused[static_cast<std::size_t>(spot.refused)];
    if (spot.score > s.best) {
        s.best = spot.score;
        s.bestSpot = spot.end;
        s.bestWalk = spot.walk;
    }
    const int tries = static_cast<int>(neoai::GetTuning().civilians.refugeTries);
    if (!neoai::RefugeSearchDone(s.tries, tries, s.best >= 0)) return;
    if (s.best >= 0) {
        s.spot = s.bestSpot;
        s.refuge = Refuge::Going;
        StartWalk(world, agent, now);
        if (gas) {
            Log("GAS civilian %s: out of it by %.0f,%.0f,%.0f, %.0f cm on foot", game::Name(agent.actor).c_str(), s.spot.x,
                s.spot.y, s.spot.z, s.bestWalk);
        } else if (Cfg().trace || Cfg().stage) {
            Log("civilian %s: refuge at %.0f,%.0f,%.0f, %.0f cm on foot", game::Name(agent.actor).c_str(), s.spot.x,
                s.spot.y, s.spot.z, s.bestWalk);
        }
    } else {
        s.refuge = Refuge::Nowhere;
        s.retryAt = now + kRetrySeconds;
        ++g_tally.nowhere;
        StopMoving(agent);
        if (gas || Cfg().trace || Cfg().stage) {
            Log("civilian %s: nowhere to go (from %.0f,%.0f,%.0f, danger %.0f,%.0f,%.0f, of %d spots: %s)",
                game::Name(agent.actor).c_str(), agent.location.x, agent.location.y, agent.location.z,
                s.soughtFrom.x, s.soughtFrom.y, s.soughtFrom.z, s.tries, Tally(s.refused).c_str());
        }
    }
}

// The way of their room to get out by: a locked door, when every other way out of it is
// locked too or takes them toward the danger. -1: none, or there is a way without a boot.
int LockedExit(SDK::UWorld* world, const Agent& agent, int room) {
    const rooms::Building& building = rooms::Get(world);
    std::vector<Vec3> open, barred;
    std::vector<int> ways;
    for (std::size_t i = 0; i < building.ways.size() && i < building.portals.size(); ++i) {
        const neoai::Portal& portal = building.portals[i];
        if (portal.a != room && portal.b != room) continue;
        const rooms::Way& way = building.ways[i];
        if (way.door && game::IsAlive(way.door, way.doorIndex) && traps::Bars(agent, way.door)) continue;
        if (way.door && game::IsAlive(way.door, way.doorIndex) && way.door->IsLocked() && !way.door->IsOpen() &&
            !way.door->IsDoorBroken()) {
            barred.push_back(way.middle);
            ways.push_back(static_cast<int>(i));
        } else {
            open.push_back(way.middle);
        }
    }
    if (neoai::ChooseExit(agent.location, agent.civ.danger, open) >= 0) return -1;
    const int best = neoai::ChooseExit(agent.location, agent.civ.danger, barred);
    return best < 0 ? -1 : ways[static_cast<std::size_t>(best)];
}

// Stops a kick half way, and nothing else the game may have put on them since.
void StopKick(const Agent& agent) {
    SDK::UAnimMontage* playing = agent.actor->GetCurrentMontage();
    if (game::IsAlive(playing) && neoai::names::Has(game::Name(playing), "kick")) {
        agent.actor->StopAnimMontage(playing);
    }
}

void EndExit(Agent& agent) {
    State& s = agent.civ;
    StopWalk(agent);
    if (s.kicks) StopKick(agent);
    Unfocus(agent);
    s.exit = -1;
    s.kicking = false;
    s.kicks = 0;
    s.refuge = Refuge::None;
    s.urgency = Urgency::None;
}

// Frightened enough, of a kind and temper to do it, and not just tried.
bool MayBreakOut(const Config& cfg, const Agent& agent, double now) {
    const State& s = agent.civ;
    const bool frightened = s.decision.rule == 5 || s.decision.rule == 6;  // shots or a gunman
    return frightened && s.exit < 0 && now - s.exitTriedAt > kExitAgain && neoai::BreaksOut(s.temperament) &&
           Listed(cfg.civilianKickers, agent.archetype);
}

void StartExit(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.civ;
    s.exitTriedAt = now;
    const int room = rooms::RoomOf(world, agent.location);
    if (room < 0) return;
    const int exit = LockedExit(world, agent, room);
    if (exit < 0) return;
    const Vec3 side = rooms::SideOf(rooms::Get(world), exit, room, kDoorSide);
    StopWalk(agent);
    s.spot = {side.x, side.y, agent.location.z - Half(agent)};
    s.bestWalk = Flat(agent.location, s.spot) * 1.5f;  // the way there turns; for the time allowed
    s.refuge = Refuge::None;
    s.exit = exit;
    s.kicking = false;
    s.kicks = 0;
    StartWalk(world, agent, now);
    if (Cfg().trace || Cfg().stage) {
        Log("civilian %s: the only way out is locked, going to kick it", game::Name(agent.actor).c_str());
    }
}

void LogStuck(SDK::UWorld* world, const Agent& agent);
bool OpenDoorAhead(SDK::UWorld* world, const Agent& agent);

// A walk that has stopped: an unlocked door in the way is opened, and the walk asked for again.
// False when there is nothing more to try.
bool WalkAgain(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.civ;
    if (now > s.deadline) return false;
    if (!OpenDoorAhead(world, agent) && !neoai::WalkOn(s.reissues, game::Distance(agent.location, s.toldAt))) {
        return false;
    }
    s.toldAt = agent.location;
    activities::Finish(agent, s.walk);
    Walk(agent);  // once more, with nothing around the move
    s.movedAt = now;
    return true;
}

// On the way to the locked door, or at it.
void BreakOut(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.civ;
    const rooms::Building& building = rooms::Get(world);
    const rooms::Way* way = static_cast<std::size_t>(s.exit) < building.ways.size()
                                ? &building.ways[static_cast<std::size_t>(s.exit)]
                                : nullptr;
    if (!way || !way->door || !game::IsAlive(way->door, way->doorIndex)) return EndExit(agent);
    s.still = s.crouch = false;
    s.urgency = Urgency::None;
    // A kick in progress is seen through before they walk off.
    const bool recovered = !s.kicks || now - s.exitAt >= s.kickSeconds;
    if ((way->door->IsOpen() || way->door->IsDoorBroken()) && recovered) {
        if (s.kicks) ++g_tally.brokeOut;
        if (Cfg().trace || Cfg().stage) Log("civilian %s: the way out is open", game::Name(agent.actor).c_str());
        return EndExit(agent);  // what they are about finds its way through from here
    }
    if (!s.kicking) {
        if (Flat(agent.location, s.spot) < kArrived * 1.5f) {
            StopWalk(agent);
            s.kicking = true;
            s.exitAt = now;
            Focus(agent, way->middle);
            return;
        }
        s.urgency = Urgency::Run;
        if (Speed2d(agent.velocity) > 20) s.movedAt = now;
        if (now > s.deadline || now - s.movedAt > 2.0) {
            if (Cfg().trace || Cfg().stage) LogStuck(world, agent);
            if (!WalkAgain(world, agent, now)) EndExit(agent);
        }
        return;
    }
    Focus(agent, way->middle);
    if (s.kicks && !s.landed && now - s.exitAt >= kKickLands) {
        s.landed = true;
        way->door->KickDoor(agent.actor, true, false);
        return;
    }
    if (now - s.exitAt < (s.kicks ? s.kickSeconds : kTurnSeconds)) return;
    if (s.kicks >= kKicks) return EndExit(agent);  // it will not give; they may try again later
    SDK::UAnimMontage* kick = activities::KickMontage();
    s.kickSeconds = kick ? agent.actor->PlayAnimMontage(kick, 1.0f, SDK::FName{}) : 0.0;
    if (s.kickSeconds <= 0) {
        Log("civilian %s: the kick animation would not play", game::Name(agent.actor).c_str());
        return EndExit(agent);
    }
    ++s.kicks;
    s.landed = false;
    s.exitAt = now;
    if (Cfg().trace || Cfg().stage) {
        Log("civilian %s: kick %d of %d at the door (chance %.2f, never %d)", game::Name(agent.actor).c_str(), s.kicks,
            kKicks, way->door->DoorKickSuccessChance, static_cast<int>(way->door->bKickAlwaysFails));
    }
}

// Takes up a new state.
void Enter(Agent& agent) {
    State& s = agent.civ;
    if (s.exit >= 0) {  // a new state: what it asks comes first
        EndExit(agent);
        s.exitTriedAt = -1000;
    }
    StopWalk(agent);
    Unfocus(agent);
    s.refuge = Refuge::None;
    s.still = s.crouch = false;
    s.urgency = Urgency::None;
    switch (s.decision.state) {
        case CivilianState::Freeze:
            ++g_tally.froze;
            s.still = s.crouch = true;
            StopMoving(agent);
            break;
        case CivilianState::Cower:
            ++g_tally.cowered;
            StopMoving(agent);
            if (s.decision.behind) Seek(agent);
            break;
        case CivilianState::Hide:
            ++g_tally.hid;
            StopMoving(agent);
            Seek(agent);
            break;
        case CivilianState::Flee:
            ++(s.decision.rule == neoai::kOutOfGas ? g_tally.gassed : g_tally.fled);
            Seek(agent);  // a stock move under way carries on until there is somewhere better
            break;
        case CivilianState::Addressed:
            if (!s.decision.mayRun) StopMoving(agent);
            break;
        case CivilianState::Alert:
        case CivilianState::Watch:
            StopMoving(agent);
            break;
        default:
            break;
    }
}

// For the trace: what a civilian who is not getting anywhere is doing instead.
void LogStuck(SDK::UWorld* world, const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!controller || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return;
    auto* brain = static_cast<SDK::ACyberneticController*>(controller);
    const SDK::UObject* doing = brain->CurrentActivity;
    static const SDK::FName cower = game::MakeName(L"tp_civ_cower");
    Log("civilian %s: not moving: cower pose %d, activity %s, move status %d, speed %.0f, awake %d",
        game::Name(agent.actor).c_str(), static_cast<int>(agent.actor->IsTableMontagePlayingByName(cower)),
        doing ? game::ClassName(doing).c_str() : "-", static_cast<int>(brain->GetMoveStatus()),
        std::hypot(agent.velocity.x, agent.velocity.y), static_cast<int>(game::Awake(world, agent.actor)));
    // What could be holding the walk: no speed, an animation, or something where it starts.
    auto* legs = agent.actor->CharacterMovement;
    auto* montage = agent.actor->GetCurrentMontage();
    auto* path = brain->GetPathFollowingComponent();
    const Vec3 next = game::IsAlive(path) ? game::ToCore(path->GetPathDestination()) : Vec3{};
    Log("civilian %s: at %.0f,%.0f,%.0f, path ends %.0f,%.0f,%.0f, top speed %.0f, movement mode %d, montage %s",
        game::Name(agent.actor).c_str(), agent.location.x, agent.location.y, agent.location.z, next.x, next.y, next.z,
        game::IsAlive(legs) ? legs->GetMaxSpeed() : -1.0f,
        game::IsAlive(legs) ? static_cast<int>(legs->MovementMode) : -1,
        game::IsAlive(montage) ? game::Name(montage).c_str() : "-");
    if (!game::IsAlive(doing)) return;
    auto* activity = static_cast<const SDK::UBaseActivity*>(doing);
    Log("civilian %s: its activity: ours %d, started %d, paused %d, state %s, pause in combat %d, pause tracking %d",
        game::Name(agent.actor).c_str(), static_cast<int>(activities::Ours(agent, agent.civ.walk)),
        static_cast<int>(activity->HasStartedActivity()), static_cast<int>(activity->IsActivityPaused()),
        activity->GetActiveStateName().ToString().c_str(), static_cast<int>(activity->bPauseIfRecentlyInCombat),
        static_cast<int>(activity->bPauseIfTrackingEnemy));
}

// Their walk takes them up to a shut door and no further: one that is not locked they open.
bool OpenDoorAhead(SDK::UWorld* world, const Agent& agent) {
    const Vec3 facing = game::Forward(agent.actor);
    for (const rooms::Way& way : rooms::Get(world).ways) {
        SDK::ADoor* door = way.door;
        if (!door || !game::IsAlive(door, way.doorIndex) || door->IsOpen() || door->IsLocked() ||
            door->IsDoorBroken() || traps::Bars(agent, door)) {
            continue;
        }
        if (Flat(agent.location, way.middle) > kAtShutDoor || std::fabs(way.middle.z - agent.location.z) > 150) continue;
        if ((way.middle.x - agent.location.x) * facing.x + (way.middle.y - agent.location.y) * facing.y <= 0) continue;
        door->OpenDoor(agent.actor, false, true, false);
        if (Cfg().trace || Cfg().stage) Log("civilian %s: opens the door in their way", game::Name(agent.actor).c_str());
        return true;
    }
    return false;
}

// ---- Will not --------------------------------------------------------------------------

void Say(Agent& agent, const wchar_t* line, double now) {
    agent.civ.answer.spokeAt = now;
    agent.actor->PlayRawVO(SDK::FString(line), SDK::FString(L""), true);
}

// Somewhere away from the officers, as the game finds it for one who hesitates.
// The game's own pick, but not one whose way there leads towards the officer: it looks at the place
// alone, and somebody told to back away came at you.
bool FindAway(const Agent& agent, Vec3& spot) {
    auto* cybernetic = Cybernetic(agent);
    if (!cybernetic) return false;
    const Vec3 officer = agent.civ.police;
    const Vec3 start{agent.location.x, agent.location.y, agent.location.z - Half(agent)};
    const float gap = Flat(start, officer);
    for (int i = 0; i < kAwayTries; ++i) {
        SDK::FVector out{};
        if (!SDK::UBpGameplayHelperLib::FindPositionAwayFromSwat(cybernetic, agent.actor->K2_GetActorLocation(), &out,
                                                                 kBackRadius, nullptr, false)) {
            return false;
        }
        spot = game::ToCore(out);
        if (Flat(spot, agent.location) <= kArrived) continue;
        SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
            game::World(), game::ToGame(start), out, agent.actor, {});
        if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 2 || path->PathPoints.Num() > 64) continue;
        bool nearer = false;
        for (int p = 1; p < path->PathPoints.Num() && !nearer; ++p) {
            Vec3 a = game::ToCore(path->PathPoints[p - 1]), b = game::ToCore(path->PathPoints[p]);
            a.z = b.z = officer.z;
            nearer = neoai::DistanceToLine(a, b, 0, officer) < gap - kNearerBy;
        }
        if (!nearer) return true;
    }
    return false;
}

// Eyes on the officer, feet the other way.
void StepBack(Agent& agent, const Vec3& spot, double now) {
    agent.civ.answer.steppedAt = now;
    if (auto* controller = ControllerOf(agent)) {
        controller->MoveToLocation(game::ToGame(spot), 30.0f, false, true, false, true, traps::Rules(agent, spot), true);
    }
}

void EndRefusal(Agent& agent) {
    Answer& a = agent.civ.answer;
    if (!a.refusing) return;
    a.refusing = false;
    if (a.refusal == neoai::Refusal::BackAway && Speed2d(agent.velocity) > 10) StopMoving(agent);
}

// `told`: yelled at, else only a gun on them, and the next yell finds them listening.
void BeginRefusal(Agent& agent, neoai::Refusal what, bool told, double now) {
    State& s = agent.civ;
    Answer& a = s.answer;
    EndRefusal(agent);
    // Your yell may have set the game's own hesitation off already, and that would pin them there.
    activities::EndHesitation(agent);
    Vec3 away;
    if (what == neoai::Refusal::BackAway && !FindAway(agent, away)) what = neoai::Refusal::Hesitate;
    a.refusal = what;
    a.refusing = true;
    a.refusedAt = now;
    a.refusesUntil = now + neoai::RefusalSeconds(what, agent.Seed());
    if (told || what == neoai::Refusal::Bolt) a.deafUntil = a.refusesUntil;
    ++g_tally.instead[static_cast<std::size_t>(what)];
    switch (what) {
        case neoai::Refusal::Argue: {
            static const SDK::FName row = game::MakeName(L"tp_noncompliant");
            agent.actor->PlayMontageFromTableByName(row);
            Say(agent, L"[BARK]NonCompliant", now);
            break;
        }
        case neoai::Refusal::BackAway:
            StepBack(agent, away, now);
            Say(agent, L"[BARK]Hesitating", now);
            break;
        case neoai::Refusal::Hesitate: Say(agent, L"[BARK]Hesitating", now); break;
        case neoai::Refusal::Bolt: a.boltFrom = s.police; break;
    }
    agent.Decide(now, std::string("WILL NOT GIVE UP: ") + neoai::RefusalName(what));
}

// While an officer has their attention.
void CarryRefusal(Agent& agent, double now) {
    Answer& a = agent.civ.answer;
    if (!a.refusing) return;
    if (a.refusal == neoai::Refusal::Argue) return;
    if (now - a.spokeAt > kSpeakAgain) Say(agent, L"[BARK]Hesitating", now);
    if (a.refusal != neoai::Refusal::BackAway || Speed2d(agent.velocity) > 10 || now - a.steppedAt < kStepAgain) return;
    Vec3 away;
    if (FindAway(agent, away)) StepBack(agent, away, now);
}

// Hands half up: on some while they take in what they are told, and on those who hesitate, for as
// long as an officer has their attention. Down for anything else.
void ShowHands(Agent& agent) {
    const State& s = agent.civ;
    const Answer& a = s.answer;
    const bool thinking = a.yellFirst >= 0 && a.lookingSince >= 0 && a.mulls;
    const bool hesitates = a.refusedAt >= 0 && (a.refusal == neoai::Refusal::Hesitate || a.refusal == neoai::Refusal::BackAway);
    if (s.decision.state == CivilianState::Addressed && !s.inputs.untouchable && (thinking || hesitates)) halfup::On(agent);
    else halfup::Off(agent);
}

// What the state asks of them now, and how their walk is getting on.
void Carry(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.civ;
    const CivilianState state = s.decision.state;
    s.still = s.crouch = false;
    s.urgency = Urgency::None;

    if (state == CivilianState::Freeze) {
        s.still = s.crouch = true;
        Focus(agent, s.danger);
        return;
    }
    if (state == CivilianState::Alert) {
        Focus(agent, s.danger);
        return;
    }
    if (state == CivilianState::Watch) {
        Focus(agent, s.police);
        return;
    }
    if (state == CivilianState::Addressed) {
        // Round to whoever it is, before anything comes of it: TurnRound, every frame.
        if (s.decision.mayRun && Speed2d(agent.velocity) > 20) Unfocus(agent);
        else Focus(agent, s.police, true);
        CarryRefusal(agent, now);
        return;
    }
    if (state == CivilianState::Cower && !s.decision.behind) {
        s.still = s.crouch = true;
        return;
    }
    if (state != CivilianState::Cower && state != CivilianState::Hide && state != CivilianState::Flee) return;

    // The danger has moved towards the refuge, or the gas has reached it: it may not be one any more.
    if (s.soughtAt < 0 || s.soughtAt > now) s.soughtAt = now;
    const bool gas = s.decision.rule == neoai::kOutOfGas;
    const bool nearer = gas ? neoai::InGas(Gas(world, now), {s.spot.x, s.spot.y, s.spot.z + Half(agent)})
                            : Flat(s.danger, s.soughtFrom) > kDangerMoved &&
                                  Flat(s.danger, s.spot) < Flat(s.soughtFrom, s.spot) - kDangerCloser;
    const bool worse = nearer && now - s.soughtAt > kSoughtEvery;
    if (state != CivilianState::Cower && s.refuge != Refuge::Searching &&
        (s.refuge == Refuge::None || (worse && s.refuge != Refuge::Nowhere) ||
         (s.refuge == Refuge::Nowhere && now >= s.retryAt))) {
        Seek(agent);
    }

    if (s.refuge == Refuge::Going) {
        const float half = Half(agent);
        if (Flat(agent.location, s.spot) < kArrived && std::fabs(agent.location.z - half - s.spot.z) < 150) {
            StopWalk(agent);
            s.refuge = Refuge::There;
        } else {
            if (Speed2d(agent.velocity) > 20) {
                s.movedAt = now;
            } else if (gas && now <= s.deadline && now - s.toldToWalk > kWalkOnEvery) {
                s.toldToWalk = now;  // it stopped them, or a shut door did
                OpenDoorAhead(world, agent);
                Walk(agent);
            }
            if (now > s.deadline || now - s.movedAt > 2.0) {
                if (Cfg().trace || Cfg().stage) LogStuck(world, agent);
                if (!WalkAgain(world, agent, now)) {
                    StopWalk(agent);
                    s.refuge = Refuge::Nowhere;
                    s.retryAt = now + kRetrySeconds;
                    ++g_tally.nowhere;
                }
            }
        }
    }
    switch (s.refuge) {
        case Refuge::Searching:
            // Waiting a moment for somewhere to go: still, unless running is the idea.
            s.still = state != CivilianState::Flee;
            break;
        case Refuge::Going:
            s.urgency = state == CivilianState::Flee                       ? Urgency::Run
                        : state == CivilianState::Hide && !s.decision.nearRefuge ? Urgency::Hurry
                                                                                  : Urgency::Walk;
            break;
        case Refuge::There:
            s.crouch = state != CivilianState::Flee;
            s.still = state == CivilianState::Cower;
            break;
        case Refuge::Nowhere:
            s.still = s.crouch = true;
            break;
        case Refuge::None:
            break;
    }
}

const Kind& KindOf(const SDK::UClass* type) {
    const auto found = g_kinds.find(type);
    if (found != g_kinds.end()) return found->second;
    const std::string name = game::Name(type);
    auto has = [&](const char* part) { return neoai::names::Has(name, part); };
    bool moves = false;
    for (const char* part : {"Flee", "Hide", "Cover", "Run", "Seek", "Roam", "HesitateMove", "Move", "Retreat",
                             "Return", "Wander"}) {
        moves = moves || has(part);
    }
    // Giving up, and being led off, are never stood in the way of.
    if (has("Surrender") || has("Arrest")) moves = false;
    Kind kind;
    kind.moves = moves;
    kind.roams = moves && (has("Roam") || has("Wander"));
    // "NonCompliant" is an argument, the opposite of it.
    kind.givesUp = has("Surrender") || (has("Compliant") && !has("NonCompliant"));
    kind.hesitates = has("Hesitate");
    kind.argues = has("NonCompliant");
    return g_kinds[type] = kind;
}

// ---- Giving up ----------------------------------------------------------------------------

// The officers they are looking at: in sight, and in front of them.
struct Faced {
    const Agent* who = nullptr;  // one with a gun on them before one without, then the nearest
    int officers = 0;
    bool gun = false;
    float distance = 0;
};

Faced LookingAt(const Roster& roster, const Agent& agent, double now) {
    const auto& t = neoai::GetTuning().surrender;
    const State& s = agent.civ;
    // The body, as anyone watching them sees it: the eyes are round at once. One who cannot turn,
    // on a chair say, is let off it after a while, or they could never give up.
    const bool stuck = s.decision.state == CivilianState::Addressed && now - s.since > t.turnSeconds;
    const Vec3 facing = stuck ? game::ViewDirection(agent.actor) : game::Forward(agent.actor);
    Faced faced;
    for (const auto& [id, sight] : agent.sights) {
        if (now - sight.last > kLookLasts) continue;
        const Agent* other = roster.ById(id);
        if (!other || !Police(other->role) || !other->Active() || !game::IsAlive(other->actor, other->index)) continue;
        if (game::BearingDegrees(facing, agent.location, other->location) > t.lookDegrees) continue;
        const float distance = game::Distance(agent.location, other->location);
        const bool gun = distance < neoai::GetTuning().civilians.policeAimCm && duel::GunOnThem(*other, agent);
        ++faced.officers;
        if (!faced.who || (gun && !faced.gun) || (gun == faced.gun && distance < faced.distance)) {
            faced.who = other;
            faced.distance = distance;
        }
        faced.gun = faced.gun || gun;
    }
    return faced;
}

float Since(double from, double now) { return from < 0 ? -1.0f : static_cast<float>(std::max(now - from, 0.0)); }

void Forget(Answer& a) {
    a.yellFirst = a.yellLast = -1;
    a.paced = false;
}

// Told to by an officer, or with a gun on them: they look first, take a moment, and then make up
// their mind. True: they have just given up.
bool MakeUpMind(const Roster& roster, Agent& agent, double now) {
    State& s = agent.civ;
    Answer& a = s.answer;
    const auto& t = neoai::GetTuning().surrender;
    if (s.inputs.untouchable) {
        Forget(a);
        // One in a hiding spot has heard it all the same: it counts from when they are out.
        if (s.shoutedAt == now && hiding::Owns(agent)) a.calledAt = now;
        a.lookingSince = a.gunSince = -1;
        return false;
    }
    const auto keep = [now](bool is, double& since, double& last) {
        if (is) {
            if (since < 0) since = now;
            last = now;
        } else if (now - last > kLookLasts) {
            since = -1;
        }
    };
    if (a.calledAt >= 0) {
        if (now - a.calledAt < neoai::GetTuning().civilians.shoutSeconds) a.yellFirst = a.yellLast = now;
        a.calledAt = -1;
    }
    const Faced faced = LookingAt(roster, agent, now);
    keep(faced.officers > 0, a.lookingSince, a.lookedAt);
    keep(faced.gun, a.gunSince, a.gunAt);
    if (s.shoutedAt == now && now >= a.deafUntil) {  // heard since the last thought
        if (a.yellFirst < 0) a.yellFirst = now;
        a.yellLast = now;
        if (!a.begun) {  // before they have begun to turn
            a.begun = true;
            a.behind = game::BearingDegrees(game::Forward(agent.actor), agent.location, s.police) >
                       neoai::GetTuning().resolve.behindDegrees;
        }
    }
    // Hit with something meanwhile, or done with it.
    if (a.refusing && (now >= a.refusesUntil || agent.stunnedAt > a.refusedAt || agent.Impairment() > kDazed)) {
        if (now < a.refusesUntil) a.deafUntil = now;
        EndRefusal(agent);
    }
    // Never found out who it was.
    if (a.yellFirst >= 0 && now - a.yellLast > neoai::GetTuning().civilians.shoutSeconds) Forget(a);
    if (now - std::max(a.lookedAt, s.shoutedAt) > t.overSeconds) {
        a.refused = 0;
        a.thought = a.paced = a.begun = a.behind = false;
        a.refusedAt = -1;
    }
    if (!faced.who || s.inputs.bolting) return false;
    if (!a.paced) {
        a.paced = true;
        a.pace = neoai::DrawGiveUpPace(agent.Seed());
        a.mulls = neoai::HandsHalfUp(agent.Seed());
    }
    neoai::Confronted before;
    before.yelled = Since(a.yellFirst, now);
    before.looking = Since(a.lookingSince, now);
    before.gun = Since(a.gunSince, now);
    before.thought = a.thought;
    before.pace = a.pace;
    const neoai::Prompt prompt = neoai::Answers(before);
    if (prompt == neoai::Prompt::None) return false;

    const bool told = prompt == neoai::Prompt::Yell;
    neoai::CivilianDraw draw;
    draw.temperament = s.temperament;
    draw.stress = agent.stress;
    draw.health = agent.health;
    draw.morale = agent.morale;
    draw.officers = faced.officers;
    draw.gunOnThem = faced.gun;
    draw.told = told;
    draw.lessLethal = now - std::max(agent.stunnedAt, agent.stoppedLast) < t.lessLethalSeconds;
    draw.stunned = agent.ShockedWithin(now, t.lessLethalSeconds) ? 1.0f : 0.0f;
    draw.blast = agent.BlastWithin(now, t.lessLethalSeconds);
    draw.refused = a.refused;
    draw.behind = a.behind;
    draw.distance = faced.distance;
    a.odds = neoai::GiveUpChance(draw);
    const bool gives = neoai::GivesUp(draw, agent.Seed());
    Vec3 away;
    draw.canLeave = gives || FindAway(agent, away);
    const neoai::Refusal instead = neoai::Refuse(draw, agent.Seed());
    char after[40] = "";
    if (told) std::snprintf(after, sizeof after, " %.1f s ago", before.yelled);
    Log("DRAW civilian %s (%s, %s), %s%s: %.0f%% -> %s%s; has looked at %s for %.1f s, %.0f cm off%s; officers %d, "
        "stress %.2f, morale %.2f, refused %d%s%s%s",
        game::Name(agent.actor).c_str(), agent.archetype.c_str(), neoai::TemperamentName(s.temperament),
        told ? "yelled at" : "a gun on them", after, a.odds * 100, gives ? "gives up" : "will not: ",
        gives ? "" : neoai::RefusalName(instead),
        game::Name(faced.who->actor).c_str(), before.looking, faced.distance, faced.gun ? ", gun on them" : "",
        faced.officers, agent.stress, agent.morale, a.refused, draw.behind ? ", come up on from behind" : "",
        draw.stunned > 0 ? ", stunned" : draw.lessLethal ? ", less-lethal" : "", draw.blast > 0 ? ", by a blown door" : "");
    a.thought = true;
    Forget(a);
    if (!gives && s.decision.rule == neoai::kOutOfGas && s.inputs.gassed >= 0) {
        // They hear it, and get out of the gas first.
        ++g_tally.wouldNot;
        if (told) ++a.refused;
        a.deafUntil = now + neoai::DeafSeconds(agent.Seed());
        return false;
    }
    if (gives) {
        EndRefusal(agent);
        halfup::Off(agent);  // or the game would have them go on walking like that
        return mind::GiveUp(agent, now, told ? "yelled at" : "a gun on them");
    }
    ++g_tally.wouldNot;
    if (told) ++a.refused;
    BeginRefusal(agent, instead, told, now);
    return false;
}

// NeoAI makes a civilian give up with the game's own Surrender(), from outside the game's
// decision system. Whatever of that system was holding them just then (their hesitation at your
// shout, most often) is never ended: it keeps them at walk speed 0, hands up, and no order of
// yours moves them. Asked to give way, it lets go. Only the actions that set a gait are asked,
// so that the ones that would have them break for it later are left as they are.
void LetGo(Agent& agent) {
    auto* brain = ControllerOf(agent);
    if (!brain) return;
    int asked = 0;
    for (int i = 0; i < std::min(brain->CustomActions.Num(), 64); ++i) {
        SDK::UAIAction* action = brain->CustomActions[i];
        if (!game::IsAlive(action) || action->GetMoveStyleOverride().IsNone()) continue;
        action->AbortAction();
        ++asked;
    }
    if (Cfg().trace || Cfg().stage) {
        Log("civilian %s: %d actions that had hold of them asked to give way", game::Name(agent.actor).c_str(), asked);
    }
}

}  // namespace

float TryRefuge(SDK::UWorld* world, const Roster& roster, const Agent& agent, const Vec3& from,
                const neoai::RefugeLimits& limits, Vec3& spot) {
    const Spot weighed = Weigh(world, roster, agent, from, limits);
    spot = weighed.end;
    return weighed.score;
}

bool ActionWanted(const Agent& agent, const SDK::FAIActionData& action) {
    if (!Cfg().civilians || !agent.ai || agent.role != neoai::Role::Civilian) return true;
    using A = SDK::EAIAction;
    const SDK::UClass* type = action.ActionType == A::Custom ? static_cast<const SDK::UClass*>(action.CustomActionClass)
                                                             : nullptr;
    // For the probes: which actions the game weighs for them.
    if (Cfg().trace && g_traced.insert({agent.id, static_cast<int>(action.ActionType), type}).second) {
        Log("civilian %s: the game weighs action %d %s", game::Name(agent.actor).c_str(),
            static_cast<int>(action.ActionType), type ? game::Name(type).c_str() : "");
    }
    Kind kind;
    if (type) kind = KindOf(type);
    kind.givesUp = kind.givesUp || action.ActionType == A::Surrender || action.ActionType == A::SelfArrest;
    if (kind.givesUp) return MaySurrender(agent);
    // Hands half up is for someone they have looked at, too.
    if (kind.hesitates && agent.civ.answer.lookingSince < 0 && !MaySurrender(agent)) return false;
    // At one of these by NeoAI's choice already.
    if ((kind.hesitates || kind.argues) && agent.civ.answer.refusing) return false;

    const CivilianState state = agent.civ.decision.state;
    const bool leaving = agent.civ.exit >= 0;  // nothing of the game's walks them off it
    if (state == CivilianState::Stock && !leaving) return true;

    bool moves = false;
    switch (action.ActionType) {
        case A::HardCover:
        case A::MoveToCover:
        case A::Hide:
        case A::HideExit:
        case A::Flee:
        case A::Rush:
        case A::Flank:
        case A::Duel:
        case A::Push:
        case A::Reposition:
        case A::TraverseHole:
        case A::Investigate: moves = true; break;
        case A::Custom: moves = kind.moves; break;
        default: break;
    }
    if (leaving) return !moves;
    if (state == CivilianState::Shaken) return !kind.roams;
    if (!moves) return true;
    return state == CivilianState::Addressed && agent.civ.decision.mayRun;
}

bool GameSurrenders(Agent& agent) {
    if (MaySurrender(agent)) return true;
    // Every frame for one the game has run out of heart, so not each time.
    Answer& a = agent.civ.answer;
    const double now = game::Time(game::World());
    if (now < a.gameAt || now - a.gameAt > kRefusedEvery) {
        ++g_tally.refused;
        Log("civilian %s (%s): the game would have had them give up, %s; not done", game::Name(agent.actor).c_str(),
            agent.archetype.c_str(), a.lookingSince >= 0 ? "looking at an officer" : "with no officer they are looking at");
    }
    a.gameAt = now;
    return false;
}

bool MayPlace(const Agent& agent) {
    if (agent.gaveUp) return false;  // where they go is the player's to say
    if (!Cfg().civilians || agent.role != neoai::Role::Civilian) return true;
    const CivilianState state = agent.civ.decision.state;
    if (agent.civ.exit >= 0) return false;
    return state == CivilianState::Stock || state == CivilianState::Watch ||
           (state == CivilianState::Hide && agent.civ.refuge == Refuge::There);
}

bool Force(Agent& agent, neoai::Refusal what, double now, std::string& why) {
    if (!agent.ai || agent.role != neoai::Role::Civilian || Untouchable(agent)) return why = "not one who can", false;
    if (agent.civ.decision.state != CivilianState::Addressed) return why = "no officer has their attention", false;
    agent.civ.answer.thought = true;
    Forget(agent.civ.answer);
    BeginRefusal(agent, what, true, now);
    if (agent.civ.answer.refusal != what) return why = "nowhere to go, hesitates", false;
    return true;
}

void Release(Agent& agent, const char* why) {
    State& s = agent.civ;
    EndRefusal(agent);
    s.answer.refusedAt = -1;
    halfup::Off(agent);
    if (s.decision.state == CivilianState::Stock && !s.still && !s.crouch && !s.walking && s.exit < 0) return;
    if (Cfg().trace || Cfg().stage) {
        Log("civilian %s: %s -> stock (%s)", game::Name(agent.actor).c_str(),
            neoai::CivilianStateName(s.decision.state), why);
    }
    if (s.exit >= 0) EndExit(agent);
    StopWalk(agent);
    Unfocus(agent);
    s.decision = {};
    s.refuge = Refuge::None;
    s.still = s.crouch = false;
    s.urgency = Urgency::None;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const Config& cfg = Cfg();
    const bool on = change && cfg.civilians && cfg.senses;
    const double every = neoai::GetTuning().civilians.thinkSeconds;
    std::vector<Agent*> seeking;
    int order = 0;
    for (Agent* agent : roster.All()) {
        ++order;
        if (!agent->ai || agent->role != neoai::Role::Civilian) continue;
        State& s = agent->civ;
        if (!game::IsAlive(agent->actor, agent->index)) continue;
        // Once their hands are up, and even if NeoAI has since been switched off: it is
        // NeoAI's surrender that left them held.
        if (agent->surrenderLatched && !s.letGo && agent->actor->IsSurrendered() && agent->actor->IsSurrenderComplete()) {
            s.letGo = true;
            LetGo(*agent);
        }
        if (!on || !agent->Active()) {
            Release(*agent, !change ? "NeoAI switched off" : !on ? "feature off" : "out of it");
            continue;
        }
        if (s.refuge == Refuge::Searching) seeking.push_back(agent);
        if (s.decision.state == CivilianState::Addressed && s.exit < 0) TurnRound(*agent, now);
        if (now < s.nextThink && now >= s.nextThink - 2 * every - 1) continue;
        // Spread the thinking over the frames.
        s.nextThink = now + every + (s.nextThink <= 0 ? (order % 8) * 0.025 : 0);
        if (!s.picked) {
            const bool hostile = neoai::names::Has(agent->archetype, "Noncompliant");
            s.temperament = s.forced >= 0 ? static_cast<neoai::Temperament>(s.forced)
                                          : neoai::PickTemperament(hostile, neoai::MixSeed(agent->id, 0x63697669));
            s.picked = true;
        }
        s.inputs = Gather(world, roster, *agent, now);
        const neoai::CivilianDecision next =
            neoai::DecideCivilian(s.inputs, s.decision, static_cast<float>(now - s.since));
        if (neoai::NewCourse(s.decision, next)) {
            if (next.rule == neoai::kOutOfGas) {
                Log("GAS civilian %s (%s): has breathed it for %.1f s, makes for the way out", game::Name(agent->actor).c_str(),
                    neoai::TemperamentName(s.temperament), s.inputs.gassed);
            } else if (s.decision.rule == neoai::kOutOfGas) {
                Log("GAS civilian %s: done with it after %.1f s (%s)", game::Name(agent->actor).c_str(), now - s.since,
                    next.reason);
            }
            if (cfg.trace || cfg.stage || cfg.sensesLog) {
                Log("civilian %s (%s): %s -> %s, rule %d: %s", game::Name(agent->actor).c_str(),
                    neoai::TemperamentName(s.temperament), neoai::CivilianStateName(s.decision.state),
                    neoai::CivilianStateName(next.state), next.rule, next.reason);
            }
            s.decision = next;
            s.since = now;
            Enter(*agent);
        } else {
            s.decision = next;
        }
        // Something more pressing than the officer.
        if (s.answer.refusing && s.decision.state != CivilianState::Addressed && !s.inputs.bolting) EndRefusal(*agent);
        if (MakeUpMind(roster, *agent, now)) {
            ++g_tally.gaveUp;
            Release(*agent, "gave up");
            continue;
        }
        ShowHands(*agent);
        if (MayBreakOut(cfg, *agent, now)) StartExit(world, *agent, now);
        if (s.exit >= 0) BreakOut(world, *agent, now);
        else if (s.decision.state != CivilianState::Stock) Carry(world, *agent, now);
    }
    // One path a frame, taking those who are looking in turn.
    if (!seeking.empty()) {
        Agent* next = seeking[g_turn++ % seeking.size()];
        if (next->civ.refuge == Refuge::Searching) Sample(world, roster, *next, now);
    }
}

void Reset() {
    g_tally = {};
    g_turn = 0;
    g_kinds.clear();
    g_traced.clear();
    g_gas = {};
}

std::string Describe(const Agent& agent) {
    const State& s = agent.civ;
    if (!Cfg().civilians || !s.picked) return {};
    static constexpr const char* kRefuges[] = {"", ", looking for somewhere", ", making for it", ", there",
                                               ", nowhere to go"};
    char line[200];
    if (s.exit >= 0) {
        std::snprintf(line, sizeof line, "temperament: %s, breaking out", neoai::TemperamentName(s.temperament));
    } else if (s.decision.state == CivilianState::Stock) {
        std::snprintf(line, sizeof line, "temperament: %s", neoai::TemperamentName(s.temperament));
    } else {
        std::snprintf(line, sizeof line, "temperament: %s, %s (%s)%s", neoai::TemperamentName(s.temperament),
                      neoai::CivilianStateName(s.decision.state), s.decision.reason,
                      kRefuges[static_cast<int>(s.refuge)]);
    }
    const Answer& a = s.answer;
    if (a.odds < 0 && a.yellFirst < 0) return line;
    std::string text = line;
    if (a.yellFirst >= 0) text += a.lookingSince >= 0 ? "\ntold to give up, thinking" : "\ntold to give up, looking round";
    if (a.odds >= 0) {
        std::snprintf(line, sizeof line, "\ngive-up odds, last time %.0f%%  refused %d%s%s", a.odds * 100, a.refused,
                      a.refusing ? ": " : "", a.refusing ? neoai::RefusalName(a.refusal) : "");
        text += line;
    }
    return text;
}

std::vector<std::string> Survey(SDK::UWorld* world, const Roster& roster, const Agent& agent,
                                neoai::CivilianState state, const neoai::Vec3& danger, int samples) {
    neoai::CivilianDecision decision;
    decision.state = state;
    const neoai::RefugeLimits limits = neoai::RefugeFor(decision);
    std::array<int, neoai::kRefugeRefusals> refused{};
    std::vector<std::string> out;
    for (int i = 0; i < samples; ++i) {
        const Spot spot = Weigh(world, roster, agent, danger, limits);
        ++refused[static_cast<std::size_t>(spot.refused)];
        // The way there, point by point.
        std::string way;
        for (const Vec3& point : spot.path) {
            char at[64];
            std::snprintf(at, sizeof at, "%s%.0f,%.0f,%.0f", way.empty() ? "" : ";", point.x, point.y, point.z);
            way += at;
        }
        char line[200];
        std::snprintf(line, sizeof line, "why=%d end=%.0f,%.0f,%.0f walk=%.0f hidden=%d score=%.2f path=",
                      static_cast<int>(spot.refused), spot.end.x, spot.end.y, spot.end.z, spot.walk,
                      static_cast<int>(spot.hidden), spot.score);
        out.push_back(line + way);
    }
    out.push_back("allowed " + std::to_string(refused[0]) + " of " + std::to_string(samples) + "; " + Tally(refused));
    return out;
}

std::string Status(const Agent& agent) {
    const State& s = agent.civ;
    static constexpr const char* kRefuges[] = {"none", "searching", "going", "there", "nowhere"};
    const auto* controller = ControllerOf(agent);
    char line[760];
    std::snprintf(line, sizeof line,
                  "temperament=%s state=%s rule=%d looking=%d thinking=%d odds=%.3f refused=%d mayrun=%d stress=%.2f shout=%.1f police=%.1f@%.0f "
                  "aiming=%d gunman=%.1f@%.0f gunaimed=%d gunfire=%.1f@%.0f gassed=%.1f refuge=%s spot=%.0f,%.0f,%.0f "
                  "danger=%.0f,%.0f,%.0f still=%d crouch=%d walking=%d untouchable=%d exit=%d kicking=%d "
                  "turning=%d eyesoff=%.0f posed=%d refusal=%s halfup=%d behind=%d",
                  neoai::TemperamentName(s.temperament), neoai::CivilianStateName(s.decision.state), s.decision.rule,
                  static_cast<int>(s.answer.lookingSince >= 0), static_cast<int>(s.answer.yellFirst >= 0), s.answer.odds,
                  s.answer.refused, static_cast<int>(s.decision.mayRun), agent.stress,
                  s.inputs.shoutAge, s.inputs.policeAge, s.inputs.policeDistance,
                  static_cast<int>(s.inputs.policeAiming), s.inputs.gunmanAge, s.inputs.gunmanDistance,
                  static_cast<int>(s.inputs.gunmanAiming), s.inputs.gunfireAge, s.inputs.gunfireDistance,
                  s.inputs.gassed, kRefuges[static_cast<int>(s.refuge)], s.spot.x, s.spot.y, s.spot.z, s.danger.x, s.danger.y,
                  s.danger.z, static_cast<int>(s.still), static_cast<int>(s.crouch), static_cast<int>(s.walking),
                  static_cast<int>(s.inputs.untouchable), s.exit, static_cast<int>(s.kicking),
                  static_cast<int>(s.answer.turning),
                  s.inputs.policeAge >= 0 ? game::BearingDegrees(game::ViewDirection(agent.actor), agent.location, s.police)
                                          : -1.0f,
                  static_cast<int>(controller && Posed(controller)),
                  !s.answer.refusing                                ? "-"
                  : s.answer.refusal == neoai::Refusal::BackAway ? "back"
                                                                  : neoai::RefusalName(s.answer.refusal),
                  static_cast<int>(halfup::Worn(agent)), static_cast<int>(s.answer.behind));
    return line;
}

std::string Report() {
    if (!g_tally.froze && !g_tally.cowered && !g_tally.hid && !g_tally.fled && !g_tally.gassed && !g_tally.gaveUp &&
        !g_tally.brokeOut && !g_tally.wouldNot && !g_tally.refused) {
        return {};
    }
    char text[420];
    std::snprintf(text, sizeof text,
                  "civilians: %d froze, %d cowered, %d hid, %d fled, %d ran out of gas, %d times nowhere to go, %d gave up, %d would "
                  "not (%d hesitated, %d argued, %d backed away, %d bolted), %d of the game's own refused, %d broke out",
                  g_tally.froze, g_tally.cowered, g_tally.hid, g_tally.fled, g_tally.gassed, g_tally.nowhere, g_tally.gaveUp,
                  g_tally.wouldNot, g_tally.instead[0], g_tally.instead[1], g_tally.instead[2], g_tally.instead[3],
                  g_tally.refused, g_tally.brokeOut);
    g_tally = {};
    return text;
}

}  // namespace mod::civilian
