#include "roe.h"

#include <algorithm>

#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "perf.h"
#include "resolve.h"

namespace mod::roe {
namespace {

constexpr float kNearUs = 1500.0f;     // cm: whom a suspect comes at counts for the other officers too
constexpr double kLookEvery = 0.1;     // s between looking whom a gun is on
constexpr double kInView = 0.6;        // s an officer's last look at them stands for
constexpr float kPlayerSees = 45.0f;   // degrees off the middle of the player's view
constexpr double kJustHeld = 1.0;      // s: a hostage dead this soon after was theirs
constexpr double kAtOnce = 3.0;        // s after killing one in which nobody waits for a better shot
constexpr double kPoliceDid = 0.5;     // s: a hostage hit by us this lately was not killed by them

bool Police(const Agent& agent) {
    return agent.role == neoai::Role::Swat || agent.role == neoai::Role::Player;
}

SDK::ACyberneticCharacter* BodyOf(const Agent& agent) {
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

bool Blade(const Agent& agent) {
    const SDK::ABaseItem* item = agent.actor->GetEquippedItem();
    return game::IsAlive(item) && game::IsA(item, SDK::AMeleeWeapon::StaticClass());
}

// Whether their gun is on an officer or a civilian: this near the line of it, however far off, and with
// nothing in between.
bool GunOnSomeone(SDK::UWorld* world, const Roster& roster, const Agent& suspect) {
    if (!game::IsAlive(suspect.actor->GetEquippedWeapon())) return false;
    const neoai::Vec3 eyes = game::Eyes(suspect.actor);
    const neoai::Vec3 along = game::WeaponDirection(suspect.actor);
    const float cone = neoai::GetTuning().roe.gunOnDegrees;
    for (const Agent* other : roster.All()) {
        if (other == &suspect || other->role == neoai::Role::Suspect || other->down ||
            !game::IsAlive(other->actor, other->index)) {
            continue;
        }
        const neoai::Vec3 to{other->location.x - eyes.x, other->location.y - eyes.y, other->location.z - eyes.z};
        if (game::AngleDegrees(along, to) > cone) continue;
        if (game::ClearLine(world, eyes, game::Eyes(other->actor), suspect.actor, other->actor) ||
            game::ClearLine(world, eyes, {other->location.x, other->location.y, other->location.z + 20}, suspect.actor,
                            other->actor)) {
            return true;
        }
    }
    return false;
}

// Whether they are coming at this officer with a weapon up, or at another of us nearby. A gun counts from
// any distance for the one who looks, a blade only from close by.
bool Advancing(const Roster& roster, const Agent* officer, const Agent& suspect) {
    const bool gun = GunUp(suspect) && !suspect.actor->bLowReadyPointUp && !suspect.actor->bLowReadyPointDown;
    const bool blade = !gun && Blade(suspect);
    if (!gun && !blade) return false;
    const float reach = blade ? neoai::GetTuning().roe.bladeCm : kNearUs;
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || other->down || !game::IsAlive(other->actor, other->index)) continue;
        if (!(gun && other == officer) && game::Distance(suspect.location, other->location) > reach) continue;
        if (neoai::ComingAt(suspect.location, suspect.velocity, other->location)) return true;
    }
    return false;
}

bool InSight(SDK::UWorld* world, const Roster& roster, const Agent& suspect, double now) {
    if (suspect.stand.held.officers) return true;
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || other->down || !game::IsAlive(other->actor, other->index)) continue;
        if (other->ai) {
            const auto sight = other->sights.find(suspect.id);
            if (sight != other->sights.end() && sight->second.visible > 0 && now - sight->second.last <= kInView) return true;
        } else if (game::BearingDegrees(game::ViewDirection(other->actor), other->location, suspect.location) <= kPlayerSees &&
                   game::ClearLine(world, game::Eyes(other->actor), game::Eyes(suspect.actor), other->actor, suspect.actor)) {
            return true;
        }
    }
    return false;
}

// Whom they have hold of, and whether that one has died in their hands since.
void Hostage(const Roster& roster, Agent& suspect, double now) {
    State& s = suspect.rules;
    if (BodyOf(suspect)->IsTakingHostage()) {
        for (const Agent* other : roster.All()) {
            if (!other->ai || other->role != neoai::Role::Civilian || !game::IsAlive(other->actor, other->index) ||
                BodyOf(*other)->TakenHostageBy != suspect.actor || other->down) {
                continue;
            }
            s.hostage = other->id;
            s.heldAt = now;
            break;
        }
    }
    if (!s.hostage) return;
    const Agent* held = roster.ById(s.hostage);
    const bool dead = held && held->down;
    if (!dead && held && now - s.heldAt <= kJustHeld) return;
    s.hostage = 0;
    if (!dead || now - held->hurtByPoliceAt < kPoliceDid) return;
    s.killedAt = now;
    neoai::Attacked(s.conduct, now);
    Log("RULES %s has killed their hostage, %s", game::Name(suspect.actor).c_str(), game::Name(held->actor).c_str());
}

void Watch(SDK::UWorld* world, const Roster& roster, Agent& suspect, double now) {
    State& s = suspect.rules;
    auto* body = BodyOf(suspect);
    const float seconds = static_cast<float>(std::clamp(now - s.at, 0.0, 0.25));
    s.at = now;

    neoai::Glimpse g;
    // The game's own time since they last attacked runs on until it is set back.
    const float force = body->TimeSinceLastAggressiveForce;
    g.acted = suspect.lastShot > s.shotAt || (s.sinceForce >= 0 && force < s.sinceForce);
    s.shotAt = suspect.lastShot;
    s.sinceForce = force;
    if (suspect.compliant) {
        // They have had their chance and took it: going for a weapon after that is another matter.
        s.conduct = {};
        s.conduct.warned = true;
        s.conduct.pressedAt = now;
        s.aiming = false;
        return;
    }
    if ((now - s.lookedAt >= kLookEvery || now < s.lookedAt) && perf::HasTraces(6, Cfg().traceBudget)) {
        s.lookedAt = now;
        s.aiming = GunOnSomeone(world, roster, suspect);
        s.inSight = InSight(world, roster, suspect, now);
    }
    const SDK::ABaseMagazineWeapon* weapon = suspect.actor->GetEquippedWeapon();
    g.inSight = s.inSight;
    g.aiming = s.aiming;
    g.advancing = Advancing(roster, nullptr, suspect);
    g.reloading = game::IsAlive(weapon) && weapon->bReloading;
    g.stopped = suspect.Stopped() || suspect.Dazed();
    g.floored = resolve::Floored(suspect, now);
    if (body->bHeardYellFromOfficer) g.sinceYell = body->TimeSinceHeardOfficerYell;
    if (suspect.stand.gunSince >= 0) g.underGun = static_cast<float>(now - suspect.stand.gunSince);
    const neoai::Turn turn = neoai::Follow(s.conduct, g, seconds, now);
    if (turn != neoai::Turn::None) Log("RULES %s %s", game::Name(suspect.actor).c_str(), neoai::TurnName(turn));
    Hostage(roster, suspect, now);
}

}  // namespace

void Update(SDK::UWorld* world, Roster& roster, double now) {
    for (Agent* agent : roster.All()) {
        if (!agent->ai || agent->role != neoai::Role::Suspect || agent->down || !game::IsAlive(agent->actor, agent->index) ||
            !game::IsA(agent->actor, SDK::ACyberneticCharacter::StaticClass())) {
            continue;
        }
        Watch(world, roster, *agent, now);
    }
}

neoai::Subject SubjectOf(const Roster& roster, const Agent& officer, const Agent& other, double now) {
    neoai::Subject s;
    s.suspect = other.role == neoai::Role::Suspect;
    s.down = other.down;
    // For all anybody can tell; and one up from the floor is not shot before the game lets them give up.
    s.givenUp = other.compliant || handover::Passes(other, now) || resolve::GivingUp(other, now);
    s.floored = resolve::Floored(other, now);
    s.stunned = other.Shocked();
    s.stopped = other.Stopped() || other.Dazed();
    const auto sight = officer.sights.find(other.id);
    s.inView = sight != officer.sights.end() ? static_cast<float>(now - sight->second.since) : 0.0f;
    if (!game::IsA(other.actor, SDK::ACyberneticCharacter::StaticClass())) return s;
    auto* them = BodyOf(other);
    s.givenUp = s.givenUp || them->bIsBeingArrested;
    const bool gun = game::IsAlive(them->GetEquippedWeapon());
    s.armed = gun || Blade(other);
    s.fighting = other.rules.conduct.fighting;
    s.warned = other.rules.conduct.warned;
    s.gunOnSomeone = gun && other.rules.aiming;
    s.advancing = Advancing(roster, &officer, other);
    s.reaching = them->bDrawingWeapon || them->bPickingUpWeapon || handover::Reaching(other, now);
    s.holdsHostage = HoldsHostage(other, now);
    s.sinceForce = them->TimeSinceLastAggressiveForce;
    s.unjustified = them->IsUnjustifiedUseOfForce(officer.actor, officer.actor->GetEquippedWeapon(), nullptr);
    return s;
}

bool HoldsHostage(const Agent& suspect, double now) {
    return suspect.ai && suspect.role == neoai::Role::Suspect && !JustKilled(suspect, now) &&
           game::IsA(suspect.actor, SDK::ACyberneticCharacter::StaticClass()) && BodyOf(suspect)->IsTakingHostage();
}

bool JustKilled(const Agent& suspect, double now) {
    return now >= suspect.rules.killedAt && now - suspect.rules.killedAt < kAtOnce;
}

}  // namespace mod::roe
