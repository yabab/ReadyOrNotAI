// From the numbers the game keeps about a weapon to how it behaves in the hands.
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;

constexpr float kRootThird = 0.57735027f;  // uniform +-a has standard deviation a / sqrt(3)

// 0 for anything that does not look like a measurement.
float Positive(float value) { return value > 0 && std::isfinite(value) ? value : 0.0f; }

float Or(float value, float otherwise) { return Positive(value) > 0 ? value : otherwise; }

float Finite(float value, float otherwise) { return std::isfinite(value) ? value : otherwise; }

float Magnitude(const Vec3& v) {
    return Positive((std::fabs(v.x) + std::fabs(v.y) + std::fabs(v.z)) / 3.0f);
}

}  // namespace

WeaponProfile BuildWeaponProfile(const WeaponData& data, const WeaponProfile& fallback) {
    const auto& t = GetTuning();
    const auto& h = t.handling;
    WeaponProfile out = fallback;
    WeaponHandling& handling = out.handling;

    if (data.secondsPerShot > 0.001f)
        out.roundsPerMinute = Clamp(60.0f / (data.secondsPerShot + Positive(data.refireDelay)), 1, 3000);
    if (data.magazineCapacity > 0) out.magazineCapacity = data.magazineCapacity;
    if (data.projectiles > 0) out.pelletsPerShot = data.projectiles;
    if (data.fireModes != 0) out.fireModes = data.fireModes & (kSingleFire | kBurstFire | kAutoFire);
    if (data.burstCount > 1) out.burstCount = data.burstCount;

    // Heft, from what the game authors: how long the weapon is, how much it drags behind a
    // turning view, how far it floats. Weight is a separate term, and often not set at all.
    const float weight = Positive(data.itemWeight) > 0
                             ? (data.itemWeight + Positive(data.attachmentWeight)) * h.weightToKg
                             : handling.weightKg;
    const float reach = Or(data.reachCm, handling.reachCm);
    handling.weightKg = weight;
    handling.reachCm = reach;
    const float dragAim = Positive(std::fabs(data.inertiaDragAimRotation));
    const float freeAim = Positive(data.freeAimLimit) * h.freeAimToDegrees;
    const float length = Or(reach, h.referenceReachCm) / h.referenceReachCm;
    float heft = std::pow(length, h.lengthExponent) *
                 std::pow(Or(dragAim, h.referenceDrag) / h.referenceDrag, h.dragExponent) *
                 std::pow((h.referenceFreeAim + freeAim) / (2 * h.referenceFreeAim), h.freeAimExponent);
    if (weight > 0) heft *= std::pow(weight / h.referenceWeightKg, h.weightExponent);
    heft = Clamp(heft, 0.05f, 20.0f);
    const float adsSpeed = Clamp(Or(data.adsSpeedMultiplier, 1), 0.25f, 4);
    handling.swingSeconds = h.swingSecondsPer90 * std::pow(heft, h.swingExponent) / adsSpeed;
    const bool sized = weight > 0 || reach > 0 || dragAim > 0;  // else the class default stands
    out.settleSeconds = fallback.settleSeconds * (sized ? std::pow(heft, h.settleExponent) : 1.0f) / adsSpeed;
    // A short weapon has a short sight radius.
    handling.holdFactor = std::pow(heft, h.holdExponent) * std::pow(1.0f / length, h.sightRadiusExponent);

    // The game's own drag values where it has them; heft where not.
    const float heavy = std::sqrt(heft);
    handling.lagSeconds = Clamp(dragAim > 0 ? dragAim * h.dragToLagSeconds : h.lagSeconds * heavy, 0, 1);
    const float dragStrafe = Positive(std::fabs(data.inertiaDragStrafeRotation));
    handling.strafeDegrees =
        Clamp(dragStrafe > 0 ? dragStrafe * h.strafeToDegrees : h.strafeDegrees * heavy, 0, 180);

    float bounce = 0;
    int cues = 0;
    auto cue = [&](const Vec3& scale, float usual) {
        const float size = Magnitude(scale);
        if (size <= 0 || usual <= 0) return;
        bounce += Clamp(size / usual, 0.1f, 5.0f);
        ++cues;
    };
    cue(data.movementRotationScale, h.movementRotationReference);
    cue(data.movementSpeedScale, h.movementScaleReference);
    handling.swayDegrees = h.swayDegrees * (cues > 0 ? bounce / static_cast<float>(cues) : heavy);
    handling.speedScale = Clamp(Or(data.movementSpeedMultiplier, 1), 0.25f, 2.0f);

    // Spread, as the game draws it: each axis evenly from +- these.
    // A suppressor can take the pattern to nothing, so once read a 0 here is a 0.
    const float spread = data.spreadRead ? Clamp(Finite(data.spreadMultiplier, 1), 0, 20)
                                         : Clamp(Or(data.spreadMultiplier, 1), 0.05f, 20);
    auto range = [&](float value, float unit) { return Positive(std::fabs(value)) * unit * spread; };
    handling.spreadYawDegrees = range(data.spreadPattern.yawDegrees, h.spreadToDegrees);
    handling.spreadPitchDegrees = range(data.spreadPattern.pitchDegrees, h.spreadToDegrees);
    if (!data.ignoreAmmoSpread) {
        handling.ammoYawDegrees = range(data.ammoSpread.yawDegrees, h.ammoSpreadToDegrees);
        handling.ammoPitchDegrees = range(data.ammoSpread.pitchDegrees, h.ammoSpreadToDegrees);
    }
    // The same as one cone, for anything that wants a single number.
    const float mean = (handling.spreadYawDegrees + handling.spreadPitchDegrees + handling.ammoYawDegrees +
                        handling.ammoPitchDegrees) / 2.0f;
    out.baseSpreadDegrees = mean > 0 || data.spreadRead ? mean * kRootThird / t.accuracy.spreadToSigma
                                                        : fallback.baseSpreadDegrees * spread;
    if (data.spreadRead || Positive(data.adsSpreadMultiplier) > 0)
        out.adsSpreadMultiplier = Clamp(Finite(data.adsSpreadMultiplier, 1), 0, 4);
    handling.velocitySpread = Positive(data.velocitySpreadMultiplier) * h.velocitySpreadToDegrees;
    // Zero is a common and meaningful value for these, so "read" is told apart from "0".
    handling.gameSpread = data.spreadRead || mean > 0;
    handling.firstShotSpreadScale =
        handling.gameSpread && data.firstShotSpread >= 0 ? data.firstShotSpread : 1.0f;
    handling.firstShotStays = data.firstShotResetTime > 0;
    handling.bloomRecoverRate = Positive(data.spreadReturnRate) * h.spreadReturnToRate;

    const float deadzone = Or(data.deadzoneMultiplier, 1);
    handling.freeAimDegrees = Positive(data.freeAimLimit) * h.freeAimToDegrees * deadzone;
    handling.freeAimAdsDegrees = Positive(data.freeAimLimitAds) * h.freeAimToDegrees * deadzone;
    handling.freeAimRate = Positive(data.freeAimInterpSpeed) * h.freeAimInterpToRate;
    handling.adsZoom = std::max(Or(data.adsZoom, 1), 1.0f);

    // Recoil. The class "recoil degrees" stood for all of it; with climb modelled it goes.
    const float up = h.recoilPitchToDegrees * Or(data.verticalRecoilMultiplier, 1);
    const float across = data.recoilYawZeroed
                             ? 0.0f
                             : h.recoilYawToDegrees * Or(data.horizontalRecoilMultiplier, 1);
    float climb = 0, side = 0;
    int steps = 0;
    for (const AimOffset& step : data.recoilPattern) {
        if (steps == kRecoilSteps) break;
        AimOffset& kick = handling.recoil[static_cast<std::size_t>(steps++)];
        kick.pitchDegrees = Positive(std::fabs(step.pitchDegrees)) * up;
        kick.yawDegrees = std::isfinite(step.yawDegrees) ? step.yawDegrees * across : 0.0f;
        climb += kick.pitchDegrees;
        side += std::fabs(kick.yawDegrees);
    }
    if (steps > 0) {  // the game's pattern, even where it says no kick at all
        handling.recoilSteps = steps;
        handling.climbDegrees = climb / static_cast<float>(steps);
        handling.sideDegrees = side / static_cast<float>(steps);
        handling.stillKickScale = h.stillKickScale;
    } else {
        handling.recoilSteps = 0;
        handling.climbDegrees =
            fallback.recoilDegrees * h.climbPerRecoilDegree * Or(data.verticalRecoilMultiplier, 1);
        handling.sideDegrees = handling.climbDegrees / 2;
    }
    out.recoilDegrees = 0;
    handling.climbGrowth = std::isfinite(data.recoilMultiplierPitch) ? data.recoilMultiplierPitch : 0.0f;
    handling.yawGrowth = std::isfinite(data.recoilMultiplierYaw) ? data.recoilMultiplierYaw : 0.0f;
    handling.firstShotClimbScale = Or(data.firstShotRecoil, 1);
    handling.adsClimbScale = Or(data.adsRecoilMultiplier, 1);
    handling.kickRate = h.recoilApplyRate;
    handling.returnShare = detail::Clamp01(data.recoilReturnPercentage);
    handling.returnRate = Positive(data.recoilReturnInterpSpeed) * h.recoilReturnInterpToRate;

    handling.blockedCm = data.useLowReady ? Positive(data.lowReadyCm) : 0.0f;
    return out;
}

}  // namespace neoai
