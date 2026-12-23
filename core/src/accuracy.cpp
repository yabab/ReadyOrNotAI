// How likely a shot is to land, and how likely the shooter thinks it is.
#include <array>
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::kDegreesPerRadian;

constexpr float kMinDistance = 30.0f;      // cm, muzzle to chest
constexpr float kMinSigma = 0.02f;         // degrees

float LeanMultiplier(const Tuning::Accuracy& a, Lean lean) {
    switch (lean) {
        case Lean::Left:
        case Lean::Right: return a.sideLeanMultiplier;
        case Lean::Up:
        case Lean::Down: return a.verticalLeanMultiplier;
        case Lean::DownLeft:
        case Lean::DownRight: return a.diagonalLeanMultiplier;
        default: return 1.0f;
    }
}

// Share of a normal distribution (mean `mean`, deviation `sigma`) within [-half, half].
double Within(double half, double mean, double sigma) {
    const double scale = 1.0 / (sigma * 1.4142135623730951);
    return 0.5 * (std::erf((half - mean) * scale) - std::erf((-half - mean) * scale));
}

// Chance that at least one of `pellets` lands: integrates over where the shot as a whole
// is pointed (sigma), each pellet then scattering independently around it (pelletSigma).
// The integrand is symmetric left/right and up/down, so one quadrant is enough.
double PelletChance(double halfWidth, double halfHeight, double sigma, double pelletSigma,
                    int pellets) {
    constexpr int kSteps = 21;      // from the centre out
    constexpr double kReach = 4.0;  // standard deviations
    std::array<double, kSteps> weight{}, across{}, up{};
    double total = 0;
    for (int i = 0; i < kSteps; ++i) {
        const double z = kReach * i / (kSteps - 1);
        weight[i] = (i == 0 ? 1.0 : 2.0) * std::exp(-0.5 * z * z);  // both sides
        total += weight[i];
        across[i] = Within(halfWidth, z * sigma, pelletSigma);
        up[i] = Within(halfHeight, z * sigma, pelletSigma);
    }
    double miss = 0;
    for (int i = 0; i < kSteps; ++i)
        for (int j = 0; j < kSteps; ++j)
            miss += weight[i] * weight[j] * std::pow(1.0 - across[i] * up[j], pellets);
    return 1.0 - miss / (total * total);
}

}  // namespace

float AimErrorDegrees(const ShooterState& shooter, const TargetView& target) {
    const auto& a = GetTuning().accuracy;
    const WeaponProfile& weapon = shooter.weapon;

    float ads = 1.0f;
    if (shooter.aimingDownSights) {
        // A zero read from the game means "no data", not a perfect weapon.
        ads = weapon.adsSpreadMultiplier > 0 ? Clamp(weapon.adsSpreadMultiplier, 0.05f, 1.0f) : 0.5f;
    }
    const float shots = Clamp(static_cast<float>(shooter.recentShots), 0, a.recoilShotCap);
    const float cone = Clamp(weapon.baseSpreadDegrees, 0, 45) * ads +
                       Clamp(weapon.recoilDegrees, 0, 45) * shots;
    const float mechanical = cone * a.spreadToSigma;
    const float hand = a.handErrorDegrees * (shooter.aimingDownSights ? a.handAdsMultiplier : 1.0f) *
                       a.skillAimMultiplier[detail::Index(shooter.skill)];
    float sigma = std::hypot(mechanical, hand);

    const float running = Clamp01(shooter.speed / a.fullSpeed);
    sigma *= 1.0f + (Clamp(weapon.movingSpreadMultiplier, 1, 20) - 1.0f) * running;
    if (shooter.stance == Stance::Crouched) sigma *= a.crouchMultiplier;
    sigma *= LeanMultiplier(a, shooter.lean);

    const float stress = Clamp01(shooter.stress);
    sigma *= 1.0f + a.stressFactor * stress * stress;
    sigma *= 1.0f + a.injuryFactor * (1.0f - Clamp01(shooter.health));
    sigma *= 1.0f + a.suppressionFactor * Clamp01(shooter.suppression);
    sigma *= 1.0f + a.impairmentFactor * Clamp01(shooter.impairment);

    const float settle = Clamp(weapon.settleSeconds, 0.01f, 10);
    sigma *= 1.0f + a.settleFactor * std::exp(-Clamp(shooter.secondsOnTarget, 0, 1000) / settle);

    // Tracking error: the sights trail a target that is moving across them.
    const float distance = Clamp(target.distance, kMinDistance, 1000000);
    const float across = Clamp(std::fabs(target.speedAcross), 0, 3000);
    const float tracking = std::atan(across * a.trackingLagSeconds / distance) * kDegreesPerRadian;

    return Clamp(std::hypot(sigma, tracking), kMinSigma, 90.0f);
}

float TrueHitChance(const ShooterState& shooter, const TargetView& target) {
    const auto& a = GetTuning().accuracy;
    const WeaponProfile& weapon = shooter.weapon;
    const float visible = Clamp01(target.visibleFraction);
    if (visible <= 0 || !(target.distance >= 0)) return 0;
    if (weapon.maxRange > 0 && target.distance > weapon.maxRange) return 0;

    // The visible part of the body as a rectangle of the same proportions, seen as angles.
    const float distance = std::max(target.distance, kMinDistance);
    const float scale = std::sqrt(visible);
    const float height = target.stance == Stance::Crouched ? a.targetHeightCrouched
                                                           : a.targetHeightStanding;
    const float halfWidth = std::atan(0.5f * a.targetWidth * scale / distance) * kDegreesPerRadian;
    const float halfHeight = std::atan(0.5f * height * scale / distance) * kDegreesPerRadian;
    const float sigma = AimErrorDegrees(shooter, target);

    if (weapon.pelletsPerShot <= 1) {
        // Independent normal errors in yaw and pitch against a rectangle: exact.
        return Clamp01(static_cast<float>(Within(halfWidth, 0, sigma) * Within(halfHeight, 0, sigma)));
    }
    const float pelletCone = weapon.pelletSpreadDegrees > 0 ? weapon.pelletSpreadDegrees
                                                            : a.pelletSpreadDegrees;
    const float pelletSigma = std::max(pelletCone * a.spreadToSigma, 0.1f);
    return Clamp01(static_cast<float>(PelletChance(halfWidth, halfHeight, sigma, pelletSigma,
                                                   std::min(weapon.pelletsPerShot, 100))));
}

float PerceivedHitChance(float trueChance, Skill skill, float stress, std::uint64_t seed) {
    const auto& p = GetTuning().perception;
    const float chance = Clamp01(trueChance);
    // Nobody is wrong about certainties: an unseen target cannot be hit.
    if (chance <= 0.0f || chance >= 1.0f) return chance;

    const std::size_t i = detail::Index(skill);
    const float direction = detail::Uniform(seed, 1) < p.overconfidence[i] ? 1.0f : -1.0f;
    const float size = p.misjudgeMin[i] +
                       (p.misjudgeMax[i] - p.misjudgeMin[i]) * detail::Uniform(seed, 2);
    const float error = direction * size * (1.0f + p.stressWidening * Clamp01(stress));

    // The error is added to the log-odds, so the result stays within 0..1 and still
    // rises with the true chance.
    return Clamp01(detail::Logistic(std::log(chance / (1.0f - chance)) + error));
}

std::uint64_t MixSeed(std::uint64_t a, std::uint64_t b) {
    return detail::SplitMix64(detail::SplitMix64(a) ^ b);
}

AimOffset SampleAimError(float errorDegrees, std::uint64_t seed) {
    const float sigma = Clamp(errorDegrees, 0, 90);
    // Box-Muller.
    const float radius = sigma * std::sqrt(-2.0f * std::log(detail::Uniform(seed, 3)));
    const float angle = 6.283185307179586f * detail::Uniform(seed, 4);
    return {radius * std::cos(angle), radius * std::sin(angle)};
}

}  // namespace neoai
