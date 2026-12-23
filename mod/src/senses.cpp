#include "senses.h"

#include <algorithm>
#include <cmath>

#include "config.h"
#include "game.h"

namespace mod::senses {
namespace {

constexpr double kForgetSightSeconds = 5.0;
constexpr float kFootstepRange = 800.0f;
constexpr float kQuietFootstepRange = 300.0f;
constexpr float kWalkingSpeed = 150.0f;

}  // namespace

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
    const neoai::Vec3 eyes = game::Eyes(self.actor);
    const neoai::Vec3 view = game::ViewDirection(self.actor);

    for (Agent* other : roster.All()) {
        if (other == &self || other->down || !IsThreat(self, *other)) continue;
        const float distance = game::Distance(eyes, other->location);
        if (distance > cfg.sightRange) continue;

        bool seen = false;
        // Within arm's reach nothing needs to be in front of the eyes.
        if (distance < 100.0f || game::BearingDegrees(view, self.location, other->location) <= cfg.sightHalfAngle) {
            const float visible = game::VisibleFraction(world, eyes, self.actor, other->actor);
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
            const float range = game::Crouched(other->actor) ? kQuietFootstepRange : kFootstepRange;
            const float speed = std::hypot(other->velocity.x, other->velocity.y);
            if (speed > kWalkingSpeed && distance < range) {
                neoai::Stimulus stimulus;
                stimulus.source = other->id;
                stimulus.sourceRole = other->role;
                stimulus.sense = neoai::Sense::Hearing;
                stimulus.noise = neoai::Noise::Footstep;
                stimulus.location = other->location;
                stimulus.time = now;
                stimulus.distance = distance;
                self.memory.Observe(stimulus);
            }
        }
    }
}

}  // namespace mod::senses
