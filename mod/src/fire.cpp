#include "fire.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "config.h"
#include "game.h"
#include "log.h"
#include "mind.h"
#include "senses.h"

namespace mod::fire {
namespace {

constexpr float kRadians = 0.017453292f;
constexpr float kGunshotRange = 6000.0f;
constexpr float kFriendlyWidth = 45.0f;  // cm either side of the line of fire
constexpr double kAskAgainSeconds = 0.1;  // a held trigger is reconsidered this often

struct Ray {
    neoai::Vec3 origin, direction;
    // Distance along the line to the point abeam of `point`, and how far off the line it is.
    void Measure(const neoai::Vec3& point, float& along, float& off) const {
        const neoai::Vec3 to{point.x - origin.x, point.y - origin.y, point.z - origin.z};
        along = to.x * direction.x + to.y * direction.y + to.z * direction.z;
        const float squared = to.x * to.x + to.y * to.y + to.z * to.z - along * along;
        off = std::sqrt(std::max(squared, 0.0f));
    }
    float DegreesTo(const neoai::Vec3& point) const {
        float along, off;
        Measure(point, along, off);
        return std::atan2(off, along) / kRadians;
    }
};

neoai::Vec3 Chest(const Agent& agent) {
    static const SDK::FName spine = game::MakeName(L"spine_03");
    auto* mesh = agent.actor->Mesh;
    if (!game::IsAlive(mesh)) return agent.location;
    return game::ToCore(mesh->GetSocketLocation(spine));
}

bool Friendly(const Agent& shooter, const Agent& other) {
    using neoai::Role;
    if (shooter.role == Role::Suspect) return other.role == Role::Suspect;
    return other.role != Role::Suspect;  // police hold fire for each other and for civilians
}

bool FriendlyInLine(const Roster& roster, const Agent& shooter, const Agent& target, const Ray& ray,
                    float targetDistance) {
    for (const Agent* other : roster.All()) {
        if (other == &shooter || other == &target || other->down || !Friendly(shooter, *other)) continue;
        float along, off;
        ray.Measure(Chest(*other), along, off);
        if (along > 30.0f && along < targetDistance - 30.0f && off < kFriendlyWidth) return true;
    }
    return false;
}

float SpeedAcross(const neoai::Vec3& velocity, const neoai::Vec3& line) {
    const float along = velocity.x * line.x + velocity.y * line.y + velocity.z * line.z;
    const float squared = velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z;
    return std::sqrt(std::max(squared - along * along, 0.0f));
}

// The server does not use the direction it is sent for an AI's shot: it fires along the
// trace the AI cached on itself (docs/stock-ai/hooks.md, "Firing"). That trace is the ray
// to read, and the one to rewrite.
bool ReadAimTrace(const Agent& agent, Ray& ray) {
    const auto& hit = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->CachedHitScanResult;
    const neoai::Vec3 start = game::ToCore(hit.TraceStart), end = game::ToCore(hit.TraceEnd);
    const float length = game::Distance(start, end);
    if (!(length > 10.0f) || !(game::Distance(start, agent.location) < 300.0f)) return false;
    ray.origin = start;
    ray.direction = {(end.x - start.x) / length, (end.y - start.y) / length, (end.z - start.z) / length};
    return true;
}

void WriteAimTrace(const Agent& agent, const Ray& ray) {
    auto& hit = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->CachedHitScanResult;
    constexpr float kReach = 10000.0f;
    hit.TraceEnd.X = hit.TraceStart.X + ray.direction.x * kReach;
    hit.TraceEnd.Y = hit.TraceStart.Y + ray.direction.y * kReach;
    hit.TraceEnd.Z = hit.TraceStart.Z + ray.direction.z * kReach;
}

const char* Name(neoai::FireDecision decision) {
    switch (decision) {
        case neoai::FireDecision::Fire: return "fire";
        case neoai::FireDecision::Hold: return "hold";
        case neoai::FireDecision::Reload: return "reload";
        case neoai::FireDecision::ImproveAim: return "aim";
    }
    return "?";
}

neoai::Vec3 g_sent;  // direction of the last shot let through
int g_echoes = 0;

// The noise, the fright and the near misses of a shot that is really going out.
void Consequences(Roster& roster, Agent& shooter, const Ray& ray, double now) {
    shooter.recentShots = now - shooter.lastShot > 0.5 ? 1 : shooter.recentShots + 1;
    shooter.lastShot = now;
    ++shooter.fired;

    const bool loud = now - shooter.gunshotAt > 0.5;
    if (loud) shooter.gunshotAt = now;

    for (Agent* other : roster.All()) {
        if (other == &shooter || other->down) continue;
        const float distance = game::Distance(other->location, shooter.location);
        float along, off;
        ray.Measure(Chest(*other), along, off);
        const bool nearMiss = along > 0 && along < 8000.0f && off < 250.0f;
        // Freshness is judged before this shot itself is remembered.
        const bool fresh = senses::IsFresh(*other, shooter, now);
        if (nearMiss) {
            other->suppression = neoai::ApplySuppression(other->suppression, off);
            if (now - other->shotAtAt > 0.5) {
                other->shotAtAt = now;
                mind::Stress(*other, neoai::StressEvent::ShotAt, distance);
            }
        }
        if (loud && other->ai && distance < kGunshotRange) {
            // Once every couple of seconds however many are shooting, and your own side's
            // fire is half as frightening.
            if (now - other->gunfireHeardAt > 2.0) {
                other->gunfireHeardAt = now;
                mind::Stress(*other, neoai::StressEvent::GunshotNearby,
                             other->role == shooter.role ? distance * 2 : distance);
            }
            neoai::Stimulus stimulus;
            stimulus.source = shooter.id;
            stimulus.sourceRole = shooter.role;
            stimulus.sense = neoai::Sense::Hearing;
            stimulus.noise = neoai::Noise::Gunshot;
            stimulus.location = shooter.location;
            stimulus.time = now;
            stimulus.distance = distance;
            stimulus.hostile = IsThreat(*other, shooter);
            other->memory.Observe(stimulus);
        }
        if (nearMiss && other->ai && IsThreat(*other, shooter)) senses::Notice(*other, shooter, fresh, now);
    }
}

}  // namespace

bool HoldTrigger(SDK::UWorld* world, Roster& roster, Agent& agent, Agent& target, double now, bool change) {
    const Config& cfg = Cfg();
    const bool discipline = change && cfg.fireDiscipline;
    // The game asks again every frame while the answer is no.
    if (discipline && agent.triggerTarget == target.id && now >= agent.heldAt && now - agent.heldAt < kAskAgainSeconds) {
        return true;
    }
    Ray ray{};
    if (!ReadAimTrace(agent, ray)) return false;
    Gun gun = ReadGun(agent);
    gun.rounds = std::max(gun.rounds, 1);  // the game would not be firing on empty

    const neoai::Vec3 eyes = game::Eyes(agent.actor), chest = Chest(target);
    neoai::Vec3 aim = chest;
    neoai::TargetView view;
    view.distance = game::Distance(ray.origin, chest);
    view.visibleFraction = game::VisibleFraction(world, eyes, agent.actor, target.actor, &aim);
    view.stance = target.actor->bIsCrouching ? neoai::Stance::Crouched : neoai::Stance::Standing;
    neoai::Vec3 line{chest.x - ray.origin.x, chest.y - ray.origin.y, chest.z - ray.origin.z};
    const float length = std::sqrt(line.x * line.x + line.y * line.y + line.z * line.z);
    if (length > 1) line = {line.x / length, line.y / length, line.z / length};
    view.speedAcross = SpeedAcross(target.velocity, line);
    const float stockError = ray.DegreesTo(chest);

    if (target.id != agent.targetId || now - agent.targetSeen > 1.0) {
        agent.targetId = target.id;
        agent.targetSince = now;
    }
    if (view.visibleFraction > 0) {
        agent.targetSeen = now;
        senses::Notice(agent, target, senses::IsFresh(agent, target, now), now);
    }

    neoai::ShooterState shooter = ShooterOf(agent, gun, now);
    shooter.secondsOnTarget = static_cast<float>(now - agent.targetSince);
    const float trueChance = neoai::TrueHitChance(shooter, view);
    const float perceived = neoai::PerceivedHitChance(trueChance, agent.skill, agent.stress,
                                                      neoai::MixSeed(agent.id, target.id));
    agent.trueChance = trueChance;
    agent.perceivedChance = perceived;
    agent.chanceAt = now;

    neoai::FireInput input;
    input.shooter = shooter;
    input.target = view;
    input.perceivedChance = perceived;
    input.underFire = agent.suppression > 0.15f;
    input.friendlyInLine = FriendlyInLine(roster, agent, target, ray, view.distance);
    const neoai::FireDecision decision = neoai::DecideFire(input);
    const bool reacting =
        now - agent.noticedAt < neoai::ReactionSeconds(agent.Surprise(now), agent.stress, agent.skill);

    if (cfg.trace) {
        Log("shot %s -> %s: %.0f cm, visible %.2f, speed %.0f, true %.2f, seen %.2f, %s%s%s, stock aim off %.2f deg, "
            "rounds %d +%d",
            game::Name(agent.actor).c_str(), game::Name(target.actor).c_str(), view.distance, view.visibleFraction,
            shooter.speed, trueChance, perceived, Name(decision), reacting ? " (reacting)" : "",
            input.friendlyInLine ? " (friend in line)" : "", stockError, gun.rounds, gun.spares);
        static double blockedAt = -100;
        if (view.visibleFraction <= 0 && (now - blockedAt > 2.0 || now < blockedAt)) {
            blockedAt = now;
            Log("  blocked by %s; from the muzzle: %s",
                game::Blocker(world, eyes, chest, agent.actor, target.actor).c_str(),
                game::Blocker(world, ray.origin, chest, agent.actor, target.actor).c_str());
        }
    }

    if (discipline && (reacting || decision != neoai::FireDecision::Fire)) {
        // Count the shots not taken at roughly the rate they could have been taken.
        const double interval = std::max(60.0 / std::max(gun.profile.roundsPerMinute, 1.0f), 0.1);
        if (now - agent.countedAt >= interval || now < agent.countedAt) {
            agent.countedAt = now;
            ++agent.held;
        }
        agent.heldAt = now;
        agent.triggerTarget = target.id;
        if (reacting) {
            agent.Decide(now, "REACTING");
        } else if (input.friendlyInLine) {
            agent.Decide(now, "HOLD: friendly in the way");
        } else if (view.visibleFraction <= 0) {
            agent.Decide(now, "HOLD: cannot see them");
        } else if (decision == neoai::FireDecision::ImproveAim) {
            agent.Decide(now, "AIMING: stop and settle");
            agent.aimUntil = now + 2.0;
            auto* controller = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->GetCyberneticsController();
            if (game::IsAlive(controller) && shooter.speed > 50.0f) controller->StopMovement();
        } else {
            agent.Decide(now, "HOLD: odds too low");
        }
        return true;
    }
    agent.Decide(now, "FIRING");

    // The game's own aim is replaced, not added to: it is aimed at what can be seen and
    // thrown off by the error the odds were worked out from. Shots at someone who cannot be
    // seen are left as the game aimed them.
    if (change && cfg.aimModel && view.visibleFraction > 0) {
        // The game adds its own uniform +-(multiplier x speed) to anyone's shot on the move:
        // take that out of ours so that it is not counted twice.
        const float model = neoai::AimErrorDegrees(shooter, view);
        const float theirs = gun.movementSpread * shooter.speed / 1.7320508f;
        const neoai::AimOffset offset = neoai::SampleAimError(std::sqrt(std::max(model * model - theirs * theirs, 0.0f)),
                                                              neoai::MixSeed(agent.id, ++agent.shotSeed));
        const float x = aim.x - ray.origin.x, y = aim.y - ray.origin.y, z = aim.z - ray.origin.z;
        const float yaw = std::atan2(y, x) + offset.yawDegrees * kRadians;
        const float pitch = std::atan2(z, std::hypot(x, y)) + offset.pitchDegrees * kRadians;
        ray.direction = {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
        WriteAimTrace(agent, ray);
    }
    return false;
}

void OnShot(Roster& roster, SDK::ABaseMagazineWeapon* weapon, void* params, double now) {
    const auto* shot = static_cast<const SDK::Params::BaseMagazineWeapon_Server_OnFire*>(params);
    Agent* agent = roster.Find(weapon->GetOwner());
    if (!agent || agent->actor->GetEquippedWeapon() != weapon) {
        agent = nullptr;
        for (Agent* other : roster.All()) {
            if (other->actor->GetEquippedWeapon() == weapon) agent = other;
        }
        if (!agent) return;
    }

    const float pitch = static_cast<float>(shot->Direction.Pitch) * kRadians;
    const float yaw = static_cast<float>(shot->Direction.Yaw) * kRadians;
    Ray ray{game::ToCore(shot->SpawnLoc),
            {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)}};
    if (agent->ai) ReadAimTrace(*agent, ray);

    g_sent = ray.direction;
    Consequences(roster, *agent, ray, now);
}

void OnEcho(void* params) {
    if (!Cfg().trace || !params || g_echoes >= 200) return;
    const auto* echo = static_cast<SDK::Params::BaseMagazineWeapon_Multicast_OnFire*>(params);
    const neoai::Vec3 out = game::ToCore(echo->DirectionNet);
    const float length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
    if (length < 0.01f) return;
    const float dot = (out.x * g_sent.x + out.y * g_sent.y + out.z * g_sent.z) / length;
    ++g_echoes;
    Log("shot broadcast %.3f deg from what was sent (length %.2f, seed %d)",
        std::acos(std::clamp(dot, -1.0f, 1.0f)) / kRadians, length, echo->Seed);
}

}  // namespace mod::fire
