// How likely a swing is to strike, and whether its owner takes it.
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::kDegreesPerRadian;

constexpr int kSteps = 12;              // of the windup
constexpr float kBehind = 90.0f;        // the game starts no swing at a target behind it

float Wrapped(float radians) { return std::remainder(radians, 6.283185307179586f); }

// Chance that a normal error around `mean` stays at or under `limit`.
float Under(float limit, float mean, float sigma) {
    return 0.5f * std::erfc((mean - limit) / (std::max(sigma, 0.1f) * 1.4142135623730951f));
}

// The two animations the game picks between, for what the attacker holds.
struct Set {
    Tuning::Melee::Pair seconds, lunge, aside;
};

Set Animations(SwingKind kind) {
    const auto& t = GetTuning().melee;
    switch (kind) {
        case SwingKind::Rifle: return {t.rifleSeconds, t.rifleLungeCm, {0, 0}};
        case SwingKind::Pistol: return {t.pistolSeconds, t.pistolLungeCm, {0, 0}};
        case SwingKind::Knife: return {t.knifeSeconds, {0, 0}, {0, 0}};
        default: return {t.bareSeconds, t.bareLungeCm, t.bareSideCm};
    }
}

struct Velocity {
    float x, y;
};

// The target's velocity in the frame of the attacker as it faces at the start.
Velocity Moving(const MeleeTarget& target) {
    const float bearing = Clamp(target.bearing, -180, 180) / kDegreesPerRadian;
    const float away = Clamp(target.speedAway, -3000, 3000), across = Clamp(target.speedAcross, -3000, 3000);
    return {away * std::cos(bearing) - across * std::sin(bearing),
            away * std::sin(bearing) + across * std::cos(bearing)};
}

// Chance that the target is in the way of the ball, when it is swept at `at`.
float SwingChance(const MeleeTarget& target, const SwingPoint& at) {
    const auto& t = GetTuning().melee;
    if (at.ahead <= 0) return 0;
    // Someone on the move may change course: the doubt grows the way they are going.
    const Velocity v = Moving(target);
    const float share = t.motionUncertainty * at.seconds;
    const float pace = 0.3f * share * std::hypot(v.x, v.y);
    // A body is round: met off centre, it is met deeper.
    const float off = Clamp01(std::fabs(at.side) / std::max(t.halfWidth, 1.0f));
    const float along = Under(t.reachCm + t.front * std::sqrt(1.0f - off * off), at.ahead,
                              std::hypot(t.sigmaAlongCm, std::hypot(share * v.x, pace)));
    const float spread = std::hypot(t.sigmaSideCm, std::hypot(share * v.y, pace));
    return along * Clamp01(Under(t.halfWidth, at.side, spread) - Under(-t.halfWidth, at.side, spread));
}

}  // namespace

SwingPoint PredictSwing(const MeleeAttacker& attacker, const MeleeTarget& target, int variant) {
    const auto& t = GetTuning().melee;
    const Set set = Animations(attacker.kind);
    const std::size_t i = variant > 0 ? 1 : 0;
    const float bearing = Clamp(target.bearing, -180, 180) / kDegreesPerRadian;
    const float distance = Clamp(target.distance, 0, 100000);
    const Velocity v = Moving(target);

    // In the frame of the attacker as it faces now: x ahead, y to the right.
    float x = distance * std::cos(bearing), y = distance * std::sin(bearing);
    // (slipX, slipY): how far the animation's own sidestep has carried it, which it does not
    // turn after.
    float ax = 0, ay = 0, heading = 0, slipX = 0, slipY = 0;
    const float step = set.seconds[i] / kSteps;
    const float rate = attacker.kind == SwingKind::Bare ? t.bareTurnRate : t.turnRate;
    const float turned = 1.0f - std::exp(-Clamp(rate, 0, 100) * step);
    for (int n = 0; n < kSteps; ++n) {
        x += v.x * step;
        y += v.y * step;
        if (attacker.kind == SwingKind::Knife) {  // the legs are the attacker's own
            ax += Clamp(attacker.speedAhead, -3000, 3000) * step;
            ay += Clamp(attacker.speedRight, -3000, 3000) * step;
        } else {
            const float sideX = -set.aside[i] * std::sin(heading) / kSteps;
            const float sideY = set.aside[i] * std::cos(heading) / kSteps;
            ax += set.lunge[i] * std::cos(heading) / kSteps + sideX;
            ay += set.lunge[i] * std::sin(heading) / kSteps + sideY;
            slipX += sideX;
            slipY += sideY;
        }
        // The two bodies cannot pass through each other.
        const float closest = t.gapCm + Clamp(target.beyond, -t.gapCm, 200);
        const float gap = std::hypot(x - ax, y - ay);
        if (gap < closest && gap > 1.0f) {
            ax = x - (x - ax) / gap * closest;
            ay = y - (y - ay) / gap * closest;
        }
        heading += Wrapped(std::atan2(y - (ay - slipY), x - (ax - slipX)) - heading) * turned;
    }
    const float rx = x - ax, ry = y - ay;
    return {set.seconds[i], rx * std::cos(heading) + ry * std::sin(heading),
            -rx * std::sin(heading) + ry * std::cos(heading)};
}

float TrueMeleeHitChance(const MeleeAttacker& attacker, const MeleeTarget& target) {
    if (target.blocked || !(std::fabs(target.bearing) <= kBehind)) return 0;
    // The game picks either animation of the set.
    return Clamp01(0.5f * SwingChance(target, PredictSwing(attacker, target, 0)) +
                   0.5f * SwingChance(target, PredictSwing(attacker, target, 1)));
}

float PerceivedMeleeHitChance(float trueChance, const MeleeAttacker& attacker, std::uint64_t seed) {
    const auto& t = GetTuning().melee;
    const float shaken = Clamp01(Clamp01(attacker.stress) + Clamp01(attacker.impairment) +
                                 t.injuryMisjudge * (1.0f - Clamp01(attacker.health)));
    return PerceivedHitChance(trueChance, attacker.skill, shaken, seed);
}

float MinMeleeChance(const MeleeAttacker& attacker) {
    const auto& t = GetTuning();
    const std::size_t i = detail::Index(attacker.skill);
    // The temper that governs the trigger governs the fist.
    return Clamp01((t.melee.minChance + t.fire.discipline[i]) *
                   (1.0f - t.fire.panic[i] * Clamp01(attacker.stress)));
}

}  // namespace neoai
