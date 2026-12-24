// Which enemy to take on, whether to go looking for one that was lost and where, and which
// way in to watch. docs/design.md says what each rule is for.
#include <algorithm>
#include <cmath>

#include "math.h"
#include "neoai/core.h"

namespace neoai {
namespace {

// Past this, another floor.
constexpr float kSameFloor = 200.0f;

float Flat(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

}  // namespace

float ThreatScore(const ThreatView& threat, Skill skill, float stress, bool current) {
    const auto& t = GetTuning().tactics;
    const float strain = detail::Clamp01(stress);
    const float closeness = t.nearCm / (t.nearCm + std::max(threat.distance, 0.0f));
    const float aimed = detail::Clamp01((t.aimWideDegrees - threat.aimDegrees) /
                                        std::max(t.aimWideDegrees - t.aimOnDegrees, 1.0f));
    // A weapon pointed our way is what a practised eye picks out; fright narrows it.
    const float reading = t.reading[detail::Index(skill)] * (1.0f - 0.5f * strain);
    float score = t.nearWeight * closeness + t.aimWeight * reading * aimed +
                  t.visibleWeight * detail::Clamp01(threat.visible);
    if (threat.armed) score += t.armedWeight;
    if (threat.firing) score += t.firingWeight;
    if (threat.hurtUs) score += t.hurtWeight;
    // Turning to someone else costs time, and the frightened hold on to the one they have.
    if (current) score += t.keepWeight * (1.0f + strain);
    return score;
}

int ChooseThreat(const std::vector<ThreatView>& threats, ActorId current, Skill skill, float stress) {
    int best = -1;
    float top = 0;
    for (std::size_t i = 0; i < threats.size(); ++i) {
        const float score = ThreatScore(threats[i], skill, stress, current != 0 && threats[i].id == current);
        if (best < 0 || score > top) {
            best = static_cast<int>(i);
            top = score;
        }
    }
    return best;
}

bool GoesLooking(Skill skill, float stress, float morale, std::uint64_t seed) {
    const float strain = detail::Clamp01(stress), nerve = detail::Clamp01(morale);
    // Nobody panicking or broken goes hunting.
    if (strain > 0.75f || nerve < 0.3f) return false;
    const float share = GetTuning().tactics.searchShare[detail::Index(skill)] * (1.0f - 0.5f * strain) * nerve;
    return detail::Uniform(seed, 5) < share;
}

bool SetsUpWaiting(Skill skill, std::uint64_t seed) {
    return detail::Uniform(seed, 6) < GetTuning().tactics.waitShare[detail::Index(skill)];
}

int NextSearchPlace(const std::vector<SearchPlace>& places, const std::vector<Vec3>& tried, const Vec3& self,
                    const Vec3& believed, const Vec3& heading) {
    const auto& t = GetTuning().tactics;
    const float radius = std::max(t.searchRadius, 1.0f);
    const float going = std::hypot(heading.x, heading.y);
    int best = -1;
    float top = 0;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const Vec3& at = places[i].at;
        const float from = Flat(at, believed);
        if (from > radius || std::fabs(at.z - believed.z) > kSameFloor) continue;
        const bool seen = std::any_of(tried.begin(), tried.end(), [&](const Vec3& one) {
            return Flat(at, one) <= t.triedRadius && std::fabs(at.z - one.z) <= kSameFloor;
        });
        if (seen) continue;
        float score = -from / radius - t.travelWeight * Flat(at, self) / radius;
        if (going > 1.0f && from > 1.0f) {
            score += t.headingWeight *
                     ((at.x - believed.x) * heading.x + (at.y - believed.y) * heading.y) / (from * going);
        }
        if (places[i].opening) score += t.openingWeight;
        if (best < 0 || score > top) {
            best = static_cast<int>(i);
            top = score;
        }
    }
    return best;
}

int ChooseApproach(const Vec3& self, const std::optional<Vec3>& heard, const std::vector<Vec3>& openings,
                   float range) {
    const float least = GetTuning().tactics.approachMin;
    int best = -1;
    float top = 0;
    for (std::size_t i = 0; i < openings.size(); ++i) {
        const float away = Flat(self, openings[i]);
        if (away < least || away > range || std::fabs(openings[i].z - self.z) > kSameFloor) continue;
        // The way from what was heard to us is the one they would take.
        const float length = heard ? away + Flat(openings[i], *heard) : away;
        if (best < 0 || length < top) {
            best = static_cast<int>(i);
            top = length;
        }
    }
    return best;
}

}  // namespace neoai
