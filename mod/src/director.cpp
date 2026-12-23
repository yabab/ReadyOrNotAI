#include "director.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "agents.h"
#include "config.h"
#include "fire.h"
#include "game.h"
#include "lean.h"
#include "placement.h"
#include "log.h"
#include "mind.h"
#include "natives.h"
#include "overlay.h"
#include "perf.h"
#include "senses.h"
#include "shotlog.h"
#include "stage.h"
#include "weapons.h"

namespace mod::director {
namespace {

constexpr float kShoutRange = 1500.0f;
constexpr float kShoutSurpriseRange = 1200.0f;
constexpr float kGrenadeHearRange = 5000.0f;
constexpr float kBreachRange = 2000.0f;
constexpr float kAllyDownRange = 2000.0f;
constexpr float kWallMuffle = 2.0f;  // a wall in the way counts as this much extra distance
constexpr double kSenseEverySeconds = 0.2;
constexpr double kThinkEverySeconds = 0.1;
constexpr int kLookTraces = 28;  // the most one character's look around is likely to cost

Roster g_roster;
const SDK::UWorld* g_world = nullptr;
bool g_live = false;    // in a level we may change
bool g_change = true;   // master switch (F7)
bool g_overlay = true;  // F8
bool g_started = false;
double g_lastThink = -1;
double g_nextSurvey = 0, g_nextSummary = 0;
ULONGLONG g_nextPoll = 0;
size_t g_announced = 0;
int g_shotsAllowed = 0, g_shotsHeld = 0;

bool KeyPressed(int key, bool& wasDown) {
    const bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool pressed = down && !wasDown;
    wasDown = down;
    if (!pressed) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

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
    char text[320];
    snprintf(text, sizeof text,
             "NeoAI %s  (F7 on/off, F8 hide)\nsuspects %d  civilians %d  SWAT %d\n"
             "AI shots %d, held back %d, NeoAI surrenders %d\n"
             "stress:%s surrender:%s discipline:%s aim:%s bursts:%s lean:%s placement:%s",
             g_change ? "ON" : "OFF (stock AI)", suspects, civilians, swat, g_shotsAllowed, g_shotsHeld,
             mind::Surrenders(), cfg.stress ? "on" : "off", cfg.surpriseSurrender ? "on" : "off",
             !TriggerHooked() ? "UNAVAILABLE" : cfg.fireDiscipline ? "on" : "off",
             !TriggerHooked() ? "UNAVAILABLE" : cfg.aimModel ? "on" : "off",
             !CanString() ? "UNAVAILABLE" : cfg.fireModes ? "on" : "off", cfg.lean ? "on" : "off",
             cfg.lean && cfg.placement ? "on" : "off");
    return text;
}

void EnterWorld(const SDK::UWorld* world) {
    g_world = world;
    g_live = false;
    g_roster.Clear();
    mind::Reset();
    weapons::Clear();
    lean::Reset();
    placement::Reset();
    shotlog::Reset();
    stage::Reset();
    g_lastThink = -1;
    g_nextSurvey = g_nextSummary = 0;
    g_announced = 0;
    g_shotsAllowed = g_shotsHeld = 0;
}

// Distance from `point` to the agent, stretched when something is in the way: used to
// muffle shouts and blasts.
float Muffled(SDK::UWorld* world, const neoai::Vec3& point, const Agent& agent, SDK::AActor* source) {
    const float distance = game::Distance(point, agent.location);
    return game::ClearLine(world, point, game::Eyes(agent.actor), source, agent.actor) ? distance
                                                                                       : distance * kWallMuffle;
}

void OnShout(SDK::UWorld* world, Agent& source, double now) {
    const neoai::Vec3 mouth = game::Eyes(source.actor);
    for (Agent* agent : g_roster.All()) {
        if (agent == &source || !agent->ai || agent->down) continue;
        const float distance = game::Distance(source.location, agent->location);
        if (distance > kShoutRange) continue;
        const bool fresh = senses::IsFresh(*agent, source, now);

        neoai::Stimulus stimulus;
        stimulus.source = source.id;
        stimulus.sourceRole = source.role;
        stimulus.sense = neoai::Sense::Hearing;
        stimulus.noise = neoai::Noise::Shout;
        stimulus.location = source.location;
        stimulus.time = now;
        stimulus.distance = distance;
        agent->memory.Observe(stimulus);

        if (!IsThreat(*agent, source)) continue;
        const float heard = Muffled(world, mouth, *agent, source.actor);
        mind::Stress(*agent, neoai::StressEvent::ShoutedAt, heard);
        if (heard <= kShoutSurpriseRange) senses::Notice(*agent, source, fresh, now);
    }
}

void OnGrenade(SDK::UWorld* world, SDK::ABaseGrenade* grenade, double now) {
    neoai::StressEvent event;
    switch (grenade->Type) {
        case SDK::EGrenadeType::Flashbang:
        case SDK::EGrenadeType::NineBang:
        case SDK::EGrenadeType::Frag: event = neoai::StressEvent::FlashbangNearby; break;
        case SDK::EGrenadeType::Stinger:
        case SDK::EGrenadeType::Gas: event = neoai::StressEvent::StingerOrGas; break;
        default: return;
    }
    neoai::Vec3 at = game::Location(grenade);
    at.z += 30.0f;  // it lies on the floor
    Agent* thrower = g_roster.Find(grenade->ThrownBy);
    Log("Grenade type %d went off at %.0f %.0f %.0f (thrown by %s)", static_cast<int>(grenade->Type), at.x, at.y,
        at.z, thrower ? game::Name(thrower->actor).c_str() : "unknown");
    for (Agent* agent : g_roster.All()) {
        if (!agent->ai || agent->down || game::Distance(at, agent->location) > kGrenadeHearRange) continue;
        const float felt = Muffled(world, at, *agent, grenade);
        const float before = agent->stress;
        mind::Stress(*agent, event, felt);
        if (Cfg().trace && felt < 2000.0f) {
            Log("  %s at %.0f cm (felt %.0f): stress %.2f -> %.2f", game::Name(agent->actor).c_str(),
                game::Distance(at, agent->location), felt, before, agent->stress);
        }
        if (felt < 600.0f) mind::Morale(*agent, neoai::MoraleEvent::Flashed);
        if (thrower && agent != thrower) {
            neoai::Stimulus stimulus;
            stimulus.source = thrower->id;
            stimulus.sourceRole = thrower->role;
            stimulus.sense = neoai::Sense::Hearing;
            stimulus.noise = neoai::Noise::Explosion;
            stimulus.location = at;
            stimulus.time = now;
            stimulus.distance = felt;
            agent->memory.Observe(stimulus);
        }
    }
}

void OnDamaged(Agent& victim, void* params, double now) {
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
    victim.memory.Observe(stimulus);
    if (IsThreat(victim, *attacker)) senses::Notice(victim, *attacker, fresh, now);
}

void OnDowned(SDK::UWorld* world, Agent& victim) {
    if (victim.reportedDown) return;
    victim.reportedDown = true;
    const neoai::Vec3 at = victim.location;
    for (Agent* agent : g_roster.All()) {
        if (agent == &victim || !agent->ai || agent->down) continue;
        const float distance = game::Distance(at, agent->location);
        if (distance > kAllyDownRange) continue;
        // Within a few metres you hear it happen; further off you have to see it.
        if (distance > 500.0f && !game::ClearLine(world, game::Eyes(agent->actor), at, agent->actor, victim.actor)) {
            continue;
        }
        if (agent->role == victim.role) {
            mind::Stress(*agent, neoai::StressEvent::AllyDown, distance);
            mind::Morale(*agent, neoai::MoraleEvent::AllyDown);
        } else if (IsThreat(*agent, victim)) {
            mind::Morale(*agent, neoai::MoraleEvent::EnemyDown);
        }
    }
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
        lean::Want(*agent, wanted && chosen ? direction : Lean::None);
    }
    return wanted;
}

}  // namespace

void Frame() {
    SDK::UWorld* world = game::World();
    if (!world) return;
    // Without the game's tick to mark the frames, this has to do.
    if (!CanString()) perf::NextFrame();
    const perf::Scope timed;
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
        g_roster.Clear();
        overlay::Hide();
        stage::Frame(world, nullptr, 0);
        return;
    }
    const double now = game::Time(world);
    g_roster.Refresh(world, now);
    g_live = true;
    stage::Frame(world, &g_roster, now);
    shotlog::Flush(now);

    if (g_announced == 0 && g_roster.All().size() > 1) {
        g_announced = g_roster.All().size();
        Log("Level %s: %zu characters", game::Name(world).c_str(), g_announced);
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
    }

    if (g_lastThink < 0 || now < g_lastThink) g_lastThink = now;
    if (now - g_lastThink >= kThinkEverySeconds) {
        const float seconds = static_cast<float>(std::min(now - g_lastThink, 0.5));
        g_lastThink = now;
        for (Agent* agent : g_roster.All()) {
            mind::Think(world, g_roster, *agent, seconds, now, g_change);
            // So that every weapon's numbers are read, and logged, as soon as it is held.
            auto* weapon = agent->actor->GetEquippedWeapon();
            if (game::IsAlive(weapon)) weapons::Read(weapon, now);
        }
    }

    const bool testing = LeanTest(now);
    placement::Update(world, g_roster, now, g_change && !testing);
    for (Agent* agent : g_roster.All()) {
        if (!g_change) lean::Want(*agent, neoai::Lean::None);
        if (agent->lean.held || agent->lean.want != neoai::Lean::None || now < agent->lean.wakeUntil) {
            lean::Update(*agent, now);
        }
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
        const std::string cost = perf::Report();
        if (!cost.empty()) Log("%s", cost.c_str());
    }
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

int GameTick(fire::Due* out, int capacity) {
    perf::NextFrame();
    const perf::Scope timed;
    if (!g_live) return 0;
    SDK::UWorld* world = game::World();
    if (!world || world != g_world) return 0;
    stage::Tick(world, g_roster, game::Time(world));
    return fire::DueRounds(g_roster, game::Time(world), g_change, out, capacity);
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
            shotlog::Fired(weapon, params, now);
            break;
        }
        case Event::WeaponEcho:
            fire::OnEcho(params);
            break;
        case Event::Shout:
            if (Agent* source = g_roster.Find(object)) OnShout(world, *source, now);
            break;
        case Event::Scream:
            if (Agent* source = g_roster.Find(object)) {
                for (Agent* agent : g_roster.All()) {
                    if (agent == source) continue;
                    mind::Stress(*agent, neoai::StressEvent::ScreamNearby,
                                 game::Distance(source->location, agent->location));
                }
            }
            break;
        case Event::GrenadeDetonated:
            if (game::IsA(object, SDK::ABaseGrenade::StaticClass())) {
                OnGrenade(world, static_cast<SDK::ABaseGrenade*>(const_cast<SDK::UObject*>(object)), now);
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
        case Event::Downed:
            if (Agent* victim = g_roster.Find(object)) OnDowned(world, *victim);
            break;
        case Event::Posed:
            lean::OnPose(object, g_roster, now);
            break;
        case Event::Breach: {
            if (!game::IsA(object, SDK::AActor::StaticClass())) break;
            const neoai::Vec3 at = game::Location(static_cast<const SDK::AActor*>(object));
            for (Agent* agent : g_roster.All()) {
                const float distance = game::Distance(at, agent->location);
                if (distance < kBreachRange) mind::Stress(*agent, neoai::StressEvent::DoorBreached, distance);
            }
            break;
        }
    }
    return false;
}

}  // namespace mod::director
