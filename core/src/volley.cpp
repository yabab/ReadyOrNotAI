// Burst and automatic fire: the odds of a string, where its rounds go, who else it might
// hit, and how many rounds a shooter chooses to fire.
#include <array>
#include <cmath>

#include "aim.h"
#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::kMaxString;

constexpr int kStringNodes = 33;
// Auto trigger pulls a shooter considers.
constexpr int kAutoLengths[] = {1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 25, 30};

struct Odds {
    std::array<float, kMaxString> any{};   // at least one of rounds 0..i has landed
    std::array<float, kMaxString> each{};  // round i lands
};

// The odds against `outline`, aiming where `aim` says, for every length up to `length`.
Odds Evaluate(const detail::Silhouette& outline, const AimSolution& aim, const ShooterState& shooter,
              const TargetView& target, int length) {
    const std::vector<detail::Round> rounds = detail::StringRounds(shooter, target, length);
    const detail::AimError error = detail::SplitAimError(shooter, target);
    const int pellets = detail::Pellets(shooter.weapon);

    Odds odds;
    detail::StringChances(outline, aim.yawDegrees, aim.pitchDegrees, detail::CommonError(error), rounds, pellets,
                          kStringNodes, odds.any, odds.each);

    // The first round alone has one simply-distributed error: that answer is exact, and
    // the integration only supplies what each further round adds to it.
    float exact = 0;
    if (pellets > 1) {
        const detail::Round shell{error.weapon, 0, 0, error.climbX, error.climbY};
        detail::StringChances(outline, aim.yawDegrees, aim.pitchDegrees, error.human, {&shell, 1}, pellets,
                              detail::kMaxNodes, {&exact, 1}, {});
    } else {
        exact = static_cast<float>(detail::ChanceAt(outline, aim.yawDegrees + error.climbX,
                                                    aim.pitchDegrees + error.climbY, detail::Combined(error)));
    }
    const float numeric = odds.any[0];
    for (std::size_t i = 0; i < rounds.size(); ++i)
        odds.any[i] = Clamp01(exact + odds.any[i] - numeric);
    odds.each[0] = odds.any[0];
    return odds;
}

detail::Silhouette Around(const Bystander& bystander) {
    const auto& a = GetTuning().accuracy;
    const float distance = std::max(bystander.distance, 30.0f);
    auto angle = [distance](float cm) { return std::atan(cm / distance) * detail::kDegreesPerRadian; };
    detail::Silhouette out;
    // Their chest is above their middle.
    out.rects[0] = {bystander.yawDegrees, bystander.pitchDegrees - angle(20.0f), angle(0.5f * a.targetWidth),
                    angle(0.5f * a.targetHeightStanding), 1, -1};
    out.solid = out.count = 1;
    return out;
}

bool InReach(const ShooterState& shooter, const Bystander& bystander) {
    return shooter.weapon.maxRange <= 0 || bystander.distance <= shooter.weapon.maxRange;
}

float Logit(float p) { return std::log(p / (1.0f - p)); }

int Loaded(const ShooterState& shooter) { return std::clamp(shooter.roundsInMagazine, 0, kMaxString); }

struct Candidate {
    FireMode mode;
    int rounds;
};

// Every trigger pull the weapon and magazine allow this shooter, shortest first.
std::vector<Candidate> Candidates(const ShooterState& shooter) {
    const auto& v = GetTuning().modes;
    const WeaponProfile& weapon = shooter.weapon;
    const int loaded = Loaded(shooter);
    unsigned modes = weapon.fireModes & (kSingleFire | kBurstFire | kAutoFire);
    if (modes == 0) modes = kSingleFire;

    std::vector<Candidate> out;
    if (modes & kSingleFire) out.push_back({FireMode::Single, 1});
    const int burst = std::min(std::max(weapon.burstCount, 2), loaded);
    if (modes & kBurstFire) out.push_back({FireMode::Burst, burst});
    if (modes & kAutoFire) {
        const int most = std::min(static_cast<int>(v.maxAutoRounds[detail::Index(shooter.skill)]), loaded);
        for (const int rounds : kAutoLengths) {
            if (rounds > most) break;
            // A burst setting does the same job with less to get wrong.
            if ((rounds == 1 && (modes & kSingleFire)) || ((modes & kBurstFire) && rounds == burst)) continue;
            out.push_back({FireMode::Auto, rounds});
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Candidate& a, const Candidate& b) { return a.rounds < b.rounds; });
    return out;
}

}  // namespace

StringOdds FireStringOdds(const ShooterState& shooter, const TargetView& target, int rounds) {
    StringOdds result;
    result.rounds = std::clamp(rounds, 1, kMaxString);
    result.seconds = static_cast<float>(result.rounds - 1) * detail::SecondsBetweenRounds(shooter.weapon);
    const AimSolution aim = SolveAim(shooter, target);
    if (!detail::Shootable(shooter, target)) return result;

    const detail::Silhouette outline = detail::Outline(target, target.distance);
    const Odds odds = Evaluate(outline, aim, shooter, target, result.rounds);
    result.hitChance = odds.any[static_cast<std::size_t>(result.rounds - 1)];
    for (int i = 0; i < result.rounds; ++i) result.expectedHits += odds.each[static_cast<std::size_t>(i)];
    return result;
}

float RoundHitChance(const ShooterState& shooter, const TargetView& target, int round) {
    const int index = std::clamp(round, 0, kMaxString - 1);
    if (!detail::Shootable(shooter, target)) return 0;
    const Odds odds = Evaluate(detail::Outline(target, target.distance), SolveAim(shooter, target), shooter, target,
                               index + 1);
    return odds.each[static_cast<std::size_t>(index)];
}

float BystanderRisk(const ShooterState& shooter, const TargetView& target, const Bystander& bystander,
                    int rounds) {
    if (rounds <= 0 || !detail::Shootable(shooter, target) || !InReach(shooter, bystander)) return 0;
    const int length = std::min(rounds, kMaxString);
    const Odds odds = Evaluate(Around(bystander), SolveAim(shooter, target), shooter, target, length);
    return odds.any[static_cast<std::size_t>(length - 1)];
}

FirePlan PlanFire(const FireInput& input) {
    const auto& t = GetTuning();
    const auto& v = t.modes;
    const ShooterState& shooter = input.shooter;
    const TargetView& target = input.target;
    const std::size_t skill = detail::Index(shooter.skill);

    FirePlan plan;
    const std::vector<Candidate> candidates = Candidates(shooter);
    plan.mode = candidates.front().mode;
    if (!detail::Shootable(shooter, target) || Loaded(shooter) == 0) return plan;
    plan.aim = SolveAim(shooter, target);
    plan.rounds = std::max(candidates.front().rounds, 1);

    const int longest = std::max(candidates.back().rounds, 1);
    const Odds odds = Evaluate(detail::Outline(target, target.distance), plan.aim, shooter, target, longest);
    std::array<float, kMaxString> safe{};  // chance that no bystander is hit
    safe.fill(1.0f);
    for (const Bystander& bystander : input.bystanders) {
        if (!InReach(shooter, bystander)) continue;
        const Odds stray = Evaluate(Around(bystander), plan.aim, shooter, target, longest);
        for (int i = 0; i < longest; ++i) safe[static_cast<std::size_t>(i)] *= 1.0f - stray.any[static_cast<std::size_t>(i)];
    }

    // The shooter's misjudgement of one shot carries over to the string, and the
    // inexperienced also count the rounds as if each were a fresh chance.
    const float one = odds.any[0];
    const float told = Clamp01(input.perceivedChance);
    const bool biased = one > 1e-4f && one < 0.9999f && told > 1e-4f && told < 0.9999f;
    const float bias = biased ? Logit(told) - Logit(one) : 0.0f;
    auto perceived = [&](int rounds) {
        if (rounds == 1) return told;
        const float truth = odds.any[static_cast<std::size_t>(rounds - 1)];
        const float fresh = 1.0f - std::pow(1.0f - one, static_cast<float>(rounds));
        const float believed = Clamp01(truth + v.naiveBelief[skill] * std::max(fresh - truth, 0.0f));
        if (believed <= 1e-4f || believed >= 0.9999f) return believed;
        return Clamp01(detail::Logistic(Logit(believed) + bias));
    };

    // What an extra round has to buy: more when ammunition is short and when the target
    // is far enough off that spraying is a habit they were trained out of.
    const int capacity = std::max(shooter.weapon.magazineCapacity, 1);
    const float total = static_cast<float>(Loaded(shooter)) +
                        static_cast<float>(std::max(shooter.spareMagazines, 0) * capacity);
    const float ammo = Clamp01(total / (static_cast<float>(capacity) * (1.0f + t.fire.comfortableSpares)));
    const float far = Clamp(target.distance, 0, 1000000) / v.sprayReach[skill];
    const float price = v.roundPrice * (1.0f + v.scarcityPrice * (1.0f - ammo)) * (1.0f + far * far * far * far) *
                        (1.0f - t.fire.panic[skill] * Clamp01(shooter.stress));

    const int shortest = plan.rounds;
    const float base = perceived(shortest);
    float best = -1e30f;
    for (const Candidate& candidate : candidates) {
        const int rounds = std::max(candidate.rounds, 1);
        const float risk = 1.0f - safe[static_cast<std::size_t>(rounds - 1)];
        const float chance = perceived(rounds);
        if (rounds > shortest && (risk > v.maxRisk[skill] || chance - base < v.minGain)) continue;
        const float value = chance - price * static_cast<float>(rounds - 1) - v.riskWeight[skill] * risk;
        if (value <= best + 1e-5f) continue;
        best = value;
        plan.mode = candidate.mode;
        plan.rounds = rounds;
        plan.perceivedChance = chance;
        plan.bystanderRisk = risk;
    }

    plan.hitChance = odds.any[static_cast<std::size_t>(plan.rounds - 1)];
    for (int i = 0; i < plan.rounds; ++i) plan.expectedHits += odds.each[static_cast<std::size_t>(i)];
    plan.seconds = static_cast<float>(plan.rounds - 1) * detail::SecondsBetweenRounds(shooter.weapon);
    // A moment to see where the muzzle went, then the time the sights take to settle.
    plan.pauseSeconds = std::max(t.recoil.reactionSeconds + Clamp(shooter.weapon.settleSeconds, 0, 10),
                                 detail::SecondsBetweenRounds(shooter.weapon));
    return plan;
}

}  // namespace neoai
