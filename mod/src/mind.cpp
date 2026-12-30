#include "mind.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include <neoai/tuning.h>

#include "config.h"
#include "game.h"
#include "log.h"
#include "resolve.h"
#include "senses.h"

namespace mod::mind {
namespace {

constexpr float kAllyRange = 800.0f;
constexpr float kAimedRange = 2500.0f;
constexpr float kAimedDegrees = 6.0f;
constexpr float kBehindRange = 500.0f;
constexpr float kBehindDegrees = 110.0f;
constexpr double kStillAwareSeconds = 5.0;  // how long a threat counts as present
constexpr float kScreamStress = 0.75f;
constexpr double kScreamEverySeconds = 12.0;
constexpr double kRealScreamSeconds = 4.0;
constexpr float kNearlyGaveUp = 0.5f;  // log odds: this much less will, and they would have
constexpr float kWatchedDegrees = 45.0f;  // the player sees a gun on them this far off the middle of the screen

int g_surrenders = 0;

void ReconsiderSurrender(SDK::UWorld* world, Roster& roster, Agent& self, double now, bool change) {
    // You cannot give up to someone you do not know is there.
    if (now - self.threatAt > kStillAwareSeconds) {
        self.surrenderOdds = 0;
        return;
    }
    const float surprise = self.Surprise(now);
    if (now - self.noticedAt < self.noticeSeconds) return;

    neoai::SurrenderInput input;
    input.role = self.role;
    input.skill = self.skill;
    input.surprise = surprise;
    input.stress = self.stress;
    input.health = self.health;
    input.morale = self.morale;

    const neoai::Vec3 view = game::ViewDirection(self.actor);
    std::string pressure;  // who is leaning on them, for the trace
    for (const Agent* other : roster.All()) {
        if (other == &self || !other->Active()) continue;
        const float distance = game::Distance(self.location, other->location);
        if (other->role == self.role) {
            if (distance < kAllyRange) ++input.nearbyAllies;
            continue;
        }
        if (!IsThreat(self, *other)) continue;

        const auto sight = self.sights.find(other->id);
        if (sight != self.sights.end() && now - sight->second.last < 1.0) ++input.visibleThreats;

        const bool behind = game::BearingDegrees(view, self.location, other->location) > kBehindDegrees;
        if (distance > kAimedRange) continue;
        // Nobody they have neither seen nor heard of late holds them up, however close.
        const auto contact = self.memory.Recall(other->id, now);
        const double sensed = contact ? std::max(contact->lastSeen, contact->lastHeard) : -1.0;
        if (sensed < 0 || now - sensed > kStillAwareSeconds) continue;
        const neoai::Vec3 theirEyes = game::Eyes(other->actor);
        const bool aiming = game::BearingDegrees(game::ViewDirection(other->actor), other->location,
                                                 self.location) < kAimedDegrees;
        const bool close = behind && distance < kBehindRange;
        if ((!aiming && !close) || !game::ClearLine(world, theirEyes, game::Eyes(self.actor), other->actor, self.actor))
            continue;
        if (aiming) input.aimedAt = true;
        if (behind) input.threatBehind = true;
        if (Cfg().trace && !self.surrenderLatched) {
            char note[128];
            snprintf(note, sizeof note, " %s(%.0fcm%s%s)", game::Name(other->actor).c_str(), distance,
                     aiming ? " aiming" : "", behind ? " behind" : "");
            pressure += note;
        }
    }

    const Gun gun = ReadGun(self, now);
    input.outOfAmmo = gun.weapon && gun.total == 0;

    // The stock AI already gives up in ordinary stand-offs (a shout, then its own scoring).
    // What it has no notion of is being caught out, so that is all NeoAI adds.
    if (surprise < Cfg().surrenderSurprise && !input.threatBehind && !input.outOfAmmo && self.morale > 0.35f) {
        self.surrenderOdds = 0;
        return;
    }
    // What it takes goes by the difficulty and by the will they have.
    input.penalty = resolve::SurprisePenalty(world, self);
    self.surrenderOdds = neoai::SurrenderChance(input);
    if (!neoai::WouldSurrender(input, neoai::MixSeed(self.id, 0x6e657276))) {
        // Near enough to it that it was their will that held.
        neoai::SurrenderInput easy = input;
        easy.penalty = std::min(0.0f, input.penalty - kNearlyGaveUp);
        if (change && neoai::WouldSurrender(easy, neoai::MixSeed(self.id, 0x6e657276))) {
            resolve::Refused(world, roster, self, now);
        }
        return;
    }

    if (!change) return;
    self.surrenderLatched = true;
    ++g_surrenders;
    Log("SURRENDER %s (%s): odds %.0f%%, surprise %.2f, stress %.2f, threats %d, allies %d, aimed %d, behind %d",
        game::Name(self.actor).c_str(), self.archetype.c_str(), self.surrenderOdds * 100, surprise, self.stress,
        input.visibleThreats, input.nearbyAllies, input.aimedAt, input.threatBehind);
    if (!pressure.empty()) Log("  held up by:%s", pressure.c_str());
    self.Decide(now, "SURRENDER");
    static_cast<SDK::ACyberneticCharacter*>(self.actor)->Surrender();
}

// Others of their side with them while the police are about (neoai/core.h, Company): each
// one who joins takes some stress away and lifts them, theirs and the game's, and while they
// stay it wears off faster.
void Gather(SDK::UWorld* world, Roster& roster, Agent& self, float seconds, double now) {
    const auto& c = neoai::GetTuning().company;
    const double since = now - self.threatAt;
    if (!Cfg().company || since > c.contactSeconds) {
        self.company = 0;
        if (since > c.forgetSeconds) self.joined.clear();
        return;
    }
    int count = 0;
    for (const Agent* other : roster.All()) {
        if (other == &self || !other->ai || other->role != self.role || !other->Active() || other->surrenderLatched) continue;
        const float distance = game::Distance(self.location, other->location);
        if (distance > std::max(c.awareCm, c.nearCm)) continue;
        const auto seen = self.others.find(other->id);
        const float ago = seen != self.others.end() ? static_cast<float>(now - seen->second.last) : -1.0f;
        // Seen lately they count as it is; the line is only asked about for one who is not.
        bool together = neoai::InCompany(distance, false, ago);
        if (!together && distance <= c.nearCm) {
            together = neoai::InCompany(
                distance, game::ClearLine(world, game::Eyes(self.actor), game::Eyes(other->actor), self.actor, other->actor),
                ago);
        }
        if (!together) continue;
        ++count;
        if (static_cast<int>(self.joined.size()) >= static_cast<int>(c.most) || !self.joined.insert(other->id).second) continue;
        const float morale = self.morale, stress = self.stress;
        self.morale = neoai::ApplyMorale(self.morale, neoai::MoraleEvent::AllyArrived, self.skill);
        if (Cfg().stress) self.stress = neoai::ArrivalStress(self.stress);
        // The game's own morale too: its surrender is weighed by it.
        SDK::UMoraleComponent::IncreaseMoraleOnCharacter(static_cast<SDK::ACyberneticCharacter*>(self.actor),
                                                         neoai::GetTuning().morale.allyArrived,
                                                         game::MakeName(L"NeoAICompany"));
        if (Cfg().trace) {
            Log("company: %s joined by %s at %.0f cm, stress %.2f -> %.2f, morale %.2f -> %.2f",
                game::Name(self.actor).c_str(), game::Name(other->actor).c_str(), distance, stress, self.stress, morale,
                self.morale);
        }
    }
    self.company = neoai::CompanyCounted(count);
    if (Cfg().stress) self.stress = neoai::CompanyStress(self.stress, count, seconds);
    self.morale = neoai::CompanyMorale(self.morale, count, seconds);
}

}  // namespace

void Stress(Agent& agent, neoai::StressEvent event, float distance) {
    if (!agent.Feels() || agent.down) return;
    agent.stress = neoai::ApplyStress(agent.stress, event, distance, agent.skill);
}

void Morale(Agent& agent, neoai::MoraleEvent event) {
    if (!agent.ai || agent.down) return;
    const bool fall = event == neoai::MoraleEvent::AllyDown || event == neoai::MoraleEvent::AllySurrendered;
    if (agent.role == neoai::Role::Suspect && fall) {
        // It may break them, leave them cold or rally them: drawn each time.
        const float before = agent.morale;
        agent.morale = neoai::ApplyFall(agent.morale, event, agent.traits, agent.Seed());
        if (Cfg().trace) {
            Log("fall: %s (%s) sees a friend %s, morale %.2f -> %.2f", game::Name(agent.actor).c_str(),
                neoai::FactionName(agent.traits.faction),
                event == neoai::MoraleEvent::AllyDown ? "go down" : "give up", before, agent.morale);
        }
        return;
    }
    agent.morale = neoai::ApplyMorale(agent.morale, event, agent.skill);
}

bool GiveUp(Agent& agent, double now, const char* why) {
    if (!agent.ai || !agent.Active() || agent.surrenderLatched) return false;
    agent.surrenderLatched = true;
    ++g_surrenders;
    Log("SURRENDER %s (%s): %s, morale %.2f, stress %.2f", game::Name(agent.actor).c_str(), agent.archetype.c_str(), why,
        agent.morale, agent.stress);
    agent.Decide(now, "SURRENDER");
    static_cast<SDK::ACyberneticCharacter*>(agent.actor)->Surrender();
    return true;
}

void ThinkPlayer(SDK::UWorld* world, const Roster& roster, Agent& player, float seconds) {
    if (!player.Feels() || player.down) {
        player.stress = player.suppression = 0;
        return;
    }
    player.stress = neoai::DecayStress(player.stress, seconds, player.skill);
    player.suppression = neoai::DecaySuppression(player.suppression, seconds, player.traits.composure);
    for (const Agent* other : roster.All()) {
        if (!other->ai || !other->Active() || !IsThreat(*other, player) || other->role != neoai::Role::Suspect ||
            !game::IsAlive(other->actor, other->index) || !duel::GunOnThem(*other, player) ||
            game::BearingDegrees(game::ViewDirection(player.actor), player.location, other->location) > kWatchedDegrees ||
            !game::ClearLine(world, game::Eyes(player.actor), game::Eyes(other->actor), player.actor, other->actor)) {
            continue;
        }
        player.stress = neoai::AimedAtStress(player.stress, seconds, player.skill);
        break;
    }
}

void Think(SDK::UWorld* world, Roster& roster, Agent& agent, float seconds, double now, bool change) {
    if (!agent.ai || agent.down) return;
    auto* cybernetic = static_cast<SDK::ACyberneticCharacter*>(agent.actor);

    agent.stress = neoai::DecayStress(agent.stress, seconds, agent.skill);
    agent.morale = neoai::RecoverMorale(agent.morale, seconds);
    agent.suppression = neoai::DecaySuppression(agent.suppression, seconds, agent.traits.composure);
    // Looking down somebody's barrel (duel.cpp).
    if (agent.Active() && agent.duel.under != 0) {
        agent.stress = neoai::AimedAtStress(agent.stress, seconds, agent.skill);
    }

    // Flashed or stunned, nobody gathers themselves: the muster time waits.
    if (agent.Impairment() > 0) agent.memory.Stun(now);
    UpdateAim(agent, now, change);

    if (agent.Surprise(now) > 0.6f && now - agent.surprisedAt > 10.0) {
        agent.surprisedAt = now;
        Stress(agent, neoai::StressEvent::Surprised, 0);
    }

    // The game raises its own value for gunshots, yells, stuns and more: suspects' only, by the
    // same whatever their skill level. NeoAI counts all of those itself, for everyone alike.
    const float theirs = cybernetic->Stress;
    // While ours is written over it, keep what the game's own would be: its changes since.
    if (agent.gameStress >= 0) {
        agent.gameStress = std::clamp(agent.gameStress + theirs - agent.writtenStress, 0.0f, 1.0f);
    }
    // Switched off, the game's value is the truth.
    if (!Cfg().stress) agent.stress = agent.gameStress >= 0 ? agent.gameStress : theirs;
    if (change) Gather(world, roster, agent, seconds, now);
    if (change && Cfg().stress && Cfg().shareStress) {
        if (agent.gameStress < 0) agent.gameStress = theirs;
        cybernetic->Stress = agent.writtenStress = agent.stress;
    } else if (agent.gameStress >= 0) {
        // Insert, Stress=0 or ShareStress=0: give the game its own value back.
        cybernetic->Stress = agent.writtenStress = agent.gameStress;
        agent.gameStress = -1;
    } else {
        agent.writtenStress = theirs;
    }

    // A terrified civilian screams, and that spreads.
    if (agent.role == neoai::Role::Civilian && agent.stress > kScreamStress && now - agent.screamAt > kScreamEverySeconds &&
        now - agent.screamedAt > kRealScreamSeconds) {  // not on top of a cry the game has just made
        agent.screamAt = agent.screamedAt = now;
        for (Agent* other : roster.All()) {
            if (other != &agent) {
                Stress(*other, neoai::StressEvent::ScreamNearby, game::Distance(agent.location, other->location));
            }
        }
    }

    if (agent.role == neoai::Role::Suspect && Cfg().surpriseSurrender && !agent.compliant && !agent.surrenderLatched) {
        ReconsiderSurrender(world, roster, agent, now, change);
    }
}

bool CivilianSurrender(Roster& roster, Agent& self, double now) {
    if (!self.ai || !self.Active() || self.surrenderLatched) return false;
    const float surprise = self.Surprise(now);
    if (now - self.noticedAt < self.noticeSeconds) return false;

    neoai::SurrenderInput input;
    input.role = self.role;
    input.skill = self.skill;
    input.surprise = surprise;
    input.stress = self.stress;
    input.health = self.health;
    input.morale = self.morale;
    const neoai::Vec3 view = game::ViewDirection(self.actor);
    for (const auto& [id, sight] : self.sights) {
        if (now - sight.last >= 1.0) continue;
        const Agent* other = roster.ById(id);
        if (!other || !other->Active() || !IsThreat(self, *other) || !game::IsAlive(other->actor, other->index)) continue;
        ++input.visibleThreats;
        if (game::BearingDegrees(game::ViewDirection(other->actor), other->location, self.location) < kAimedDegrees) {
            input.aimedAt = true;
        }
        if (game::BearingDegrees(view, self.location, other->location) > kBehindDegrees) input.threatBehind = true;
    }
    self.surrenderOdds = neoai::SurrenderChance(input);
    if (!neoai::WouldSurrender(input, neoai::MixSeed(self.id, 0x636f6d70))) return false;

    self.surrenderLatched = true;
    ++g_surrenders;
    Log("SURRENDER civilian %s (%s): odds %.0f%%, stress %.2f, officers in view %d, aimed %d, behind %d",
        game::Name(self.actor).c_str(), self.archetype.c_str(), self.surrenderOdds * 100, self.stress,
        input.visibleThreats, input.aimedAt, input.threatBehind);
    self.Decide(now, "SURRENDER");
    static_cast<SDK::ACyberneticCharacter*>(self.actor)->Surrender();
    return true;
}

int Surrenders() {
    return g_surrenders;
}

void Reset() {
    g_surrenders = 0;
}

}  // namespace mod::mind
