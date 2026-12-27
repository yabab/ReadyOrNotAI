#include "melee.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <unordered_map>

#include <neoai/core.h>
#include <neoai/tuning.h>

#include "config.h"
#include "game.h"
#include "log.h"
#include <neoai/names.h>

namespace mod::melee {
namespace {

constexpr float kDegrees = 57.29578f;
constexpr double kNoSweepSeconds = 3.0;  // a swing that never reached its notify
constexpr float kStoreyCm = 85.0f;       // a target this far up or down is out of the sweep's level
constexpr float kTouchingCm = 40.0f;     // what the sweep meets this close to the target is beside it
constexpr float kBodyOffCm = 100.0f;     // hips further than this from the character: not its hips
constexpr float kOutOfRangeCm = 600.0f;  // no swing gets near anything this far off

struct Swing {
    neoai::MeleeAttacker attacking;  // as judged, for the model's geometry
    neoai::MeleeTarget judged;
    int attackerIndex = -1, targetIndex = -1;
    const SDK::AReadyOrNotCharacter* attacker = nullptr;
    const SDK::AReadyOrNotCharacter* target = nullptr;
    std::string json;  // the conditions at the start, ready made
    std::string outcome;
    std::string trace;    // the windup, tick by tick
    std::string montage;  // the swing playing
    std::string cutBy;    // what was playing instead, when it ended before its notify
    double at = 0, sweptAt = -1;
    double cutAt = -1;
    neoai::Vec3 from, to;  // where both stood at the start
    float yaw = 0;         // the attacker's facing then
    bool started = false;
    bool onMelee = false;  // the game told the target it was struck
};

std::unordered_map<const SDK::UObject*, Swing> g_swings;  // by attacker
std::string g_tag;
bool g_forced = false;
unsigned long long g_sequence = 0;

void Append(std::string& out, const char* format, ...) {
    char buffer[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    out += buffer;
}

float GetBallCm() { return neoai::GetTuning().melee.ballCm; }

float Wrapped(float degrees) { return std::fmod(degrees + 540.0f, 360.0f) - 180.0f; }
float Yaw(const neoai::Vec3& v) { return std::atan2(v.y, v.x) * kDegrees; }
neoai::Vec3 Minus(const neoai::Vec3& a, const neoai::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

// `v` in a frame turned to `yaw`: cm ahead and to the right.
void Frame(const neoai::Vec3& v, float yaw, float& ahead, float& right) {
    const float c = std::cos(yaw / kDegrees), s = std::sin(yaw / kDegrees);
    ahead = v.x * c + v.y * s;
    right = -v.x * s + v.y * c;
}

const char* RoleName(neoai::Role role) {
    switch (role) {
        case neoai::Role::Suspect: return "suspect";
        case neoai::Role::Civilian: return "civilian";
        case neoai::Role::Swat: return "swat";
        default: return "player";
    }
}

// Which of the game's swings what is held gets: a knife has its own, a pistol and a long
// gun each their own lunge, and empty hands a third.
neoai::SwingKind Kind(const SDK::AReadyOrNotCharacter* actor) {
    const SDK::ABaseItem* item = actor->GetEquippedItem();
    if (!game::IsAlive(item)) return neoai::SwingKind::Bare;
    if (game::IsA(item, SDK::AMeleeWeapon::StaticClass())) return neoai::SwingKind::Knife;
    return item->ItemClass == SDK::EItemClass::IC_Pistol ? neoai::SwingKind::Pistol : neoai::SwingKind::Rifle;
}

const char* KindName(neoai::SwingKind kind) {
    switch (kind) {
        case neoai::SwingKind::Knife: return "knife";
        case neoai::SwingKind::Pistol: return "pistol";
        case neoai::SwingKind::Rifle: return "rifle";
        default: return "bare";
    }
}

// Only suspects and civilians swing by these rules; a bomb vest's "melee" sets it off.
bool Gated(const Agent& attacker) {
    if (attacker.role != neoai::Role::Suspect && attacker.role != neoai::Role::Civilian) return false;
    return !static_cast<SDK::ACyberneticCharacter*>(attacker.actor)->IsWearingExplosiveVest();
}

// Degrees the attacker's eyes (its control rotation) are off `facing`.
float Eyes(const SDK::AReadyOrNotCharacter* actor, float facing) {
    const SDK::AController* mind = actor->Controller;
    if (!game::IsAlive(mind)) return 0;
    return Wrapped(static_cast<float>(mind->GetControlRotation().Yaw) - facing);
}

bool Watching(const SDK::AReadyOrNotCharacter* actor, const SDK::AActor* target) {
    SDK::AController* mind = actor->Controller;
    return game::IsAlive(mind) && game::IsA(mind, SDK::AAIController::StaticClass()) &&
           static_cast<SDK::AAIController*>(mind)->GetFocusActor() == target;
}

// How fast this character's body comes round after its eyes; the game takes zero or less as
// at once. (It has a second, quicker rate for walking, which a swing never showed.)
float TurnRate(const SDK::AReadyOrNotCharacter* actor) {
    const float rate = static_cast<const SDK::ACyberneticCharacter*>(actor)->ActorRotationInterpStandingSpeed;
    return rate > 0 ? rate : 1000.0f;
}

std::string Montage(SDK::AReadyOrNotCharacter* actor, float* rate) {
    auto* mesh = actor->Mesh;
    if (!game::IsAlive(mesh)) return {};
    SDK::UAnimInstance* anim = mesh->GetAnimInstance();
    if (!game::IsAlive(anim)) return {};
    SDK::UAnimMontage* montage = anim->GetCurrentActiveMontage();
    if (!game::IsAlive(montage)) return {};
    if (rate) *rate = anim->Montage_GetPlayRate(montage);
    return game::Name(montage);
}

bool IsSwing(const std::string& montage) {
    return neoai::names::Has(montage, "melee") || neoai::names::Has(montage, "knife");
}

struct Judged {
    neoai::MeleeAttacker attacker;
    neoai::MeleeTarget target;
    float chance = 0, perceived = 0, minimum = 0;
};

// Something other than the target between the two: the sweep would end there.
bool Blocked(SDK::UWorld* world, const Agent& attacker, const Agent& target, const neoai::Vec3& from,
             const neoai::Vec3& to, float distance) {
    if (std::fabs(to.z - from.z) > kStoreyCm) return true;  // the sweep is level, at the waist
    SDK::FHitResult hit{};
    if (!game::SphereHit(world, from, to, GetBallCm(), attacker.actor, nullptr, hit)) return false;
    SDK::UPrimitiveComponent* component = hit.Component.Get();
    SDK::AActor* owner = game::IsAlive(component) ? component->GetOwner() : nullptr;
    return owner != target.actor && hit.Distance < distance - kTouchingCm;
}

// Where the middle of a body is. The sweep meets bodies, and the player's stands behind
// the point the game gives as the player's place.
neoai::Vec3 Middle(const SDK::AReadyOrNotCharacter* actor) {
    static const SDK::FName hips = game::MakeName(L"pelvis");
    const neoai::Vec3 at = game::Location(actor);
    auto* mesh = actor->Mesh;
    if (!game::IsAlive(mesh)) return at;
    const neoai::Vec3 bone = game::ToCore(mesh->GetSocketLocation(hips));
    if (std::hypot(bone.x - at.x, bone.y - at.y) > kBodyOffCm) return at;  // no such bone
    return {bone.x, bone.y, at.z};
}

Judged Judge(SDK::UWorld* world, const Agent& attacker, const Agent& target) {
    Judged j;
    const neoai::Vec3 from = game::Location(attacker.actor), to = Middle(target.actor);
    const float facing = Yaw(game::Forward(attacker.actor));
    const neoai::Vec3 line = Minus(to, from);
    const float toward = Yaw(line);

    j.attacker.kind = Kind(attacker.actor);
    Frame(game::Velocity(attacker.actor), facing, j.attacker.speedAhead, j.attacker.speedRight);
    j.attacker.turnRate = TurnRate(attacker.actor);
    j.attacker.skill = attacker.skill;
    j.attacker.stress = attacker.stress;
    j.attacker.health = attacker.health;
    j.attacker.impairment = attacker.Impairment();

    j.target.distance = std::hypot(line.x, line.y);
    const neoai::Vec3 place = game::Location(target.actor);  // what the capsules collide around
    Frame(Minus(to, place), toward, j.target.beyond, j.target.beside);
    j.target.bearing = Wrapped(toward - facing);
    Frame(game::Velocity(target.actor), toward, j.target.speedAway, j.target.speedAcross);
    j.target.blocked = Blocked(world, attacker, target, from, to, j.target.distance);

    j.chance = neoai::TrueMeleeHitChance(j.attacker, j.target);
    j.perceived =
        neoai::PerceivedMeleeHitChance(j.chance, j.attacker, neoai::MixSeed(attacker.id, target.id));
    j.minimum = neoai::MinMeleeChance(j.attacker);
    return j;
}

// For the readout.
void Show(Agent& attacker, const Judged& j, double now) {
    attacker.swingChance = j.chance;
    attacker.swingPerceived = j.perceived;
    attacker.swingAt = now;
}

void Trace(Swing& s, double now) {
    if (!game::IsAlive(s.target, s.targetIndex) || s.trace.size() > 3000) return;
    auto* actor = const_cast<SDK::AReadyOrNotCharacter*>(s.attacker);
    const neoai::Vec3 from = game::Location(actor), velocity = game::Velocity(actor);
    Append(s.trace, "%s[%.3f,%.1f,%.1f,%.1f,%.1f,%.0f]", s.trace.empty() ? "" : ",", now - s.at,
           Wrapped(Yaw(game::Forward(actor)) - s.yaw), Eyes(actor, s.yaw),
           Wrapped(Yaw(Minus(game::Location(s.target), from)) - s.yaw),
           Wrapped(Yaw(Minus(Middle(s.target), from)) - s.yaw), std::hypot(velocity.x, velocity.y));
}

void Write(Swing& s) {
    Log("melee-record %s%s,\"onmelee\":%d}", s.json.c_str(), s.outcome.c_str(), s.onMelee);
}

}  // namespace

bool Wanted(SDK::UWorld* world, Agent& attacker, const Agent& target, double now, bool change) {
    if (!change || !Cfg().melee || !Gated(attacker)) return true;
    // Choosing again while the swing plays must not cut it short.
    if (IsSwing(Montage(attacker.actor, nullptr))) return true;
    // The game weighs melee at any range and often: spare the traces where there is no doubt.
    if (game::Distance(attacker.location, target.location) > kOutOfRangeCm) return false;
    const Judged j = Judge(world, attacker, target);
    Show(attacker, j, now);
    const bool wanted = j.perceived >= j.minimum;
    if (!wanted) {
        attacker.Decide(now, "WAIT: swing would miss");
        if ((Cfg().trace || Cfg().shotLog) && now - attacker.swingLoggedAt > 1.0) {
            attacker.swingLoggedAt = now;
            Log("Swing of %d not chosen: %.0f cm, chance %.2f, believed %.2f, wants %.2f", attacker.index,
                j.target.distance, j.chance, j.perceived, j.minimum);
        }
    }
    return wanted;
}

bool HoldSwing(SDK::UWorld* world, Agent& attacker, const Agent& target, double now, bool change) {
    const bool forced = g_forced;
    g_forced = false;
    const std::string tag = std::move(g_tag);
    g_tag.clear();
    if (!Gated(attacker)) return false;
    // The game asks again every tick while its action lasts; with a swing already playing
    // its function does nothing, so there is nothing to decide or to record.
    if (IsSwing(Montage(attacker.actor, nullptr))) return false;
    const bool on = change && Cfg().melee;
    if (!on && !Cfg().shotLog) return false;

    const Judged j = Judge(world, attacker, target);
    if (on) Show(attacker, j, now);
    const bool hold = on && !forced && j.perceived < j.minimum;
    bool repeat = false;  // the game asking again for a swing already turned down
    if (hold) {
        attacker.Decide(now, "HOLD: swing would miss");
        repeat = tag.empty() && now - attacker.swingHeldAt < 1.0;
        attacker.swingHeldAt = now;
        if (!repeat) ++attacker.swingsHeld;
    }
    if (!hold) attacker.swingAskedAt = now;
    if (!Cfg().shotLog || repeat) return hold;

    if (const auto open = g_swings.find(attacker.actor); open != g_swings.end()) {
        Write(open->second);
        g_swings.erase(open);
    }

    Swing s;
    s.attacker = attacker.actor;
    s.target = target.actor;
    s.attackerIndex = attacker.index;
    s.targetIndex = target.index;
    s.at = now;
    s.from = game::Location(attacker.actor);
    s.to = game::Location(target.actor);
    s.yaw = Yaw(game::Forward(attacker.actor));
    s.attacking = j.attacker;
    s.judged = j.target;

    const SDK::ABaseItem* held = attacker.actor->GetEquippedItem();
    std::string& out = s.json;
    Append(out, "{\"n\":%llu,\"tag\":\"%s\",\"t\":%.3f,\"sh\":%d,\"shrole\":\"%s\",\"tg\":%d,\"tgrole\":\"%s\"",
           ++g_sequence, tag.c_str(), now, s.attackerIndex, RoleName(attacker.role), s.targetIndex,
           RoleName(target.role));
    Append(out, ",\"w\":\"%s\",\"held\":\"%s\"", KindName(j.attacker.kind),
           game::IsAlive(held) ? game::ClassName(held).c_str() : "-");
    // Whether the game itself would allow a swing (not stunned, not holding its weapon low).
    Append(out, ",\"can\":%d,\"yield\":%d", static_cast<int>(attacker.actor->CanMelee()), attacker.compliant);
    Append(out, ",\"forced\":%d,\"dist\":%.1f,\"dz\":%.1f,\"bearing\":%.1f,\"facing\":%.1f", forced,
           j.target.distance, s.to.z - s.from.z, j.target.bearing,
           game::BearingDegrees(game::Forward(target.actor), s.to, s.from));
    Append(out, ",\"aahead\":%.0f,\"aright\":%.0f,\"taway\":%.0f,\"tacross\":%.0f", j.attacker.speedAhead,
           j.attacker.speedRight, j.target.speedAway, j.target.speedAcross);
    Append(out, ",\"acrouch\":%d,\"tcrouch\":%d,\"stress\":%.3f,\"health\":%.3f,\"imp\":%.3f,\"skill\":%d",
           game::Crouched(attacker.actor), game::Crouched(target.actor), j.attacker.stress,
           j.attacker.health, j.attacker.impairment, static_cast<int>(j.attacker.skill));
    Append(out, ",\"beyond\":%.1f,\"beside\":%.1f", j.target.beyond, j.target.beside);
    Append(out, ",\"cyaw\":%.1f,\"focus\":%d,\"rs\":%.2f", Eyes(attacker.actor, s.yaw),
           Watching(attacker.actor, target.actor), j.attacker.turnRate);
    Append(out, ",\"blocked\":%d,\"pred\":%.4f,\"perceived\":%.4f,\"min\":%.4f,\"gated\":%d", j.target.blocked,
           j.chance, j.perceived, j.minimum, hold);
    // The odds for each of the two animations: the game picks one, and only then.
    Append(out, ",\"pa\":%.4f,\"pb\":%.4f", neoai::MeleeVariantChance(j.attacker, j.target, 0),
           neoai::MeleeVariantChance(j.attacker, j.target, 1));
    if (hold) {  // nothing will follow
        Log("melee-record %s}", out.c_str());
        return true;
    }
    g_swings[attacker.actor] = std::move(s);
    return false;
}

void Started(Agent& attacker, double now) {
    // Only for a swing just decided on, not for the game asking again while one plays.
    if (attacker.swingAskedAt != now) return;
    attacker.swingAskedAt = -100;
    float rate = 0;
    const std::string montage = Montage(attacker.actor, &rate);
    const bool swinging = IsSwing(montage);  // not: stunned, facing away, the game's own check
    if (swinging) ++attacker.swings;

    const auto entry = g_swings.find(attacker.actor);
    if (entry == g_swings.end() || entry->second.sweptAt >= 0 || entry->second.started) return;
    Swing& s = entry->second;
    if (!swinging) {
        Append(s.outcome, ",\"started\":0,\"montage\":\"%s\"", montage.c_str());
        Write(s);
        g_swings.erase(entry);
        return;
    }
    s.started = true;
    s.at = now;
    s.montage = montage;
    // The animations are named a/b or 1/2, in the order the tuning lists them.
    const bool second = montage.find("_b_") != std::string::npos || montage.find("_2_") != std::string::npos;
    const neoai::SwingPoint model = neoai::PredictSwing(s.attacking, s.judged, second);
    Append(s.json, ",\"started\":1,\"montage\":\"%s\",\"rate\":%.3f", montage.c_str(), rate);
    Append(s.json, ",\"mt\":%.3f,\"mahead\":%.1f,\"mside\":%.1f", model.seconds, model.ahead, model.side);
}

void Swept(Roster& roster, const SDK::UObject* object, double now) {
    const auto entry = g_swings.find(object);
    if (entry == g_swings.end() || entry->second.sweptAt >= 0) return;
    Swing& s = entry->second;
    Agent* attacker = roster.Find(object);
    if (!attacker || !game::IsAlive(s.target, s.targetIndex)) return;
    s.sweptAt = now;

    auto* actor = static_cast<SDK::ACyberneticCharacter*>(attacker->actor);
    const neoai::Vec3 from = game::Location(actor), to = game::Location(s.target);
    const neoai::Vec3 forward = game::Forward(actor);
    const float yaw = Yaw(forward);
    float adv, adr, taway, tacross;
    Frame(Minus(from, s.from), s.yaw, adv, adr);
    Frame(Minus(to, s.to), Yaw(Minus(s.to, s.from)), taway, tacross);
    const neoai::Vec3 line = Minus(to, from);
    const float length = std::max(game::Distance(from, to), 1.0f);
    const float dot = (forward.x * line.x + forward.y * line.y + forward.z * line.z) / length;

    const SDK::AReadyOrNotCharacter* struck = actor->RecentMeleeVictim;
    const char* what = !struck ? "none" : struck == s.target ? "target" : "other";
    // What the sweep meets: the game's own shape, from where the attacker is now.
    std::string blocker = "clear";
    float blockedCm = -1;
    {
        const neoai::Vec3 end{from.x + forward.x * 150, from.y + forward.y * 150, from.z + forward.z * 150};
        SDK::FHitResult hit{};
        if (game::SphereHit(game::World(), from, end, 10.0f, actor, nullptr, hit)) {
            SDK::UPrimitiveComponent* component = hit.Component.Get();
            SDK::AActor* owner = game::IsAlive(component) ? component->GetOwner() : nullptr;
            blocker = owner == s.target ? "target:" + hit.BoneName.ToString()
                                        : game::ClassName(owner) + "/" + game::Name(component);
            blockedCm = hit.Distance;
        }
    }

    const neoai::Vec3 middle = Middle(s.target);
    float ahead, side;
    Frame(Minus(middle, from), yaw, ahead, side);

    std::string& o = s.outcome;
    Append(o, ",\"dt\":%.3f,\"adv\":%.1f,\"adr\":%.1f,\"turn\":%.1f", now - s.at, adv, adr, Wrapped(yaw - s.yaw));
    Append(o, ",\"tmaway\":%.1f,\"tmacross\":%.1f,\"dist2\":%.1f,\"bearing2\":%.1f,\"dot\":%.3f", taway, tacross,
           std::hypot(line.x, line.y), Wrapped(Yaw(line) - yaw), dot);
    Append(o, ",\"ahead\":%.1f,\"side\":%.1f", ahead, side);
    Append(o, ",\"cturn\":%.1f,\"focus2\":%d", Eyes(actor, s.yaw), Watching(actor, s.target));
    // Tick by tick: seconds; how far the body and the eyes have come round and where the
    // target's place and the middle of its body are (degrees off the facing at the start);
    // the attacker's speed.
    if (!s.trace.empty()) o += ",\"trace\":[" + s.trace + "]";
    Append(o, ",\"struck\":\"%s\",\"hit\":%d,\"sweep\":\"%s\",\"sweepcm\":%.0f", what,
           struck == s.target && dot > -0.1f, blocker.c_str(), blockedCm);
}

void Meleed(const SDK::UObject* victim, const void* params) {
    if (!params) return;
    // OnMelee(Attacker, Hit)
    const SDK::AReadyOrNotCharacter* attacker = *static_cast<SDK::AReadyOrNotCharacter* const*>(params);
    const auto entry = g_swings.find(attacker);
    if (entry != g_swings.end() && entry->second.target == victim) entry->second.onMelee = true;
}

void Flush(double now) {
    for (auto it = g_swings.begin(); it != g_swings.end();) {
        Swing& s = it->second;
        if (s.started && s.sweptAt < 0 && s.cutAt < 0 && game::IsAlive(s.attacker, s.attackerIndex)) {
            Trace(s, now);
            const std::string playing = Montage(const_cast<SDK::AReadyOrNotCharacter*>(s.attacker), nullptr);
            if (playing != s.montage) {
                s.cutAt = now - s.at;
                s.cutBy = playing;
            }
        }
        const bool swept = s.sweptAt >= 0 && (now - s.sweptAt >= 0.05 || now < s.sweptAt);
        const bool lost = s.sweptAt < 0 && (now - s.at >= kNoSweepSeconds || now < s.at);
        if (!swept && !lost) {
            ++it;
            continue;
        }
        if (lost) {
            s.outcome = ",\"nosweep\":1";
            if (s.cutAt >= 0) Append(s.outcome, ",\"cut\":%.3f,\"by\":\"%s\"", s.cutAt, s.cutBy.c_str());
        }
        Write(s);
        it = g_swings.erase(it);
    }
}

void Reset() {
    g_swings.clear();
    g_tag.clear();
    g_forced = false;
}

void Stage(const std::string& tag, bool force) {
    g_tag = tag;
    g_forced = force;
}

}  // namespace mod::melee
