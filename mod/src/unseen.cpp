#include "unseen.h"

#include <cmath>
#include <cstdio>
#include <unordered_map>

#include <neoai/names.h>
#include <neoai/tactics.h>

#include "aimless.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "perf.h"
#include "rooms.h"
#include "walls.h"

namespace mod::unseen {
namespace {

using neoai::Vec3;

constexpr float kBodyHeight = 90.0f;   // an actor's location above the floor it stands on
constexpr double kLookAgain = 0.25;    // s an answer about a place in view stands
constexpr double kSameString = 3.0;    // s: rounds at the same place within this are one string
constexpr float kSamePlace = 50.0f;    // cm
constexpr float kAtSomebody = 120.0f;  // cm: a point this near somebody's middle is on them
constexpr float kAlong = 500.0f;       // cm: where a round at nobody is said to go
constexpr double kInView = 0.5;        // s since one was last looked at

enum class Kind { Other, KickedDoor, LastSeen };

// Which of the game's actions that fire at a place this is. Asked a great many times over the
// same few classes.
Kind KindOf(const SDK::FAIActionData& action) {
    if (action.ActionType != SDK::EAIAction::Custom) return Kind::Other;
    const SDK::UClass* type = action.CustomActionClass;
    if (!type) return Kind::Other;
    static std::unordered_map<const void*, std::pair<int, Kind>> known;
    const auto found = known.find(type);
    if (found != known.end() && found->second.first == type->Index) return found->second.second;
    const std::string name = game::Name(type);
    const Kind kind = neoai::names::Has(name, "FireAtDoor")          ? Kind::KickedDoor
                      : neoai::names::Has(name, "FireAtLastSeenPos") ? Kind::LastSeen
                                                                     : Kind::Other;
    known[type] = {type->Index, kind};
    return kind;
}

bool IsZero(const SDK::FVector& v) { return v.X == 0 && v.Y == 0 && v.Z == 0; }

// The game's scripted fire as its combat activity holds it (docs/stock-ai/hooks.md).
struct Scripted {
    bool on = false;
    Vec3 at;
    float penalty = 0;
    bool endless = false;  // ammunition that is not taken from the magazine
};

Scripted ScriptedOf(const SDK::UBaseCombatActivity* combat) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(combat);
    Scripted out;
    if (*reinterpret_cast<const float*>(bytes + 0x270) <= 0) return out;
    const auto* at = reinterpret_cast<const SDK::FVector*>(bytes + 0x258);
    if (IsZero(*at)) return out;
    out.on = true;
    out.at = game::ToCore(*at);
    out.penalty = *reinterpret_cast<const float*>(bytes + 0x278);
    out.endless = bytes[0x280] != 0;
    return out;
}

// Whose doing the game's scripted fire is, by what it is aimed at.
std::string Whose(const Agent& shooter, const SDK::ACyberneticController* brain, const Scripted& fire, double now) {
    char text[200];
    switch (aimless::At(shooter, now)) {
        case neoai::aimless::Source::Added:
            return "RANDOM FIRE, added by NeoAI: at nobody, and nothing set it off";
        case neoai::aimless::Source::Game:
            return "RANDOM FIRE, the game's own (\"Fire Randomly\"): at nobody, and nothing set it off";
        case neoai::aimless::Source::Nobody: break;
    }
    const auto* door = brain->LastHeardDoorKick;
    if (game::IsAlive(door) && game::Distance(game::ToCore(door->GetDoorMidLocation()), fire.at) < 1) {
        std::snprintf(text, sizeof text, "the game's \"Fire At Kicked Door\": heard that door kicked %.1f s ago, "
                      "sounding %.0f cm off, %s", now - shooter.kick.at, shooter.kick.heard.distance,
                      walls::Between(shooter.kick.heard.path).c_str());
        return text;
    }
    const auto* targeting = brain->TargetingComponent;
    if (game::IsAlive(targeting) &&
        game::Distance(game::ToCore(targeting->LastKnownTargetPositionInLOS), fire.at) < 1) {
        return "the game's \"Suppressing Fire\": where their enemy was last in the open";
    }
    std::snprintf(text, sizeof text, "the game's own scripted fire, not its random fire (penalty %.0f, %s ammunition)",
                  fire.penalty, fire.endless ? "endless" : "real");
    return text;
}

}  // namespace

void HeardKick(Agent& self, SDK::AActor* door, const neoai::Heard& heard, double now) {
    self.kick = {door, door ? door->Index : -1, now, heard, false};
}

bool AtPlace(const SDK::FAIActionData& action) { return KindOf(action) != Kind::Other; }

bool Allows(SDK::UWorld* world, Agent& self, SDK::ACyberneticController* brain, const SDK::FAIActionData& action,
            double now) {
    const Kind kind = KindOf(action);
    if (kind == Kind::Other) return true;
    if (kind == Kind::KickedDoor) {
        const auto* door = brain->LastHeardDoorKick;
        if (!game::IsAlive(door)) return true;  // the action finds that out for itself
        Agent::Kick& kick = self.kick;
        const bool that = kick.door == door && kick.doorIndex == door->Index;
        if (that && neoai::MayFireAtDoor(kick.heard, now - kick.at)) return true;
        if (Cfg().log && !kick.told) {
            kick.told = true;
            Log("out of view: %s may not fire at a door kicked in: %s", game::Name(self.actor).c_str(),
                !that ? "they never heard it, or have heard another since"
                      : (now - kick.at > neoai::GetTuning().cover.kickedDoorSeconds
                             ? "that was a while ago"
                             : "too far off or shut away (" + walls::Between(kick.heard.path) + ")").c_str());
        }
        return false;
    }
    const auto* targeting = brain->TargetingComponent;
    if (!game::IsAlive(targeting) || IsZero(targeting->LastKnownTargetPositionInLOS)) return true;
    if (now >= self.lastOpenAt && now - self.lastOpenAt < kLookAgain) return self.lastOpen;
    if (!perf::HasTraces(1, Cfg().traceBudget)) return false;
    self.lastOpenAt = now;
    self.lastOpen = game::ClearLine(world, game::Eyes(self.actor),
                                    game::ToCore(targeting->LastKnownTargetPositionInLOS), self.actor,
                                    targeting->LastTrackedTarget);
    return self.lastOpen;
}

std::string Cause(const Agent& self, const neoai::Contact& contact, bool bySound, double now) {
    char text[200];
    if (!bySound) {
        std::snprintf(text, sizeof text, "saw them there %.1f s ago", now - contact.lastSeen);
        return text;
    }
    const auto heard = self.heardOf.find(contact.id);
    if (heard == self.heardOf.end()) return "heard them";
    const Agent::HeardOf& of = heard->second;
    std::snprintf(text, sizeof text, "heard %s %.1f s ago, %.0f cm off, sounding %.0f, %s", neoai::SoundName(of.heard.kind),
                  now - of.at, of.off, of.heard.distance, walls::Between(of.heard.path).c_str());
    return text;
}

void Fired(SDK::UWorld* world, Roster& roster, Agent& shooter, const Vec3& out, double now) {
    if (!Cfg().log || !shooter.ai) return;
    auto* brain = static_cast<SDK::ACyberneticCharacter*>(shooter.actor)->GetCyberneticsController();
    if (!game::IsAlive(brain)) return;
    const Vec3 eyes = game::Eyes(shooter.actor);
    const SDK::UBaseCombatActivity* combat = brain->CombatActivity;
    const Scripted fire = game::IsAlive(combat) ? ScriptedOf(combat) : Scripted{};
    Vec3 at;
    std::string why;
    if (shooter.blind.active) {
        if (shooter.blind.fired > 0) return;
        at = shooter.blind.aim;
        why = shooter.blind.about.empty() ? "a staged string" : shooter.blind.about;
    } else {
        // At somebody, most likely: whom the game is on, or was.
        const auto* targeting = brain->TargetingComponent;
        SDK::AReadyOrNotCharacter* target = nullptr;
        if (game::IsAlive(targeting)) {
            target = targeting->TrackedTarget;
            if (!target && !fire.on) target = targeting->LastTrackedTarget;
        }
        if (!game::IsAlive(target)) target = nullptr;
        const auto inView = [&](const Agent& other) {
            const auto sight = shooter.sights.find(other.id);
            return (sight != shooter.sights.end() && now - sight->second.last < kInView) ||
                   game::VisibleFraction(world, eyes, shooter.actor, other.actor) > 0;
        };
        if (const Agent* other = roster.Find(target); other && inView(*other)) return;
        // The game puts a hostage to death by this same scripted fire, at their head.
        if (fire.on && aimless::At(shooter, now) == neoai::aimless::Source::Nobody) {
            for (const Agent* other : roster.All()) {
                if (other != &shooter && game::Distance(other->location, fire.at) < kAtSomebody && inView(*other)) return;
            }
        }
        if (fire.on) {
            at = fire.at;
            why = Whose(shooter, brain, fire, now);
        } else if (target) {
            at = game::Location(target);
            why = "the game's trigger, at " + game::Name(target) + ", whom they do not see";
        } else {
            at = {eyes.x + out.x * kAlong, eyes.y + out.y * kAlong, eyes.z + out.z * kAlong};
            why = "the game's trigger with nobody to shoot at (the place is 5 m along the barrel)";
        }
    }
    if (now >= shooter.unseenAt && now - shooter.unseenAt < kSameString &&
        game::Distance(at, shooter.unseenPlace) < kSamePlace) {
        shooter.unseenAt = now;
        return;
    }
    shooter.unseenAt = now;
    shooter.unseenPlace = at;
    walls::Line line;
    line.at = line.from = at;
    neoai::SoundPath path;
    path.distance = game::Distance(shooter.location, at);
    walls::Measure(world, shooter, line, path, [](const neoai::SoundPath&) { return false; });
    Log("out of view: %s (%s, %s) fires at a place %.0f cm off and %.0f cm above their own floor, %s, %s; %s",
        game::Name(shooter.actor).c_str(), shooter.archetype.c_str(), neoai::SkillName(shooter.skill), path.distance,
        at.z - (shooter.location.z - kBodyHeight),
        rooms::OtherFloor(shooter.location, at) ? "ANOTHER STOREY" : "the same storey", walls::Between(path).c_str(),
        why.c_str());
}

}  // namespace mod::unseen
