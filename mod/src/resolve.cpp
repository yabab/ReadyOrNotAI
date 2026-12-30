#include "resolve.h"

#include <algorithm>
#include <map>
#include <string>

#include "agents.h"
#include "config.h"
#include "duel.h"
#include "game.h"
#include "log.h"
#include "mind.h"
#include "parts.h"
#include "tactics.h"
#include <neoai/names.h>

namespace mod::resolve {
namespace {

using neoai::Defiance;
using neoai::Difficulty;

constexpr float kBehindRange = 250.0f;
constexpr float kBehindDegrees = 110.0f;
constexpr double kStillKnown = 5.0;       // an officer sensed this lately is one to deal with
constexpr double kSameShout = 1.0;        // shouts closer together than this are one
constexpr double kUnasked = 20.0;         // without a shout, they make up their mind this often
constexpr double kShooting = 3.0;         // s after their own last round that they are in a gunfight still
constexpr float kHurt = 0.05f;            // health lost that ends a stand
constexpr float kDazed = 0.3f;            // as does this much flash, gas or taser

enum class Kind { Other, Surrender, Hesitate };

Kind KindOf(const SDK::FAIActionData& action) {
    using A = SDK::EAIAction;
    if (action.ActionType == A::Surrender || action.ActionType == A::SelfArrest) return Kind::Surrender;
    if (action.ActionType != A::Custom) return Kind::Other;
    const SDK::UClass* type = static_cast<const SDK::UClass*>(action.CustomActionClass);
    if (!type) return Kind::Other;
    static std::map<const SDK::UClass*, Kind> known;  // classes: reading a name each time is slow
    auto found = known.find(type);
    if (found == known.end()) {
        const std::string name = game::Name(type);
        const Kind kind = neoai::names::Has(name, "FakeSurrender") ? Kind::Other
                          : neoai::names::Has(name, "Surrender")   ? Kind::Surrender
                          : neoai::names::Has(name, "Hesitate")    ? Kind::Hesitate
                                                                          : Kind::Other;
        found = known.emplace(type, kind).first;
    }
    return found->second;
}

SDK::ACyberneticCharacter* BodyOf(const Agent& agent) {
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

bool Police(const Agent& other) {
    return other.role == neoai::Role::Swat || other.role == neoai::Role::Player;
}

struct Facing {
    const Agent* nearest = nullptr;  // the officer to deal with
    neoai::Vec3 at;                  // where they take them to be
    bool sensed = false;             // ...one they have seen or heard, not one a shout stands for
    int officers = 0;                // of them in view
    bool behind = false;
};

// The police they know of: what they have seen or heard lately, nothing more.
Facing Around(Roster& roster, const Agent& self, double now) {
    Facing facing;
    float closest = 1e9f;
    const neoai::Vec3 view = game::ViewDirection(self.actor);
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || !other->Active()) continue;
        const auto sight = self.sights.find(other->id);
        const bool visible = sight != self.sights.end() && now - sight->second.last < 1.0;
        const auto contact = self.memory.Recall(other->id, now);
        const double sensed = contact ? std::max(contact->lastSeen, contact->lastHeard) : -1.0;
        if (!visible && (sensed < 0 || now - sensed > kStillKnown)) continue;
        const float distance = game::Distance(self.location, other->location);
        if (visible) ++facing.officers;
        if (distance < kBehindRange && game::BearingDegrees(view, self.location, other->location) > kBehindDegrees) {
            facing.behind = true;
        }
        if (distance < closest) {
            closest = distance;
            facing.nearest = other;
            facing.at = visible || !contact ? other->location : contact->believedLocation;
            facing.sensed = true;
        }
    }
    // Told to give up by someone they cannot place: it is the player's side.
    if (!facing.nearest) {
        for (const Agent* other : roster.All()) {
            if (other->role != neoai::Role::Player) continue;
            facing.nearest = other;
            facing.at = other->location;
        }
    }
    return facing;
}

neoai::DefianceInput Facts(SDK::UWorld* world, const Agent& self, const Facing& facing, double now) {
    neoai::DefianceInput input;
    input.difficulty = Level(world);
    input.surprise = self.Surprise(now);
    input.morale = self.morale;
    input.health = self.health;
    const Gun gun = ReadGun(self, now);
    input.armed = gun.weapon && gun.total > 0;
    input.behind = facing.behind;
    input.officers = std::max(facing.officers, 1);
    input.friends = self.company;
    input.stood = self.stand.stood;
    neoai::SetCharacter(input, self.traits);
    return input;
}

// Whether one of the police has them: a gun on them that they can see, or somebody right
// behind them that they know of.
bool AtGunpoint(const Roster& roster, const Agent& self, const Facing& facing, double now) {
    if (facing.behind) return true;
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || !other->Active() || !game::IsAlive(other->actor, other->index)) continue;
        const auto sight = self.sights.find(other->id);
        if (sight == self.sights.end() || now - sight->second.last > 1.0) continue;
        if (duel::GunOnThem(*other, self)) return true;
    }
    return false;
}

void Unfocus(Agent& agent) {
    State& s = agent.stand;
    if (!s.focused) return;
    s.focused = false;
    auto* controller = BrainOf(agent);
    if (controller && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 50) controller->K2_ClearFocus();
}

// Turned on the officer: eyes and muzzle their way, and the game's own trigger does the rest.
void TurnOn(Agent& agent, const neoai::Vec3& at) {
    State& s = agent.stand;
    auto* controller = BrainOf(agent);
    if (!controller) return;
    controller->K2_SetFocalPoint(game::ToGame(at));
    s.focus = at;
    s.focused = true;
    agent.aimUntil = s.until;
}

void End(Agent& agent, const char* why) {
    State& s = agent.stand;
    if (s.what == Defiance::Yield) return;
    if (Cfg().trace) Log("stand over, %s: %s", game::Name(agent.actor).c_str(), why);
    s.what = Defiance::Yield;
    s.until = -100;
    Unfocus(agent);
}

void Begin(SDK::UWorld* world, Agent& agent, const Facing& facing, neoai::Stand stand, float chance, const char* told,
           double now) {
    State& s = agent.stand;
    s.what = stand.what;
    s.until = now + stand.seconds;
    s.health = agent.health;
    ++s.stood;
    if (s.what == Defiance::Retreat &&
        !(facing.nearest && tactics::GiveGround(world, agent, facing.at, s.until, now))) {
        s.what = Defiance::Stall;  // nowhere to back away to
    }
    if (s.what == Defiance::Fight && facing.nearest) TurnOn(agent, facing.at);
    agent.Decide(now, std::string("STANDS FIRM: ") + neoai::DefianceName(s.what));
    Log("DEFIES %s (%s), %s: %s for %.0f s, chance %.0f%%, time %d, %s", game::Name(agent.actor).c_str(),
        agent.archetype.c_str(), told, neoai::DefianceName(s.what), stand.seconds, chance * 100, s.stood,
        neoai::DifficultyName(Level(world)));
}

// Whether there is something new to make up their mind about, and if so, doing it. True
// when there is but they have not yet taken the officer in: no giving up before they have.
bool Weigh(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    auto* body = BodyOf(agent);
    const double shout = body->bHeardYellFromOfficer ? now - body->TimeSinceHeardOfficerYell : -100.0;
    const bool told = shout > s.weighed + kSameShout;
    if (!told && now - s.weighed < kUnasked) return false;
    const Facing facing = Around(roster, agent, now);
    // Unasked, only over an officer they know is there: turning on one they have not noticed,
    // or away from them, would give them eyes in the back of their head.
    if (!told && !facing.sensed) return false;
    if (!told && now - agent.noticedAt < agent.noticeSeconds) return true;
    s.weighed = told ? shout : now;
    const neoai::DefianceInput input = Facts(world, agent, facing, now);
    const float chance = neoai::DefianceChance(input);
    const neoai::Stand stand = neoai::Confront(input, neoai::MixSeed(agent.id, 0x7374616e));
    if (stand.what == Defiance::Yield) {
        // In the middle of a gunfight it takes the game's own reckoning of their morale too.
        s.givesUp = told && now - agent.lastShot > kShooting && AtGunpoint(roster, agent, facing, now);
        if (Cfg().trace) {
            Log("gives in, %s%s: chance of standing firm was %.0f%% (surprise %.2f, morale %.2f, health %.2f, time %d)",
                game::Name(agent.actor).c_str(), s.givesUp ? " at gunpoint" : "", chance * 100, input.surprise,
                input.morale, input.health, s.stood + 1);
        }
        return false;
    }
    Begin(world, agent, facing, stand, chance, told ? "told to give up" : "faced", now);
    return false;
}

neoai::Difficulty g_level = Difficulty::Standard;
double g_readAt = -100;
std::string g_readAs;

}  // namespace

neoai::Difficulty Level(SDK::UWorld* world) {
    const double now = world ? game::Time(world) : 0;
    const std::string& forced = Cfg().defianceLevel;
    if (now >= g_readAt && now - g_readAt < 1.0 && g_readAs == forced) return g_level;
    g_readAt = now;
    g_readAs = forced;
    bool known = true;
    std::string tag = forced;
    Difficulty level = g_level;
    if (forced == "auto" || forced.empty()) tag = game::DifficultyTag();
    level = neoai::DifficultyFromTag(tag, &known);
    static std::string said;
    if (tag != said) {
        said = tag;
        Log("difficulty '%s': suspects stand up to you as on %s%s", tag.c_str(), neoai::DifficultyName(level),
            known ? "" : " (not one of the game's three)");
    }
    return g_level = level;
}

neoai::Difficulty Level() {
    return g_level;
}

const char* LevelName() {
    return neoai::DifficultyName(g_level);
}

float SurprisePenalty(SDK::UWorld* world, const Agent& agent) {
    return Cfg().defiance ? neoai::SurprisePenalty(Level(world)) + neoai::WillPenalty(agent.traits) : 0.0f;
}

bool Standing(const Agent& agent, double now) {
    return agent.stand.what != Defiance::Yield && now < agent.stand.until;
}

bool Concerns(const SDK::FAIActionData& action) {
    return KindOf(action) != Kind::Other;
}

bool Hesitation(const SDK::FAIActionData& action) {
    return KindOf(action) == Kind::Hesitate;
}

bool ActionWanted(SDK::UWorld* world, Roster& roster, Agent& agent, const SDK::FAIActionData& action) {
    if (!Cfg().defiance || !agent.ai || agent.role != neoai::Role::Suspect || !agent.Active()) return true;
    if (agent.surrenderLatched) return true;
    const Kind kind = KindOf(action);
    if (kind == Kind::Other) return true;
    bool wanted = true;
    parts::Run(parts::Part::Defiance, "weighing a surrender", [&] {
        const double now = game::Time(world);
        if (agent.Impairment() > kDazed) return;
        if (!Standing(agent, now) && Weigh(world, roster, agent, now)) {
            wanted = kind != Kind::Surrender;
            return;
        }
        if (!Standing(agent, now)) return;
        wanted = kind == Kind::Hesitate && agent.stand.what != Defiance::Fight;
    });
    return wanted;
}

void Refused(SDK::UWorld* world, Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    if (Standing(agent, now) || now - s.refused < kUnasked) return;
    s.refused = now;
    parts::Run(parts::Part::Defiance, "refusing a surprise", [&] {
        const Facing facing = Around(roster, agent, now);
        neoai::DefianceInput input = Facts(world, agent, facing, now);
        const neoai::Stand stand = neoai::Respond(input, agent.Seed());
        Begin(world, agent, facing, stand, 1.0f, "caught out", now);
    });
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    Level(world);  // read, and said in the log, as the level starts
    for (Agent* agent : roster.All()) {
        State& s = agent->stand;
        if (s.givesUp) {
            s.givesUp = false;
            if (change && Cfg().defiance) mind::GiveUp(*agent, now, "told to at gunpoint");
        }
        if (s.what == Defiance::Yield) continue;
        parts::Run(parts::Part::Defiance, "standing firm", [&] {
            if (!change || !Cfg().defiance) return End(*agent, "switched off");
            if (!agent->Active() || agent->surrenderLatched) return End(*agent, "out of the fight");
            if (agent->health < s.health - kHurt) return End(*agent, "hurt");
            if (agent->Impairment() > kDazed) return End(*agent, "dazed");
            if (now >= s.until) return End(*agent, "time");
            if (s.what == Defiance::Fight) {
                // Followed only while they can tell where the officer is.
                const Facing facing = Around(roster, *agent, now);
                if (facing.sensed) TurnOn(*agent, facing.at);
            }
        });
        if (!parts::On(parts::Part::Defiance)) s = {};
    }
}

void Reset() {
    g_readAt = -100;
}

}  // namespace mod::resolve
