// Give up, shoot, or move.
#include <algorithm>
#include <cmath>

#include "aim.h"
#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;

// The best shot this shooter could line up by stopping, shouldering and settling. Aim that is
// still coming on is no reason to wait: it comes on while they shoot.
ShooterState Settled(ShooterState shooter) {
    shooter.speed = 0;
    shooter.aimingDownSights = true;
    shooter.sightsUp = 1;
    shooter.secondsOnTarget = std::max(shooter.secondsOnTarget, 10.0f);
    shooter.recentShots = 0;
    shooter.turnRate = 0;
    shooter.acquireDegrees = 0;
    return shooter;
}

float PeekScore(const PeekOption& option, const ShooterState& shooter) {
    const auto& k = GetTuning().peek;
    const bool loaded = shooter.roundsInMagazine > 0;
    const float visible = Clamp01(option.targetVisible);

    float exposure = k.exposure * k.awareness[detail::Index(shooter.skill)] *
                     (1.0f + k.caution * (Clamp01(shooter.stress) + Clamp01(shooter.suppression) +
                                          1.0f - Clamp01(shooter.health)));
    // Nothing to shoot with: cover is all that matters, however unaware the shooter is.
    if (shooter.lookOnly) exposure *= k.lookExposure;
    else if (!loaded) exposure = k.exposure * k.reloadExposure;

    float score = -exposure * Clamp01(option.selfExposed);
    score -= k.travelPerMetre * (1.0f + Clamp01(shooter.suppression)) *
             Clamp(option.travelDistance, 0, 1000000) / 100.0f;
    if ((loaded || shooter.lookOnly) && visible > 0) {
        if (shooter.lookOnly) score += k.lookSee * std::min(1.0f, visible / k.lookEnough);
        else score += k.see * std::sqrt(visible) * (option.muzzleBlocked ? k.peekOnly : 1.0f);
        // A lean is worth something for what it hides behind, not in the open.
        if (option.lean != Lean::None && option.selfExposed <= k.leanCover) score += k.leanBonus;
    }
    if (option.stance == Stance::Crouched) score += k.crouchBonus;
    return score;
}

bool IsCurrentPose(const PeekOption& option, const ShooterState& shooter) {
    return option.travelDistance <= 1.0f && option.stance == shooter.stance &&
           option.lean == shooter.lean;
}

int BestAbove(const std::vector<PeekOption>& options, const ShooterState& shooter, float bar) {
    int best = -1;
    float bestScore = bar;
    for (std::size_t i = 0; i < options.size(); ++i) {
        const float score = PeekScore(options[i], shooter);
        if (score > bestScore) {
            best = static_cast<int>(i);
            bestScore = score;
        }
    }
    return best;
}

}  // namespace

float SurrenderChance(const SurrenderInput& input) {
    if (input.role != Role::Suspect && input.role != Role::Civilian) return 0;
    // Nobody surrenders to an empty room.
    if (input.visibleThreats <= 0 && !input.aimedAt && !input.threatBehind) return 0;

    const auto& g = GetTuning().surrender;
    float odds = input.role == Role::Civilian ? g.civilianBase
                                              : g.suspectBase[detail::Index(input.skill)];
    odds += g.surprise * Clamp01(input.surprise);
    odds += g.stress * Clamp01(input.stress);
    odds += g.injury * (1.0f - Clamp01(input.health));
    odds += g.lostMorale * (1.0f - Clamp01(input.morale));
    odds += g.perThreat * static_cast<float>(std::clamp(input.visibleThreats, 0, 4));
    odds -= g.perAlly * static_cast<float>(std::clamp(input.nearbyAllies, 0, 4));
    if (input.aimedAt) odds += g.aimedAt;
    if (input.threatBehind) odds += g.behind;
    if (input.outOfAmmo && input.role == Role::Suspect) odds += g.outOfAmmo;
    return Clamp01(detail::Logistic(odds - input.penalty));
}

bool WouldSurrender(const SurrenderInput& input, std::uint64_t seed) {
    return detail::Uniform(seed, 5) < SurrenderChance(input);
}

Engagement DecideEngagement(const FireInput& input) {
    const auto& f = GetTuning().fire;
    const ShooterState& shooter = input.shooter;
    const WeaponProfile& weapon = shooter.weapon;
    const int capacity = std::max(weapon.magazineCapacity, 1);
    const int rounds = std::max(shooter.roundsInMagazine, 0);
    const bool canReload = shooter.spareMagazines > 0;

    Engagement out;
    auto verdict = [&out](FireDecision decision) {
        out.decision = decision;
        return out;
    };

    if (rounds == 0) return verdict(canReload ? FireDecision::Reload : FireDecision::Hold);

    if (!detail::Shootable(shooter, input.target)) {
        // Nothing to shoot at: a good moment to top up.
        if (canReload && !input.underFire &&
            static_cast<float>(rounds) < f.tacticalReloadFraction * static_cast<float>(capacity))
            return verdict(FireDecision::Reload);
        return verdict(FireDecision::Hold);
    }
    const std::size_t skill = detail::Index(FiringSkill(shooter));
    const float stress = FiringStress(shooter);
    // Everyone but the untrained checks who is downrange.
    if (input.friendlyInLine && FiringSkill(shooter) != Skill::Untrained) return verdict(FireDecision::Hold);

    out.plan = PlanFire(input);
    // Even the shortest pull is too likely to hit someone it must not.
    if (out.plan.bystanderRisk > GetTuning().modes.maxRisk[skill]) return verdict(FireDecision::Hold);

    // How sure does this shooter need to be?
    const float total = static_cast<float>(rounds) +
                        static_cast<float>(std::max(shooter.spareMagazines, 0) * capacity);
    const float ammo = Clamp01(total / (static_cast<float>(capacity) * (1.0f + f.comfortableSpares)));
    float minimum = (weapon.lethal ? f.minChanceLethal : f.minChanceLessLethal) +
                    f.discipline[skill] + f.scarcity * (1.0f - ammo);
    minimum *= 1.0f - f.panic[skill] * stress;
    const bool suppressing = input.underFire && weapon.lethal && ammo >= f.suppressiveReserve;
    if (suppressing) minimum = std::min(minimum, f.suppressiveChance);
    minimum = Clamp(minimum, 0.02f, 0.95f);

    const float perceived = Clamp01(out.plan.perceivedChance);
    // What would waiting buy? The shooter judges the improvement, added to what it believes.
    const float gain = TrueHitChance(Settled(shooter), input.target) -
                       TrueHitChance(shooter, input.target);

    if (perceived < minimum) {
        const bool worthIt = gain >= f.minGain && perceived + gain >= minimum;
        return verdict(worthIt ? FireDecision::ImproveAim : FireDecision::Hold);
    }
    const float patience = f.patientChance * (1.0f - f.panic[skill] * stress);
    if (!input.underFire && perceived < patience && gain >= f.patientGain)
        return verdict(FireDecision::ImproveAim);
    return verdict(FireDecision::Fire);
}

FireDecision DecideFire(const FireInput& input) { return DecideEngagement(input).decision; }

float ScorePeek(const PeekOption& option, const ShooterState& shooter) {
    return PeekScore(option, shooter);
}

int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter) {
    float bar = 0;
    bool known = false;
    for (const PeekOption& option : options) {
        if (!IsCurrentPose(option, shooter)) continue;
        const float score = PeekScore(option, shooter);
        bar = known ? std::max(bar, score) : score;
        known = true;
    }
    const int best = BestAbove(options, shooter, bar + GetTuning().peek.margin);
    return best;
}

int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter,
               const PeekOption& current) {
    PeekOption here = current;
    here.travelDistance = 0;
    return BestAbove(options, shooter, PeekScore(here, shooter) + GetTuning().peek.margin);
}

}  // namespace neoai
