#include "fire.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>

#include <neoai/ambush.h>
#include <neoai/roe.h>

#include "ambush.h"
#include "body.h"
#include "config.h"
#include "cover.h"
#include "duel.h"
#include "game.h"
#include "hunt.h"
#include "log.h"
#include "mind.h"
#include "movement.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "resolve.h"
#include "senses.h"
#include "shotlog.h"
#include "vip.h"
#include "weapons.h"

namespace mod::fire {
namespace {

constexpr float kRadians = 0.017453292f;
constexpr float kGunshotRange = 6000.0f;
constexpr float kFriendlyWidth = 45.0f;    // cm either side of the line of fire
constexpr float kBystanderAngle = 30.0f;   // degrees from the line within which others are weighed
constexpr float kBystanderBehind = 1500.0f;  // cm past the target a stray round still matters
constexpr double kAskAgainSeconds = 0.1;   // a held trigger is reconsidered this often
constexpr double kLookAgainSeconds = 0.1;  // how long the body traces stay good
constexpr double kStaleLookSeconds = 0.5;  // ...and how long when the frame cannot afford new ones
constexpr double kChoiceLasts = 1.0;       // s without a round after which what to aim at is chosen afresh
constexpr float kRoundReach = 8000.0f;     // cm a round is followed for the scares it gives
constexpr std::uintptr_t kWeaponCooldown = 0x15BC;  // seconds until the weapon may fire again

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

// What the strings have added up to since the last report.
struct Tally {
    int strings[3] = {};  // single, burst, auto
    int planned = 0, fired = 0, cut = 0;
    int longest = 0;
    int blind = 0, blindRounds = 0, refused = 0;  // through cover
} g_tally;
std::map<std::string, int> g_unfired;  // why strings through cover ended before a round

constexpr double kTurnSeconds = 0.4;  // to bring the gun round before the first blind round
constexpr double kStopSeconds = 1.2;  // ...and to come to a stop for it, if they were on their way
constexpr float kNearUs = 1500.0f;    // cm: whom a suspect comes at counts for the other officers too

neoai::Vec3 g_sent;  // direction of the last shot let through
int g_echoes = 0;

neoai::Vec3 Chest(const Agent& agent) {
    static const SDK::FName spine = game::MakeName(L"spine_3");
    auto* mesh = agent.actor->Mesh;
    if (!game::IsAlive(mesh)) return agent.location;
    return game::ToCore(mesh->GetSocketLocation(spine));
}

const char* Who(const Agent& agent) {
    static char names[4][64];
    static int next = 0;
    char* out = names[next = (next + 1) % 4];
    std::snprintf(out, 64, "%s", game::Name(agent.actor).c_str());
    return out;
}

const char* ModeName(neoai::FireMode mode) {
    switch (mode) {
        case neoai::FireMode::Burst: return "burst";
        case neoai::FireMode::Auto: return "auto";
        default: return "single";
    }
}

SDK::EFireMode GameMode(neoai::FireMode mode) {
    switch (mode) {
        case neoai::FireMode::Burst: return SDK::EFireMode::FM_Burst;
        case neoai::FireMode::Auto: return SDK::EFireMode::FM_Auto;
        default: return SDK::EFireMode::FM_Single;
    }
}

float& Cooldown(SDK::ABaseMagazineWeapon* weapon) {
    return *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(weapon) + kWeaponCooldown);
}

int Loaded(const SDK::ABaseMagazineWeapon* weapon) {
    return weapons::Ammo(weapon).loaded;
}

bool Friendly(const Agent& shooter, const Agent& other) {
    using neoai::Role;
    if (shooter.role == Role::Suspect) {
        // Whoever came to kill a VIP does not hold fire at the police for their sake.
        return other.role == Role::Suspect && !(hunt::Seeking(shooter) && vip::Is(other));
    }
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

float Yaw(const neoai::Vec3& v) { return std::atan2(v.y, v.x) / kRadians; }
float Pitch(const neoai::Vec3& v) { return std::atan2(v.z, std::hypot(v.x, v.y)) / kRadians; }
neoai::Vec3 Between(const neoai::Vec3& from, const neoai::Vec3& to) {
    return {to.x - from.x, to.y - from.y, to.z - from.z};
}

// Everyone near the line, in front of the target or behind it, that a round must not find.
void AddBystanders(SDK::UWorld* world, const Roster& roster, const Agent& shooter, const Agent& target, const Ray& ray,
                   float targetDistance, const neoai::Vec3& chest, std::vector<neoai::Bystander>& out) {
    const neoai::Vec3 line = Between(ray.origin, chest);
    for (const Agent* other : roster.All()) {
        if (other == &shooter || other == &target || other->down || !Friendly(shooter, *other)) continue;
        if (game::Distance(ray.origin, other->location) > targetDistance + kBystanderBehind) continue;
        const neoai::Vec3 theirs = Chest(*other);
        const neoai::Vec3 to = Between(ray.origin, theirs);
        float yaw = std::fmod(Yaw(to) - Yaw(line) + 540.0f, 360.0f) - 180.0f;
        const float pitch = Pitch(to) - Pitch(line);
        if (std::fabs(yaw) > kBystanderAngle || std::fabs(pitch) > kBystanderAngle) continue;
        // Behind a wall they are safe. The target is no shield: rounds miss past it.
        if (!game::ClearLine(world, ray.origin, theirs, shooter.actor, other->actor, target.actor)) continue;
        out.push_back({yaw, pitch, game::Distance(ray.origin, theirs)});
    }
}

float SpeedAcross(const neoai::Vec3& velocity, const neoai::Vec3& line) {
    const float length = std::sqrt(line.x * line.x + line.y * line.y + line.z * line.z);
    if (length < 1) return 0;
    const float along = (velocity.x * line.x + velocity.y * line.y + velocity.z * line.z) / length;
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

// How the target looks from here, now. The body traces are reused for a moment; false
// when there are none and this frame cannot pay for them.
bool LookAt(SDK::UWorld* world, Agent& agent, const Agent& target, const Ray& ray, double now,
            neoai::TargetView& view, neoai::Vec3& chest) {
    chest = Chest(target);
    view.distance = game::Distance(ray.origin, chest);
    view.stance = Crouched(target) ? neoai::Stance::Crouched : neoai::Stance::Standing;
    view.speedAcross = duel::Across(agent, target.id, now, SpeedAcross(target.velocity, Between(ray.origin, chest)));
    view.facingDegrees = game::BearingDegrees(game::Forward(target.actor), target.location, agent.location);

    BodyCache& cache = agent.look;
    const double age = now - cache.at;
    const bool mine = cache.target == target.id && age >= 0;
    bool reuse = mine && age < kLookAgainSeconds;
    if (!reuse && !perf::HasTraces(2 * body::kSamples, Cfg().traceBudget)) {
        perf::CountDeferred();
        if (!mine || age > kStaleLookSeconds) return false;
        reuse = true;
    }
    if (!reuse) {
        cache.body = body::Measure(world, agent.actor, target.actor, game::Eyes(agent.actor), ray.origin, chest,
                                   view.facingDegrees);
        view.body = cache.body;
        cache.visible = cache.body.measured ? neoai::VisibleShare(view) : 0.0f;
        cache.target = target.id;
        cache.at = now;
    }
    view.body = cache.body;
    view.visibleFraction = cache.visible;
    return true;
}

// Free space ahead of the gun, cm, toward what it would be pointed at. Peeking past a corner,
// the corner is a hand's width ahead on the line to a chest that cannot be seen, and nothing
// is ahead on the line to the head that can.
float Ahead(SDK::UWorld* world, const Agent& agent, const neoai::Vec3& eyes, const neoai::Vec3& chest,
            const neoai::BodyView& body, float blockedCm) {
    const auto toward = [&](const neoai::Vec3& point) {
        const neoai::Vec3 line = Between(eyes, point);
        const float length = std::max(game::Distance(eyes, point), 1.0f);
        const float wall = body::Clearance(world, agent.actor, eyes,
                                           {line.x / length, line.y / length, line.z / length}, blockedCm);
        // Whoever is standing there to be shot is not a wall.
        return wall < length - 50.0f ? wall : 0.0f;
    };
    const float ahead = toward(chest);
    if (!(ahead > 0 && ahead < blockedCm) || !body.measured) return ahead;
    const float yaw = std::atan2(chest.y - eyes.y, chest.x - eyes.x);
    const float acrossX = -std::sin(yaw), acrossY = std::cos(yaw);  // the shooter's right
    for (const neoai::PartView& part : body.parts) {  // the head first
        if (!part.placed || !(part.visible > 0)) continue;
        const float other = toward({chest.x + acrossX * part.right, chest.y + acrossY * part.right, chest.z + part.up});
        if (!(other > 0) || other >= blockedCm) return other;
    }
    return ahead;
}

// Where the model pointed a round, and what it threw it off by.
struct Laid {
    neoai::AimSolution point;
    neoai::AimOffset error;
};

// Points the trace where the model says the best chance is, thrown off by this round's
// share of the error.
Laid Aim(const Agent& agent, Ray& ray, const neoai::Vec3& chest, const neoai::ShooterState& shooter,
         const neoai::TargetView& view, int round, std::uint64_t seed) {
    const neoai::AimSolution point = neoai::SolveAim(shooter, view);
    const neoai::AimOffset error = neoai::SampleAddedError(shooter, view, round, seed);
    const neoai::Vec3 line = Between(ray.origin, chest);
    const float yaw = (Yaw(line) + point.yawDegrees + error.yawDegrees) * kRadians;
    const float pitch = (Pitch(line) + point.pitchDegrees + error.pitchDegrees) * kRadians;
    ray.direction = {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
    WriteAimTrace(agent, ray);

    if (!Cfg().trace) return {point, error};
    static const char* const parts[neoai::kBodyParts] = {"head", "torso", "pelvis", "L.arm",
                                                         "R.arm", "L.leg", "R.leg"};
    const char* part = point.part >= 0 && point.part < neoai::kBodyParts ? parts[point.part] : "silhouette";
    char seen[64];
    body::Describe(view.body, seen, sizeof seen);
    const neoai::PartView& head = view.body[neoai::BodyPart::Head];
    char toHead[64] = "";
    if (head.visible > 0) {
        std::snprintf(toHead, sizeof toHead, ", %.0f cm from the head's middle",
                      std::hypot(point.right - head.right, point.up - head.up));
    }
    Log("  aim round %d: sees %s, aims at %s (%.0f right %.0f up of the chest%s), odds %.2f, error yaw %.2f pitch "
        "%.2f deg",
        round + 1, seen, part, point.right, point.up, toHead, point.hitChance, error.yawDegrees, error.pitchDegrees);
    return {point, error};
}

// [Debug] ShotLog: the round just aimed, with what was predicted for it.
void Record(const Agent& agent, const Agent& target, SDK::ABaseMagazineWeapon* weapon, const Laid& laid,
            const Ray& ray, const neoai::Vec3& chest, const neoai::ShooterState& shooter,
            const neoai::TargetView& view, int round, int planned, neoai::FireMode mode, std::uint64_t seed,
            float perceived, double now) {
    if (!Cfg().shotLog) return;
    shotlog::Aimed aimed;
    aimed.shooter = &agent;
    aimed.target = &target;
    aimed.weapon = weapon;
    aimed.state = &shooter;
    aimed.view = &view;
    aimed.aim = laid.point;
    aimed.error = laid.error;
    aimed.round = round;
    aimed.planned = planned;
    aimed.mode = mode;
    aimed.seed = seed;
    aimed.origin = ray.origin;
    aimed.direction = ray.direction;
    aimed.chest = chest;
    aimed.perceived = perceived;
    shotlog::Planned(aimed, now);
}

// Ends a string: the shooter takes a moment before the next pull.
void EndVolley(Agent& agent, const char* reason) {
    Volley& volley = agent.volley;
    if (!volley.active) return;
    volley.active = false;
    auto* weapon = agent.actor->GetEquippedWeapon();
    const bool sameGun = game::IsAlive(weapon) && static_cast<const SDK::UObject*>(weapon) == volley.weapon;
    if (volley.fired > 0 && sameGun) Cooldown(weapon) = std::max(Cooldown(weapon), volley.plan.pauseSeconds);
    g_tally.fired += volley.fired;
    g_tally.longest = std::max(g_tally.longest, volley.fired);
    if (volley.fired < volley.planned) ++g_tally.cut;
    if (Cfg().trace) {
        Log("string %s: %s, planned %d, fired %d, magazine %d -> %d%s%s", Who(agent), ModeName(volley.plan.mode),
            volley.planned, volley.fired, volley.magazineBefore, sameGun ? Loaded(weapon) : -1,
            reason[0] ? ", cut short: " : "", reason);
    }
}

// Lets the round go, and remembers what AfterPull needs to see whether it did. When the
// selector is ours, the game's own switch (to auto when close) is kept from undoing it.
void Allow(Pull* pull, const Agent& agent, SDK::ABaseMagazineWeapon* weapon, bool setMode) {
    if (!pull || !pull->activity) return;
    pull->tracked = true;
    pull->magazine = Loaded(weapon);
    pull->shots = agent.fired;
    if (!setMode) return;
    weapon->CurrentFireMode = GameMode(agent.volley.plan.mode);
    // TArray's count sits after its data pointer.
    pull->modeCount = reinterpret_cast<std::int32_t*>(reinterpret_cast<std::uint8_t*>(&weapon->AvailableFireModes) +
                                                      sizeof(void*));
    pull->savedModeCount = *pull->modeCount;
    *pull->modeCount = 0;
}

// The next round of a running string. Returns true when it must not happen.
bool ContinueVolley(SDK::UWorld* world, Roster& roster, Agent& agent, Agent& target, double now, Pull* pull) {
    Volley& volley = agent.volley;
    Ray ray{};
    if (!ReadAimTrace(agent, ray)) return true;  // wait; a string that gets nowhere times out
    auto* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || static_cast<const SDK::UObject*>(weapon) != volley.weapon) {
        EndVolley(agent, "weapon changed");
        return true;
    }
    neoai::TargetView view;
    neoai::Vec3 chest;
    if (!LookAt(world, agent, target, ray, now, view, chest)) return true;  // next frame
    if (view.visibleFraction <= 0) {
        EndVolley(agent, "lost sight of them");
        return true;
    }
    if (neoai::FiringSkill(volley.shooter) != neoai::Skill::Untrained &&
        FriendlyInLine(roster, agent, target, ray, view.distance)) {
        EndVolley(agent, "friend in the way");
        return true;
    }
    agent.targetSeen = now;
    neoai::ApplyAim(volley.shooter, agent.aim, target.id, agent.traits);  // it goes on coming on
    if (Cfg().aimModel) {
        const Laid laid = Aim(agent, ray, chest, volley.shooter, view, volley.fired, volley.seed);
        Record(agent, target, weapon, laid, ray, chest, volley.shooter, view, volley.fired, volley.planned,
               volley.plan.mode, volley.seed, -1.0f, now);
    }
    agent.Decide(now, "FIRING");
    Allow(pull, agent, weapon, Cfg().fireModes);
    return false;
}

// How near the round came to them, cm, as far as it could be told: the nearest point of its way,
// which ends where something stops it, with nothing solid between there and them. Negative when
// it never came near.
float Passed(SDK::UWorld* world, const Agent& shooter, const Agent& other, const Ray& ray, float travels) {
    const neoai::Vec3 chest = Chest(other);
    float along, off;
    ray.Measure(chest, along, off);
    if (along <= 0) return -1;
    // A round that ends beside them ends a hand's breadth short of the wall it is in.
    const float at = along < travels ? along : std::max(travels - 5.0f, 0.0f);
    if (SameSide(shooter, other) && at < neoai::GetTuning().suppression.ownSideAheadCm) return -1;
    const neoai::Vec3 passed{ray.origin.x + ray.direction.x * at, ray.origin.y + ray.direction.y * at,
                           ray.origin.z + ray.direction.z * at};
    const float miss = game::Distance(passed, chest);
    if (miss > neoai::GetTuning().suppression.noticeCm) return -1;
    if (!game::ClearLine(world, passed, chest, shooter.actor, other.actor) &&
        !game::ClearLine(world, passed, game::Eyes(other.actor), shooter.actor, other.actor)) {
        return -1;
    }
    return miss;
}

// The noise, the fright and the near misses of a shot that is really going out.
void Consequences(SDK::UWorld* world, Roster& roster, Agent& shooter, const SDK::ABaseMagazineWeapon* weapon,
                  const Ray& ray, double now) {
    shooter.recentShots = now - shooter.lastShot > 2.0 ? 1 : shooter.recentShots + 1;
    shooter.lastShot = now;
    ++shooter.fired;

    const bool loud = now - shooter.gunshotAt > 0.5;
    if (loud) shooter.gunshotAt = now;

    // Its way is only worked out when there is somebody it could have told on.
    const float notice = neoai::GetTuning().suppression.noticeCm;
    float furthest = 0;
    for (const Agent* other : roster.All()) {
        if (other == &shooter || other->down || !other->Feels()) continue;
        float along, off;
        ray.Measure(Chest(*other), along, off);
        if (along > 0 && along < kRoundReach && off < notice) furthest = std::max(furthest, along);
    }
    const float travels =
        furthest > 0 ? cover::Travels(world, roster, ray.origin, ray.direction, furthest, cover::AmmoOf(weapon)) : 0.0f;

    for (Agent* other : roster.All()) {
        if (other == &shooter || other->down) continue;
        const float distance = game::Distance(other->location, shooter.location);
        float along, off;
        ray.Measure(Chest(*other), along, off);
        const float miss = furthest > 0 && other->Feels() && along > 0 && along < kRoundReach && off < notice
                               ? Passed(world, shooter, *other, ray, travels)
                               : -1.0f;
        const bool nearMiss = miss >= 0;
        // Freshness is judged before this shot itself is remembered.
        const bool fresh = senses::IsFresh(*other, shooter, now);
        if (nearMiss) {
            other->suppression = neoai::ApplySuppression(other->suppression, miss, other->traits.composure);
            if (now - other->shotAtAt > 0.5) {
                other->shotAtAt = now;
                mind::Stress(*other, neoai::StressEvent::ShotAt, distance);
            }
        }
        if (loud) HearShot(*other, shooter, shooter.location, now);
        if (nearMiss && other->ai && IsThreat(*other, shooter)) {
            senses::Notice(*other, shooter, fresh, false, now);
        }
    }
}

// Whom the gun is being brought onto, since when, and from how far off.
void Acquire(Agent& agent, const Agent& target, const neoai::Vec3& chest, double now) {
    if (target.id == agent.targetId && now - agent.targetSeen <= 1.0) return;
    agent.targetId = target.id;
    agent.targetSince = now;
    agent.acquireDegrees = game::AngleDegrees(game::WeaponDirection(agent.actor),
                                              Between(game::Eyes(agent.actor), chest));
    const auto sight = agent.sights.find(target.id);
    if (sight != agent.sights.end() && now - sight->second.last < 1.0) {
        // In view for a while already: the gun started to move once the news had sunk in.
        agent.targetSince = std::clamp(sight->second.actsAt, std::min(sight->second.since, now), now);
        agent.acquireDegrees = sight->second.offAngle;
    }
}

// The combat activity of an AI, which is what pulls triggers.
SDK::UBaseCombatActivity* CombatOf(const Agent& agent) {
    auto* controller = agent.ai ? static_cast<SDK::ACyberneticCharacter*>(agent.actor)->GetCyberneticsController()
                                : nullptr;
    if (!game::IsAlive(controller)) return nullptr;
    SDK::UBaseCombatActivity* combat = controller->CombatActivity;
    return game::IsAlive(combat) ? combat : nullptr;
}

// The scripted fire is still the one we set: the game then works the shot out towards it,
// with a target or without. Its point is at +0x258 and the time it has left at +0x270.
bool ScriptedAt(const SDK::UObject* combat, const neoai::Vec3& aim) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(combat);
    const auto* at = reinterpret_cast<const SDK::FVector*>(bytes + 0x258);
    return *reinterpret_cast<const float*>(bytes + 0x270) > 0 && game::Distance(game::ToCore(*at), aim) < 1;
}

// What the game's own gates read, when it fired none of a string (docs/stock-ai/hooks.md).
void LogGates(const Agent& agent, const BlindString& blind) {
    const auto* combat = reinterpret_cast<const std::uint8_t*>(blind.activity);
    const auto* character = static_cast<const SDK::AReadyOrNotCharacter*>(agent.actor);
    auto* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(blind.activity, blind.activityIndex) || !game::IsAlive(weapon)) return;
    // The game's aim check comes before ours: asked for and never aimed means it refused there
    // (the gun not round yet, or a friend in the way, the bit at +0x2620).
    const auto* body = reinterpret_cast<const std::uint8_t*>(agent.actor);
    Log("  the game's gates for %s: strafing %d, low ready up %d down %d, cooldown %.2f, weapon up %.2f of %.2f s, "
        "scripted fire %.1f s left; asked %d times, aimed %d, friend in line %d, gun %.0f degrees off, %.0f cm away",
        Who(agent), static_cast<int>(character->bIsStrafing), static_cast<int>(character->bLowReadyPointUp),
        static_cast<int>(character->bLowReadyPointDown), Cooldown(weapon),
        *reinterpret_cast<const float*>(combat + 0x2B0), *reinterpret_cast<const float*>(combat + 0x32C),
        *reinterpret_cast<const float*>(combat + 0x270), blind.claims, blind.aims,
        static_cast<int>((body[0x2620] & 0x80) != 0),
        game::AngleDegrees(game::WeaponDirection(agent.actor), Between(game::Eyes(agent.actor), blind.aim)),
        game::Distance(game::Eyes(agent.actor), blind.aim));
}

// Whose a string is: a launcher's shot is a throw.
parts::Part PartOf(const BlindString& blind) {
    return blind.launcher ? parts::Part::Throwing : parts::Part::CoverFire;
}

// Whether the officer's weapon is one that is not meant to kill.
bool LessLethal(const SDK::ABaseMagazineWeapon* weapon) {
    return game::IsAlive(weapon) && (weapon->WeaponType == SDK::EWeaponType::WT_PistolsNonLethal ||
                                     weapon->WeaponType == SDK::EWeaponType::WT_PrimaryNonLethal ||
                                     weapons::KindOf(weapon) == WeaponKind::LessLethal);
}

// Whether the player has told this officer to use less-lethal force on somebody.
bool OrderedLessLethal(const Agent& officer) {
    auto* controller = static_cast<SDK::ACyberneticCharacter*>(officer.actor)->GetCyberneticsController();
    if (!game::IsAlive(controller)) return false;
    const SDK::UBaseActivity* activity = controller->CurrentActivity;
    return game::IsAlive(activity) && game::IsA(activity, SDK::UEngageTargetLessLethalActivity::StaticClass());
}

// Whether an officer is to leave this one be: on the floor, or getting up from it. Not when the player has
// told them to use less-lethal force.
bool Spares(const Agent& agent, const Agent& target, double now) {
    return agent.role == neoai::Role::Swat && resolve::Floored(target, now) &&
           !(LessLethal(agent.actor->GetEquippedWeapon()) && OrderedLessLethal(agent));
}

}  // namespace

bool StartBlind(Agent& agent, const neoai::Vec3& aim, int rounds, neoai::CoverFire kind,
                const neoai::ShooterState& state, bool launcher, double now) {
    if (agent.blind.active || agent.volley.active || rounds <= 0 || !CanString()) return false;
    SDK::UBaseCombatActivity* combat = CombatOf(agent);
    auto* weapon = agent.actor->GetEquippedWeapon();
    if (!combat || !game::IsAlive(weapon) || Loaded(weapon) <= 0) return false;
    BlindString& blind = agent.blind;
    blind = {};
    blind.active = true;
    blind.launcher = launcher;
    blind.kind = kind;
    blind.aim = aim;
    blind.shooter = state;
    blind.seed = neoai::MixSeed(agent.id, ++agent.shotSeed);
    blind.planned = rounds;
    blind.magazineBefore = Loaded(weapon);
    blind.startedAt = now;
    blind.roundAt = now + kTurnSeconds;
    blind.activity = combat;
    blind.activityIndex = combat->Index;
    blind.weapon = weapon;
    // Left to itself the game swaps back to the sidearm before the launcher is brought round.
    if (launcher) combat->DisableWeaponSwitching(true);
    const float seconds = 5.0f + rounds * 0.5f;  // past the time-out below; stopped at the end
    combat->ScriptedFireAtLocation(game::ToGame(aim), seconds, true, 1.0f, false);
    if (auto* controller = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->GetCyberneticsController();
        game::IsAlive(controller)) {
        controller->K2_SetFocalPoint(game::ToGame(aim));
    }
    ++g_tally.blind;
    return true;
}

void EndBlind(Agent& agent, const char* why) {
    BlindString& blind = agent.blind;
    if (!blind.active) return;
    blind.active = false;
    // Tried with the part off too: it is what stops the game's scripted fire.
    parts::Cleanup(PartOf(blind), "ending a string through cover", [&] {
        if (!game::IsAlive(agent.actor, agent.index)) return;
        if (game::IsAlive(blind.activity, blind.activityIndex)) {
            auto* combat = static_cast<SDK::UBaseCombatActivity*>(const_cast<SDK::UObject*>(blind.activity));
            if (blind.launcher) combat->DisableWeaponSwitching(false);
            if (ScriptedAt(blind.activity, blind.aim)) combat->StopScriptedFire();
        }
        if (auto* controller = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->GetCyberneticsController();
            game::IsAlive(controller) && game::Distance(game::ToCore(controller->GetFocalPoint()), blind.aim) < 1) {
            controller->K2_ClearFocus();
        }
        g_tally.blindRounds += blind.fired;
        if (!blind.fired) {
            ++g_tally.refused;
            ++g_unfired[why[0] ? why : "over"];
        }
        if (Cfg().trace) {
            Log("through cover %s: %s, %d of %d rounds%s%s", Who(agent), neoai::CoverFireName(blind.kind), blind.fired,
                blind.planned, why[0] ? ", ended: " : "", why);
        }
    });
}

bool BlindPull(Agent& agent, Pull& pull) {
    BlindString& blind = agent.blind;
    if (!blind.active) return false;
    bool ours = false;
    parts::Run(PartOf(blind), "claiming a shot through cover", [&] {
        if (blind.activity != pull.activity || !ScriptedAt(blind.activity, blind.aim)) return;
        auto* weapon = agent.actor->GetEquippedWeapon();
        if (!game::IsAlive(weapon) || static_cast<const SDK::UObject*>(weapon) != blind.weapon) return;
        pull.blind = true;
        pull.tracked = true;
        pull.magazine = Loaded(weapon);
        pull.shots = agent.fired;
        ++blind.claims;
        ours = true;
    });
    return ours;
}

bool AimBlind(Agent& agent) {
    BlindString& blind = agent.blind;
    if (!blind.active) return false;
    ++blind.aims;
    bool aimed = false;  // not aimed, the game holds the round
    parts::Run(PartOf(blind), "aiming a shot through cover", [&] {
        Ray ray{};
        if (!ReadAimTrace(agent, ray)) return;
        const float distance = game::Distance(ray.origin, blind.aim);
        if (distance < 10) return;
        const neoai::Vec3 line = Between(ray.origin, blind.aim);
        float yaw = Yaw(line), pitch = Pitch(line);
        if (blind.launcher) {
            pitch += std::atan(0.02f) / kRadians;  // a little high: the projectile drops
        } else if (!blind.exact) {
            neoai::TargetView view;
            view.distance = distance;
            const neoai::AimOffset error = neoai::SampleAddedError(blind.shooter, view, blind.fired, blind.seed);
            yaw += error.yawDegrees;
            pitch += error.pitchDegrees;
        }
        ray.direction = {std::cos(pitch * kRadians) * std::cos(yaw * kRadians),
                         std::cos(pitch * kRadians) * std::sin(yaw * kRadians), std::sin(pitch * kRadians)};
        WriteAimTrace(agent, ray);
        aimed = true;
    });
    return aimed;
}

bool HoldTrigger(SDK::UWorld* world, Roster& roster, Agent& agent, Agent& target, double now, bool change,
                 Pull* pull) {
    const Config& cfg = Cfg();
    Volley& volley = agent.volley;
    EndBlind(agent, "the game has someone to shoot at");
    if (change && resolve::HandsOff(agent)) {
        if (volley.active) EndVolley(agent, "giving up, or as good as");
        agent.engage.held = "not fighting";
        return true;
    }
    if (change && Spares(agent, target, now)) {
        if (volley.active) EndVolley(agent, "they are on the floor, or getting up");
        agent.engage.held = "on the floor, or getting up";
        return true;
    }
    // Nobody shoots while running, nor until the gun is back up: the player cannot.
    if (change && !movement::MayFire(agent, now)) {
        if (volley.active) EndVolley(agent, "running");
        agent.Decide(now, "HOLD: running");
        agent.engage.held = agent.decision;
        return true;
    }
    if (volley.active) {
        if (!change) {
            EndVolley(agent, "NeoAI switched off");
        } else if (volley.target != target.id || !pull || volley.activity != pull->activity) {
            EndVolley(agent, "turned to something else");
        } else {
            return ContinueVolley(world, roster, agent, target, now, pull);
        }
    }

    const bool discipline = change && cfg.fireDiscipline;
    // The game asks again every frame while the answer is no.
    if (discipline && agent.triggerTarget == target.id && now >= agent.heldAt && now - agent.heldAt < kAskAgainSeconds) {
        return true;
    }
    Ray ray{};
    if (!ReadAimTrace(agent, ray)) return false;
    // What the frame cannot pay for now is asked again next frame.
    if (!perf::TakeDecision(cfg.decisionsPerFrame)) {
        perf::CountDeferred();
        return change;
    }
    Gun gun = ReadGun(agent, now);
    if (!gun.weapon) return false;
    gun.rounds = std::max(gun.rounds, 1);  // the game would not be firing on empty

    neoai::TargetView view;
    neoai::Vec3 chest;
    if (!LookAt(world, agent, target, ray, now, view, chest)) return change;
    const float stockError = ray.DegreesTo(chest);
    const neoai::Vec3 eyes = game::Eyes(agent.actor);

    const bool sees = view.visibleFraction > 0 && !agent.Blinded();
    if (sees) senses::Sighted(agent, target, view.visibleFraction, now);
    Acquire(agent, target, chest, now);
    if (sees) {
        agent.targetSeen = now;
        senses::Notice(agent, target, senses::IsFresh(agent, target, now), true, now);
    }

    neoai::ShooterState shooter = ShooterOf(agent, gun, now);
    neoai::ApplyAim(shooter, agent.aim, target.id, agent.traits);
    // What this attack is meant for: drawn once for each, and again when it comes to nothing.
    Engagement& e = agent.engage;
    if (now - e.choseAt > kChoiceLasts || now < e.choseAt) {
        ++e.attack;
        e.choseAt = now;
    }
    shooter.choice = neoai::ChooseTarget(agent.traits, neoai::MixSeed(agent.id, 0x61696d00ull + e.attack));
    shooter.secondsOnTarget = static_cast<float>(now - agent.targetSince);
    shooter.clearanceCm = Ahead(world, agent, eyes, chest, view.body, gun.profile.handling.blockedCm);
    const float trueChance = neoai::TrueHitChance(shooter, view);
    const float perceived = neoai::PerceivedHitChance(trueChance, neoai::FiringSkill(shooter),
                                                      neoai::FiringStress(shooter), neoai::BeliefSeed(agent.id));
    agent.trueChance = trueChance;
    agent.perceivedChance = perceived;
    agent.chanceAt = now;

    neoai::FireInput input;
    input.shooter = shooter;
    input.target = view;
    input.perceivedChance = perceived;
    input.underFire = agent.suppression > 0.15f;
    input.friendlyInLine = FriendlyInLine(roster, agent, target, ray, view.distance);
    AddBystanders(world, roster, agent, target, ray, view.distance, chest, input.bystanders);
    const neoai::Engagement engagement = neoai::DecideEngagement(input);
    const neoai::FireDecision decision = engagement.decision;
    const bool blocked = neoai::WeaponBlocked(shooter);
    // The aim goes on coming on for the part they have settled on.
    if (sees) {
        const int part = neoai::SolveAim(shooter, view).part;
        if (part >= 0) neoai::BuildAim(agent.aim, target.id, part, 0, 0, agent.traits);
    }
    // On the harder difficulties one lying in wait whose wait is up does not go on weighing it:
    // the first round goes whatever the odds, if it can go without hitting a wall or a friend.
    const bool overdue = agent.role == neoai::Role::Suspect && resolve::Level(world) != neoai::Difficulty::Casual &&
                         !ambush::MayHesitate(agent, now) && agent.lastShot < agent.ambush.since &&
                         view.visibleFraction > 0 && !blocked && !input.friendlyInLine &&
                         engagement.plan.bystanderRisk <= 0.05f;
    // Never faster than they can take in whom they see. A bystander is shot only because the
    // game's AI has long made up its mind to.
    const bool reacting = sees && IsThreat(agent, target) && !senses::Reacted(agent, target.id, now);

    if (cfg.trace) {
        char seen[64];
        body::Describe(view.body, seen, sizeof seen);
        Log("shot %s -> %s with %s: %.0f cm, visible %.2f (%s), facing %.0f, speed %.0f, on target %.2f s from %.0f "
            "deg, turning %.0f, wall %.0f/%.0f, true %.2f, seen %.2f, %s%s%s, plan %s x%d hit %.2f (%.2f expected) "
            "pause %.2f risk %.2f, %zu near the line, stock aim off %.2f deg, rounds %d +%d",
            Who(agent), Who(target), gun.name.c_str(), view.distance, view.visibleFraction, seen, view.facingDegrees,
            shooter.speed, shooter.secondsOnTarget, shooter.acquireDegrees, shooter.turnRate, shooter.clearanceCm,
            gun.profile.handling.blockedCm, trueChance, perceived, Name(decision), reacting ? " (reacting)" : "",
            input.friendlyInLine ? " (friend in line)" : "", ModeName(engagement.plan.mode), engagement.plan.rounds,
            engagement.plan.hitChance, engagement.plan.expectedHits, engagement.plan.pauseSeconds,
            engagement.plan.bystanderRisk, input.bystanders.size(), stockError, gun.rounds, gun.spares);
        static double blockedAt = -100;
        if (view.visibleFraction <= 0 && (now - blockedAt > 2.0 || now < blockedAt)) {
            blockedAt = now;
            Log("  blocked by %s; from the muzzle: %s",
                game::Blocker(world, eyes, chest, agent.actor, target.actor).c_str(),
                game::Blocker(world, ray.origin, chest, agent.actor, target.actor).c_str());
        }
    }

    if (discipline && (reacting || (!overdue && decision != neoai::FireDecision::Fire))) {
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
        } else if (view.visibleFraction <= 0) {
            agent.Decide(now, "HOLD: cannot see them");
        } else if (blocked) {
            agent.Decide(now, "HOLD: wall too close to raise the gun");
        } else if (input.friendlyInLine || engagement.plan.bystanderRisk > 0.05f) {
            agent.Decide(now, "HOLD: friendly in the way");
        } else if (decision == neoai::FireDecision::ImproveAim) {
            auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
            if (character->bIsFleeing) {
                agent.Decide(now, "HOLD: fleeing");  // nothing stops them, or makes them aim
            } else {
                // An officer is under orders: they aim on the move and are never stopped.
                const bool swat = agent.role == neoai::Role::Swat;
                agent.Decide(now, swat ? "AIMING: settle" : "AIMING: stop and settle");
                agent.aimUntil = now + 2.0;
                UpdateAim(agent, now, change);
                auto* controller = character->GetCyberneticsController();
                if (!swat && game::IsAlive(controller) && shooter.speed > 50.0f) controller->StopMovement();
            }
        } else {
            agent.Decide(now, "HOLD: odds too low");
        }
        agent.engage.held = agent.decision;
        return true;
    }
    agent.Decide(now, "FIRING");
    // Shots at someone who cannot be seen are left as the game aimed them.
    if (!change || view.visibleFraction <= 0) return false;

    // A string needs the trigger hook and the frame tick; without them it is one round at a
    // time with the selector left to the game.
    const bool strings = cfg.fireModes && pull && pull->activity && CanString();
    neoai::FirePlan plan = engagement.plan;
    if (decision != neoai::FireDecision::Fire || plan.rounds < 1) {
        plan.mode = neoai::FireMode::Single;
        plan.rounds = 1;
        plan.pauseSeconds = 0;
    }
    if (!strings) plan.rounds = 1;

    const std::uint64_t seed = neoai::MixSeed(agent.id, ++agent.shotSeed);
    e.choseAt = -100;  // the next attack is another
    int part = -1;     // what this one stays on
    if (cfg.aimModel) {
        const Laid laid = Aim(agent, ray, chest, shooter, view, 0, seed);
        part = laid.point.part;
        Record(agent, target, gun.weapon, laid, ray, chest, shooter, view, 0, plan.rounds, plan.mode, seed, perceived,
               now);
    }

    if (strings) {
        volley = {};
        volley.active = true;
        volley.target = target.id;
        volley.activity = pull->activity;
        volley.activityIndex = pull->activityIndex;
        volley.weapon = gun.weapon;
        volley.plan = plan;
        volley.shooter = shooter;
        volley.shooter.holdPart = part;
        volley.seed = seed;
        volley.planned = plan.rounds;
        volley.magazineBefore = Loaded(gun.weapon);
        volley.roundAt = now;
        ++g_tally.strings[static_cast<int>(plan.mode)];
        g_tally.planned += plan.rounds;
        agent.planMode = plan.mode;
        agent.planRounds = plan.rounds;
        agent.planAt = now;
    }
    Allow(pull, agent, gun.weapon, strings);
    return false;
}

void AfterPull(Roster& roster, Pull& pull, double now) {
    Agent* agent = roster.Find(pull.shooter);
    if (!agent) return;
    Volley& volley = agent->volley;
    auto* weapon = agent->actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon)) return;
    if (pull.blind) {
        BlindString& blind = agent->blind;
        if (!blind.active) return;
        parts::Run(PartOf(blind), "counting a shot through cover", [&] {
            const int left = Loaded(weapon);
            if (agent->fired == pull.shots && left >= pull.magazine) return;
            ++blind.fired;
            blind.roundAt = now;
            agent->Decide(now, "FIRING THROUGH COVER");
            if (blind.fired >= blind.planned || left <= 0) {
                Cooldown(weapon) = std::max(Cooldown(weapon), 0.3f);
                EndBlind(*agent, "");
            } else {
                Cooldown(weapon) = std::max(weapon->FireRate + std::max(weapon->RefireDelay, 0.0f), 0.04f);
            }
        });
        return;
    }

    // The game can still hold the round back after the aim is worked out (something in the
    // way at the last moment): only the magazine and the shot itself say that one left.
    const int rounds = Loaded(weapon);
    if (agent->fired == pull.shots && rounds >= pull.magazine) return;
    if (!volley.active || volley.activity != pull.activity || static_cast<const SDK::UObject*>(weapon) != volley.weapon) {
        return;
    }
    ++volley.fired;
    volley.roundAt = now;
    if (Cfg().trace && volley.planned > 1) {
        Log("  round %d of %d out: magazine %d -> %d, selector %d", volley.fired, volley.planned, pull.magazine, rounds,
            static_cast<int>(weapon->CurrentFireMode));
    }
    if (volley.fired >= volley.planned) {
        EndVolley(*agent, "");  // which leaves the pause on the weapon
    } else if (rounds <= 0) {
        EndVolley(*agent, "magazine empty");
    } else {
        Cooldown(weapon) = std::max(weapon->FireRate + std::max(weapon->RefireDelay, 0.0f), 0.04f);
    }
}

// ---- NeoAI's own trigger ------------------------------------------------------

namespace {

constexpr double kAskLasts = 1.5;    // s a pull of the game's AI counts as meant
constexpr float kOnThem = 30.0f;     // degrees the gun may be off them when it fires
constexpr float kPointBlank = 200.0f;  // cm within which where it points is not asked
constexpr double kHung = 1.5;        // s after which a body turned to them is enough
constexpr float kCornered = 300.0f;  // cm within which one running off shoots

// Whether their gun is trained on an officer or a civilian.
bool GunOnSomeone(const Roster& roster, const Agent& suspect) {
    const neoai::Vec3 eyes = game::Eyes(suspect.actor);
    const neoai::Vec3 along = game::WeaponDirection(suspect.actor);
    const float cone = neoai::GetTuning().roe.gunOnDegrees;
    for (const Agent* other : roster.All()) {
        if (other == &suspect || other->role == neoai::Role::Suspect || other->down ||
            !game::IsAlive(other->actor, other->index)) {
            continue;
        }
        const neoai::Vec3 to{other->location.x - eyes.x, other->location.y - eyes.y, other->location.z - eyes.z};
        if (game::AngleDegrees(along, to) <= cone) return true;
    }
    return false;
}

// Whether they are coming, gun up, at the officer who is looking or at another of us nearby.
bool Advancing(const Roster& roster, const Agent& officer, const Agent& suspect) {
    if (!GunUp(suspect) || suspect.actor->bLowReadyPointUp || suspect.actor->bLowReadyPointDown) return false;
    if (neoai::ComingAt(suspect.location, suspect.velocity, officer.location)) return true;
    for (const Agent* other : roster.All()) {
        if (other == &officer || (other->role != neoai::Role::Swat && other->role != neoai::Role::Player) ||
            other->down || !game::IsAlive(other->actor, other->index) ||
            game::Distance(suspect.location, other->location) > kNearUs) {
            continue;
        }
        if (neoai::ComingAt(suspect.location, suspect.velocity, other->location)) return true;
    }
    return false;
}

// What the rules of engagement are to judge `other` on, as this officer has it. The last of
// it is the mission score's own rule, asked so that no round of an officer's costs the player.
neoai::Subject SubjectOf(const Roster& roster, const Agent& officer, const Agent& other, double now) {
    neoai::Subject s;
    s.suspect = other.role == neoai::Role::Suspect;
    s.down = other.down;
    // For all anybody can tell; and one up from the floor is not shot before the game lets them give up.
    s.givenUp = other.compliant || resolve::Shamming(other) || resolve::GivingUp(other, now);
    s.floored = resolve::Floored(other, now);
    s.stunned = other.Impairment() > 0;
    const auto sight = officer.sights.find(other.id);
    s.inView = sight != officer.sights.end() ? static_cast<float>(now - sight->second.since) : 0.0f;
    if (!game::IsA(other.actor, SDK::ACyberneticCharacter::StaticClass())) return s;
    auto* them = static_cast<SDK::ACyberneticCharacter*>(other.actor);
    s.givenUp = s.givenUp || them->bIsBeingArrested;
    const bool gun = game::IsAlive(them->GetEquippedWeapon());
    const SDK::ABaseItem* item = them->GetEquippedItem();
    s.armed = gun || (game::IsAlive(item) && game::IsA(item, SDK::AMeleeWeapon::StaticClass()));
    s.gunOnSomeone = gun && GunOnSomeone(roster, other);
    s.advancing = gun && Advancing(roster, officer, other);
    s.reaching = them->bDrawingWeapon || them->bPickingUpWeapon;
    s.hasFired = them->bHasEverShot;
    s.hurtUs = them->bHasDamagedSWATTeam;
    s.holdsHostage = them->IsTakingHostage();
    s.sinceForce = them->TimeSinceLastAggressiveForce;
    if (other.stand.stoodUpAt >= 0) {
        neoai::StartAfresh(s, static_cast<float>(now - other.stand.stoodUpAt), static_cast<float>(now - other.lastShot));
    }
    s.unjustified = them->IsUnjustifiedUseOfForce(officer.actor, officer.actor->GetEquippedWeapon(), nullptr);
    return s;
}

bool InView(const Agent& agent, neoai::ActorId id, double now) {
    const auto sight = agent.sights.find(id);
    return sight != agent.sights.end() && sight->second.visible > 0 && now - sight->second.last <= 0.6;
}

// Whom an officer may put a round into: the one the player named, else the one they are on,
// else the nearest of those in view whom the rules allow.
const Agent* OfficersTarget(const Roster& roster, Agent& agent, const Agent* asked, double now) {
    Engagement& e = agent.engage;
    const bool lessLethal = LessLethal(agent.actor->GetEquippedWeapon());
    const Agent* ordered = asked && lessLethal && OrderedLessLethal(agent) ? asked : nullptr;
    const auto may = [&](const Agent* other) {
        if (!other || other == &agent || other->down || !game::IsAlive(other->actor, other->index) ||
            other->role == neoai::Role::Swat || other->role == neoai::Role::Player) {
            return false;
        }
        const neoai::Subject subject = SubjectOf(roster, agent, *other, now);
        const neoai::Ruling ruling = lessLethal ? neoai::LessLethalForce(subject, other == ordered)
                                                : neoai::LethalForce(subject);
        if (ruling.shoot) {
            if (other->id != e.target || now - e.lawfulAt > 1.0) agent.Decide(now, std::string("ENGAGE: ") + ruling.why);
            e.lawfulAt = now;
            return true;
        }
        // Once a threat, one for a little longer: a gun swinging past is not a gun put down.
        return !lessLethal && other->id == e.target && subject.suspect && !subject.givenUp && !subject.floored &&
               !subject.unjustified &&
               now - e.lawfulAt < neoai::GetTuning().roe.threatLasts;
    };
    if (may(ordered)) return ordered;
    const Agent* held = roster.ById(e.target);
    if (held && InView(agent, held->id, now) && may(held)) return held;
    const Agent* chosen = roster.ById(agent.chosenThreat);
    if (chosen && InView(agent, chosen->id, now) && may(chosen)) return chosen;
    const Agent* nearest = nullptr;
    for (const auto& [id, sight] : agent.sights) {
        const Agent* other = roster.ById(id);
        if (!other || !InView(agent, id, now) ||
            (nearest && game::Distance(agent.location, other->location) >=
                            game::Distance(agent.location, nearest->location))) {
            continue;
        }
        if (may(other)) nearest = other;
    }
    return nearest;
}

// Whom they are to be firing at: of those in view, and of what the game's AI has pulled at.
const Agent* Quarry(const Roster& roster, Agent& agent, double now) {
    const Engagement& e = agent.engage;
    const auto there = [&](const Agent* other) {
        return other && other != &agent && !other->down && game::IsAlive(other->actor, other->index);
    };
    const Agent* asked = now - e.askedAt < kAskLasts ? roster.ById(e.asked) : nullptr;
    // Never their own side: the game's fire function, which refused those itself, is gone round.
    if (!there(asked) || (agent.role == neoai::Role::Suspect
                              ? asked->role == neoai::Role::Suspect
                              : asked->role == neoai::Role::Swat || asked->role == neoai::Role::Player)) {
        asked = nullptr;
    }
    if (agent.role == neoai::Role::Swat) return OfficersTarget(roster, agent, asked, now);
    // A hostage or a bystander, shot only because the game's AI means to.
    if (asked && !IsThreat(agent, *asked)) return asked;
    const auto enemy = [&](const Agent* other) {
        return there(other) && !other->compliant && IsThreat(agent, *other);
    };
    const Agent* urged = now < agent.urge.until ? roster.ById(agent.urge.target) : nullptr;
    if (enemy(urged)) return urged;
    const Agent* held = roster.ById(e.target);
    if (enemy(held) && InView(agent, held->id, now)) return held;
    if (enemy(asked)) return asked;
    const Agent* nearest = nullptr;
    for (const auto& [id, sight] : agent.sights) {
        const Agent* other = roster.ById(id);
        if (!InView(agent, id, now) || !enemy(other)) continue;
        if (!nearest || game::Distance(agent.location, other->location) <
                            game::Distance(agent.location, nearest->location)) {
            nearest = other;
        }
    }
    // Nobody of the police in view: a VIP left alone, for one who came for them.
    return nearest ? nearest : hunt::Target(roster, agent, now);
}

// Whether they may open on this one: suspect or officer, once they have taken in whom they see.
// At once on a bystander, whom the game's AI has already made up its mind to shoot.
bool MayOpen(const Agent& agent, const Agent& target, double now) {
    return !IsThreat(agent, target) || !agent.sights.contains(target.id) || senses::Reacted(agent, target.id, now);
}

// Turns the body after what the gun has not come round to.
void Turn(Agent& agent, const neoai::Vec3& at, double now) {
    Engagement& e = agent.engage;
    const float passed = static_cast<float>(std::clamp(now - e.turnedAt, 0.0, 0.1));
    e.turnedAt = now;
    SDK::FRotator facing = agent.actor->K2_GetActorRotation();
    const float want = std::atan2(at.y - agent.location.y, at.x - agent.location.x) * 57.29578f;
    const float off = std::remainder(want - static_cast<float>(facing.Yaw), 360.0f);
    facing.Yaw += std::clamp(off, -270.0f * passed, 270.0f * passed);
    agent.actor->K2_SetActorRotation(facing, false);
}

// Brings the gun up; true if it was not.
bool Raise(SDK::ACyberneticCharacter* character) {
    if (character->bIsStrafing) return false;
    character->bIsStrafing = true;
    if (SDK::URoNMoveStyleComponent* style = character->MoveStyle; game::IsAlive(style)) {
        style->bIsStrafing = true;
        style->OnRep_IsStrafing();
    }
    return true;
}

// Whether the gun is round for the next round of a string at a place; turns them if it is not.
bool RoundOnto(Agent& agent, const BlindString& blind, double now) {
    Raise(static_cast<SDK::ACyberneticCharacter*>(agent.actor));
    const neoai::Vec3 eyes = game::Eyes(agent.actor);
    const neoai::Vec3 to{blind.aim.x - eyes.x, blind.aim.y - eyes.y, blind.aim.z - eyes.z};
    if (game::AngleDegrees(game::WeaponDirection(agent.actor), to) <= kOnThem) return true;
    Turn(agent, blind.aim, now);
    // As with someone in view, the pose can hang: the body round is then enough.
    return now - blind.roundAt > kHung &&
           game::BearingDegrees(game::Forward(agent.actor), agent.location, blind.aim) <= kOnThem;
}

// Whether a round is to be asked for this frame. Whether it then goes, and where, is
// HoldTrigger's: the same discipline and aim as ever.
bool Wanted(SDK::UWorld* world, const Roster& roster, Agent& agent, double now, Due& out) {
    if (!agent.ai || (agent.role != neoai::Role::Suspect && agent.role != neoai::Role::Swat)) return false;
    if (!game::IsAlive(agent.actor, agent.index) || !agent.Active() || resolve::HandsOff(agent)) return false;
    const Agent* target = Quarry(roster, agent, now);
    Engagement& e = agent.engage;
    const auto stop = [&](const char* at) {
        e.gate = at;
        return false;
    };
    if (!target) return stop("no one in view to shoot at");

    if (e.target != target->id || now - e.seen > neoai::GetTuning().reaction.forgetSeconds || now < e.seen) {
        e.target = target->id;
        e.raisedAt = e.offSince = -1;
    }
    e.seen = now;
    // Lying in wait, the gun comes up and round while they take it in, so that this is all
    // there is between seeing and firing.
    const bool lying = agent.ambush.phase == ambush::Phase::Sprung;
    const bool open = MayOpen(agent, *target, now);
    if (!open && !lying) return stop("still taking them in");

    auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    if (character->bIsFleeing && game::Distance(agent.location, target->location) > kCornered) return stop("fleeing");
    auto* weapon = agent.actor->GetEquippedWeapon();
    SDK::UBaseCombatActivity* combat = CombatOf(agent);
    if (!combat) return stop("no combat activity");
    if (!game::IsAlive(weapon)) return stop("nothing in their hands");
    if (weapon->bReloading) return stop("reloading");
    if (Cooldown(weapon) > 0.0f) return stop("the weapon is cycling");
    if (!movement::MayFire(agent, now)) return stop("running, or only just stopped");

    // The gun up and round onto them first.
    agent.aimUntil = std::max(agent.aimUntil, now + 0.6);
    auto* controller = character->GetCyberneticsController();
    if (game::IsAlive(controller)) {
        controller->K2_SetFocalPoint(game::ToGame(target->location));
        // Short of this the game carries the gun off to one side.
        if (controller->GetAwarenessState() != SDK::EAIAwarenessState::Alerted) {
            controller->SetAwarenessState(SDK::EAIAwarenessState::Alerted);
        }
    }
    if (Raise(character) && e.raisedAt < 0) e.raisedAt = now;  // once: the game may take the pose back
    const neoai::Vec3 eyes = game::Eyes(agent.actor);
    const neoai::Vec3 to{target->location.x - eyes.x, target->location.y - eyes.y, target->location.z - eyes.z};
    const bool off = game::Distance(agent.location, target->location) > kPointBlank &&
                     game::AngleDegrees(game::WeaponDirection(agent.actor), to) > kOnThem;
    if (!off) {
        e.offSince = -1;
    } else {
        if (e.offSince < 0) e.offSince = now;
        if (lying || now - e.offSince > 0.5) Turn(agent, target->location, now);
    }
    if (!open) return stop("still taking them in");
    if (e.raisedAt >= 0 && now - e.raisedAt < agent.traits.raiseSeconds) return stop("the gun is coming up");
    // The pose can lag or hang, and must not be what decides: the body round is then enough, at
    // once for one lying in wait.
    if (off && ((!lying && now - e.offSince < kHung) ||
                game::BearingDegrees(game::Forward(agent.actor), agent.location, target->location) > kOnThem)) {
        return stop("not turned onto them");
    }
    e.gate = "asked for; if no reason follows, the gun could not fire";
    e.held.clear();
    out = {combat, target->actor, true};
    return true;
}

}  // namespace

bool MayFireThrough(const Roster& roster, const Agent& officer, neoai::ActorId target, double lastSeen, double now) {
    const Agent* other = roster.ById(target);
    const Engagement& e = officer.engage;
    if (!other || other->down || !game::IsAlive(other->actor, other->index) || e.target != target ||
        lastSeen - e.lawfulAt > neoai::GetTuning().roe.threatLasts) {
        return false;
    }
    const neoai::Subject subject = SubjectOf(roster, officer, *other, now);
    return subject.suspect && !subject.givenUp && !subject.floored && !subject.unjustified;
}

void GameAsks(Agent& shooter, const Agent& target, double now) {
    shooter.engage.asked = target.id;
    shooter.engage.askedAt = now;
}

SDK::ABaseMagazineWeapon* Chamber(Roster& roster, const Pull& pull) {
    Agent* agent = roster.Find(pull.shooter);
    if (!agent || !game::IsAlive(agent->actor, agent->index)) return nullptr;
    SDK::ABaseMagazineWeapon* weapon = agent->actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || !game::IsAlive(weapon->BulletSpawn)) return nullptr;
    auto& trace = static_cast<SDK::ACyberneticCharacter*>(agent->actor)->CachedHitScanResult;
    const SDK::FVector muzzle = weapon->BulletSpawn->K2_GetComponentLocation();
    trace.TraceStart.X = muzzle.X, trace.TraceStart.Y = muzzle.Y, trace.TraceStart.Z = muzzle.Z;
    const neoai::Vec3 ahead = game::ToCore(weapon->BulletSpawn->GetForwardVector());
    WriteAimTrace(*agent, {game::ToCore(trace.TraceStart), ahead});
    return weapon;
}

void Cycle(SDK::ABaseMagazineWeapon* weapon) {
    const float cycle = weapon->FireRate + std::max(weapon->RefireDelay, 0.0f);
    Cooldown(weapon) = std::max(Cooldown(weapon), std::max(cycle, 0.1f));
    // What else the game does with each shot it fires: the face of one shooting.
    SDK::AActor* owner = weapon->GetOwner();
    if (game::IsAlive(owner) && game::IsA(owner, SDK::AReadyOrNotCharacter::StaticClass())) {
        static_cast<SDK::AReadyOrNotCharacter*>(owner)->Multicast_ChangeFaceEmotion(
            static_cast<SDK::ECharacterEmotion>(1), 5.0f, 1.0f, 0.25f, 1);
    }
}

int DueRounds(SDK::UWorld* world, Roster& roster, double now, bool change, bool own, Due* out, int capacity) {
    int count = 0;
    for (Agent* agent : roster.All()) {
        BlindString& blind = agent->blind;
        // Often behind a wall from whoever is looking, where the game would not turn their gun.
        if (game::IsAlive(agent->actor, agent->index)) {
            if (blind.active) pose::Keep(agent->actor, agent->pose, pose::Firing);
            else pose::Release(agent->actor, agent->pose, pose::Firing);
        }
        if (blind.active) {
            if (!game::IsAlive(agent->actor, agent->index)) {
                blind.active = false;
                continue;
            }
            bool turned = false;
            if (own && count < capacity) {
                parts::Run(parts::Part::Trigger, "NeoAI's trigger", [&] {
                    const Agent* seen = Quarry(roster, *agent, now);
                    if (seen && InView(*agent, seen->id, now) && Wanted(world, roster, *agent, now, out[count])) {
                        EndBlind(*agent, "someone came into view");
                        ++count;
                        turned = true;
                    }
                });
            }
            if (turned) continue;
            if (!parts::On(PartOf(blind))) {
                EndBlind(*agent, "switched off after a fault");
                continue;
            }
            parts::Run(PartOf(blind), "keeping up a string through cover", [&] {
                // The gun is up for it: one who was not already in a fight carries it down, and
                // the game fires nothing that way.
                agent->aimUntil = std::max(agent->aimUntil, now + 0.6);
                auto* weapon = agent->actor->GetEquippedWeapon();
                if (!change) EndBlind(*agent, "NeoAI switched off");
                else if (!agent->Active() || resolve::HandsOff(*agent)) EndBlind(*agent, "shooter out of the fight");
                else if (!game::IsAlive(blind.activity, blind.activityIndex) || !ScriptedAt(blind.activity, blind.aim)) {
                    EndBlind(*agent, "the game dropped the attack");
                }
                else if (!game::IsAlive(weapon) || static_cast<const SDK::UObject*>(weapon) != blind.weapon) {
                    EndBlind(*agent, "weapon changed");
                } else if (weapon->bReloading) EndBlind(*agent, "reloading");
                else if (Loaded(weapon) <= 0) EndBlind(*agent, "magazine empty");
                else if (!movement::MayFire(*agent, now)) {
                    // One who broke off a walk for it has yet to stop and get the gun back up.
                    if (blind.fired || now - blind.startedAt > kStopSeconds) EndBlind(*agent, "running");
                }
                else if (now - blind.startedAt > 3.0 + blind.planned * 0.5) {
                    if (Cfg().trace && !blind.fired) LogGates(*agent, blind);
                    EndBlind(*agent, "the game would not fire");
                }
                else if (now >= blind.roundAt && Cooldown(weapon) <= 0.0f && count < capacity) {
                    // Fired by NeoAI, nothing else waits for the gun to come round.
                    if (!own || RoundOnto(*agent, blind, now)) {
                        out[count++] = {blind.activity, nullptr, own};
                    }
                }
            });
            continue;
        }
        Volley& volley = agent->volley;
        if (!volley.active) {
            if (own && count < capacity) {
                parts::Run(parts::Part::Trigger, "NeoAI's trigger", [&] {
                    if (Wanted(world, roster, *agent, now, out[count])) ++count;
                });
            }
            continue;
        }
        // The roster is as of the last event: either of them may have been removed since.
        if (!game::IsAlive(agent->actor, agent->index)) {
            volley.active = false;
            continue;
        }
        const Agent* target = roster.ById(volley.target);
        if (target && !game::IsAlive(target->actor, target->index)) target = nullptr;
        auto* weapon = agent->actor->GetEquippedWeapon();
        if (!change) {
            EndVolley(*agent, "NeoAI switched off");
        } else if (!agent->Active() || resolve::HandsOff(*agent)) {
            EndVolley(*agent, "shooter out of the fight");
        } else if (!target || target->down || Spares(*agent, *target, now) ||
                   (target->compliant && hunt::Target(roster, *agent, now) != target)) {
            EndVolley(*agent, "target down");
        } else if (!game::IsAlive(volley.activity, volley.activityIndex)) {
            EndVolley(*agent, "the game dropped the attack");
        } else if (!game::IsAlive(weapon) || static_cast<const SDK::UObject*>(weapon) != volley.weapon) {
            EndVolley(*agent, "weapon changed");
        } else if (!movement::MayFire(*agent, now)) {
            EndVolley(*agent, "running");
        } else if (weapon->bReloading) {
            EndVolley(*agent, "reloading");
        } else if (Loaded(weapon) <= 0) {
            EndVolley(*agent, "magazine empty");
        } else if (now - volley.roundAt > std::max(0.6, 4.0 * (weapon->FireRate + weapon->RefireDelay))) {
            EndVolley(*agent, "the game would not fire");
        } else if (Cooldown(weapon) <= 0.0f && count < capacity) {
            out[count++] = {volley.activity, target->actor, own};
        }
    }
    return count;
}

bool HearShot(Agent& listener, const Agent& shooter, const neoai::Vec3& from, double now) {
    const float distance = game::Distance(listener.location, from);
    if (!listener.Feels() || distance >= kGunshotRange) return false;
    // Once every couple of seconds however many are shooting, and your own side's fire is
    // half as frightening.
    if (now - listener.gunfireHeardAt > 2.0) {
        listener.gunfireHeardAt = now;
        mind::Stress(listener, neoai::StressEvent::GunshotNearby,
                     listener.role == shooter.role ? distance * 2 : distance);
    }
    if (!listener.ai) return false;  // the player hears for themselves
    senses::Hear(listener, shooter, neoai::Noise::Gunshot, from, distance, now, IsThreat(listener, shooter));
    return true;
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
    if (SDK::UWorld* world = game::World()) Consequences(world, roster, *agent, weapon, ray, now);
}

void OnEcho(void* params) {
    if (!Cfg().trace || !params || g_echoes >= 1000) return;
    const auto* echo = static_cast<SDK::Params::BaseMagazineWeapon_Multicast_OnFire*>(params);
    const neoai::Vec3 out = game::ToCore(echo->DirectionNet);
    const float length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
    if (length < 0.01f) return;
    const float dot = (out.x * g_sent.x + out.y * g_sent.y + out.z * g_sent.z) / length;
    ++g_echoes;
    Log("shot broadcast %.3f deg from what was sent (length %.2f, seed %d)",
        std::acos(std::clamp(dot, -1.0f, 1.0f)) / kRadians, length, echo->Seed);
}

std::string Report() {
    if (!g_tally.strings[0] && !g_tally.strings[1] && !g_tally.strings[2] && !g_tally.fired && !g_tally.blind) {
        return {};
    }
    char text[400];
    std::snprintf(text, sizeof text,
                  "strings: %d single, %d burst, %d auto; rounds planned %d, fired %d, longest %d, cut short %d; "
                  "through cover %d strings, %d rounds, %d that never fired",
                  g_tally.strings[0], g_tally.strings[1], g_tally.strings[2], g_tally.planned, g_tally.fired,
                  g_tally.longest, g_tally.cut, g_tally.blind, g_tally.blindRounds, g_tally.refused);
    std::string line = text;
    const char* before = " (";
    for (const auto& [why, times] : g_unfired) {
        line += before + why + " " + std::to_string(times);
        before = ", ";
    }
    if (!g_unfired.empty()) line += ")";
    g_unfired.clear();
    g_tally = {};
    return line;
}

}  // namespace mod::fire
