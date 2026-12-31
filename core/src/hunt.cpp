#include "neoai/hunt.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "math.h"
#include "neoai/tuning.h"

namespace neoai::hunt {
namespace {

// Of a draw made for one thing: the same seed gives each of them its own.
float Share(std::uint64_t seed, std::uint64_t what) {
    return static_cast<float>(MixSeed(seed, what) >> 40) / static_cast<float>(1ull << 24);
}

float Between(float least, float most, float share) {
    return least + (std::max(most, least) - least) * share;
}

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
// Another floor is further than it looks.
float Off(const Vec3& a, const Vec3& b) { return Flat(a, b) + 3.0f * std::fabs(a.z - b.z); }

}  // namespace

const char* AnswerName(Answer answer) {
    switch (answer) {
        case Answer::Nothing: return "nobody comes";
        case Answer::Fresh: return "others come";
        case Answer::Everyone: return "others come, and those left join them";
    }
    return "?";
}

float DrawThreshold(std::uint64_t seed) {
    const auto& t = GetTuning().hunt;
    return Between(t.thresholdLeast, t.thresholdMost, Share(seed, 0x74687265ull));
}

Answer Decide(const Field& field, float threshold) {
    if (field.standing <= 0) return Answer::Fresh;
    return static_cast<float>(field.standing) < threshold * static_cast<float>(field.tabled) ? Answer::Everyone
                                                                                              : Answer::Nothing;
}

int DrawSize(int tabled, int factions, std::uint64_t seed) {
    const auto& t = GetTuning().hunt;
    const float share = Between(t.sizeLeast, t.sizeMost, Share(seed, 0x73697a65ull));
    return std::max({1, factions, static_cast<int>(std::lround(share * static_cast<float>(std::max(tabled, 0))))});
}

std::vector<Side> Muster(const std::vector<Side>& level, int size) {
    std::vector<Side> sides;
    int total = 0;
    for (const Side& side : level) {
        if (side.count <= 0) continue;
        sides.push_back({side.faction, 0});
        total += side.count;
    }
    if (sides.empty() || size <= 0) return {};

    std::vector<int> counts;
    for (const Side& side : level) {
        if (side.count > 0) counts.push_back(side.count);
    }
    std::vector<std::size_t> order(sides.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    if (size <= static_cast<int>(sides.size())) {
        // Not enough for all: the largest factions send one each.
        std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return counts[a] > counts[b]; });
        for (int i = 0; i < size; ++i) sides[order[static_cast<std::size_t>(i)]].count = 1;
    } else {
        // Whole ones first, then the rest to whoever is furthest short of their share.
        std::vector<float> due(sides.size());
        int given = 0;
        for (std::size_t i = 0; i < sides.size(); ++i) {
            due[i] = static_cast<float>(size) * static_cast<float>(counts[i]) / static_cast<float>(total);
            sides[i].count = std::max(1, static_cast<int>(due[i]));
            given += sides[i].count;
        }
        const auto shortBy = [&](std::size_t i) { return due[i] - static_cast<float>(sides[i].count); };
        while (given < size) {
            const auto next = std::max_element(order.begin(), order.end(),
                                               [&](auto a, auto b) { return shortBy(a) < shortBy(b); });
            ++sides[*next].count;
            ++given;
        }
        while (given > size) {
            // The one each was sure of came to too many: whoever is most over gives one up.
            std::size_t most = sides.size();
            for (std::size_t i = 0; i < sides.size(); ++i) {
                if (sides[i].count > 1 && (most == sides.size() || shortBy(i) < shortBy(most))) most = i;
            }
            if (most == sides.size()) break;
            --sides[most].count;
            --given;
        }
    }
    std::erase_if(sides, [](const Side& side) { return side.count == 0; });
    return sides;
}

std::vector<float> Outskirts(const std::vector<Vec3>& places) {
    std::vector<float> edge(places.size(), 0.0f);
    if (places.empty()) return edge;
    Vec3 middle{};
    for (const Vec3& place : places) middle.x += place.x, middle.y += place.y;
    middle.x /= static_cast<float>(places.size());
    middle.y /= static_cast<float>(places.size());
    float furthest = 0;
    for (std::size_t i = 0; i < places.size(); ++i) {
        edge[i] = Flat(places[i], middle);
        furthest = std::max(furthest, edge[i]);
    }
    if (furthest > 0) {
        for (float& e : edge) e /= furthest;
    }
    return edge;
}

bool MayEnter(const Entry& entry, float share) {
    const auto& t = GetTuning().hunt;
    return !entry.seen && entry.walk >= 0 && entry.police >= t.policeCm * share && entry.walk >= t.walkCm * share;
}

float DistanceShare(double waited) {
    const auto& t = GetTuning().hunt;
    if (t.easeSeconds <= 0) return 1;
    const float gone = std::clamp(static_cast<float>(waited) / t.easeSeconds, 0.0f, 1.0f);
    return 1 + (std::min(t.easeLeast, 1.0f) - 1) * gone;
}

int ChooseEntry(const std::vector<Entry>& entries, const std::vector<Vec3>& taken, std::uint64_t seed,
                float share) {
    const auto& t = GetTuning().hunt;
    int best = -1;
    float most = 0;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Entry& entry = entries[i];
        if (!MayEnter(entry, share)) continue;
        float apart = 1;
        for (const Vec3& other : taken) apart = std::min(apart, Off(entry.at, other) / std::max(t.apartCm, 1.0f));
        // Each of these matters more than all of those after it. The last is chance.
        float score = Share(seed, 0x656e7472ull + i);
        score += entry.edge;
        if (entry.exit >= t.exitCm) score += 3;
        if (entry.edge >= t.outskirts) score += 6;
        score += 12 * apart;
        if (best < 0 || score > most) best = static_cast<int>(i), most = score;
    }
    return best;
}

int NextStop(const std::vector<Stop>& stops, const Vec3& from, const Vec3& heading, double now, std::uint64_t seed) {
    const auto& t = GetTuning().hunt;
    const float length = std::hypot(heading.x, heading.y);
    int best = -1;
    float least = 0;
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const Stop& stop = stops[i];
        const float off = Off(from, stop.at);
        if (off < t.stopCm) continue;  // where they are now
        // The nearest not looked at, with some chance in it; back the way they came is further,
        // and a place looked at is further the more recently that was.
        float cost = off * Between(0.7f, 1.6f, Share(seed, 0x73746f70ull + i));
        if (length > 1) {
            const float ahead = ((stop.at.x - from.x) * heading.x + (stop.at.y - from.y) * heading.y) /
                                (length * std::max(Flat(from, stop.at), 1.0f));
            cost *= 1.25f - 0.5f * ahead;
        }
        if (stop.lookedAt >= 0) {
            const float age = static_cast<float>(now - stop.lookedAt);
            if (age < t.revisitSeconds) cost += 1.0e5f * (1.0f - age / std::max(t.revisitSeconds, 1.0f)) + 1.0e4f;
        }
        if (best < 0 || cost < least) best = static_cast<int>(i), least = cost;
    }
    return best;
}

float LookSeconds(std::uint64_t seed) {
    const auto& t = GetTuning().hunt;
    return Between(t.lookLeast, t.lookMost, Share(seed, 0x6c6f6f6bull));
}

float DrawDoubt(std::uint64_t seed) {
    const auto& t = GetTuning().hunt;
    return Between(t.doubtLeast, t.doubtMost, Share(seed, 0x646f7562ull));
}

bool Attended(float distance, float age) {
    const auto& t = GetTuning().hunt;
    return distance <= t.attendedCm && age <= t.knownSeconds;
}

Prey Choose(const View& view, float doubt) {
    if (!view.vip || view.police) return Prey::None;
    if (view.held || view.knownPolice <= GetTuning().hunt.attendedCm || view.alone < doubt) return Prey::Wait;
    return Prey::Vip;
}

bool StaysOpen(int lost, bool leaving) { return lost > 0 && !leaving; }

}  // namespace neoai::hunt
