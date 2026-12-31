// What an actor has seen, heard and been told, and what therefore surprises it.
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::kDegreesPerRadian;

constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);
// History keeps one entry per time slot, so that even with a sighting every frame it
// reaches back (kHistoryLength - 1) slots: enough to say what was known a reaction time ago.
constexpr double kHistorySlot = 0.2;
constexpr std::size_t kHistoryLength = 16;

bool SameSlot(double a, double b) {
    return std::floor(a / kHistorySlot) == std::floor(b / kHistorySlot);
}

float BaseRadius(const Stimulus& stimulus) {
    const auto& m = GetTuning().memory;
    if (stimulus.sense == Sense::Sight) return m.sightRadius;
    if (stimulus.sense == Sense::Damage) return m.damageRadius;
    float radius = m.otherNoiseRadius;
    switch (stimulus.noise) {
        case Noise::Footstep: radius = m.footstepRadius; break;
        case Noise::Voice: radius = m.voiceRadius; break;
        case Noise::Shout: radius = m.shoutRadius; break;
        case Noise::Door: radius = m.doorRadius; break;
        case Noise::Gunshot: radius = m.gunshotRadius; break;
        case Noise::Explosion: radius = m.explosionRadius; break;
        case Noise::None: break;
    }
    return radius + m.hearingDistanceError * Clamp(stimulus.distance, 0, 1000000);
}

bool IsAlarming(Noise noise) {
    return noise == Noise::Gunshot || noise == Noise::Explosion || noise == Noise::Shout;
}

float Grown(float radius, double seconds) {
    const auto& m = GetTuning().memory;
    const float grown = radius + m.uncertaintyGrowth * static_cast<float>(std::max(seconds, 0.0));
    return std::min(grown, std::max(m.maxUncertainty, radius));
}

float Distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

// Angle between two directions in the horizontal plane, 0..180 degrees.
float Bearing(float ax, float ay, float bx, float by) {
    if (std::hypot(ax, ay) < 1e-3f || std::hypot(bx, by) < 1e-3f) return 0;
    return std::fabs(std::atan2(ax * by - ay * bx, ax * bx + ay * by)) * kDegreesPerRadian;
}

}  // namespace

Vec3 HeardLocation(const Stimulus& stimulus, std::uint64_t seed) {
    Vec3 at = stimulus.location;
    if (stimulus.sense != Sense::Hearing) return at;
    const float reach = BaseRadius(stimulus) * GetTuning().memory.hearingScatter;
    const float angle = 6.283185307179586f * detail::Uniform(seed, 10);
    const float radius = reach * std::sqrt(detail::Uniform(seed, 11));  // even over the disc
    at.x += radius * std::cos(angle);
    at.y += radius * std::sin(angle);
    return at;
}

bool TellsWhereTheyAreNow(Vec3 reported, Vec3 made, Vec3 maker) {
    return Distance(reported, maker) < Distance(reported, made);
}

std::size_t Memory::Find(ActorId id) const {
    for (std::size_t i = 0; i < contacts_.size(); ++i)
        if (contacts_[i].id == id) return i;
    return kNotFound;
}

void Memory::Merge(std::size_t index, const Observation& observation) {
    Contact& contact = contacts_[index];
    std::vector<Observation>& history = tracks_[index].history;
    Observation next = observation;

    if (!history.empty()) {
        const Observation& latest = history.back();
        if (observation.informed < latest.informed) return;  // stale news
        // A vaguer impression that agrees with a sharper one does not blur it: hearing a
        // step from where you are watching someone keeps the watched position.
        const float current = Grown(latest.radius, observation.learned - latest.learned);
        if (observation.radius > current &&
            Distance(observation.location, latest.location) <= current + observation.radius) {
            next.location = latest.location;
            next.radius = current;
            next.byEar = latest.byEar;
            next.placed = latest.placed || (observation.byEar && observation.placed);
        }
    }

    contact.believedLocation = next.location;
    contact.byEar = next.byEar;
    contact.placed = next.placed;
    if (!history.empty() && SameSlot(next.learned, history.back().learned))
        history.back() = next;
    else
        history.push_back(next);
    if (history.size() > kHistoryLength) history.erase(history.begin());
}

void Memory::Prune(double now) {
    const double limit = GetTuning().memory.forgetSeconds;
    for (std::size_t i = contacts_.size(); i-- > 0;) {
        if (now - tracks_[i].history.back().informed > limit) {
            contacts_.erase(contacts_.begin() + static_cast<std::ptrdiff_t>(i));
            tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

void Memory::Observe(const Stimulus& stimulus) {
    Prune(stimulus.time);

    std::size_t index = Find(stimulus.source);
    if (index == kNotFound) {
        index = contacts_.size();
        contacts_.push_back({});
        tracks_.push_back({});
        contacts_[index].id = stimulus.source;
    }
    Contact& contact = contacts_[index];
    contact.role = stimulus.sourceRole;
    if (stimulus.sense == Sense::Sight && stimulus.time >= contact.lastSeen) {
        contact.lastSeen = stimulus.time;
        contact.seenLocation = stimulus.location;
    }
    if (stimulus.sense == Sense::Hearing) {
        contact.lastHeard = std::max(contact.lastHeard, stimulus.time);
        if (stimulus.placed) contact.lastPlaced = std::max(contact.lastPlaced, stimulus.time);
    }
    contact.hostile = contact.hostile || stimulus.hostile || stimulus.sense == Sense::Damage;

    Merge(index, {stimulus.time, stimulus.time, stimulus.location, BaseRadius(stimulus),
                  stimulus.sense == Sense::Hearing, stimulus.sense != Sense::Hearing || stimulus.placed});

    if (stimulus.sense == Sense::Hearing && IsAlarming(stimulus.noise)) KeepAlarm(stimulus.time);
}

void Memory::KeepAlarm(double time) {
    // The first noise of a slot is kept: a burst should not keep postponing itself.
    if (alarms_.empty() || (time > alarms_.back() && !SameSlot(time, alarms_.back()))) alarms_.push_back(time);
    if (alarms_.size() > kHistoryLength) alarms_.erase(alarms_.begin());
}

bool Memory::Alarmed(double now) const {
    return alarmedAt_ >= 0 && now - lastSign_ <= GetTuning().surprise.standDownSeconds;
}

bool Memory::Mustered(double now) const {
    return Alarmed(now) && now - musterFrom_ >= GetTuning().surprise.musterSeconds;
}

void Memory::Alarm(double now, bool unmistakable) {
    if (!Alarmed(now)) {
        alarmedAt_ = musterFrom_ = now;
        sure_ = unmistakable;
    } else if (unmistakable && !sure_) {
        musterFrom_ = now;
        sure_ = true;
    }
    lastSign_ = std::max(lastSign_, now);
}

void Memory::Stun(double now) {
    Alarm(now, true);
    musterFrom_ = std::max(musterFrom_, now);
}

void Memory::Startle(double now) {
    KeepAlarm(now);
    Alarm(now, true);
}

void Memory::Receive(const Contact& report, double now) {
    Prune(now);
    const double informed = std::max({report.lastSeen, report.lastHeard, report.lastReported});
    const auto& m = GetTuning().memory;
    if (informed < 0 || now - informed > m.forgetSeconds) return;

    std::size_t index = Find(report.id);
    if (index == kNotFound) {
        index = contacts_.size();
        contacts_.push_back({});
        tracks_.push_back({});
        contacts_[index].id = report.id;
        contacts_[index].role = report.role;
    } else if (informed <= tracks_[index].history.back().informed) {
        return;
    }
    contacts_[index].lastReported = informed;
    contacts_[index].hostile = contacts_[index].hostile || report.hostile;
    Merge(index, {now, informed, report.believedLocation, report.uncertaintyRadius + m.reportRadius, report.byEar,
                  report.placed});
}

std::optional<Contact> Memory::Recall(ActorId id, double now) const {
    const std::size_t index = Find(id);
    if (index == kNotFound) return std::nullopt;
    const Observation& latest = tracks_[index].history.back();
    if (now - latest.informed > GetTuning().memory.forgetSeconds) return std::nullopt;
    Contact contact = contacts_[index];
    contact.uncertaintyRadius = Grown(latest.radius, now - latest.learned);
    return contact;
}

std::vector<Contact> Memory::Contacts(double now) const {
    std::vector<std::pair<double, Contact>> known;
    for (std::size_t i = 0; i < contacts_.size(); ++i)
        if (auto contact = Recall(contacts_[i].id, now))
            known.emplace_back(tracks_[i].history.back().informed, *contact);
    std::stable_sort(known.begin(), known.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Contact> result;
    result.reserve(known.size());
    for (const auto& entry : known) result.push_back(entry.second);
    return result;
}

void Memory::Forget(ActorId id) {
    const std::size_t index = Find(id);
    if (index == kNotFound) return;
    contacts_.erase(contacts_.begin() + static_cast<std::ptrdiff_t>(index));
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(index));
}

float Memory::Alertness(double now) const {
    for (auto it = alarms_.rbegin(); it != alarms_.rend(); ++it) {
        if (*it <= now)
            return std::exp(-static_cast<float>(now - *it) / GetTuning().surprise.alertSeconds);
    }
    return 0;
}

float Memory::Surprise(ActorId id, Vec3 self, Vec3 facing, Vec3 from, double now) const {
    const auto& s = GetTuning().surprise;
    // Only what there was time to take in counts as warning.
    const double ready = now - s.reactionSeconds;

    // How well did that knowledge predict the direction the threat is now in?
    float expected = 0;
    const std::size_t index = Find(id);
    if (index != kNotFound &&
        now - tracks_[index].history.back().informed <= GetTuning().memory.forgetSeconds) {
        const std::vector<Observation>& history = tracks_[index].history;
        for (auto it = history.rbegin(); it != history.rend(); ++it) {
            if (it->learned > ready) continue;
            const float recency = std::exp(
                -static_cast<float>(std::max(ready - it->informed, 0.0)) / s.recencySeconds);
            const float bx = it->location.x - self.x, by = it->location.y - self.y;
            const float off = Bearing(bx, by, from.x - self.x, from.y - self.y);
            const float radius = Grown(it->radius, ready - it->learned);
            const float spread = std::atan2(radius, std::max(std::hypot(bx, by), 1.0f)) *
                                 kDegreesPerRadian;
            const float tolerance = std::min(s.baseToleranceDegrees + spread, s.maxToleranceDegrees);
            const float beyond = std::max(off - tolerance, 0.0f) / s.falloffDegrees;
            expected = recency * std::exp(-beyond * beyond);
            break;
        }
    }

    const float angle = Bearing(facing.x, facing.y, from.x - self.x, from.y - self.y);
    const float behind = Clamp01((angle - s.frontDegrees) /
                                 std::max(s.behindDegrees - s.frontDegrees, 1.0f));

    const float unknown = s.unknownInFront + (1.0f - s.unknownInFront) * behind;
    const float known = s.knownBehind * behind;
    const bool alarmed = Alarmed(now);
    if (alarmed && !Mustered(now)) {
        // Caught before they could gather themselves: what the alarm told them is no help
        // yet, and neither is the edge it put them on.
        return Clamp01(unknown * (1.0f - s.alertRelief * Alertness(alarmedAt_ - s.reactionSeconds)));
    }
    // Braced, a stranger is no shock where they are looking.
    const float stranger = alarmed ? behind : unknown;
    float surprise = stranger + (known - stranger) * expected;
    surprise *= 1.0f - s.alertRelief * Alertness(ready);
    return Clamp01(surprise);
}

}  // namespace neoai
