#include "senses.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include <neoai/tuning.h>

#include "config.h"
#include "game.h"
#include "log.h"
#include "resolve.h"
#include "rooms.h"

namespace mod::senses {
namespace {

constexpr double kForgetSightSeconds = 5.0;
constexpr float kOnTheMove = 20.0f;     // cm/s: slower than this makes no steps
constexpr double kSamePlaceSeconds = 3.0;
constexpr double kSayAgain = 10.0;      // s before the same pair's noises are logged again
constexpr float kAroundRange = 2500.0f;  // friends and civilians further off are not looked for
constexpr double kOutOfView = 0.6;      // s unseen after which they come into view anew
constexpr double kLookEvery = 0.2;      // about how long there is between two looks
constexpr float kAtTheDoor = 200.0f;     // cm: a door this near to where one is broken in is the one
constexpr float kOfTheDoor = 60.0f;      // its frame and its other leaf are within this of its middle
constexpr float kLockHeight = 100.0f;
constexpr float kReadyDegrees = 15.0f;  // a raised gun this near where they appear was waiting for them

// What became of the noises the stock AI was about to act on, for the log.
struct Tally {
    int plain = 0, faint = 0, kept = 0;
} g_tally;
struct Said {
    neoai::Hearing how;
    double at;
};
std::map<std::uint64_t, Said> g_said;

neoai::Sighting SightingBy(const Agent& self, float surprise) {
    neoai::Sighting s;
    s.difficulty = resolve::Level();
    s.skill = self.skill;
    s.surprise = surprise;
    s.stress = self.stress;
    s.drugged = self.traits.drugged;
    return s;
}

// Whether they were waiting for whoever has just appeared `offAngle` from where their gun
// points: it is up and on the place, or they lie in wait and look that way.
bool WasReady(const Agent& self, const neoai::Vec3& to, float offAngle) {
    if (self.ambush.phase == ambush::Phase::Holding || self.ambush.phase == ambush::Phase::Sprung) {
        return game::AngleDegrees(game::ViewDirection(self.actor), to) <= 2 * kReadyDegrees;
    }
    return (self.actor->bAiming || self.actor->bIsStrafing) && offAngle <= kReadyDegrees &&
           game::IsAlive(self.actor->GetEquippedWeapon());
}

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

neoai::SoundPath OpenPath(const Agent& self, const neoai::Vec3& at) {
    neoai::SoundPath path;
    path.distance = game::Distance(self.location, at);
    path.background = self.noise;
    return path;
}

neoai::SoundPath PathOf(SDK::UWorld* world, const Agent& self, const walls::Line& line,
                        const std::function<bool(const neoai::SoundPath&)>& lost) {
    neoai::SoundPath path = OpenPath(self, line.at);
    walls::Measure(world, self, line, path, lost);
    return path;
}

neoai::Heard Hears(SDK::UWorld* world, const Agent& self, neoai::SoundKind kind, const walls::Line& line) {
    const neoai::Heard open = neoai::HowHeard(kind, OpenPath(self, line.at));
    if (open.how == neoai::Hearing::Nothing) return open;
    return neoai::HowHeard(kind, PathOf(world, self, line, [kind](const neoai::SoundPath& path) {
        return neoai::HowHeard(kind, path).how == neoai::Hearing::Nothing;
    }));
}

neoai::Heard Hears(SDK::UWorld* world, const Agent& self, neoai::SoundKind kind, const neoai::Vec3& at,
                   const neoai::Vec3& from, SDK::AActor* maker) {
    walls::Line line;
    line.at = at;
    line.from = from;
    line.maker = maker;
    line.again = kind == neoai::SoundKind::Bang;
    return Hears(world, self, kind, line);
}

walls::Line DoorLine(SDK::UWorld* world, const neoai::Vec3& at, SDK::AActor* maker) {
    walls::Line line;
    line.at = at;
    line.maker = maker;
    line.own = kOfTheDoor;
    float nearest = kAtTheDoor;
    neoai::Vec3 middle = at;
    for (const rooms::Way& way : rooms::Get(world).ways) {
        const float off = std::hypot(way.middle.x - at.x, way.middle.y - at.y);
        if (off >= nearest || std::fabs(way.middle.z - at.z) > kAtTheDoor || !way.door ||
            !game::IsAlive(way.door, way.doorIndex)) {
            continue;
        }
        nearest = off;
        line.thing = way.door;
        middle = way.middle;
    }
    // At the height of the lock, whether it was reported at the door's foot or by who is at it.
    line.from = {middle.x, middle.y, (line.thing ? game::Location(line.thing).z : at.z) + kLockHeight};
    return line;
}

neoai::SoundKind StepOf(const Agent& walker) {
    // The same flags the game works out a player's speed from, and how far their steps carry.
    std::optional<bool> walking;
    if (game::IsA(walker.actor, SDK::APlayerCharacter::StaticClass())) {
        walking = static_cast<const SDK::APlayerCharacter*>(walker.actor)->bHoldingFastWalk;  // the slow one, for all its name
    }
    return neoai::StepKind(Crouched(walker), walker.actor->bLowReadyPointUp || walker.actor->bLowReadyPointDown,
                           std::hypot(walker.velocity.x, walker.velocity.y), walking);
}

neoai::Vec3 Placed(const Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance,
                   double now) {
    if (!Cfg().senses) return at;
    neoai::Stimulus stimulus;
    stimulus.sense = neoai::Sense::Hearing;
    stimulus.noise = noise;
    stimulus.location = at;
    stimulus.distance = distance;
    const auto window = static_cast<std::uint64_t>(std::max(now, 0.0) / kSamePlaceSeconds);
    return neoai::HeardLocation(stimulus, neoai::MixSeed(neoai::MixSeed(self.id, source.id), window));
}

void Hear(Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, const neoai::Heard& heard,
          double now, bool hostile) {
    if (!heard.known) return;
    neoai::Stimulus stimulus;
    stimulus.source = source.id;
    stimulus.sourceRole = source.role;
    stimulus.sense = neoai::Sense::Hearing;
    stimulus.noise = noise;
    stimulus.location = Placed(self, source, noise, at, heard.distance, now);
    stimulus.time = now;
    stimulus.distance = heard.distance;
    stimulus.hostile = hostile;
    stimulus.placed = heard.placed;
    self.memory.Observe(stimulus);
    if (heard.placed) self.heardOf[source.id] = {now, game::Distance(self.location, at), heard};
    if (noise == neoai::Noise::Gunshot || noise == neoai::Noise::Explosion) {
        self.bangAt = now;
        self.bangPlace = stimulus.location;
    }

    // The other side making itself heard. A bang or a shout leaves no doubt who it is, a step or
    // a door does.
    if (IsThreat(self, source) && heard.how == neoai::Hearing::Plain) {
        self.memory.Alarm(now, noise == neoai::Noise::Gunshot || noise == neoai::Noise::Explosion ||
                                   noise == neoai::Noise::Shout);
    }
}

void Note(const Agent& self, const Agent* source, neoai::SoundKind kind, float distance, const neoai::Heard& heard,
          double now) {
    ++(heard.how == neoai::Hearing::Plain ? g_tally.plain
       : heard.how == neoai::Hearing::Faint ? g_tally.faint
                                            : g_tally.kept);
    // One's own side about the place is not worth a line, nor is each step of a walk or shot of a burst.
    if (!Cfg().log || !source || !IsThreat(self, *source)) return;
    const std::uint64_t pair =
        neoai::MixSeed(neoai::MixSeed(self.id, source->id), static_cast<std::uint64_t>(kind) + 1);
    const auto said = g_said.find(pair);
    if (said != g_said.end() && said->second.how == heard.how && now >= said->second.at &&
        now - said->second.at < kSayAgain) {
        return;
    }
    g_said[pair] = {heard.how, now};
    char music[32] = "";
    if (self.noise > 1) snprintf(music, sizeof music, ", in music (x%.1f)", self.noise);
    const bool tooFar = neoai::HowHeard(kind, OpenPath(self, source->location)).how == neoai::Hearing::Nothing;
    Log("hearing: %s, %s of %s %.0f cm off, %s, sounding %.0f%s: %s", game::Name(self.actor).c_str(),
        neoai::SoundName(kind), game::Name(source->actor).c_str(), distance,
        heard.how == neoai::Hearing::Nothing && heard.path.clear && tooFar ? "too far even in the open"
                                                                          : walls::Between(heard.path).c_str(),
        heard.distance, music,
        heard.how == neoai::Hearing::Plain   ? (heard.placed ? "plain" : "plain, too shut away to shoot at")
        : heard.how == neoai::Hearing::Faint ? (heard.known ? "faint" : "faint, only wary")
                                             : "not heard");
}

std::string Report() {
    if (g_tally.plain + g_tally.faint + g_tally.kept == 0) return {};
    char text[160];
    snprintf(text, sizeof text, "hearing: noises heard plainly %d, faintly %d, too far off or too many walls away %d",
             g_tally.plain, g_tally.faint, g_tally.kept);
    return text;
}

void Reset() {
    g_tally = {};
    g_said.clear();
}

bool IsFresh(const Agent& self, const Agent& other, double now) {
    const auto contact = self.memory.Recall(other.id, now);
    return !contact || contact->lastSeen < 0 || now - contact->lastSeen > kForgetSightSeconds ||
           contact->lastSeen <= self.blindedAt;
}

bool Faces(const Agent& self, const neoai::Vec3& at) {
    if (self.Blinded()) return false;
    const Field field = FieldOf(self);
    return game::Distance(self.location, at) <= field.find &&
           game::BearingDegrees(game::ViewDirection(self.actor), self.location, at) <= field.halfAngle;
}

void Notice(Agent& self, const Agent& threat, bool fresh, bool sighted, double now) {
    if (fresh) {
        // Asked before this appearance raises the alarm: the first one finds them unwarned.
        const float surprise = self.memory.Surprise(threat.id, self.location,
                                                    game::ViewDirection(self.actor), threat.location, now);
        if (surprise > self.Surprise(now)) {
            self.surprise = surprise;
            self.surpriseAt = now;
        }
        // A new engagement restarts the reaction clock; a second enemy does not. It runs from
        // the appearance, so a shout or a noise before it does not use it up, and what was
        // seen before a flash does not count.
        const double since = sighted ? self.seenAt : self.threatAt;
        if (now - since > kForgetSightSeconds || since <= self.blindedAt) {
            self.noticedAt = now;
            const auto sight = self.sights.find(threat.id);
            self.noticeSeconds =
                sighted && sight != self.sights.end()
                    ? static_cast<float>(std::max(sight->second.actsAt - now, 0.0))
                    : neoai::ReactionDelay(SightingBy(self, self.Surprise(now)), self.Seed());
        }
    }
    if (sighted) self.seenAt = now;
    self.threatAt = now;
    self.memory.Alarm(now, true);
}

void Sighted(Agent& self, const Agent& other, float visible, double now) {
    Sight& sight = self.sights[other.id];
    const double away = now - sight.last;
    if (away > kOutOfView || away < 0) {
        sight.since = now;
        // How far the gun has to come round, before the game starts bringing it.
        const neoai::Vec3 eyes = game::Eyes(self.actor);
        const neoai::Vec3 to{other.location.x - eyes.x, other.location.y - eyes.y, other.location.z - eyes.z};
        sight.offAngle = game::AngleDegrees(game::WeaponDirection(self.actor), to);
        const bool ready = WasReady(self, to, sight.offAngle);
        // One they had in view a moment ago, or were waiting for, comes as no surprise.
        const bool expected = ready || (away >= 0 && away < neoai::GetTuning().reaction.forgetSeconds &&
                                        sight.last > self.blindedAt);
        sight.sighting = SightingBy(self, expected ? 0.0f
                                                   : self.memory.Surprise(other.id, self.location,
                                                                          game::ViewDirection(self.actor),
                                                                          other.location, now));
        sight.sighting.ready = ready;
        sight.sighting.shown = visible;
        sight.draw = self.Seed();
        // Somewhere between this look and the last.
        sight.from = now - std::clamp(now - self.lookedAt, 0.0, kLookEvery) / 2;
        sight.actsAt = sight.from + neoai::ReactionDelay(sight.sighting, sight.draw);
    } else if (now < sight.actsAt && visible > sight.sighting.shown) {
        // More of them to see before it had sunk in: it does so sooner, by the same draw.
        sight.sighting.shown = visible;
        sight.actsAt = std::max(sight.from + neoai::ReactionDelay(sight.sighting, sight.draw), now);
    }
    sight.visible = visible;
    sight.last = now;
    sight.moving = other.velocity;
    sight.facing = game::Forward(other.actor);
}

bool Reacted(const Agent& self, neoai::ActorId other, double now) {
    const auto sight = self.sights.find(other);
    return sight != self.sights.end() && now >= sight->second.actsAt;
}

void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now) {
    const Config& cfg = Cfg();
    const Field field = FieldOf(self);
    const neoai::Vec3 eyes = game::Eyes(self.actor);
    const neoai::Vec3 view = game::ViewDirection(self.actor);
    // A flashbang takes the eyes, not the ears.
    const bool blind = self.Blinded();
    if (blind) self.blindedAt = now;

    for (Agent* other : roster.All()) {
        if (other == &self || other->down || !IsThreat(self, *other)) continue;
        const float distance = game::Distance(eyes, other->location);
        const auto known = self.sights.find(other->id);
        const bool held = known != self.sights.end() && now - known->second.last < kForgetSightSeconds;

        bool seen = false;
        // Within arm's reach nothing needs to be in front of the eyes.
        if (!blind && (distance < 100.0f ||
                       (distance <= (held ? field.keep : field.find) &&
                        game::BearingDegrees(view, self.location, other->location) <= field.halfAngle))) {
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
                Sighted(self, *other, visible, now);

                neoai::Stimulus stimulus;
                stimulus.source = other->id;
                stimulus.sourceRole = other->role;
                stimulus.sense = neoai::Sense::Sight;
                stimulus.location = other->location;
                stimulus.time = now;
                stimulus.distance = distance;
                stimulus.hostile = !other->compliant;
                self.memory.Observe(stimulus);
                Notice(self, *other, fresh, true, now);
            }
        }
        if (!seen) {
            // The first look since the game claimed them: what it found, for tuning.
            const auto claim = self.denied.find(other->id);
            if (!blind && cfg.sensesLog && claim != self.denied.end() && claim->second.firstWanted > self.lookedAt) {
                Log("senses: missed %s -> %s: %.0f cm of %.0f, bearing %.0f of %.0f, visible %.2f",
                    game::Name(self.actor).c_str(), game::Name(other->actor).c_str(), distance,
                    held ? field.keep : field.find, game::BearingDegrees(view, self.location, other->location),
                    field.halfAngle, game::VisibleFraction(world, eyes, self.actor, other->actor));
            }
            const neoai::SoundKind step = StepOf(*other);
            if (std::hypot(other->velocity.x, other->velocity.y) > kOnTheMove &&
                neoai::HowHeard(step, OpenPath(self, other->location)).known) {
                Hear(self, *other, neoai::Noise::Footstep, other->location,
                     Hears(world, self, step, other->location, game::Eyes(other->actor), other->actor), now);
            }
        }
    }
    self.lookedAt = now;
}

void LookAround(SDK::UWorld* world, Roster& roster, Agent& self, double now) {
    if (self.Blinded()) return;
    const Field field = FieldOf(self);
    const neoai::Vec3 eyes = game::Eyes(self.actor);
    const neoai::Vec3 view = game::ViewDirection(self.actor);
    for (Agent* other : roster.All()) {
        if (other == &self || IsThreat(self, *other)) continue;
        const float distance = game::Distance(eyes, other->location);
        if (distance > kAroundRange) continue;
        if (distance >= 100.0f && game::BearingDegrees(view, self.location, other->location) > field.halfAngle) continue;
        if (!game::ClearLine(world, eyes, game::Eyes(other->actor), self.actor, other->actor)) continue;
        Seen& seen = self.others[other->id];
        seen.last = now;
        seen.location = other->location;
        seen.moving = other->velocity;
        seen.facing = game::Forward(other->actor);
        seen.role = other->role;
        seen.armed = game::IsAlive(other->actor->GetEquippedWeapon());
        seen.active = other->Active() && !other->surrenderLatched;
    }
}

}  // namespace mod::senses
