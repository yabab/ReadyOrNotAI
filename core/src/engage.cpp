// Reaction, aim coming on, what is aimed at, and dodging (neoai/engage.h).
#include "neoai/engage.h"

#include <algorithm>
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::Uniform;

constexpr std::uint64_t kDelay = 301, kErratic = 303, kChoice = 305, kDodge = 307, kPause = 309,
                        kWay = 311, kJudges = 313, kPast = 315, kGuess = 317, kDodgeLean = 319;

float Between(float low, float high, float draw) { return low + (high - low) * draw; }

}  // namespace

float ReactionDelay(const Sighting& sighting, std::uint64_t seed) {
    const auto& r = GetTuning().reaction;
    const std::size_t i = detail::Index(sighting.skill);
    float delay = Between(r.low[i], r.high[i], Uniform(seed, kDelay));
    delay *= r.difficulty[static_cast<std::size_t>(sighting.difficulty)];
    delay *= 1.0f + r.surpriseFactor * Clamp01(sighting.surprise);
    delay *= 1.0f + r.stressFactor * Clamp01(sighting.stress);
    const float hidden = Clamp01((r.plainlyShown - Clamp01(sighting.shown)) / std::max(r.plainlyShown - r.barelyShown, 0.01f));
    delay *= 1.0f + (r.barelyVisible - 1.0f) * hidden;
    if (sighting.ready) delay *= r.ready;
    // As likely to be twice as quick as half as quick.
    if (sighting.drugged) delay *= std::pow(std::max(GetTuning().drugged.swing, 1.0f), 2.0f * Uniform(seed, kErratic) - 1.0f);
    return std::max(delay, r.floorSeconds);
}

void BuildAim(AimBuild& aim, ActorId target, int part, float speedAcross, float seconds, const Traits& traits) {
    if (aim.target != target) aim = {target, part, 0};
    if (part >= 0 && part != aim.part) {
        if (aim.part >= 0) aim.built *= Clamp01(traits.keep);
        aim.part = part;
    }
    if (!(seconds > 0)) return;
    const float slowed = 1.0f + Clamp(std::fabs(speedAcross), 0, 3000) / std::max(GetTuning().aim.slowSpeed, 1.0f);
    aim.built = Clamp01(aim.built + seconds / (std::max(traits.buildSeconds, 0.01f) * slowed));
}

void LoseAim(AimBuild& aim, float seconds) {
    if (!(seconds > 0)) return;
    aim.built = Clamp01(aim.built - seconds / std::max(GetTuning().aim.forgetSeconds, 0.01f));
}

void ApplyAim(ShooterState& shooter, const AimBuild& aim, ActorId target, const Traits& traits) {
    shooter.aimError = traits.aimError;
    shooter.trail = traits.trail;
    shooter.swing = traits.swing;
    shooter.reckless = traits.drugged;
    const bool theirs = aim.target == target && target != 0;
    shooter.aimBuilt = theirs ? aim.built : 0;
    shooter.builtOn = theirs ? aim.part : -1;
    shooter.builtKept = traits.keep;
}

AimChoice ChooseTarget(const Traits& traits, std::uint64_t seed) {
    const auto& a = GetTuning().aim;
    const std::size_t i = detail::Index(traits.drugged ? Skill::Untrained : traits.skill);
    const float draw = Uniform(seed, kChoice);
    if (draw < a.bestShot[i]) return AimChoice::Best;
    return draw < a.bestShot[i] + a.headInstead[i] ? AimChoice::Head : AimChoice::Limb;
}

bool ShouldDodge(const GunOnMe& gun) {
    return gun.seen && gun.seconds >= gun.reaction && gun.shot < GetTuning().dodge.decentShot;
}

bool WillDodge(Skill skill, std::uint64_t seed) {
    return Uniform(seed, kDodge) < GetTuning().dodge.chance[detail::Index(skill)];
}

float DodgePause(Difficulty difficulty, Skill skill, std::uint64_t seed) {
    const auto& d = GetTuning().dodge;
    const std::size_t i = detail::Index(skill);
    return Between(d.pauseLow[i], d.pauseHigh[i], Uniform(seed, kPause)) *
           d.difficulty[static_cast<std::size_t>(difficulty)];
}

float DodgeLean(std::uint64_t seed) {
    return Between(Clamp01(GetTuning().dodge.leanLow), 1.0f, Uniform(seed, kDodgeLean));
}

const char* DodgeWayName(DodgeWay way) {
    switch (way) {
        case DodgeWay::Duck: return "ducks";
        case DodgeWay::Lean: return "leans";
        case DodgeWay::Step: return "steps aside";
        default: return "stays";
    }
}

DodgeWay ChooseDodge(bool cover, bool open, bool canLean, bool canStep, std::uint64_t seed) {
    if (cover) return DodgeWay::Duck;
    if (canLean && canStep) {
        return open && Uniform(seed, kWay) < GetTuning().dodge.stepShare ? DodgeWay::Step : DodgeWay::Lean;
    }
    if (canLean) return DodgeWay::Lean;
    return canStep ? DodgeWay::Step : DodgeWay::None;
}

LeanDraw DrawLean(const Traits& traits, std::uint64_t seed) {
    const auto& k = GetTuning().peek;
    const std::size_t i = detail::Index(traits.skill);
    LeanDraw out;
    out.judges = Uniform(seed, kJudges) < k.judgeChance[i];
    out.pastCm = Between(k.pastLowCm[i], k.pastHighCm[i], Uniform(seed, kPast));
    out.guess = Between(Clamp01(k.guessLow), 1.0f, Uniform(seed, kGuess));
    return out;
}

float LeanTo(const LeanDraw& draw, float enough, const std::function<float(float)>& cmAt) {
    enough = Clamp01(enough);
    const float target = cmAt(enough) + draw.pastCm;
    float low = draw.pastCm < 0 ? 0.0f : enough, high = draw.pastCm < 0 ? enough : 1.0f;
    if (cmAt(low) >= target) return low;
    if (cmAt(high) <= target) return high;
    for (int i = 0; i < 10; ++i) {
        const float middle = (low + high) / 2;
        (cmAt(middle) < target ? low : high) = middle;
    }
    return (low + high) / 2;
}

}  // namespace neoai
