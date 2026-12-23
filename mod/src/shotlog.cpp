#include "shotlog.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::shotlog {
namespace {

constexpr float kDegrees = 57.29578f;
// The damage calls of a hitscan round come inside its own server call; this is slack.
constexpr double kOutcomeSeconds = 0.1;

struct Record {
    // Identity and prediction, taken when the round was aimed.
    const SDK::UObject* weapon = nullptr;
    const SDK::AActor* shooter = nullptr;
    const SDK::AActor* target = nullptr;
    int shooterIndex = -1, targetIndex = -1;
    neoai::Role shooterRole = neoai::Role::Suspect, targetRole = neoai::Role::Player;
    std::string json;          // the conditions, ready made
    neoai::Vec3 origin, direction, chest;
    double aimedAt = 0, firedAt = -1;

    // Outcome.
    bool hit = false;          // the weapon reported damage to the target
    bool hurt = false, blocked = false;  // the target's own damage / armour events
    int impacts = 0;           // damage calls against the target (pellets)
    std::string bone, others;
    float actualYaw = 0, actualPitch = 0;  // the hit's line, from what was sent
    float startOff = -1, impactCm = -1;
    float echo = -1;           // angle of the first projectile's broadcast line from what was sent
    std::string trace;         // our own line along what was sent
    float traceCm = -1;
    std::string real;          // ...and along the broadcast lines: the target's if any strikes
    float sentOff = -1;        // the direction the server call carried, from what was planned
};

// Aimed, not yet seen to leave; keyed by weapon.
std::unordered_map<const SDK::UObject*, Record> g_aimed;
std::vector<Record> g_flying;
unsigned long long g_sequence = 0;

void Append(std::string& out, const char* format, ...) {
    char buffer[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    out += buffer;
}

neoai::Vec3 Minus(const neoai::Vec3& a, const neoai::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Yaw(const neoai::Vec3& v) { return std::atan2(v.y, v.x) * kDegrees; }
float Pitch(const neoai::Vec3& v) { return std::atan2(v.z, std::hypot(v.x, v.y)) * kDegrees; }
float Wrapped(float degrees) { return std::fmod(degrees + 540.0f, 360.0f) - 180.0f; }

const char* RoleName(neoai::Role role) {
    switch (role) {
        case neoai::Role::Suspect: return "suspect";
        case neoai::Role::Civilian: return "civilian";
        case neoai::Role::Swat: return "swat";
        default: return "player";
    }
}

// Our own line along a direction from the shot's origin: what it strikes first, and how far.
std::string TraceAlong(const Record& r, const neoai::Vec3& direction, float* cm) {
    SDK::UWorld* world = game::World();
    if (!world || !game::IsAlive(r.shooter)) return {};
    const neoai::Vec3 end{r.origin.x + direction.x * 20000, r.origin.y + direction.y * 20000,
                          r.origin.z + direction.z * 20000};
    SDK::FHitResult hit{};
    auto* shooter = const_cast<SDK::AActor*>(r.shooter);
    auto* weapon = static_cast<SDK::AActor*>(const_cast<SDK::UObject*>(r.weapon));
    if (!game::LineHit(world, r.origin, end, shooter, weapon, hit)) return "none";
    SDK::UPrimitiveComponent* component = hit.Component.Get();
    SDK::AActor* actor = game::IsAlive(component) ? component->GetOwner() : nullptr;
    if (cm) *cm = game::Distance(r.origin, game::ToCore(hit.ImpactPoint));
    if (actor == r.target) return "target:" + hit.BoneName.ToString();
    return game::IsA(actor, SDK::AReadyOrNotCharacter::StaticClass()) ? "character" : "world";
}

void Write(const Record& r) {
    std::string line = r.json;
    Append(line, ",\"hit\":%d,\"impacts\":%d,\"hurt\":%d,\"blocked\":%d,\"bone\":\"%s\",\"others\":\"%s\"", r.hit,
           r.impacts, r.hurt, r.blocked, r.bone.c_str(), r.others.c_str());
    Append(line, ",\"actual\":[%.3f,%.3f],\"startoff\":%.1f,\"impactcm\":%.0f,\"echo\":%.3f,\"sentoff\":%.3f",
           r.actualYaw, r.actualPitch, r.startOff, r.impactCm, r.echo, r.sentOff);
    Append(line, ",\"trace\":\"%s\",\"tracecm\":%.0f,\"real\":\"%s\"}", r.trace.c_str(), r.traceCm, r.real.c_str());
    Log("shot-record %s", line.c_str());
}

Record* Flying(const SDK::UObject* weapon) {
    for (auto r = g_flying.rbegin(); r != g_flying.rend(); ++r) {
        if (r->weapon == weapon) return &*r;
    }
    return nullptr;
}

}  // namespace

void Planned(const Aimed& a, double now) {
    if (!a.shooter || !a.target || !a.weapon || !a.state || !a.view) return;
    const neoai::ShooterState& s = *a.state;
    const neoai::TargetView& v = *a.view;

    Record r;
    r.weapon = a.weapon;
    r.shooter = a.shooter->actor;
    r.target = a.target->actor;
    r.shooterIndex = a.shooter->index;
    r.targetIndex = a.target->index;
    r.shooterRole = a.shooter->role;
    r.targetRole = a.target->role;
    r.origin = a.origin;
    r.direction = a.direction;
    r.chest = a.chest;
    r.aimedAt = now;

    const float pred = neoai::RoundHitChance(s, v, a.round);
    const float yawOff = Wrapped(Yaw(a.direction) - Yaw(Minus(a.chest, a.origin)));
    const float pitchOff = Pitch(a.direction) - Pitch(Minus(a.chest, a.origin));
    const int ray = neoai::SilhouetteHit(v, {yawOff, pitchOff});

    std::string& j = r.json;
    Append(j, "{\"n\":%llu,\"t\":%.3f,\"sh\":%d,\"shrole\":\"%s\",\"tg\":%d,\"tgrole\":\"%s\"", ++g_sequence, now,
           r.shooterIndex, RoleName(r.shooterRole), r.targetIndex, RoleName(r.targetRole));
    Append(j, ",\"w\":\"%s\",\"class\":%d,\"pellets\":%d,\"mode\":%d,\"round\":%d,\"planned\":%d,\"string\":\"%llx\"",
           game::ClassName(a.weapon).c_str(), static_cast<int>(a.weapon->ItemClass), s.weapon.pelletsPerShot,
           static_cast<int>(a.mode), a.round, a.planned, static_cast<unsigned long long>(a.seed));
    Append(j, ",\"dist\":%.1f,\"speed\":%.1f,\"crouch\":%d,\"lean\":%d,\"stress\":%.3f,\"health\":%.3f", v.distance,
           s.speed, s.stance == neoai::Stance::Crouched, static_cast<int>(s.lean), s.stress, s.health);
    Append(j, ",\"supp\":%.3f,\"imp\":%.3f,\"ads\":%d,\"skill\":%d,\"ontarget\":%.2f,\"acquire\":%.1f", s.suppression,
           s.impairment, s.aimingDownSights, static_cast<int>(s.skill), s.secondsOnTarget, s.acquireDegrees);
    Append(j, ",\"turn\":%.1f,\"wall\":%.0f,\"recent\":%d,\"since\":%.3f", s.turnRate, s.clearanceCm, s.recentShots,
           s.secondsSinceShot);
    Append(j, ",\"across\":%.1f,\"tcrouch\":%d,\"facing\":%.1f,\"visible\":%.3f", v.speedAcross,
           v.stance == neoai::Stance::Crouched, v.facingDegrees, neoai::VisibleShare(v));
    j += ",\"parts\":[";
    for (int i = 0; i < neoai::kBodyParts; ++i) {
        const neoai::PartView& p = v.body.parts[static_cast<std::size_t>(i)];
        Append(j, "%s[%.2f,%.1f,%.1f]", i ? "," : "", p.visible, p.right, p.up);
    }
    j += "]";
    Append(j, ",\"pred\":%.4f,\"perceived\":%.4f,\"point\":[%.3f,%.3f],\"sent\":[%.3f,%.3f],\"part\":%d,\"ray\":%d",
           pred, a.perceived, a.aim.yawDegrees, a.aim.pitchDegrees, yawOff, pitchOff, a.aim.part, ray);
    Append(j, ",\"sigma\":%.3f,\"gamesigma\":%.3f,\"reach\":%.0f,\"god\":%d", neoai::AimErrorDegrees(s, v),
           neoai::GameSpreadDegrees(s), s.weapon.handling.reachCm, static_cast<int>(a.target->actor->bGodMode));
    Append(j, ",\"origin\":[%.1f,%.1f,%.1f],\"chest\":[%.1f,%.1f,%.1f]", r.origin.x, r.origin.y, r.origin.z,
           r.chest.x, r.chest.y, r.chest.z);
    g_aimed[a.weapon] = std::move(r);
}

void Fired(SDK::ABaseMagazineWeapon* weapon, const void* params, double now) {
    // Whatever the weapon reports from here on belongs to this round, recorded or not: the
    // earlier round's outcome is complete.
    for (auto it = g_flying.begin(); it != g_flying.end();) {
        if (it->weapon == weapon) {
            Write(*it);
            it = g_flying.erase(it);
        } else {
            ++it;
        }
    }
    const auto entry = g_aimed.find(weapon);
    if (entry == g_aimed.end()) return;
    const auto* shot = static_cast<const SDK::Params::BaseMagazineWeapon_Server_OnFire*>(params);
    const float pitch = static_cast<float>(shot->Direction.Pitch) / kDegrees;
    const float yaw = static_cast<float>(shot->Direction.Yaw) / kDegrees;
    const neoai::Vec3 sent{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};

    Record r = std::move(entry->second);
    g_aimed.erase(entry);
    if (now - r.aimedAt > 0.2 || now < r.aimedAt) return;  // a plan the game held back, now stale
    if (!game::IsAlive(r.shooter) || !game::IsAlive(r.target)) return;
    r.sentOff = game::AngleDegrees(sent, r.direction);
    r.firedAt = now;
    r.trace = TraceAlong(r, r.direction, &r.traceCm);
    g_flying.push_back(std::move(r));
}

void Damage(Roster& roster, const SDK::UObject* object, const void* params) {
    if (!params) return;
    const auto* damage = static_cast<const SDK::Params::BaseItem_Server_ApplyPointDamage*>(params);
    Record* r = Flying(object);
    if (!r && game::IsA(object, SDK::AReadyOrNotCharacter::StaticClass())) {
        r = Flying(damage->DamageCauser);
        if (!r) {
            auto* character = static_cast<SDK::AReadyOrNotCharacter*>(const_cast<SDK::UObject*>(object));
            r = Flying(character->GetEquippedWeapon());
        }
    }
    if (!r) return;

    const SDK::AActor* victim = damage->DamagedActor;
    if (victim != r->target) {
        const Agent* other = roster.Find(victim);
        std::string what = other ? RoleName(other->role) : game::ClassName(victim);
        if (r->others.find(what) == std::string::npos) r->others += (r->others.empty() ? "" : " ") + what;
        return;
    }
    ++r->impacts;
    if (r->hit) return;  // further pellets add nothing to whether it hit
    r->hit = true;
    const SDK::FHitResult& info = damage->HitInfo;
    r->bone = info.BoneName.ToString();
    const neoai::Vec3 start = game::ToCore(info.TraceStart), impact = game::ToCore(info.ImpactPoint);
    r->startOff = game::Distance(start, r->origin);
    r->impactCm = game::Distance(r->origin, impact);
    const neoai::Vec3 line = Minus(impact, r->origin);
    r->actualYaw = Wrapped(Yaw(line) - Yaw(r->direction));
    r->actualPitch = Pitch(line) - Pitch(r->direction);
}

void Hurt(const Agent& victim, const void* params, bool blocked) {
    if (!params) return;
    // Both events' parameters name the instigator at the same place.
    const auto* damage = static_cast<const SDK::Params::ReadyOrNotCharacter_Multicast_TakeDamage*>(params);
    const SDK::AActor* instigator = damage->InstigatorCharacter;
    for (Record& r : g_flying) {
        if (r.shooter != instigator || r.target != victim.actor) continue;
        (blocked ? r.blocked : r.hurt) = true;
    }
}

void Hitscan(const SDK::UObject* weapon, const void* params) {
    Record* r = Flying(weapon);
    if (!r || !params) return;
    const auto* shot = static_cast<const SDK::Params::BaseMagazineWeapon_Multicast_PerformHitscan*>(params);
    const neoai::Vec3 out = game::ToCore(shot->HitscanShot.Direction);
    const float length = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
    if (!(length > 0.01f)) return;
    if (r->echo < 0) r->echo = game::AngleDegrees(out, r->direction);
    const std::string struck = TraceAlong(*r, {out.x / length, out.y / length, out.z / length}, nullptr);
    if (r->real.empty() || struck.compare(0, 7, "target:") == 0) r->real = struck;
}

void Flush(double now) {
    for (auto it = g_flying.begin(); it != g_flying.end();) {
        if (now - it->firedAt >= kOutcomeSeconds || now < it->firedAt) {
            Write(*it);
            it = g_flying.erase(it);
        } else {
            ++it;
        }
    }
}

void Reset() {
    g_aimed.clear();
    g_flying.clear();
}

}  // namespace mod::shotlog
