#include "targeting.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::targeting {
namespace {

// A character whose own last look is older than this gets no new veto: the trace budget
// may have put them off, and what has not been looked for cannot be called unseen.
constexpr double kOverdueSeconds = 0.6;
// Flickering: hidden again this soon after being given back.
constexpr double kQuickSeconds = 0.5;
constexpr float kVeto = 1000.0f;
constexpr float kVetoed = -500.0f;  // below this an entry is one we have hidden
constexpr int kMaxEntries = 128;

struct Stats {
    long ticks = 0;
    long claimed = 0;       // stock had a live threat in view...
    long unseen = 0;        // ...that NeoAI had not seen lately
    long vetoes = 0, lifts = 0, quick = 0;
    long investigators = 0;
    long positions = 0;     // believed position written where the game kept one
    long moved = 0;         // the game's "where are they" answered with the believed place
    long looksAway = 0;     // head tracking refused
    long trackedUnseen = 0; // tracking someone NeoAI has not seen
    long omniscient = 0;    // the game's position on top of the truth of someone unseen
} g_stats;

bool Damaged(const SDK::ACyberneticController* brain, const SDK::AReadyOrNotCharacter* other) {
    const auto& map = brain->DamagedBy;  // value: seconds since the damage
    for (int i = 0; i < std::min(map.NumAllocated(), kMaxEntries); ++i) {
        if (map.IsValidIndex(i) && map[i].First == other) return map[i].Second < 1.0f;
    }
    return false;
}

// Someone whose whereabouts the stock AI is not to know: a threat still in play that `self`
// has lately looked for and not seen.
bool Hidden(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now) {
    return self.Active() && other.Active() && IsThreat(self, other) && now - self.lookedAt <= kOverdueSeconds &&
           !Sees(self, other, brain, now);
}

bool IsZero(const SDK::FVector& v) {
    return v.X == 0 && v.Y == 0 && v.Z == 0;
}

void LogChange(const char* what, const Agent& self, const Agent& other, double now) {
    if (!Cfg().sensesLog) return;
    const auto sight = self.sights.find(other.id);
    Log("senses: %s %s -> %s (last seen %.2f s ago, %.0f cm)", what, game::Name(self.actor).c_str(),
        game::Name(other.actor).c_str(), sight == self.sights.end() ? -1.0 : now - sight->second.last,
        game::Distance(self.location, other.location));
}

// Where the game claims a sighting NeoAI has not had: how NeoAI's eyes differ from the game's.
void LogClaim(const Agent& self, const Agent& other, float value, double now) {
    SDK::UWorld* world = game::World();
    if (!world) return;
    const neoai::Vec3 eyes = game::Eyes(self.actor);
    const auto sight = self.sights.find(other.id);
    Log("senses: claim %s -> %s unseen: in view %.2f s, bearing %.0f, %.0f cm, visible %.2f, last seen %.2f s ago",
        game::Name(self.actor).c_str(), game::Name(other.actor).c_str(), value,
        game::BearingDegrees(game::ViewDirection(self.actor), self.location, other.location),
        game::Distance(eyes, other.location), game::VisibleFraction(world, eyes, self.actor, other.actor),
        sight == self.sights.end() ? -1.0 : now - sight->second.last);
}

// The veto. Given back the moment NeoAI sees them; imposed only after a look, made since the
// game first claimed them, has found nothing.
void Vet(Roster& roster, Agent& self, SDK::ACyberneticController* brain, SDK::UTargetingComponent* targeting,
         double now, bool act) {
    auto& seen = targeting->CharactersSeen;  // value: seconds in view
    for (int i = 0; i < std::min(seen.NumAllocated(), kMaxEntries); ++i) {
        if (!seen.IsValidIndex(i)) continue;
        Agent* other = roster.Find(seen[i].First);
        if (!other || other == &self) continue;
        float& value = seen[i].Second;
        const bool vetoed = value < kVetoed;
        const bool threat = other->Active() && IsThreat(self, *other);
        const bool sees = !threat || Sees(self, *other, brain, now);

        if (threat) {
            ++g_stats.claimed;
            if (!sees) ++g_stats.unseen;
        }
        bool hide = false;
        auto entry = self.denied.find(other->id);
        if (sees || !self.Active()) {
            if (entry != self.denied.end()) entry->second.firstWanted = -100;
        } else {
            if (entry == self.denied.end()) entry = self.denied.emplace(other->id, Agent::Denied{}).first;
            Agent::Denied& denial = entry->second;
            if (denial.firstWanted < 0) {
                denial.firstWanted = now;
                self.nextSense = std::min(self.nextSense, now);  // look for them at once
                if (Cfg().sensesLog) LogClaim(self, *other, value, now);
            }
            hide = vetoed || self.lookedAt > denial.firstWanted;
        }

        if (!act) {
            if (vetoed) value += kVeto;  // switched off: give it back
        } else if (hide && !vetoed) {
            value -= kVeto;
            ++g_stats.vetoes;
            Agent::Denied& denial = entry->second;
            if (now - denial.liftedAt < kQuickSeconds) ++g_stats.quick;
            denial.since = now;
            LogChange("hide", self, *other, now);
        } else if (!hide && vetoed) {
            value += kVeto;
            ++g_stats.lifts;
            if (entry != self.denied.end()) entry->second.liftedAt = now;
            LogChange("show", self, *other, now);
        }
    }
}

// An investigator given an instigator walks to where that character really is. Taken from the
// activity while they are unseen, it goes to where the noise was heard.
void Investigator(Roster& roster, Agent& self, SDK::ACyberneticController* brain, double now, bool act) {
    auto* activity = brain->InvestigateStimulusActivity;
    if (!game::IsAlive(activity)) return;
    if (SDK::AReadyOrNotCharacter* quarry = activity->Instigator) {
        const Agent* other = roster.Find(quarry);
        if (!other || !Hidden(self, *other, brain, now)) return;
        ++g_stats.investigators;
        if (!act) return;
        self.heldActivity = activity;
        self.heldActivityIndex = activity->Index;
        self.heldQuarry = other->id;
        activity->Instigator = nullptr;
        LogChange("forget the quarry", self, *other, now);
    } else if (self.heldQuarry && self.heldActivity == activity &&
               game::IsAlive(self.heldActivity, self.heldActivityIndex)) {
        const Agent* other = roster.ById(self.heldQuarry);
        if (act && !(other && Sees(self, *other, brain, now))) return;
        if (other) activity->Instigator = other->actor;
        self.heldQuarry = 0;
    }
}

}  // namespace

bool Sees(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now) {
    const auto sight = self.sights.find(other.id);
    if (sight != self.sights.end() && now - sight->second.last < Cfg().lostSightSeconds) return true;
    return brain && Damaged(brain, other.actor);
}

void Before(Roster& roster, Agent& self, SDK::ACyberneticController* brain, SDK::UTargetingComponent* targeting,
            double now, bool act) {
    ++g_stats.ticks;
    self.targetedAt = now;
    Vet(roster, self, brain, targeting, now, act);
    Investigator(roster, self, brain, now, act);
}

void After(Roster& roster, Agent& self, SDK::ACyberneticController* brain, SDK::UTargetingComponent* targeting,
           double now, bool act) {
    if (!self.Active()) return;
    if (const SDK::AReadyOrNotCharacter* tracked = targeting->TrackedTarget) {
        const Agent* other = roster.Find(tracked);
        if (other && Hidden(self, *other, brain, now)) ++g_stats.trackedUnseen;
        return;  // what is in view is where it is
    }
    SDK::FVector& kept = targeting->LastKnownTargetPosition;
    if (IsZero(kept)) return;

    // Whom that position is about: the last one tracked, else the newest threat we know of.
    std::optional<neoai::Contact> contact;
    const Agent* about = roster.Find(targeting->LastTrackedTarget);
    if (about && about->Active() && IsThreat(self, *about)) {
        if (!Hidden(self, *about, brain, now)) return;
        contact = self.memory.Recall(about->id, now);
    }
    if (!contact) {
        for (const neoai::Contact& known : self.memory.Contacts(now)) {
            about = roster.ById(known.id);
            if (!about || !about->Active() || !IsThreat(self, *about)) continue;
            if (!Hidden(self, *about, brain, now)) return;
            contact = known;
            break;
        }
    }
    if (!contact) return;  // nothing to go on: the game's own stays

    const SDK::FVector believed = game::ToGame(contact->believedLocation);
    if (game::Distance(game::ToCore(kept), about->location) < 30.0f &&
        game::Distance(contact->believedLocation, about->location) > 100.0f) {
        ++g_stats.omniscient;
    }
    if (!act || game::Distance(game::ToCore(kept), contact->believedLocation) < 1.0f) return;
    kept = believed;
    if (!IsZero(targeting->LastKnownEnemyPosition)) targeting->LastKnownEnemyPosition = believed;
    ++g_stats.positions;
}

void Position(Agent& self, const Agent& other, const SDK::ACyberneticController* brain, SDK::FVector& where,
              double now) {
    if (!Hidden(self, other, brain, now)) return;
    const auto contact = self.memory.Recall(other.id, now);
    if (!contact) return;
    // Keeps whatever the game added to the character's own position (a height).
    where.X += contact->believedLocation.x - other.location.x;
    where.Y += contact->believedLocation.y - other.location.y;
    where.Z += contact->believedLocation.z - other.location.z;
    ++g_stats.moved;
}

bool MayLookAt(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now) {
    if (!Hidden(self, other, brain, now)) return true;
    ++g_stats.looksAway;
    return false;
}

void Restore(Roster& roster) {
    for (Agent* agent : roster.All()) {
        if (!agent->ai || !game::IsAlive(agent->actor, agent->index)) continue;
        auto* controller = agent->actor->Controller;
        if (!game::IsA(controller, SDK::ACyberneticController::StaticClass())) continue;
        auto* brain = static_cast<SDK::ACyberneticController*>(controller);
        auto* targeting = brain->TargetingComponent;
        if (game::IsAlive(targeting)) {
            auto& seen = targeting->CharactersSeen;
            for (int i = 0; i < std::min(seen.NumAllocated(), kMaxEntries); ++i) {
                if (seen.IsValidIndex(i) && seen[i].Second < kVetoed) seen[i].Second += kVeto;
            }
        }
        auto* activity = brain->InvestigateStimulusActivity;
        if (agent->heldQuarry && activity == agent->heldActivity && game::IsAlive(activity) && !activity->Instigator) {
            if (const Agent* other = roster.ById(agent->heldQuarry)) activity->Instigator = other->actor;
        }
        agent->heldQuarry = 0;
        agent->denied.clear();
    }
}

std::string Report() {
    if (!g_stats.ticks) return {};
    char line[320];
    snprintf(line, sizeof line,
             "senses: %ld targeting ticks, %ld threats the game had in view (%ld unseen by NeoAI), hidden %ld, "
             "shown %ld, flickers %ld, investigators %ld, positions %ld, moved %ld, looks refused %ld, "
             "tracked unseen %ld, on the truth %ld",
             g_stats.ticks, g_stats.claimed, g_stats.unseen, g_stats.vetoes, g_stats.lifts, g_stats.quick,
             g_stats.investigators, g_stats.positions, g_stats.moved, g_stats.looksAway, g_stats.trackedUnseen,
             g_stats.omniscient);
    g_stats = {};
    return line;
}

void Reset() {
    g_stats = {};
}

}  // namespace mod::targeting
