#include "senses.h"

#include <algorithm>
#include <cmath>

#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::senses {
namespace {

constexpr double kForgetSightSeconds = 5.0;
constexpr float kFootstepRange = 800.0f;
constexpr float kQuietFootstepRange = 300.0f;
constexpr float kWalkingSpeed = 150.0f;
constexpr double kSamePlaceSeconds = 3.0;

// How far round and how far a character sees: what the game itself gives that AI, so that
// NeoAI is never blind where the stock AI is not. Someone already in view is held to the
// further radius.
struct Field {
    float halfAngle, find, keep;
};

Field FieldOf(const Agent& self) {
    const Config& cfg = Cfg();
    SDK::AController* controller = self.actor->Controller;
    if (self.ai && game::IsA(controller, SDK::ACyberneticController::StaticClass())) {
        const auto* sight = static_cast<SDK::ACyberneticController*>(controller)->SightConfig;
        if (game::IsAlive(sight) && sight->SightRadius > 0) {
            // The game rewrites these as an AI grows alert, and has been seen to leave the
            // angle at 0 while that AI still had someone in view; hence the floor.
            return {std::max(sight->PeripheralVisionAngleDegrees, cfg.sightHalfAngle), sight->SightRadius,
                    std::max(sight->LoseSightRadius, sight->SightRadius)};
        }
    }
    return {cfg.sightHalfAngle, cfg.sightRange, cfg.sightRange};
}

}  // namespace

void Hear(Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance, double now,
          bool hostile) {
    neoai::Stimulus stimulus;
    stimulus.source = source.id;
    stimulus.sourceRole = source.role;
    stimulus.sense = neoai::Sense::Hearing;
    stimulus.noise = noise;
    stimulus.location = at;
    stimulus.time = now;
    stimulus.distance = distance;
    stimulus.hostile = hostile;
    if (Cfg().senses) {
        const auto window = static_cast<std::uint64_t>(std::max(now, 0.0) / kSamePlaceSeconds);
        stimulus.location = neoai::HeardLocation(stimulus, neoai::MixSeed(neoai::MixSeed(self.id, source.id), window));
    }
    self.memory.Observe(stimulus);
}

bool IsFresh(const Agent& self, const Agent& other, double now) {
    const auto contact = self.memory.Recall(other.id, now);
    return !contact || now - std::max(contact->lastSeen, contact->lastHeard) > kForgetSightSeconds;
}

void Notice(Agent& self, const Agent& threat, bool fresh, double now) {
    if (fresh) {
        const float surprise = self.memory.Surprise(threat.id, self.location,
                                                    game::ViewDirection(self.actor), threat.location, now);
        if (surprise > self.Surprise(now)) {
            self.surprise = surprise;
            self.surpriseAt = now;
        }
        // A new engagement restarts the reaction clock; a second enemy does not.
        if (now - self.threatAt > kForgetSightSeconds) self.noticedAt = now;
    }
    self.threatAt = now;
}

void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now) {
    const Config& cfg = Cfg();
    const Field field = FieldOf(self);
    const neoai::Vec3 eyes = game::Eyes(self.actor);
    const neoai::Vec3 view = game::ViewDirection(self.actor);

    for (Agent* other : roster.All()) {
        if (other == &self || other->down || !IsThreat(self, *other)) continue;
        const float distance = game::Distance(eyes, other->location);
        const auto known = self.sights.find(other->id);
        const bool held = known != self.sights.end() && now - known->second.last < kForgetSightSeconds;

        bool seen = false;
        // Within arm's reach nothing needs to be in front of the eyes.
        if (distance < 100.0f ||
            (distance <= (held ? field.keep : field.find) &&
             game::BearingDegrees(view, self.location, other->location) <= field.halfAngle)) {
            float visible = game::VisibleFraction(world, eyes, self.actor, other->actor);
            // The game's eyes count a forearm or the top of a head: where it claims to have
            // them and the body shows nothing, look for those too.
            if (visible <= 0.05f) {
                const auto claim = self.denied.find(other->id);
                if (claim != self.denied.end() && claim->second.firstWanted >= 0 &&
                    game::Glimpsed(world, eyes, self.actor, other->actor)) {
                    visible = 0.06f;
                }
            }
            if (visible > 0.05f) {
                seen = true;
                const bool fresh = IsFresh(self, *other, now);
                Sight& sight = self.sights[other->id];
                if (now - sight.last > 0.6) {
                    sight.since = now;
                    // How far the gun has to come round, before the game starts bringing it.
                    const neoai::Vec3 to{other->location.x - eyes.x, other->location.y - eyes.y,
                                         other->location.z - eyes.z};
                    sight.offAngle = game::AngleDegrees(game::WeaponDirection(self.actor), to);
                }
                sight.visible = visible;
                sight.last = now;

                neoai::Stimulus stimulus;
                stimulus.source = other->id;
                stimulus.sourceRole = other->role;
                stimulus.sense = neoai::Sense::Sight;
                stimulus.location = other->location;
                stimulus.time = now;
                stimulus.distance = distance;
                stimulus.hostile = !other->compliant;
                self.memory.Observe(stimulus);
                Notice(self, *other, fresh, now);
            }
        }
        if (!seen) {
            // The first look since the game claimed them: what it found, for tuning.
            const auto claim = self.denied.find(other->id);
            if (cfg.sensesLog && claim != self.denied.end() && claim->second.firstWanted > self.lookedAt) {
                Log("senses: missed %s -> %s: %.0f cm of %.0f, bearing %.0f of %.0f, visible %.2f",
                    game::Name(self.actor).c_str(), game::Name(other->actor).c_str(), distance,
                    held ? field.keep : field.find, game::BearingDegrees(view, self.location, other->location),
                    field.halfAngle, game::VisibleFraction(world, eyes, self.actor, other->actor));
            }
            const float range = game::Crouched(other->actor) ? kQuietFootstepRange : kFootstepRange;
            const float speed = std::hypot(other->velocity.x, other->velocity.y);
            if (speed > kWalkingSpeed && distance < range) {
                Hear(self, *other, neoai::Noise::Footstep, other->location, distance, now);
            }
        }
    }
    self.lookedAt = now;
}

}  // namespace mod::senses
