// Who sets up for a fight they have heard, which doorway they watch and from where.
// docs/design-tactics.md, "Ambushes".
#include "neoai/ambush.h"

#include <algorithm>
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

// Independent draws from one seed.
constexpr std::uint64_t kJoin = 101, kDelay = 103, kChoke = 107, kSlow = 109, kBrace = 113, kOpen = 127;

// How much of a mark against a doorway nobody has to come through, or that someone else has.
constexpr float kAside = 0.6f, kShared = 0.7f, kWalkCost = 0.5f, kChance = 0.3f;

}  // namespace

const char* CommotionName(Commotion what) {
    switch (what) {
        case Commotion::Suppressed: return "a suppressed shot";
        case Commotion::Explosion: return "an explosion";
        case Commotion::Breach: return "a door going in";
        case Commotion::Shout: return "shouting";
        case Commotion::Scream: return "screaming";
        default: return "gunfire";
    }
}

float CommotionRange(Commotion what) {
    const auto& a = GetTuning().ambush;
    switch (what) {
        case Commotion::Suppressed: return a.suppressedCm;
        case Commotion::Explosion: return a.explosionCm;
        case Commotion::Breach: return a.breachCm;
        case Commotion::Shout: return a.shoutCm;
        case Commotion::Scream: return a.screamCm;
        default: return a.gunshotCm;
    }
}

bool HearsCommotion(Commotion what, float distance, bool clear) {
    const float range = CommotionRange(what);
    return distance <= (clear ? range : range / std::max(GetTuning().ambush.wallDivisor, 1.0f));
}

bool NoteTrouble(Trouble& trouble, const Vec3& where, double now) {
    return NoteTrouble(trouble, where, now, GetTuning().ambush.quietSeconds);
}

bool NoteTrouble(Trouble& trouble, const Vec3& where, double now, float quietSeconds) {
    // The clock starting over (a new mission) is a new episode too.
    const bool fresh = trouble.episode == 0 || now - trouble.last > quietSeconds || now < trouble.last;
    if (fresh) {
        ++trouble.episode;
        trouble.since = now;
    }
    trouble.last = now;
    trouble.where = where;
    return fresh;
}

AmbushPlan DecideAmbush(const AmbushInput& input) {
    const auto& a = GetTuning().ambush;
    AmbushPlan out;
    if (!input.armed) {
        out.why = "no gun";
    } else if (input.fighting) {
        out.why = "in the fight";
    } else if (input.sameRoom || input.distance < a.awayCm) {
        out.why = "too near it";
    } else {
        const std::uint64_t seed = MixSeed(input.seed, static_cast<std::uint64_t>(input.episode));
        if (detail::Uniform(seed, kJoin) >= a.joinChance[detail::Index(input.skill)]) {
            out.why = "not this time";
        } else {
            out.join = true;
            out.why = "setting up";
            const float low = std::min(a.delayMin, a.delayMax), high = std::max(a.delayMin, a.delayMax);
            out.delay = low + (high - low) * detail::Uniform(seed, kDelay);
        }
    }
    return out;
}

int ChooseChoke(const std::vector<Choke>& chokes, std::uint64_t seed) {
    const auto& a = GetTuning().ambush;
    int best = -1;
    float most = 0;
    for (std::size_t i = 0; i < chokes.size(); ++i) {
        const Choke& c = chokes[i];
        if (c.walk > a.walkMaxCm || c.fromTrouble < a.chokeFromNoiseCm) continue;
        float score = c.onWay ? 1.0f : 1.0f - kAside;
        score -= kShared * static_cast<float>(std::max(c.claimed, 0));
        score -= kWalkCost * c.walk / std::max(a.walkMaxCm, 1.0f);
        score += kChance * detail::Uniform(seed, kChoke + i);
        if (best < 0 || score > most) {
            best = static_cast<int>(i);
            most = score;
        }
    }
    return best;
}

float AmbushSpotScore(const AmbushSpot& spot) {
    const auto& a = GetTuning().ambush;
    if (!spot.sees || spot.inDoorway || spot.taken || spot.cramped) return -1;
    if (spot.distance < a.spotMinCm || spot.distance > a.spotMaxCm) return -1;
    if (spot.shown > a.spotMaxShown || spot.walk > a.walkMaxCm) return -1;
    // Behind something first; then off to one side, out of where a gun comes through the
    // door pointing; then about the right way off; then near to hand.
    float score = 1.0f + (1.0f - detail::Clamp01(spot.shown));
    score += 0.4f * detail::Clamp01(std::fabs(spot.offAxis) / 60.0f);
    score -= 0.3f * std::min(std::fabs(spot.distance - a.spotIdealCm) / std::max(a.spotIdealCm, 1.0f), 1.5f);
    score -= 0.2f * spot.walk / std::max(a.walkMaxCm, 1.0f);
    return std::max(score, 0.0f);
}

float OpeningDelay(Difficulty difficulty, std::uint64_t seed, int occasion) {
    const auto& t = GetTuning().trigger;
    const std::uint64_t drawn = MixSeed(seed, static_cast<std::uint64_t>(occasion));
    const float quick = std::max(t.quickMax, t.quickMin);
    const bool slow = detail::Uniform(drawn, kSlow) < t.slowShare;
    const float low = slow ? quick : t.quickMin;
    const float high = slow ? std::max(t.slowMax, quick) : quick;
    const float wait = low + (high - low) * detail::Uniform(drawn, kOpen);
    return std::min(wait, t.longest[static_cast<std::size_t>(difficulty)]);
}

bool BracesForRunner(Difficulty difficulty, std::uint64_t seed, int episode) {
    const float chance = GetTuning().brace.chance[static_cast<std::size_t>(difficulty)];
    return detail::Uniform(MixSeed(seed, static_cast<std::uint64_t>(episode)), kBrace) < chance;
}

bool AmbushStale(const Trouble& trouble, double heldSince, double now) {
    return now - std::max(trouble.last, heldSince) > GetTuning().ambush.giveUpSeconds;
}

}  // namespace neoai
