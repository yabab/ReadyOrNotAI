#include "aimless.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include <neoai/names.h>
#include <neoai/tuning.h>

#include "ambush.h"
#include "config.h"
#include "game.h"
#include "hiding.h"
#include "hunt.h"
#include "log.h"
#include "parts.h"
#include "perf.h"
#include "resolve.h"
#include "search.h"
#include "tactics.h"
#include "vip.h"
#include "weapons.h"

namespace mod::aimless {
namespace {

namespace rules = neoai::aimless;
using neoai::Vec3;
using parts::Part;
using rules::Against;
using rules::Source;

// As the game's action has it (AIAction_FireRandomly; docs/stock-ai/tactics.md, 5).
constexpr float kPenalty = 5.0f;
// The level's own event for the order to kill the civilians: the script of the yacht fires it when
// the Sheik gives it, and the game's own executions wait for it (docs/stock-ai/missions.md).
constexpr const wchar_t* kOrder = L"Events.ActiveShooter";
constexpr double kAskEvery = 0.25;     // s, whether that has been given
// The action of its archetype's lists that a controller is at, whatever its state of alertness. Not
// reflected (docs/stock-ai/hooks.md).
constexpr std::ptrdiff_t kCurrentAction = 0x920;

constexpr double kLookEvery = 0.1;     // s between looks at whether one can begin
constexpr double kJustNow = 0.25;      // s: the noise of a burst's last round comes in after it
constexpr double kShaken = 10.0;       // s after a fright or a yell they do not start
constexpr double kKnownFor = 60.0;     // s a friend or a civilian is taken to be where they were seen
constexpr float kGunUp = 50.0f;        // cm from the middle of somebody to a gun at the shoulder
constexpr float kStill = 20.0f;        // cm/s
constexpr int kTries = 10;             // ways weighed, one a frame, before they leave it
constexpr double kNoWay = 5.0;         // ...for this long, s

struct Shooter {
    bool drawn = false, one = false;
    float habit = 0;           // s between bursts, as a rule for this one
    double nextAt = -1;        // the next burst; negative: not begun with yet
    double calmSince = -1;     // nothing has been against it since; negative: something is
    Against against = Against::Nothing;
    std::string doing;         // what they are busy with
    int tries = 0, bursts = 0;
    // The burst under way.
    bool on = false;
    Vec3 at;
    double begunAt = -100, until = -100, endedAt = -100;
    int firedBefore = 0, firedAfter = 0;
    SDK::UBaseCombatActivity* combat = nullptr;
    int combatIndex = -1;
    double lookAt = -100;      // between bursts it is only asked now and then what is against one
};

rules::Rule g_rule;
bool g_known = false;                      // ...has been worked out for this level
int g_reads = -1;                          // ...by which reading of the settings
bool g_ordered = false, g_told = false;    // the civilians are to be killed, and the log has it
double g_askedAt = -100;
std::map<neoai::ActorId, Shooter> g_shooters;
std::set<neoai::ActorId> g_refused, g_let;  // whom the game would have fire at random
int g_bursts = 0, g_rounds = 0, g_cut = 0, g_nowhere = 0;

const char* Who(const Agent& agent) {
    static std::string name;
    name = game::Name(agent.actor);
    return name.c_str();
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    if (!agent.ai || !game::IsAlive(agent.actor, agent.index)) return nullptr;
    auto* brain = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->GetCyberneticsController();
    return game::IsAlive(brain) ? brain : nullptr;
}

// Whether the game says so now, of the world as it is: a mission begun again is another world,
// with nothing in it that was fired in the last.
bool OrderGiven(SDK::UWorld* world) {
    auto* events = static_cast<SDK::UMissionEventSubsystem*>(
        SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::UMissionEventSubsystem::StaticClass()));
    if (!game::IsAlive(events)) return false;
    SDK::FGameplayTag tag{};
    tag.TagName = game::MakeName(kOrder);
    return events->HasEventFired(tag);
}

// What this level has, and on the yacht whether the order has been given.
void Learn(SDK::UWorld* world, double now) {
    if (!g_known || g_reads != ConfigReads()) {
        const std::string level = game::Name(world);
        const rules::Listed listed = rules::ReadLevels(Cfg().randomFireLevels);
        const rules::Rule rule = rules::RuleOf(level, listed);
        if (g_reads != ConfigReads()) {
            for (const std::string& other : listed.others) {
                LogAlways("[RandomFire] Levels: \"%s\" is no level of the game's; taken for the file name of a mod's",
                          other.c_str());
            }
        }
        if (!g_known || rule.source != g_rule.source) {
            const rules::Level* named = rules::LevelOf(level);
            Log("random fire on %s (%s): %s%s", named ? named->name : "this level", level.c_str(),
                rule.source == Source::Game    ? "the game's own, as it is"
                : rule.source == Source::Added ? "some of them, by NeoAI"
                                               : "none",
                rule.afterOrder ? ", once the Sheik has ordered the civilians killed and not before" : "");
        }
        g_rule = rule;
        g_reads = ConfigReads();
        g_known = true;
    }
    if (!g_rule.afterOrder || (now >= g_askedAt && now - g_askedAt < kAskEvery)) return;
    g_askedAt = now;
    g_ordered = OrderGiven(world);
    if (g_ordered && !g_told) {
        g_told = true;
        Log("random fire: the Sheik has ordered the civilians killed (Events.ActiveShooter), %.0f s in: from now on "
            "they may", now);
    }
}

bool Allowed() { return g_rule.source != Source::Nobody && (!g_rule.afterOrder || g_ordered); }

// The scripted fire is still the one we set. Whatever else the game or NeoAI has set since, putting a
// civilian to death above all, is not ours to stop.
bool Ours(const Shooter& s) {
    if (!game::IsAlive(s.combat, s.combatIndex)) return false;
    const SDK::FScriptedFireAt& fire = s.combat->CurrentScriptedFireAt;
    return !fire.FireAtActor && game::Distance(game::ToCore(fire.FireAtLocation), s.at) < 1;
}
bool Overtaken(const Shooter& s) {
    return game::IsAlive(s.combat, s.combatIndex) && s.combat->CurrentScriptedFireAt.TimeRemaining > 0 && !Ours(s);
}

void Stop(const Agent& agent, Shooter& s, const char* why, bool cut, double now) {
    if (!s.on) return;
    s.on = false;
    s.endedAt = now;
    s.firedAfter = agent.fired;
    const bool overtaken = Overtaken(s);
    if (Ours(s)) s.combat->StopScriptedFire();
    const int rounds = std::max(agent.fired - s.firedBefore, 0);
    g_rounds += rounds;
    g_cut += cut;
    s.nextAt = now + rules::DrawPause(s.habit, neoai::MixSeed(agent.id, 0x70000ull + static_cast<std::uint64_t>(s.bursts)));
    s.calmSince = -1;
    Log("random fire: %s (%s, %s) fired %d rounds in %.1f s at a point %.0f cm off, %s%s%s; next in %.0f s", Who(agent),
        agent.archetype.c_str(), neoai::SkillName(agent.skill), rounds, now - s.begunAt,
        game::Distance(agent.location, s.at), cut ? "stopped at once: " : "", why,
        overtaken ? " (the gun was at something else by then)" : "", s.nextAt - now);
}

// Whether somebody has told them to give up, or frightened them, just now.
bool Shaken(const Agent& agent, double now) {
    const auto lately = [now](double at) { return now >= at && now - at < kShaken; };
    const auto* body = static_cast<const SDK::ACyberneticCharacter*>(agent.actor);
    return lately(agent.threatAt) || lately(agent.shotAtAt) || lately(agent.woundedAt) || lately(agent.stand.yell) ||
           (body->bHeardYellFromOfficer && body->TimeSinceHeardOfficerYell < kShaken);
}

bool KnowsOfPolice(const Agent& agent, const SDK::ACyberneticController* brain, double now) {
    const auto* targeting = brain->TargetingComponent;
    if (game::IsAlive(targeting) && game::IsAlive(targeting->TrackedTarget)) return true;
    const std::vector<neoai::Contact> contacts = agent.memory.Contacts(now);
    return std::any_of(contacts.begin(), contacts.end(), [](const neoai::Contact& c) { return c.hostile; });
}

// What they are at, whoever's doing it is; empty: nothing.
std::string Doing(const Agent& agent, const SDK::ACyberneticController* brain, const SDK::UBaseCombatActivity* combat,
                  bool firing) {
    if (game::IsAlive(brain->CurrentActivity)) return game::ClassName(brain->CurrentActivity);
    if (game::IsAlive(combat->CombatMoveActivity)) return game::ClassName(combat->CombatMoveActivity);
    if (!firing && combat->CurrentScriptedFireAt.TimeRemaining > 0) return "firing at something";
    if (agent.blind.active || agent.volley.active) return "firing";
    if (tactics::Busy(agent)) return "tactics";
    if (ambush::Owns(agent)) return "an ambush";
    if (hunt::Seeking(agent)) return "looking for a VIP";
    if (agent.search.phase != search::Phase::Idle) return "searching";
    if (resolve::Grabbing(agent) || static_cast<const SDK::ACyberneticCharacter*>(agent.actor)->IsTakingHostage()) {
        return "a hostage";
    }
    const auto* weapon = agent.actor->GetEquippedWeapon();
    if (game::IsAlive(weapon) && weapon->bReloading) return "reloading";
    return {};
}

rules::Moment Look(const Agent& agent, Shooter& s, const SDK::ACyberneticController* brain, double now) {
    rules::Moment m;
    m.allowed = Allowed();
    const auto* combat = brain ? static_cast<const SDK::UBaseCombatActivity*>(brain->CombatActivity) : nullptr;
    m.fit = brain && game::IsAlive(combat) && tactics::Eligible(agent) && !agent.Stopped() && !agent.Dazed() &&
            !vip::Is(agent);
    if (!m.allowed || !m.fit) return m;
    m.unaware = brain->AwarenessState == SDK::EAIAwarenessState::Unalerted;
    m.knows = KnowsOfPolice(agent, brain, now) || Shaken(agent, now);
    s.doing = Doing(agent, brain, combat, s.on);
    m.busy = !s.doing.empty();
    m.moving = std::hypot(agent.velocity.x, agent.velocity.y) > kStill ||
               brain->GetMoveStatus() != SDK::EPathFollowingStatus::Idle;
    const Gun gun = ReadGun(agent, now);
    m.armed = gun.weapon && gun.rounds > 0 && weapons::KindOf(gun.weapon) != WeaponKind::LessLethal;
    return m;
}

// Turns to a point somewhere near and fires. False: this way will not do, or there is no time to see.
bool Begin(SDK::UWorld* world, Agent& agent, Shooter& s, SDK::UBaseCombatActivity* combat, double now) {
    std::vector<Vec3> known;
    for (const auto& [id, seen] : agent.others) {
        if (now - seen.last < kKnownFor) known.push_back(seen.location);
    }
    const std::uint64_t seed = agent.Seed();
    const auto at = rules::DrawPlace(agent.location, known, seed);
    if (at) {
        const float room = neoai::GetTuning().randomFire.roomCm;
        const float off = game::Distance(agent.location, *at);
        const Vec3 gun{agent.location.x, agent.location.y, agent.location.z + kGunUp};
        const float share = off > 1 ? room / off : 0.0f;
        const Vec3 before{gun.x + (at->x - agent.location.x) * share, gun.y + (at->y - agent.location.y) * share, gun.z};
        if (game::ClearLine(world, gun, before, agent.actor, nullptr)) {
            const float seconds = rules::DrawBurst(seed);
            s.on = true;
            s.at = *at;
            s.begunAt = now;
            s.until = now + seconds;
            s.firedBefore = agent.fired;
            s.combat = combat;
            s.combatIndex = combat->Index;
            s.tries = 0;
            ++s.bursts;
            ++g_bursts;
            combat->ScriptedFireAtLocation(game::ToGame(*at), seconds, false, kPenalty, true);
            return true;
        }
    }
    if (++s.tries >= kTries) {
        s.tries = 0;
        s.nextAt = now + kNoWay;
        ++g_nowhere;
    }
    return false;
}

void Draw(const Agent& agent, Shooter& s) {
    s.drawn = true;
    // One who wears a bomb is left to it, whatever they are called.
    const bool bomb = static_cast<const SDK::ACyberneticCharacter*>(agent.actor)->IsWearingExplosiveVest();
    s.one = rules::MayBeOne(agent.archetype) && !bomb && !vip::Is(agent) && rules::DrawIsOne(agent.skill, agent.id);
    s.habit = rules::DrawHabit(agent.id);
    if (s.one) {
        Log("random fire: %s (%s, %s) is one who does it, every %.0f s or so", Who(agent), agent.archetype.c_str(),
            neoai::SkillName(agent.skill), s.habit);
    } else {
        Log("random fire: %s (%s, %s) is not one who does it%s", Who(agent), agent.archetype.c_str(),
            neoai::SkillName(agent.skill),
            bomb                                 ? ": wears a bomb"
            : !rules::MayBeOne(agent.archetype) ? ": not their kind"
                                                 : "");
    }
}

void Follow(SDK::UWorld* world, Agent& agent, Shooter& s, double now) {
    if (!s.one) return;
    const bool allowed = Allowed();
    if (s.on) {
        SDK::ACyberneticController* brain = BrainOf(agent);
        s.against = rules::WhatIsAgainst(Look(agent, s, brain, now));
        if (s.against != Against::Nothing) {
            const std::string why = s.against == Against::Busy ? "busy with " + s.doing : rules::AgainstName(s.against);
            Stop(agent, s, why.c_str(), true, now);
        } else if (now >= s.until || !Ours(s)) {
            Stop(agent, s, "over", false, now);
        }
        return;
    }
    if (!allowed) {
        s.against = Against::NoOrder;
        s.nextAt = -1;  // begun with afresh once it is
        return;
    }
    if (s.nextAt < 0) s.nextAt = now + rules::DrawFirst(s.habit, agent.id);
    const double calm = neoai::GetTuning().randomFire.calmSeconds;
    if (now < s.nextAt - calm) {
        s.against = Against::Nothing;
        return;
    }
    if (now >= s.lookAt && now - s.lookAt < kLookEvery && s.tries == 0) return;
    s.lookAt = now;
    SDK::ACyberneticController* brain = BrainOf(agent);
    s.against = rules::WhatIsAgainst(Look(agent, s, brain, now));
    if (s.against != Against::Nothing) {
        s.calmSince = -1;
        return;
    }
    if (s.calmSince < 0) s.calmSince = now;
    if (now < s.nextAt || now - s.calmSince < calm || !perf::HasTraces(1, Cfg().traceBudget)) return;
    // Asked of the game itself once more, right before each burst.
    if (g_rule.afterOrder && !OrderGiven(world)) {
        g_ordered = false;
        return;
    }
    Begin(world, agent, s, brain->CombatActivity, now);
}

}  // namespace

bool IsRandomFire(const SDK::FAIActionData& action) {
    if (action.ActionType != SDK::EAIAction::Custom) return false;
    const SDK::UClass* type = action.CustomActionClass;
    if (!type) return false;
    static std::unordered_map<const void*, std::pair<int, bool>> known;
    const auto found = known.find(type);
    if (found != known.end() && found->second.first == type->Index) return found->second.second;
    const bool is = neoai::names::Has(game::Name(type), "FireRandomly");
    known[type] = {type->Index, is};
    return is;
}

Source At(const Agent& agent, double now) {
    if (!agent.ai || agent.role != neoai::Role::Suspect) return Source::Nobody;
    if (const auto found = g_shooters.find(agent.id); found != g_shooters.end()) {
        const Shooter& s = found->second;
        // A round since the burst is at somebody, and everybody is to hear it.
        if (s.on ? Ours(s) : now >= s.endedAt && now - s.endedAt < kJustNow && agent.fired == s.firedAfter) {
            return Source::Added;
        }
    }
    Source source = Source::Nobody;
    parts::Run(Part::RandomFire, "what the game has them do", [&] {
        const SDK::ACyberneticController* brain = BrainOf(agent);
        if (!brain) return;
        const SDK::UBaseCombatActivity* combat = brain->CombatActivity;
        if (!game::IsAlive(combat)) return;
        const SDK::FScriptedFireAt& fire = combat->CurrentScriptedFireAt;
        if (fire.TimeRemaining <= 0 || !fire.bInfiniteAmmo || fire.AccuracyPenaltyMultiplier != kPenalty) return;
        const auto* action = *reinterpret_cast<const SDK::FAIActionData* const*>(
            reinterpret_cast<const std::uint8_t*>(brain) + kCurrentAction);
        if (action && IsRandomFire(*action)) source = Source::Game;
    });
    return source;
}

bool Allows(SDK::UWorld* world, const Agent& self, double now) {
    // Should this fail there is none, which is what most levels have.
    bool allowed = false;
    parts::Run(Part::RandomFire, "the game's own random fire", [&] {
        Learn(world, now);
        allowed = Allowed();
        if ((allowed ? g_let : g_refused).insert(self.id).second) {
            Log("random fire: the game would have %s (%s) fire at random round them: %s", Who(self), self.archetype.c_str(),
                allowed                             ? "let, as this level has it"
                : g_rule.source == Source::Nobody ? "kept from it, this level has none"
                                                    : "kept from it until the civilians are ordered killed");
        }
    });
    return allowed;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    parts::Run(Part::RandomFire, "firing at random", [&] {
        Learn(world, now);
        const bool on = change && g_rule.source == Source::Added;
        if (!on && g_shooters.empty()) return;
        for (Agent* agent : roster.All()) {
            if (!agent->ai || agent->role != neoai::Role::Suspect) continue;
            if (!on) {
                if (const auto found = g_shooters.find(agent->id); found != g_shooters.end()) {
                    Stop(*agent, found->second, "switched off", true, now);
                }
                continue;
            }
            Shooter& s = g_shooters[agent->id];
            // Who they are is known once the roster entry they came from has been read.
            if (!s.drawn && agent->who.settled && !agent->archetype.empty()) Draw(*agent, s);
            Follow(world, *agent, s, now);
        }
    });
}

std::string Describe(const Agent& agent, double now) {
    const auto found = g_shooters.find(agent.id);
    if (found == g_shooters.end() || !found->second.one || agent.down) return {};
    const Shooter& s = found->second;
    if (s.on) return "firing at random";
    char text[120];
    if (s.against != Against::Nothing) {
        std::snprintf(text, sizeof text, "fires at random, but %s%s%s", rules::AgainstName(s.against),
                      s.against == Against::Busy ? ": " : "", s.against == Against::Busy ? s.doing.c_str() : "");
    } else {
        std::snprintf(text, sizeof text, "fires at random, in %.0f s", std::max(s.nextAt - now, 0.0));
    }
    return text;
}

std::string Report(const Roster& roster) {
    if (g_rule.source != Source::Added) return {};
    int ones = 0, up = 0;
    std::map<std::string, int> held;
    for (const Agent* agent : roster.All()) {
        const auto found = g_shooters.find(agent->id);
        if (found == g_shooters.end() || agent->down) continue;
        ++up;
        const Shooter& s = found->second;
        if (!s.one) continue;
        ++ones;
        if (s.against == Against::Nothing) continue;
        ++held[s.against == Against::Busy ? "busy with " + s.doing : rules::AgainstName(s.against)];
    }
    char text[200];
    std::snprintf(text, sizeof text,
                  "random fire: %d of the %d suspects up do it; so far %d bursts, %d rounds, %d stopped at once, %d with "
                  "no way clear", ones, up, g_bursts, g_rounds, g_cut, g_nowhere);
    std::string out = text;
    const char* next = "; now kept from it: ";
    for (const auto& [why, count] : held) {
        out += next + std::to_string(count) + " " + why;
        next = ", ";
    }
    return out;
}

void Reset() {
    g_rule = {};
    g_known = g_ordered = g_told = false;
    g_askedAt = -100;
    g_shooters.clear();
    g_refused.clear();
    g_let.clear();
    g_bursts = g_rounds = g_cut = g_nowhere = 0;
}

}  // namespace mod::aimless
