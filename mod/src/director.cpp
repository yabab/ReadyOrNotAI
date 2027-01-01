#include "director.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <tuple>

#include <neoai/orders.h>

#include "activities.h"
#include "agents.h"
#include "aimless.h"
#include "ambush.h"
#include "ammotypes.h"
#include "breachthrow.h"
#include "charge.h"
#include "civilian.h"
#include "config.h"
#include "doorforce.h"
#include "doorpull.h"
#include "traps.h"
#include "doors.h"
#include "cover.h"
#include "duel.h"
#include "fire.h"
#include "game.h"
#include "hiding.h"
#include "hunt.h"
#include "kit.h"
#include "lean.h"
#include "lights.h"
#include "placement.h"
#include "resolve.h"
#include "routes.h"
#include "search.h"
#include "log.h"
#include "lowready.h"
#include "melee.h"
#include "mind.h"
#include "mission.h"
#include "movement.h"
#include "music.h"
#include "natives.h"
#include "officers.h"
#include "orders.h"
#include "overlay.h"
#include "parity.h"
#include "parts.h"
#include "perf.h"
#include "rooms.h"
#include "senses.h"
#include "shotlog.h"
#include "stage.h"
#include "vip.h"
#include "tactics.h"
#include "targeting.h"
#include "unseen.h"
#include "weapons.h"
#include "wounds.h"
#include <neoai/names.h>

namespace mod::director {
namespace {

constexpr float kShoutRange = 1500.0f;
constexpr float kShoutSurpriseRange = 1200.0f;
constexpr float kGrenadeHearRange = 5000.0f;
constexpr float kBreachRange = 2000.0f;
constexpr float kAllyDownRange = 2000.0f;
constexpr float kHeardFalling = 500.0f;
constexpr double kOneHitSeconds = 0.5;
constexpr double kEnduresSeconds = 1.5;  // of one spray that a drugged one can shrug off
constexpr float kArmsReach = 200.0f;
constexpr float kAtTheDoor = 300.0f;  // whoever is breaking one in is this near it
// One bang is one fright, and one cry one scream, however many times the game reports it.
constexpr double kOneBangSeconds = 2.0;
constexpr double kOneScreamSeconds = 4.0;
constexpr float kDoorHeight = 90.0f;  // a door's noise comes from its floor; a body is this much up
constexpr float kAboveMiddle = 30.0f;  // what people do is heard from the chest: this puts it at the head
constexpr double kSenseEverySeconds = 0.2;
constexpr double kLookAroundSeconds = 1.0;
constexpr double kThinkEverySeconds = 0.1;
constexpr int kLookTraces = 28;  // the most one character's look around is likely to cost

Roster g_roster;
const SDK::UWorld* g_world = nullptr;
bool g_live = false;    // in a level we may change
bool g_change = true;   // master switch (Insert)
bool g_overlay = true;  // Home
bool g_acting = false;  // the senses are steering the stock AI
int g_breaches = 0, g_screams = 0, g_noises = 0;
// How the noise the stock AI is being told of was heard, for Heard, which is told of it next.
struct Judged {
    const SDK::UObject* controller = nullptr;
    double at = -1;
    neoai::SoundKind kind = neoai::SoundKind::Bang;
    neoai::Vec3 where;
    neoai::Heard heard;
} g_judged;
bool g_started = false;
double g_lastThink = -1;
double g_nextSurvey = 0, g_nextSummary = 0;
ULONGLONG g_nextPoll = 0;
size_t g_announced = 0;
int g_shotsAllowed = 0, g_shotsHeld = 0;

void Keys() {
    static bool overlayDown = false, masterDown = false;
    if (KeyPressed(Cfg().overlayKey, overlayDown)) {
        g_overlay = !g_overlay;
        if (!g_overlay) overlay::Hide();
        Log("Overlay %s", g_overlay ? "on" : "off");
    }
    if (KeyPressed(Cfg().masterKey, masterDown)) {
        g_change = !g_change;
        Log("Behaviour changes %s", g_change ? "ON" : "OFF");
    }
}

std::string Status() {
    int suspects = 0, civilians = 0, swat = 0;
    for (const Agent* agent : g_roster.All()) {
        if (!agent->ai || agent->down) continue;
        if (agent->role == neoai::Role::Suspect) ++suspects;
        else if (agent->role == neoai::Role::Civilian) ++civilians;
        else ++swat;
    }
    const Config& cfg = Cfg();
    char text[640];
    snprintf(text, sizeof text,
             "NeoAI %s  (%s on/off, %s hide)\nsuspects %d  civilians %d  SWAT %d\n"
             "AI shots %d, held back %d, NeoAI surrenders %d\n"
             "stress:%s hiding:%s discipline:%s aim:%s bursts:%s lean:%s placement:%s senses:%s melee:%s orders:%s\n"
             "movement:%s yield:%s crouch:%s dodge:%s civilians:%s company:%s defiance:%s%s doors:%s",
             g_change ? "ON" : "OFF (stock AI)", neoai::orders::KeyName(cfg.masterKey).c_str(),
             neoai::orders::KeyName(cfg.overlayKey).c_str(), suspects, civilians, swat, g_shotsAllowed, g_shotsHeld,
             mind::Surrenders(), cfg.stress ? "on" : "off", !hiding::Hooked() ? "UNAVAILABLE" : !parts::On(parts::Part::Hiding) ? "OFF (fault)" : cfg.hiding ? "on" : "off",
             !TriggerHooked() ? "UNAVAILABLE" : cfg.fireDiscipline ? "on" : "off",
             !TriggerHooked() ? "UNAVAILABLE" : cfg.aimModel ? "on" : "off",
             !CanString() ? "UNAVAILABLE" : cfg.fireModes ? "on" : "off", cfg.lean ? "on" : "off",
             cfg.lean && cfg.placement ? "on" : "off",
             !SensesHooked() ? "UNAVAILABLE" : cfg.senses ? "on" : "off",
             !MeleeHooked() ? "UNAVAILABLE" : cfg.melee ? "on" : "off",
             !orders::Hooked() ? "UNAVAILABLE" : orders::Failed() ? "OFF (fault)" : cfg.orders ? "on" : "off",
             !movement::SpeedsAvailable() ? "UNAVAILABLE" : cfg.movement ? "on" : "off", cfg.yield ? "on" : "off",
             cfg.crouchUnderFire ? "on" : "off",
             !parts::On(parts::Part::Dodging) ? "OFF (fault)" : cfg.dodge ? "on" : "off",
             !cfg.senses ? "off (needs senses)" : cfg.civilians ? "on" : "off",
             cfg.company ? "on" : "off",
             !parts::On(parts::Part::Defiance) ? "OFF (fault)" : !cfg.defiance ? "off" : "on ",
             parts::On(parts::Part::Defiance) && cfg.defiance ? resolve::LevelName() : "",
             !DoorsHooked() ? "UNAVAILABLE" : !parts::On(parts::Part::Doors) ? "OFF (fault)" : cfg.doorPull ? "on" : "off");
    return text;
}

void EnterWorld(const SDK::UWorld* world) {
    g_world = world;
    g_live = false;
    g_roster.Clear();
    mind::Reset();
    kit::Reset();
    ammotypes::Reset();
    doorpull::Reset();
    doorforce::Reset();
    traps::Reset();
    weapons::Clear();
    lowready::Clear();
    lean::Reset();
    placement::Reset();
    search::Reset();
    hunt::Reset();
    mission::Reset();
    vip::Reset();
    tactics::Reset();
    resolve::Reset();
    hiding::Reset();
    routes::Reset();
    music::Reset();
    aimless::Reset();
    breachthrow::Reset();
    charge::Reset();
    ambush::Reset();
    senses::Reset();
    walls::Reset();
    movement::Reset();
    duel::Reset();
    civilian::Reset();
    rooms::Reset();
    cover::Reset();
    shotlog::Reset();
    melee::Reset();
    wounds::Reset();
    stage::Reset();
    targeting::Reset();  // nothing of the old level's to give back
    g_acting = false;
    g_breaches = g_screams = g_noises = 0;
    g_judged = {};
    g_lastThink = -1;
    g_nextSurvey = g_nextSummary = 0;
    g_announced = 0;
    g_shotsAllowed = g_shotsHeld = 0;
}

// Distance from `point` to the agent, stretched by what is in the way: what is left of a blast
// (neoai::BlastDistance), with nothing past `gone` left of it. What is heard goes by senses::Hears.
float Muffled(SDK::UWorld* world, const neoai::Vec3& point, const Agent& agent, SDK::AActor* source, float own,
              float gone) {
    neoai::SoundPath path;
    path.distance = game::Distance(point, agent.location);
    if (game::ClearLine(world, point, game::Eyes(agent.actor), source, agent.actor)) return path.distance;
    walls::Line line;
    line.at = line.from = point;
    line.maker = source;
    line.own = own;
    walls::Measure(world, agent, line, path, [gone](const neoai::SoundPath& so) { return neoai::BlastDistance(so) >= gone; });
    path.clear = false;
    return neoai::BlastDistance(path);
}

// A door kicked, rammed or blown in, as they hear it.
void Breach(Agent& listener, const neoai::Heard& heard, double now) {
    if (heard.how == neoai::Hearing::Nothing || now - listener.breachAt < kOneBangSeconds) return;
    const float before = listener.stress;
    mind::Stress(listener, neoai::StressEvent::DoorBreached, heard.distance);
    if (listener.stress == before) return;  // too far to count: a nearer one still may
    listener.breachAt = now;
    ++g_breaches;
    if (Cfg().sensesLog) {
        Log("breach: %s at %.0f cm, sounding %.0f (%s), stress %.2f -> %.2f", game::Name(listener.actor).c_str(),
            heard.path.distance, heard.distance, walls::Between(heard.path).c_str(), before, listener.stress);
    }
}

// A cry of pain or fear, heard by everyone near enough.
void Scream(Agent& screamer, double now, const char* what) {
    if (now - screamer.screamedAt < kOneScreamSeconds) return;
    screamer.screamedAt = now;
    ++g_screams;
    SDK::UWorld* world = game::World();
    if (!world) return;
    ambush::Heard(world, g_roster, neoai::Commotion::Scream, screamer.location, &screamer, now);
    for (Agent* agent : g_roster.All()) {
        if (agent == &screamer) continue;
        const float before = agent->stress;
        const neoai::Heard heard = mind::HearScream(world, *agent, screamer);
        if (Cfg().sensesLog && agent->stress != before) {
            Log("scream: %s (%s) heard by %s at %.0f cm, sounding %.0f (%s), stress %.2f -> %.2f",
                game::Name(screamer.actor).c_str(), what, game::Name(agent->actor).c_str(), heard.path.distance,
                heard.distance, walls::Between(heard.path).c_str(), before, agent->stress);
        }
    }
}

void OnShout(SDK::UWorld* world, Agent& source, double now) {
    const neoai::Vec3 mouth = game::Eyes(source.actor);
    if (source.role == neoai::Role::Swat || source.role == neoai::Role::Player) {
        ambush::Heard(world, g_roster, neoai::Commotion::Shout, source.location, &source, now);
    }
    for (Agent* agent : g_roster.All()) {
        if (agent == &source || !agent->Feels() || agent->down) continue;
        const float distance = game::Distance(source.location, agent->location);
        if (distance > kShoutRange) continue;
        const bool fresh = agent->ai && senses::IsFresh(*agent, source, now);
        const neoai::Heard heard =
            senses::Hears(world, *agent, neoai::SoundKind::Voice, source.location, mouth, source.actor);
        if (heard.how == neoai::Hearing::Nothing) continue;
        if (agent->ai) senses::Hear(*agent, source, neoai::Noise::Shout, source.location, heard, now);

        if (!IsThreat(*agent, source)) continue;
        mind::Stress(*agent, neoai::StressEvent::ShoutedAt, heard.distance);
        if (agent->ai && heard.distance <= kShoutSurpriseRange) senses::Notice(*agent, source, fresh, false, now);
    }
}

// An officer's grenade does not say who threw it: the object that flies does.
Agent* ThrowerOf(const SDK::ABaseGrenade* grenade) {
    if (Agent* known = g_roster.Find(grenade->ThrownBy)) return known;
    if (game::IsAlive(grenade->Thrown)) {
        if (Agent* known = g_roster.Find(grenade->Thrown->Instigator)) return known;
        if (Agent* known = g_roster.Find(grenade->Thrown->Owner)) return known;
    }
    return g_roster.Find(grenade->Owner);
}

// Who fired a launcher's round. The game notes it in one place for you and in others for the AI.
Agent* ShooterOf(const SDK::AGrenadeProjectile* round) {
    if (Agent* known = g_roster.Find(round->FiredFromPlayer)) return known;
    if (game::IsAlive(round->FiredFromWeapon)) {
        if (Agent* known = g_roster.Find(round->FiredFromWeapon->Owner)) return known;
    }
    if (Agent* known = g_roster.Find(round->Instigator)) return known;
    return g_roster.Find(round->Owner);
}

// What a launcher's round is. It has no type of its own, unlike a grenade: what it does to those it
// reaches says it, and its name where that does not.
SDK::EGrenadeType TypeOf(const SDK::AGrenadeProjectile* round) {
    using Grenade = SDK::EGrenadeType;
    for (int i = 0; i < std::min(round->GrenadeDamage.Num(), 16); ++i) {
        const SDK::UClass* kind = round->GrenadeDamage[i].DamageType;
        const SDK::UObject* damage = game::IsAlive(kind) ? kind->ClassDefaultObject : nullptr;
        if (!game::IsAlive(damage) || !game::IsA(damage, SDK::UStunDamage::StaticClass())) continue;
        switch (static_cast<const SDK::UStunDamage*>(damage)->StunType) {
            case SDK::EStunType::ST_Flash: return Grenade::Flashbang;
            case SDK::EStunType::ST_Stung: return Grenade::Stinger;
            case SDK::EStunType::ST_Gassed: return Grenade::Gas;
            default: break;
        }
    }
    const std::string name = game::Name(round->Class);
    if (neoai::names::Has(name, "Flash")) return Grenade::Flashbang;
    if (neoai::names::Has(name, "Stinger")) return Grenade::Stinger;
    if (neoai::names::Has(name, "Gas")) return Grenade::Gas;
    return Grenade::None;
}

// One bang of a grenade, thrown or out of a launcher, felt by everyone who is near enough.
void WentOff(SDK::UWorld* world, SDK::AActor* grenade, SDK::EGrenadeType type, Agent* thrower, bool first, double now) {
    neoai::StressEvent event;
    const bool nine = type == SDK::EGrenadeType::NineBang, gas = type == SDK::EGrenadeType::Gas;
    switch (type) {
        case SDK::EGrenadeType::NineBang: event = neoai::StressEvent::NineBang; break;
        case SDK::EGrenadeType::Flashbang:
        case SDK::EGrenadeType::Frag: event = neoai::StressEvent::FlashbangNearby; break;
        case SDK::EGrenadeType::Stinger:
        case SDK::EGrenadeType::Gas: event = neoai::StressEvent::StingerOrGas; break;
        default: return;
    }
    neoai::Vec3 at = kit::PlaceOf(grenade);
    at.z += 30.0f;  // it lies on the floor
    if (first) {
        Log("Grenade type %d went off at %.0f %.0f %.0f (%s by %s)", static_cast<int>(type), at.x, at.y, at.z,
            game::IsA(grenade, SDK::ABaseGrenade::StaticClass()) ? "thrown" : "launched",
            thrower ? game::Name(thrower->actor).c_str() : "unknown");
        breachthrow::WentOff(grenade, at);
        ambush::Heard(world, g_roster, neoai::Commotion::Explosion, at, thrower, now);
    }
    for (Agent* agent : g_roster.All()) {
        if (!agent->Feels() || agent->down || game::Distance(at, agent->location) > kGrenadeHearRange) continue;
        const float felt = Muffled(world, at, *agent, grenade, 0, kGrenadeHearRange);
        const float before = agent->stress;
        const bool harmless = gas && parity::GasProof(agent->actor);
        if (!harmless) mind::Stress(*agent, event, felt);
        const neoai::Heard heard = senses::Hears(world, *agent, neoai::SoundKind::Bang, at, at, grenade);
        if (Cfg().trace && felt < 2000.0f) {
            Log("  %s at %.0f cm (felt %.0f, %s): stress %.2f -> %.2f", game::Name(agent->actor).c_str(),
                game::Distance(at, agent->location), felt, walls::Between(heard.path).c_str(), before, agent->stress);
        }
        // Too many walls away. With nothing in the way it is as loud as ever, music or not.
        if (heard.how == neoai::Hearing::Nothing && felt > game::Distance(at, agent->location)) continue;
        agent->bangAt = now;  // where a blast goes off is where it is heard
        agent->bangPlace = at;
        if (first && !harmless && felt < (nine ? 500.0f : 600.0f)) mind::Morale(*agent, neoai::MoraleEvent::Flashed);
        // It says nothing of where the thrower is, only that they are about (and their own
        // side's grenade not even that).
        if (agent->ai && !(thrower && (agent == thrower || SameSide(*agent, *thrower)))) {
            agent->memory.Startle(now);
        }
    }
    if (thrower) tactics::OnDetonation(*thrower, now);
}

void OnGrenade(SDK::UWorld* world, SDK::ABaseGrenade* grenade, double now) {
    // A 9-bang comes here for each of its bangs. The game notes the first as played only after it.
    WentOff(world, grenade, grenade->Type, ThrowerOf(grenade), !grenade->bDetonationEffectsPlayed, now);
}

void OnRound(SDK::UWorld* world, SDK::AGrenadeProjectile* round, double now) {
    // Already counted. A gas round goes off anew for as long as it gives off gas, five times a second:
    // it is the first that startles, as with a gas grenade.
    if (round->DetonationCount > 1) return;
    WentOff(world, round, TypeOf(round), ShooterOf(round), true, now);
}

void OnDamaged(Agent& victim, void* params, double now) {
    if (const auto* hit = static_cast<SDK::Params::ReadyOrNotCharacter_Multicast_TakeDamage*>(params)) {
        const Agent* by = g_roster.Find(hit->InstigatorCharacter);
        if (by && (by->role == neoai::Role::Swat || by->role == neoai::Role::Player)) victim.hurtByPoliceAt = now;
    }
    if (now - victim.woundedAt < 0.5) return;
    victim.woundedAt = now;
    mind::Stress(victim, neoai::StressEvent::Wounded, 0);
    mind::Morale(victim, neoai::MoraleEvent::Wounded);

    const auto* damage = static_cast<SDK::Params::ReadyOrNotCharacter_Multicast_TakeDamage*>(params);
    Agent* attacker = damage ? g_roster.Find(damage->InstigatorCharacter) : nullptr;
    if (!attacker || attacker == &victim || !victim.ai) return;
    const bool fresh = senses::IsFresh(victim, *attacker, now);
    neoai::Stimulus stimulus;
    stimulus.source = attacker->id;
    stimulus.sourceRole = attacker->role;
    stimulus.sense = neoai::Sense::Damage;
    stimulus.location = attacker->location;
    stimulus.time = now;
    // Past arm's reach a hit says no more of where it came from than the shot's noise does.
    const float distance = game::Distance(victim.location, attacker->location);
    if (distance > kArmsReach) {
        stimulus.location = senses::Placed(victim, *attacker, neoai::Noise::Gunshot, attacker->location, distance, now);
    }
    victim.memory.Observe(stimulus);
    if (IsThreat(victim, *attacker)) senses::Notice(victim, *attacker, fresh, false, now);
    resolve::Struck(victim, *attacker, distance, now);
}

void OnDowned(SDK::UWorld* world, Agent& victim) {
    if (victim.reportedDown) return;
    victim.reportedDown = true;
    const neoai::Vec3 at = victim.location;
    for (Agent* agent : g_roster.All()) {
        if (agent == &victim || !agent->Feels() || agent->down) continue;
        const float distance = game::Distance(at, agent->location);
        if (distance > kAllyDownRange) continue;
        // Within a few metres you hear it happen (each wall halves that); further off you have
        // to be looking, with nothing in the way.
        const auto lost = [](const neoai::SoundPath& path) {
            return neoai::SoundDistance(neoai::SoundKind::Voice, path) > kHeardFalling;
        };
        walls::Line line;
        line.at = line.from = at;
        line.maker = victim.actor;
        const neoai::SoundPath path = senses::PathOf(world, *agent, line, lost);
        if (lost(path) && !(path.clear && senses::Faces(*agent, at))) continue;
        // The player is one of the officers, whose role is not the player's.
        const bool police = victim.role == neoai::Role::Swat || victim.role == neoai::Role::Player;
        if (agent->role == victim.role || (agent->role == neoai::Role::Player && police)) {
            mind::Stress(*agent, neoai::StressEvent::AllyDown, distance);
            mind::Morale(*agent, neoai::MoraleEvent::AllyDown);
        } else if (IsThreat(*agent, victim)) {
            mind::Morale(*agent, neoai::MoraleEvent::EnemyDown);
        }
    }
}

// One of them has given up: what it does to those of their side who see it.
void OnGaveUp(SDK::UWorld* world, const Agent& who) {
    for (Agent* agent : g_roster.All()) {
        if (agent == &who || !agent->ai || !agent->Active() || !SameSide(*agent, who)) continue;
        if (game::Distance(who.location, agent->location) > kAllyDownRange || !senses::Faces(*agent, who.location) ||
            !game::ClearLine(world, game::Eyes(agent->actor), game::Eyes(who.actor), agent->actor, who.actor)) {
            continue;
        }
        mind::Morale(*agent, neoai::MoraleEvent::AllySurrendered);
    }
}

// Whoever is kicking or ramming this door in: the game notes who last had a hand in it before
// the noise is made. Failing that, whoever is nearest to it.
const Agent* BreakingIn(const SDK::ADoor& door, const neoai::Vec3& at) {
    const Agent* user = g_roster.Find(door.LastDoorUser);
    if (user && user->Active() && game::Distance(user->location, at) < kAtTheDoor) return user;
    const Agent* nearest = nullptr;
    for (const Agent* agent : g_roster.All()) {
        const float distance = game::Distance(agent->location, at);
        if (!agent->Active() || agent->role == neoai::Role::Civilian || distance >= kAtTheDoor) continue;
        if (!nearest || distance < game::Distance(nearest->location, at)) nearest = agent;
    }
    return nearest;
}

// How fast the character's view is swinging round, smoothed over a tenth of a second.
void TrackAim(Agent& agent, double now) {
    const double seconds = now - agent.viewAt;
    if (seconds >= 0 && seconds < 0.03) return;
    const neoai::Vec3 view = game::ViewDirection(agent.actor);
    if (seconds >= 0.03 && seconds < 0.5) {
        const float step = static_cast<float>(seconds);
        const float rate = std::min(game::AngleDegrees(agent.lastView, view) / step, 720.0f);
        agent.turnRate += (rate - agent.turnRate) * std::min(step / 0.1f, 1.0f);
    } else {
        agent.turnRate = 0;
    }
    agent.lastView = view;
    agent.viewAt = now;
}

// [Debug] LeanTest: every AI leans as told, so that it can be looked at. True while doing so.
bool LeanTest(double now) {
    static bool testing = false;
    const Config& cfg = Cfg();
    const bool wanted = !cfg.leanTest.empty() && _stricmp(cfg.leanTest.c_str(), "off") != 0 && cfg.lean && g_change;
    if (!wanted && !testing) return false;
    testing = wanted;

    using neoai::Lean;
    static const std::pair<const char*, Lean> kNames[] = {
        {"left", Lean::Left},         {"right", Lean::Right}, {"up", Lean::Up}, {"down", Lean::Down},
        {"downleft", Lean::DownLeft}, {"downright", Lean::DownRight}};
    Lean direction = Lean::None;
    for (const auto& [name, value] : kNames) {
        if (_stricmp(cfg.leanTest.c_str(), name) == 0) direction = value;
    }
    if (_stricmp(cfg.leanTest.c_str(), "cycle") == 0) {
        const int step = static_cast<int>(now / 2.0) % 7;
        direction = step < 6 ? kNames[step].second : Lean::None;
    }
    for (Agent* agent : g_roster.All()) {
        if (!agent->ai) continue;
        const char* role = agent->role == neoai::Role::Suspect ? "suspect"
                           : agent->role == neoai::Role::Swat  ? "swat"
                                                               : "civilian";
        const bool chosen = cfg.leanTestRole.empty() || _stricmp(cfg.leanTestRole.c_str(), role) == 0;
        lean::Want(*agent, lean::Full(wanted && chosen ? direction : Lean::None));
    }
    return wanted;
}

// The AI whose controller this is, or whose controller has this targeting component.
Agent* ByBrain(const SDK::UObject* controller, const SDK::UObject* component, SDK::ACyberneticController** brain) {
    for (Agent* agent : g_roster.All()) {
        if (!agent->ai || !game::IsAlive(agent->actor, agent->index)) continue;
        SDK::AController* mine = agent->actor->Controller;
        if (!mine || (controller && mine != controller)) continue;
        if (!game::IsA(mine, SDK::ACyberneticController::StaticClass())) continue;
        auto* cybernetic = static_cast<SDK::ACyberneticController*>(mine);
        if (component && cybernetic->TargetingComponent != component) continue;
        *brain = cybernetic;
        return agent;
    }
    return nullptr;
}

// The level we may change, or null.
SDK::UWorld* Live() {
    if (!g_live) return nullptr;
    SDK::UWorld* world = game::World();
    return world == g_world ? world : nullptr;
}

void FitLowReady(Agent& agent) {
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return;
    for (SDK::ABaseItem* item : inventory->InventoryItems) {
        if (game::IsAlive(item) && game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) {
            lowready::Fit(static_cast<SDK::ABaseMagazineWeapon*>(item));
        }
    }
}

}  // namespace

void TargetingTick(const SDK::UObject* component, bool after) {
    const bool act = g_change && Cfg().senses;
    if (!act && !Cfg().sensesLog) return;
    SDK::UWorld* world = Live();
    if (!world) return;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(nullptr, component, &brain);
    if (!self) return;
    auto* targeting = brain->TargetingComponent;
    if (after) targeting::After(g_roster, *self, brain, targeting, game::Time(world), act);
    else targeting::Before(g_roster, *self, brain, targeting, game::Time(world), act);
}

void PositionOf(const SDK::UObject* controller, const SDK::UObject* actor, SDK::FVector& where) {
    if (!g_change || !Cfg().senses || !controller) return;
    SDK::UWorld* world = Live();
    if (!world) return;
    const perf::Scope timed;
    const Agent* other = g_roster.Find(actor);
    if (!other) return;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    if (self && self != other) targeting::Position(*self, *other, brain, where, game::Time(world));
}

bool MayLookAt(const SDK::UObject* component, const SDK::UObject* actor) {
    if (!g_change || !Cfg().senses || !component) return true;
    SDK::UWorld* world = Live();
    if (!world) return true;
    const perf::Scope timed;
    const Agent* other = g_roster.Find(actor);
    if (!other) return true;
    SDK::ACyberneticController* brain = nullptr;
    const Agent* self = ByBrain(nullptr, component, &brain);
    return !self || self == other || targeting::MayLookAt(*self, *other, brain, game::Time(world));
}

SDK::UTargetingComponent* UnseenTarget(const SDK::UObject* controller) {
    if (!g_change || !Cfg().senses || !controller) return nullptr;
    SDK::UWorld* world = Live();
    if (!world) return nullptr;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    const Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self || !game::IsAlive(brain->TargetingComponent)) return nullptr;
    SDK::UTargetingComponent* targeting = brain->TargetingComponent;
    const SDK::AActor* target = targeting->TrackedTarget;
    if (!target) target = targeting->LastTrackedTarget;
    const Agent* other = g_roster.Find(target);
    if (!other || other == self) return nullptr;
    return targeting::MayReadTarget(*self, *other, brain, game::Time(world)) ? nullptr : targeting;
}

void HandedOver(const SDK::AActor* maker, const SDK::FVector& made, SDK::FVector& place) {
    if (!g_change || !Cfg().senses || !maker || !Live()) return;
    if (neoai::TellsWhereTheyAreNow(game::ToCore(place), game::ToCore(made), game::Location(maker))) place = made;
}

void AfterHearing(const SDK::UObject* controller, const SDK::UObject* source, const SDK::FVector& made) {
    if (!g_change || !Cfg().senses) return;
    SDK::UWorld* world = Live();
    if (!world) return;
    const perf::Scope timed;
    const Agent* other = g_roster.Find(source);
    if (!other) return;
    SDK::ACyberneticController* brain = nullptr;
    const Agent* self = ByBrain(controller, nullptr, &brain);
    if (self && self != other) targeting::AfterHearing(*self, *other, brain, made, game::Time(world));
}

// Whose doing a noise is: its source is whoever made it, or their weapon.
const Agent* MakerOf(const SDK::AActor* source) {
    if (const Agent* maker = g_roster.Find(source)) return maker;
    if (const Agent* owner = g_roster.Find(source->Owner)) return owner;
    return g_roster.Find(source->Instigator);
}

// What kind of sound the game's name for a noise stands for. Shots, blasts, alarms and whatever
// has no name here are loud.
neoai::SoundKind KindOf(const std::string& tag, const Agent* maker) {
    const auto is = [&](const char* spelt) { return neoai::names::Is(tag, spelt); };
    if (is("Footstep")) return maker ? senses::StepOf(*maker) : neoai::SoundKind::Step;
    if (is("Falling")) return neoai::SoundKind::Run;  // as somebody landing sounds
    if (is("MoveDoor") || is("DoorUse")) return neoai::SoundKind::Door;
    if (is("SWATYellForCompliance") || is("DeathScream")) return neoai::SoundKind::Voice;
    if (is("KickDoor") || is("RamDoor") || is("RammedDoor")) return neoai::SoundKind::Break;
    return neoai::SoundKind::Bang;
}

// The way such a noise takes, made at `at`, which is put at the height it is heard from.
walls::Line LineOf(SDK::UWorld* world, const std::string& tag, neoai::SoundKind kind, neoai::Vec3& at,
                   SDK::AActor* source, const Agent* maker) {
    if (kind == neoai::SoundKind::Break || neoai::names::Is(tag, "ExplodeDoor") ||
        neoai::names::Starts(tag, "Explosion")) {
        const walls::Line line = senses::DoorLine(world, at, source);
        // The game reports it at the door's foot or at the middle of whoever is at it.
        if (line.thing) at.z = game::Location(line.thing).z + kDoorHeight;
        return line;
    }
    walls::Line line;
    line.maker = maker ? maker->actor : nullptr;
    line.thing = source;  // the maker themselves, their gun or a door
    line.from = at;
    if (kind == neoai::SoundKind::Door) {
        at.z += kDoorHeight;
        line.from = at;
        if (game::IsA(source, SDK::ADoor::StaticClass())) {
            // The game makes some of a door's noises at its floor and some at its handle.
            const auto* leaf = static_cast<const SDK::ADoor*>(source);
            const SDK::FVector middle = leaf->GetDoorMidLocation();
            at.z = game::Location(leaf).z + kDoorHeight;
            line.from = {static_cast<float>(middle.X), static_cast<float>(middle.Y), at.z};
        }
    } else {
        // By now they may be well away from where it was.
        line.from.z += kAboveMiddle;
        line.again = kind == neoai::SoundKind::Bang;
    }
    line.at = at;
    return line;
}

bool Carries(const SDK::UObject* controller, SDK::AActor* source, const SDK::FName& tag, const SDK::FVector& made) {
    g_judged = {};
    if (!g_change || !Cfg().senses || !controller || !game::IsAlive(source)) return true;
    SDK::UWorld* world = Live();
    if (!world) return true;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self) return true;

    const std::string name = tag.ToString();
    const Agent* maker = MakerOf(source);
    if (game::IsA(source, SDK::ADoor::StaticClass())) {
        maker = g_roster.Find(static_cast<const SDK::ADoor*>(source)->LastDoorUser);
    } else if (maker == self) {
        return true;
    }
    // Where NeoAI has suspects fire at random, their own know them for it: nobody on that side is put
    // on their guard by it, or comes to see. Everybody else hears gunfire.
    if (maker && SameSide(*self, *maker) &&
        (neoai::names::Is(name, "Gunshot") || neoai::names::Is(name, "SuppressedGunshot")) &&
        aimless::At(*maker, game::Time(world)) == neoai::aimless::Source::Added) {
        return false;
    }
    const neoai::SoundKind kind = KindOf(name, maker);
    neoai::Vec3 at = game::ToCore(made);
    const walls::Line line = LineOf(world, name, kind, at, source, maker);
    const neoai::Heard heard = senses::Hears(world, *self, kind, line);
    const float off = game::Distance(self->location, at);
    g_judged = {controller, game::Time(world), kind, at, heard};
    // The one the game keeps as LastHeardDoorKick: only this tag, and only what the door itself
    // reports. Whoever kicks makes a noise of their own.
    if (heard.how != neoai::Hearing::Nothing && neoai::names::Is(name, "KickDoor") &&
        game::IsA(source, SDK::ADoor::StaticClass())) {
        unseen::HeardKick(*self, source, heard, game::Time(world));
    }
    // A yell or a cry too far off for NeoAI's own rule: with nothing in the way the game's hearing
    // decides, as it always has.
    if (heard.how == neoai::Hearing::Nothing && kind == neoai::SoundKind::Voice && self->noise <= 1 &&
        heard.path.clear && game::ClearLine(world, game::Eyes(self->actor), line.from, self->actor, source)) {
        return true;
    }
    if (heard.how == neoai::Hearing::Nothing && maker) {
        // A yell at somebody close by whose head or body shows is never lost: what it does to
        // them is the game's to say, which looks for itself whether they can be reached by it.
        if (kind == neoai::SoundKind::Voice && off <= neoai::GetTuning().hearing.overMusicCm &&
            game::VisibleFraction(world, game::Eyes(maker->actor), maker->actor, self->actor) > 0) {
            return true;
        }
        neoai::SoundPath quiet = heard.path;
        quiet.background = 1;
        const bool loud = kind == neoai::SoundKind::Voice || kind == neoai::SoundKind::Break ||
                          kind == neoai::SoundKind::Bang;
        if (loud && self->noise > 1 && neoai::HowHeard(kind, quiet).how != neoai::Hearing::Nothing) {
            music::Drowned(*self, *maker, kind, off);
        }
    }
    senses::Note(*self, maker, kind, off, heard, game::Time(world));
    return heard.how != neoai::Hearing::Nothing;
}

void Heard(const SDK::UObject* controller, const SDK::FName& tag, const SDK::FVector& location,
           const SDK::UObject* instigator) {
    if ((!Cfg().senses && !Cfg().stress) || !controller) return;
    SDK::UWorld* world = Live();
    if (!world) return;
    const perf::Scope timed;
    Agent* source = g_roster.Find(instigator);
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self || self->down) return;
    const double now = game::Time(world);
    const std::string name = tag.ToString();
    neoai::Vec3 at = game::ToCore(location);

    // What a shot or a blast does where it lands says nothing of where its maker stands.
    static const std::pair<const char*, neoai::Noise> kPlaced[] = {
        {"Gunshot", neoai::Noise::Gunshot},  {"SuppressedGunshot", neoai::Noise::Gunshot},
        {"Footstep", neoai::Noise::Footstep}, {"Falling", neoai::Noise::Footstep},
        {"KickDoor", neoai::Noise::Door},    {"RamDoor", neoai::Noise::Door},
        {"RammedDoor", neoai::Noise::Door},  {"ExplodeDoor", neoai::Noise::Door},
        {"MoveDoor", neoai::Noise::Door},    {"DoorUse", neoai::Noise::Door},
        {"SWATYellForCompliance", neoai::Noise::Shout}, {"DeathScream", neoai::Noise::Voice},
        {"Trap", neoai::Noise::None},        {"AlarmTrap", neoai::Noise::None},
        {"TrapAlert", neoai::Noise::None}};
    const auto placed = std::find_if(std::begin(kPlaced), std::end(kPlaced),
                                     [&](const auto& entry) { return neoai::names::Is(name, entry.first); });
    const auto is = [&](const char* spelt) { return neoai::names::Is(name, spelt); };
    const bool breach = is("KickDoor") || is("RamDoor") || is("RammedDoor") || is("ExplodeDoor") ||
                        neoai::names::Starts(name, "Explosion");

    ++g_noises;
    if (Cfg().sensesLog) {
        const float off = source ? game::Distance(at, source->location) : -1.0f;
        Log("heard: %s %s by %s, %.0f cm off, %.0f cm from them (%.0f up)", game::Name(self->actor).c_str(),
            name.c_str(), source ? game::Name(source->actor).c_str() : "nobody",
            game::Distance(self->location, at), off, source ? at.z - source->location.z : 0.0f);
    }
    // The noise the hearing handler has just let through has been judged already (Carries).
    const neoai::SoundKind kind = KindOf(name, source);
    const bool judged = g_judged.controller == controller && g_judged.at == now && g_judged.kind == kind;
    const auto listen = [&](SDK::AActor* from) {
        if (judged) return g_judged.heard;
        const walls::Line line = LineOf(world, name, kind, at, from, source);
        return senses::Hears(world, *self, kind, line);
    };
    if (Cfg().stress && breach) {
        const neoai::Vec3 made = at;
        Breach(*self, listen(source ? source->actor : nullptr), now);
        at = made;
    }
    if (!source || source == self) return;
    if (Cfg().stress && is("DeathScream")) Scream(*source, now, "death");
    if (Cfg().senses && placed != std::end(kPlaced)) {
        const bool hostile = IsThreat(*self, *source) && placed->second == neoai::Noise::Gunshot;
        const neoai::Heard heard = listen(source->actor);
        if (judged) at = g_judged.where;
        senses::Hear(*self, *source, placed->second, at, heard, now, hostile);
    }
}

bool Stunned(const SDK::UObject* character, int stun) {
    using Type = SDK::EStunType;
    const auto type = static_cast<Type>(stun);
    // Flash, gas and the sting of a grenade are felt as what they are (OnGrenade).
    if (type != Type::ST_Tased && type != Type::ST_Beanbag && type != Type::ST_Pepperball &&
        type != Type::ST_Rubberball && type != Type::ST_Pepperspray) {
        return false;
    }
    SDK::UWorld* world = Live();
    if (!world || !g_change) return false;
    Agent* who = g_roster.Find(character);
    if (!who || !who->ai || !who->Active()) return false;
    const double now = game::Time(world);
    // One hit goes through more than one of the game's functions, and a spray through the same
    // one every frame.
    const double since = now - who->stunnedAt;
    who->stunnedAt = now;
    if (since >= 0 && since < kOneHitSeconds) {
        // Kept in a spray, it gets to them in the end.
        if (who->shrugged && now - who->stunBegan > kEnduresSeconds) {
            who->shrugged = false;
            who->Decide(now, "STOPPED");
            Log("stun: %s, drugged, is stopped by it after all", game::Name(who->actor).c_str());
        }
        return who->shrugged;
    }
    who->stunBegan = now;
    who->shrugged = Cfg().drugged && neoai::ShrugsOff(who->traits, since >= 0 ? static_cast<float>(since) : -1.0f,
                                                       who->Seed());
    if (Cfg().stress) mind::Stress(*who, neoai::StressEvent::Stunned, 0);
    if (who->traits.drugged) {
        who->Decide(now, who->shrugged ? "SHRUGS IT OFF" : "STOPPED");
        Log("stun: %s, drugged, %s one of type %d, %.1f s after the last", game::Name(who->actor).c_str(),
            who->shrugged ? "shrugs off" : "is stopped by", stun, since);
    }
    return who->shrugged;
}

bool AmmoDue(const SDK::UObject* officer) {
    if (!g_change || !Cfg().ammoTypes) return false;
    SDK::UWorld* world = Live();
    const Agent* who = world && officer ? g_roster.Find(officer) : nullptr;
    return who && ammotypes::Due(g_roster, *who, game::Time(world));
}

void Voice(const SDK::UObject* character, const SDK::FString& key) {
    if (!Cfg().stress || !key.IsValid()) return;
    SDK::UWorld* world = Live();
    if (!world) return;
    const perf::Scope timed;
    Agent* who = g_roster.Find(character);
    if (!who) return;
    const std::string line = key.ToString();
    // The lines that are a cry: of pain, or of someone at the end of their nerve.
    static const char* const kCries[] = {"Pain", "Death", "Hostage", "Flashed", "Gassed", "Tased", "Stunned",
                                         "ToxicGas", "Fleeing"};
    const std::size_t close = line.find(']');
    const std::string word = close == std::string::npos ? line : line.substr(close + 1);
    if (Cfg().sensesLog) Log("voice: %s %s", game::Name(who->actor).c_str(), line.c_str());
    if (std::none_of(std::begin(kCries), std::end(kCries), [&](const char* cry) { return word == cry; })) return;
    Scream(*who, game::Time(world), line.c_str());
}

void Frame() {
    SDK::UWorld* world = game::World();
    if (!world) return;
    // Without the game's tick to mark the frames, this has to do.
    if (!CanString()) perf::NextFrame();
    std::optional<perf::Scope> timed(std::in_place);
    if (!g_started) {
        g_started = true;
        g_overlay = Cfg().overlay;
    }
    if (world != g_world) EnterWorld(world);

    if (GetTickCount64() >= g_nextPoll) {
        g_nextPoll = GetTickCount64() + 1000;
        ConfigPoll();
    }
    Keys();

    if (!game::GameState(world) || !game::HasAuthority(world)) {
        // Menus, or a client in someone else's game: keep out.
        g_live = false;
        SetSuspectCoverCap(true);
        g_roster.Clear();
        overlay::Hide();
        timed.reset();
        orders::Frame(world, false);
        stage::Frame(world, nullptr, 0);
        return;
    }
    const double now = game::Time(world);
    g_roster.Refresh(world, now);
    g_live = true;
    orders::Frame(world, true);
    officers::Frame(world);
    ammotypes::Frame(g_roster, now, g_change);
    parts::Run(parts::Part::Lights, "officers' lights and lasers", [&] { lights::Frame(world, g_roster, now, g_change); });
    parts::Run(parts::Part::Doors, "the door prompt and press", [&] { doors::Frame(world, g_change); });
    parts::Run(parts::Part::Doors, "the suspects' own traps", [&] { traps::Frame(world, now, g_change); });
    parts::Run(parts::Part::Doors, "the AI's pulls", [&] { doorpull::Frame(world, g_roster, now, g_change); });
    parts::Run(parts::Part::Doors, "doors held shut and kicked", [&] { doorforce::Frame(g_roster, now, g_change); });
    const bool acting = g_change && Cfg().senses;
    if (g_acting && !acting) targeting::Restore(g_roster);  // Insert or Senses=0: the stock AI again
    g_acting = acting;
    timed.reset();  // test commands, navmesh sampling among them, are not the mod's cost
    stage::Frame(world, &g_roster, now);
    timed.emplace();
    SetSuspectCoverCap(!g_change || Cfg().suspectCoverCap);
    shotlog::Flush(now);
    melee::Flush(now);

    if (g_announced == 0 && g_roster.All().size() > 1) {
        g_announced = g_roster.All().size();
        Log("Level %s: %zu characters", game::Name(world).c_str(), g_announced);
    }
    // The level's actors are all in once its characters are.
    if (g_announced != 0) {
        parts::Run(parts::Part::Routes, "the ways found", [&] { routes::Frame(world, g_change); });
        const bool damp = g_change && Cfg().loudMusic;
        if (!parts::Run(parts::Part::Music, "loud music", [&] { music::Frame(world, g_roster, now, damp); })) {
            music::Quiet(g_roster);
        }
    }

    for (Agent* agent : g_roster.All()) {
        if (agent->ai && agent->Active()) TrackAim(*agent, now);
    }

    for (Agent* agent : g_roster.All()) {
        if (!agent->ai || !agent->Active() || now < agent->nextSense) continue;
        if (!perf::HasTraces(kLookTraces, Cfg().traceBudget)) {
            perf::CountDeferred();
            break;  // the rest look next frame
        }
        agent->nextSense = now + kSenseEverySeconds;
        senses::Look(world, g_roster, *agent, now);
        // Who of their own, and which civilians, a suspect can see, and which armed
        // suspects a civilian can: less often.
        const Config& cfg = Cfg();
        // Company goes by who is about them, too.
        const bool looks = agent->role == neoai::Role::Suspect
                               ? cfg.tactics || cfg.coverFire || cfg.throwables || cfg.company
                           : agent->role == neoai::Role::Civilian ? cfg.civilians || cfg.company
                                                                  : false;
        if (looks && now >= agent->nextAround) {
            agent->nextAround = now + kLookAroundSeconds;
            senses::LookAround(world, g_roster, *agent, now);
        }
    }

    charge::Frame(g_roster);
    if (g_announced != 0) {
        parts::Run(parts::Part::BreachThrow, "what is behind the doors",
                   [&] { breachthrow::Frame(world, g_roster, now, g_change); });
    }

    if (g_lastThink < 0 || now < g_lastThink) g_lastThink = now;
    if (now - g_lastThink >= kThinkEverySeconds) {
        const float seconds = static_cast<float>(std::min(now - g_lastThink, 0.5));
        g_lastThink = now;
        if (!g_change) weapons::RestoreTuned();  // Insert: the game's own recoil again
        wounds::Tick(g_roster, now);
        const bool fitting = g_change && Cfg().lowReadyByLength;
        if (!fitting) lowready::RestoreFitted();
        const bool unpadding = g_change && !Cfg().g3a3LowReady;
        if (!unpadding) lowready::RestoreUnpadded();
        for (Agent* agent : g_roster.All()) {
            if (g_change && agent->ai) activities::Mend(*agent);
            if (g_change && Cfg().throwables && parts::On(parts::Part::Throwing)) {
                parts::Run(parts::Part::Throwing, "arming a suspect", [&] { kit::Issue(world, *agent); });
            }
            // The player has no mind of ours, but what stresses them wears off all the same.
            if (!agent->ai) mind::ThinkPlayer(world, g_roster, *agent, seconds);
            if (!agent->compliant || resolve::Shamming(*agent)) {  // one who fakes it tells their friends nothing
                agent->reportedGivenUp = false;
            } else if (!agent->reportedGivenUp && !agent->down) {
                agent->reportedGivenUp = true;
                OnGaveUp(world, *agent);
            }
            mind::Think(world, g_roster, *agent, seconds, now, g_change);
            // What the player carries is lowered near a wall by how far it sticks out.
            if (fitting && agent->role == neoai::Role::Player) FitLowReady(*agent);
            // So that every weapon's numbers are read, and logged, as soon as it is held.
            auto* weapon = agent->actor->GetEquippedWeapon();
            if (game::IsAlive(weapon)) {
                if (unpadding && agent->ai) lowready::Unpad(weapon);
                weapons::Read(weapon, now);
                if (g_change) {
                    weapons::Tune(weapon);
                    weapons::SteadyOnTheMove(weapon, agent->ai && Cfg().aimModel);
                }
            }
        }
    }

    const bool testing = LeanTest(now);
    duel::Update(world, g_roster, now, g_change && !testing);  // before the leans it may override
    hiding::Update(world, g_roster, now, g_change && !testing);  // before whoever would move them
    resolve::Update(world, g_roster, now, g_change && !testing);
    parts::Run(parts::Part::Trigger, "what the suspects are at", [&] { roe::Update(world, g_roster, now); });
    ambush::Update(world, g_roster, now, g_change && !testing);  // before the tactics, which leave theirs be
    tactics::Update(world, g_roster, now, g_change && !testing);
    civilian::Update(world, g_roster, now, g_change && !testing);
    search::Update(world, g_roster, now, g_change && !testing);
    parts::Run(parts::Part::Vips, "who is a VIP", [&] { vip::Frame(world, g_roster, now, g_change); });
    parts::Run(parts::Part::Vips, "the hunt for a VIP", [&] { hunt::Update(world, g_roster, now, g_change); });
    parts::Run(parts::Part::Vips, "the mission after a VIP", [&] { mission::Frame(world, g_change); });
    aimless::Update(world, g_roster, now, g_change && !testing);  // after whatever else has a use for them
    placement::Update(world, g_roster, now, g_change && !testing);
    movement::Update(world, g_roster, now, g_change);  // after whatever else moves them
    for (Agent* agent : g_roster.All()) {
        if (!g_change) lean::Want(*agent, {});
        if (lean::Needed(*agent, now)) lean::Update(*agent, now);
    }

    if (g_overlay) overlay::Update(world, g_roster, now, Status());

    if (Cfg().survey && now >= g_nextSurvey) {
        g_nextSurvey = now + 10.0;
        for (const Agent* agent : g_roster.All()) {
            if (!agent->ai) continue;
            std::string text = overlay::Describe(*agent, now);
            std::replace(text.begin(), text.end(), '\n', '|');
            Log("state %s [%s] %s", game::Name(agent->actor).c_str(), agent->archetype.c_str(), text.c_str());
        }
    }
    if (now >= g_nextSummary) {
        g_nextSummary = now + 30.0;
        if (g_shotsAllowed || g_shotsHeld) {
            Log("So far this level: %d AI shots, %d held back, %d NeoAI surrenders", g_shotsAllowed, g_shotsHeld,
                mind::Surrenders());
        }
        const std::string strings = fire::Report();
        if (!strings.empty()) Log("%s", strings.c_str());
        const std::string placing = placement::Report();
        if (!placing.empty()) Log("%s", placing.c_str());
        const std::string leaning = lean::Report();
        if (!leaning.empty()) Log("%s", leaning.c_str());
        const std::string searching = search::Report();
        if (!searching.empty()) Log("%s", searching.c_str());
        const std::string giving = resolve::Report();
        if (!giving.empty()) Log("%s", giving.c_str());
        const std::string hid = hiding::Report();
        if (!hid.empty()) Log("%s", hid.c_str());
        const std::string doing = tactics::Report();
        if (!doing.empty()) Log("%s", doing.c_str());
        const std::string lying = ambush::Report();
        if (!lying.empty()) Log("%s", lying.c_str());
        const std::string walking = movement::Report();
        if (!walking.empty()) Log("%s", walking.c_str());
        const std::string dodging = duel::Report();
        if (!dodging.empty()) Log("%s", dodging.c_str());
        const std::string people = civilian::Report();
        if (!people.empty()) Log("%s", people.c_str());
        const std::string senses = targeting::Report();
        if (!senses.empty()) Log("%s", senses.c_str());
        const std::string hearing = senses::Report();
        if (!hearing.empty()) Log("%s", hearing.c_str());
        const std::string between = walls::Report();
        if (!between.empty()) Log("%s", between.c_str());
        const std::string aimless = aimless::Report(g_roster);
        if (!aimless.empty()) Log("%s", aimless.c_str());
        const std::string playing = music::Report(g_roster);
        if (!playing.empty()) Log("%s", playing.c_str());
        if (g_noises || g_breaches || g_screams) {
            Log("So far this level: %d noises the AI heard, %d frights from doors and blasts, %d screams", g_noises,
                g_breaches, g_screams);
        }
        const std::string cost = perf::Report();
        if (!cost.empty()) Log("%s", cost.c_str());
    }
}

namespace {

// Whether NeoAI's trigger is in charge at all: it needs the discipline and the aim it fires by.
bool Owning() {
    return g_change && Cfg().ownTrigger && Cfg().fireDiscipline && Cfg().aimModel && TriggerOwnable() &&
           parts::On(parts::Part::Trigger);
}

}  // namespace

bool Takes(const fire::Pull& pull) {
    SDK::UWorld* world = Live();
    if (!world || !Owning()) return false;
    Agent* agent = g_roster.Find(pull.shooter);
    const Agent* victim = g_roster.Find(pull.target);
    if (!agent || !agent->ai || !victim) return false;
    if (agent->role != neoai::Role::Suspect && agent->role != neoai::Role::Swat) return false;
    fire::GameAsks(*agent, *victim, game::Time(world));
    return true;
}

SDK::ABaseMagazineWeapon* Chamber(const fire::Pull& pull) {
    return Live() ? fire::Chamber(g_roster, pull) : nullptr;
}

bool HoldTrigger(fire::Pull& pull) {
    const perf::Scope timed;
    if (!g_live) return false;
    SDK::UWorld* world = game::World();
    if (!world || world != g_world) return false;
    Agent* agent = g_roster.Find(pull.shooter);
    Agent* victim = g_roster.Find(pull.target);
    if (!agent || !agent->ai || !victim || victim->down) return false;

    const int before = agent->held;
    const bool hold = fire::HoldTrigger(world, g_roster, *agent, *victim, game::Time(world), g_change, &pull);
    g_shotsHeld += agent->held - before;
    return hold;
}

void AfterPull(fire::Pull& pull) {
    const perf::Scope timed;
    if (!g_live) return;
    SDK::UWorld* world = game::World();
    if (!world || world != g_world) return;
    fire::AfterPull(g_roster, pull, game::Time(world));
}

bool HoldSwing(const SDK::UObject* attacker, const SDK::UObject* target) {
    const perf::Scope timed;
    SDK::UWorld* world = Live();
    if (!world) return false;
    Agent* agent = g_roster.Find(attacker);
    const Agent* victim = g_roster.Find(target);
    if (!agent || !agent->ai || !victim) return false;
    return melee::HoldSwing(world, *agent, *victim, game::Time(world), g_change);
}

namespace {

bool MeleeWanted(const SDK::UObject* controller) {
    if (!g_change || !Cfg().melee || !controller) return true;
    SDK::UWorld* world = Live();
    if (!world) return true;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self || !game::IsAlive(brain->TargetingComponent)) return true;
    // Whom the melee action would go for (the game's own choice).
    const SDK::AActor* target = brain->TargetingComponent->TrackedTarget;
    if (!target) target = brain->TargetingComponent->LastTrackedTarget;
    const Agent* victim = g_roster.Find(target);
    return !victim || melee::Wanted(world, *self, *victim, game::Time(world), g_change);
}

}  // namespace

bool Changing() {
    return g_change;
}

bool Deferred(void* useable, SDK::AActor* who, SDK::UObject* component) {
    // Only where Frame runs to answer the press: not as a client in someone else's game.
    if (!g_live) return false;
    bool ours = false;
    parts::Run(parts::Part::Doors, "a press on a door", [&] { ours = doors::Deferred(useable, who, component, g_change); });
    return ours;
}

bool OwnsLine(const void* prompt) {
    bool ours = false;
    parts::Run(parts::Part::Doors, "a door's prompt line", [&] { ours = doors::OwnsLine(prompt); });
    return ours;
}

bool KeyPressed(int key, bool& wasDown) {
    const bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool pressed = down && !wasDown;
    wasDown = down;
    if (!pressed) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

namespace {

// For the probes (Debug Trace): which of the game's actions it weighs for each suspect.
void TraceAction(const SDK::UObject* controller, const SDK::FAIActionData& action) {
    static std::set<std::tuple<neoai::ActorId, int, const void*>> seen;
    SDK::UWorld* world = Live();
    if (!world) return;
    SDK::ACyberneticController* brain = nullptr;
    const Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self || self->role != neoai::Role::Suspect) return;
    const SDK::UClass* type = action.ActionType == SDK::EAIAction::Custom
                                  ? static_cast<const SDK::UClass*>(action.CustomActionClass)
                                  : nullptr;
    if (!seen.insert({self->id, static_cast<int>(action.ActionType), type}).second) return;
    Log("suspect %s: the game weighs action %d %s", game::Name(self->actor).c_str(),
        static_cast<int>(action.ActionType), type ? game::Name(type).c_str() : "");
}

// Giving up is NeoAI's to decide for a suspect, whatever else is switched off.
bool StandsAgainst(const SDK::UObject* controller, const SDK::FAIActionData& action) {
    if (!g_change || !controller || !Cfg().defiance || !resolve::Concerns(action)) return false;
    SDK::UWorld* world = Live();
    if (!world) return false;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    return self && !resolve::ActionWanted(*self, action, game::Time(world));
}

// "Fire Randomly" of the game's active shooters: until they are on their guard, a burst at a
// random point within 5 m of them every few seconds, which is a wall or the floor. Only where the
// level has it (aimless.h).
bool Aimless(const SDK::UObject* controller, const SDK::FAIActionData& action) {
    if (!g_change || !controller || !aimless::IsRandomFire(action)) return false;
    SDK::UWorld* world = Live();
    if (!world) return false;
    SDK::ACyberneticController* brain = nullptr;
    const Agent* self = ByBrain(controller, nullptr, &brain);
    return self && !aimless::Allows(world, *self, game::Time(world));
}

// The game's actions that fire at a place, not at somebody: whether this one may now.
bool FiresAt(const SDK::UObject* controller, const SDK::FAIActionData& action) {
    if (!g_change || !controller || !Cfg().senses || !SensesHooked() ||
        !unseen::AtPlace(action)) {
        return true;
    }
    SDK::UWorld* world = Live();
    if (!world) return true;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    return !self || unseen::Allows(world, *self, brain, action, game::Time(world));
}

}  // namespace

bool HoldsLean(const SDK::UObject* character) {
    if (!Live()) return false;
    const Agent* who = g_roster.Find(character);
    return who && who->ai && who->lean.held;
}

bool KeepsPosed(const SDK::UObject* character) {
    if (!Live()) return false;
    const Agent* who = g_roster.Find(character);
    return who && who->ai && who->pose.holders != 0;
}

bool MaySurrender(const SDK::UObject* character) {
    if (!g_change || !Live()) return true;
    Agent* who = g_roster.Find(character);
    if (!who) return true;
    return who->role == neoai::Role::Civilian ? civilian::GameSurrenders(*who) : resolve::GameSurrenders(*who);
}

bool FoundOut(const SDK::UObject* character) {
    SDK::UWorld* world = Live();
    if (!g_change || !world) return false;
    Agent* who = g_roster.Find(character);
    return who && resolve::FoundOut(*who, game::Time(world));
}

bool ActionWanted(const SDK::UObject* controller, const SDK::FAIActionData& action) {
    if (Cfg().trace && controller) TraceAction(controller, action);
    if (action.ActionType == SDK::EAIAction::Melee) return MeleeWanted(controller);
    if (StandsAgainst(controller, action) || Aimless(controller, action)) return false;
    if (!FiresAt(controller, action)) return false;
    if (!g_change || !controller || !Cfg().senses) return true;
    const tactics::Move move = tactics::KindOf(action);
    const bool suspects = Cfg().tactics && SensesHooked() && move != tactics::Move::Other;
    const bool waiters = (Cfg().ambush || Cfg().brace) && Cfg().vetoStockMoves && SensesHooked();
    const bool lying = waiters && move != tactics::Move::Other;
    const bool dithering = waiters && resolve::Hesitation(action);
    if (!suspects && !lying && !dithering && !Cfg().civilians) return true;
    SDK::UWorld* world = Live();
    if (!world) return true;
    const perf::Scope timed;
    SDK::ACyberneticController* brain = nullptr;
    Agent* self = ByBrain(controller, nullptr, &brain);
    if (!self) return true;
    if (self->role == neoai::Role::Civilian) return civilian::ActionWanted(*self, action);
    if (resolve::Grabbing(*self) && !resolve::Concerns(action)) return false;
    // The stock kick is only for those who may (Suspect_Tactical has one of its own).
    if (move != tactics::Move::Other && action.ActionType == SDK::EAIAction::Custom &&
        !Listed(Cfg().kickers, self->archetype)) {
        const SDK::UClass* type = action.CustomActionClass;
        if (type && neoai::names::Has(game::Name(type), "KickDoor")) return false;
    }
    if (move != tactics::Move::Other && self->role == neoai::Role::Suspect &&
        (self->hide.sent.Any() || resolve::Shamming(*self))) {  // not for one the game itself hides
        return false;
    }
    if (lying && !ambush::ActionWanted(*self, move)) return false;
    if (dithering && !ambush::MayHesitate(*self, game::Time(world))) return false;
    return !suspects || tactics::ActionWanted(*self, move, game::Time(world));
}

bool BlindPull(fire::Pull& pull) {
    if (!Live()) return false;
    Agent* agent = g_roster.Find(pull.shooter);
    return agent && agent->ai && fire::BlindPull(*agent, pull);
}

bool AimBlind(fire::Pull& pull) {
    if (!Live()) return false;
    Agent* agent = g_roster.Find(pull.shooter);
    return agent && fire::AimBlind(*agent);
}

void SetMaster(bool on) {
    if (g_change == on) return;
    g_change = on;
    Log("Behaviour changes %s", g_change ? "ON" : "OFF");
}

void SwingStarted(const SDK::UObject* attacker) {
    const perf::Scope timed;
    SDK::UWorld* world = Live();
    if (!world) return;
    if (Agent* agent = g_roster.Find(attacker)) melee::Started(*agent, game::Time(world));
}

float ShotPenalty(SDK::AActor* weapon) {
    if (!g_live || !g_change || !Cfg().playerPenalties || !game::IsAlive(weapon)) return 0;
    SDK::UWorld* world = game::World();
    Agent* agent = g_roster.Find(weapon->Owner);
    if (!world || world != g_world || !agent || agent->ai || agent->down ||
        !game::IsAlive(agent->actor, agent->index) || agent->actor->GetEquippedWeapon() != weapon) {
        return 0;
    }
    const double now = game::Time(world);
    return neoai::PlayerPenaltyDegrees(ShooterOf(*agent, ReadGun(*agent, now), now));
}

int GameTick(fire::Due* out, int capacity) {
    perf::NextFrame();
    const perf::Scope timed;
    if (!g_live) return 0;
    SDK::UWorld* world = game::World();
    if (!world || world != g_world) return 0;
    movement::Tick(g_roster);  // before the stage, whose holds win
    stage::Tick(world, g_roster, game::Time(world));
    return fire::DueRounds(world, g_roster, game::Time(world), g_change, Owning(), out, capacity);
}

bool OnEvent(Event event, const SDK::UObject* object, void* params) {
    const perf::Scope timed;
    if (!g_live) return false;
    SDK::UWorld* world = game::World();
    if (!world || world != g_world) return false;
    const double now = game::Time(world);

    switch (event) {
        case Event::WeaponFired: {
            if (!game::IsA(object, SDK::ABaseMagazineWeapon::StaticClass()) || !params) return false;
            auto* weapon = static_cast<SDK::ABaseMagazineWeapon*>(const_cast<SDK::UObject*>(object));
            const Agent* owner = g_roster.Find(weapon->GetOwner());
            if (owner && owner->ai) ++g_shotsAllowed;
            fire::OnShot(g_roster, weapon, params, now);
            wounds::Fired(weapon, now);  // ahead of the damage, which comes inside this call
            shotlog::Fired(weapon, params, now);
            // Random fire is no fight: nobody sets up for one over it.
            if (owner && (!g_change || aimless::At(*owner, now) == neoai::aimless::Source::Nobody)) {
                ambush::Heard(world, g_roster,
                              weapon->bSupressed ? neoai::Commotion::Suppressed : neoai::Commotion::Gunshot,
                              owner->location, owner, now);
            }
            break;
        }
        case Event::WeaponEcho:
            fire::OnEcho(params);
            break;
        case Event::Shout:
            if (Agent* source = g_roster.Find(object)) OnShout(world, *source, now);
            break;
        case Event::Scream:
            if (Agent* source = g_roster.Find(object)) Scream(*source, now, "injured");
            break;
        case Event::GrenadeDetonated:
            if (game::IsA(object, SDK::ABaseGrenade::StaticClass())) {
                OnGrenade(world, static_cast<SDK::ABaseGrenade*>(const_cast<SDK::UObject*>(object)), now);
            }
            break;
        case Event::RoundDetonated:
            if (game::IsA(object, SDK::AGrenadeProjectile::StaticClass())) {
                OnRound(world, static_cast<SDK::AGrenadeProjectile*>(const_cast<SDK::UObject*>(object)), now);
            }
            break;
        case Event::Damaged:
            if (Agent* victim = g_roster.Find(object)) {
                shotlog::Hurt(*victim, params, false);
                OnDamaged(*victim, params, now);
            }
            break;
        case Event::PointDamage:
            shotlog::Damage(g_roster, object, params);
            break;
        case Event::DamageBlocked:
            if (const Agent* victim = g_roster.Find(object)) shotlog::Hurt(*victim, params, true);
            break;
        case Event::Hitscan:
            shotlog::Hitscan(object, params);
            break;
        case Event::MeleeSweep:
            melee::Swept(g_roster, object, now);
            break;
        case Event::Meleed:
            melee::Meleed(object, params);
            break;
        case Event::Downed:
            if (Agent* victim = g_roster.Find(object)) OnDowned(world, *victim);
            break;
        case Event::Posed:
            lean::OnPose(object, g_roster, now);
            break;
        case Event::DoorDamaged: {
            const auto* damage = static_cast<const SDK::Params::Door_Multicast_PlayDoorDamageSound*>(params);
            if (!damage || (damage->DoorDamage != SDK::EDoorDamageType::DDT_Ramming &&
                            damage->DoorDamage != SDK::EDoorDamageType::DDT_Kicking)) {
                break;
            }
            [[fallthrough]];
        }
        case Event::Breach: {
            if (!game::IsA(object, SDK::AActor::StaticClass())) break;
            const neoai::Vec3 at = game::Location(static_cast<const SDK::AActor*>(object));
            if (Cfg().sensesLog) Log("door bang: %s", game::Name(object).c_str());
            const bool charge = game::IsA(object, SDK::ADoor::StaticClass()) &&
                                static_cast<const SDK::ADoor*>(object)->LastDoorDamage ==
                                    SDK::EDoorDamageType::DDT_Blasting;
            // Charges are the police's; a kick or a ram is whoever's is at the door.
            const Agent* maker = !charge && game::IsA(object, SDK::ADoor::StaticClass())
                                     ? BreakingIn(*static_cast<const SDK::ADoor*>(object), at)
                                     : nullptr;
            ambush::Heard(world, g_roster, charge ? neoai::Commotion::Explosion : neoai::Commotion::Breach, at, nullptr,
                          now);
            if (g_change && maker) ambush::Banged(world, g_roster, at, maker, now);
            auto* const broken = static_cast<SDK::AActor*>(const_cast<SDK::UObject*>(object));
            const walls::Line line = senses::DoorLine(world, at, broken);
            for (Agent* agent : g_roster.All()) {
                const float distance = game::Distance(at, agent->location);
                if (distance >= kBreachRange) continue;
                // Whoever is on the far side of it has been warned; the side doing it not.
                const bool theirs = charge ? agent->role == neoai::Role::Swat
                                           : maker && (agent == maker || SameSide(*agent, *maker));
                const neoai::Heard heard = senses::Hears(
                    world, *agent, charge ? neoai::SoundKind::Bang : neoai::SoundKind::Break, line);
                if (heard.how != neoai::Hearing::Nothing && heard.distance < kBreachRange && agent->ai &&
                    !agent->down && !theirs) {
                    agent->memory.Alarm(now, true);
                }
                if (charge && agent->ai && !agent->down && !theirs) {
                    const float felt = neoai::BlastFelt(
                        Muffled(world, at, *agent, broken, line.own, neoai::GetTuning().stun.blastFarCm));
                    // One bang may be reported more than once.
                    if (felt > 0 && felt > agent->BlastWithin(now, static_cast<float>(kOneBangSeconds))) {
                        Log("BLAST %s, %.0f cm from the door: %.2f", game::Name(agent->actor).c_str(), distance, felt);
                        if (now - agent->blastAt > kOneBangSeconds && felt > 0.5f) {
                            mind::Morale(*agent, neoai::MoraleEvent::Flashed);
                        }
                        agent->blast = felt;
                        agent->blastAt = now;
                    }
                }
                if (Cfg().stress) Breach(*agent, heard, now);
            }
            break;
        }
    }
    return false;
}

}  // namespace mod::director
