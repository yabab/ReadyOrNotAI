// How likely a shot is to land, where to point it, and how likely the shooter thinks it is.
#include <array>
#include <cmath>

#include "aim.h"
#include "math.h"

namespace neoai {
namespace detail {
namespace {

constexpr float kMinDistance = 30.0f;      // cm, muzzle to chest
constexpr float kMinSigma = 0.02f;         // degrees
constexpr float kRootThird = 0.57735027f;  // uniform +-a has standard deviation a / sqrt(3)
// The game adds a fresh +-a to its pending spread with every round; after n of them the
// pending amount averages about this times a times sqrt(n).
constexpr float kPendingPerShot = 0.4607f;

float FullLeanMultiplier(const Tuning::Accuracy& a, Lean lean) {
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
// Half a lean costs half of what all of it does.
float LeanMultiplier(const Tuning::Accuracy& a, const ShooterState& shooter) {
    return 1.0f + (FullLeanMultiplier(a, shooter.lean) - 1.0f) * Clamp01(shooter.leanShare);
}

// Area under the normal distribution's cumulative curve up to `z`.
double Cumulated(double z) {
    return z * 0.5 * std::erfc(-z * 0.7071067811865476) + 0.3989422804014327 * std::exp(-0.5 * z * z);
}

// Chance that mean + a normal error (`sigma`) + an even one (+-`even`) ends up in [-half, half].
double Within(double half, double mean, double sigma, double even) {
    if (sigma < 1e-4) sigma = 1e-4;
    if (even < 0.2 * sigma) {  // too little of the even part to matter: all one bell curve
        const double scale = 1.0 / (std::sqrt(sigma * sigma + even * even / 3) * 1.4142135623730951);
        return 0.5 * (std::erf((half - mean) * scale) - std::erf((-half - mean) * scale));
    }
    auto below = [&](double x) {
        return sigma / (2 * even) * (Cumulated((x + even) / sigma) - Cumulated((x - even) / sigma));
    };
    return std::clamp(below(half - mean) - below(-half - mean), 0.0, 1.0);
}

// This long after the last round the game ends the spell of firing: it starts giving the
// kick back and counts from the start of the recoil pattern again.
float ResetSeconds(const WeaponProfile& weapon) { return 2.0f * SecondsBetweenRounds(weapon) + 0.05f; }

// How far up the sights are, and a multiplier that they bring in with them.
float SightsUp(const ShooterState& shooter) {
    return shooter.aimingDownSights ? Clamp01(shooter.sightsUp) : 0.0f;
}
float Sighted(const ShooterState& shooter, float whenUp) { return 1.0f + (whenUp - 1.0f) * SightsUp(shooter); }

bool Rested(const ShooterState& shooter) {
    return shooter.recentShots <= 0 || shooter.secondsSinceShot >= ResetSeconds(shooter.weapon);
}

int RecentShots(const ShooterState& shooter) {
    return std::clamp(shooter.recentShots, 0, static_cast<int>(GetTuning().accuracy.recoilShotCap));
}

// The wobble of a steady pair of hands that hold it, whoever's.
float HandError(const ShooterState& shooter) {
    const auto& a = GetTuning().accuracy;
    const WeaponHandling& handling = shooter.weapon.handling;
    const float hand = a.handErrorDegrees * Clamp(handling.holdFactor, 0.1f, 10);
    return hand * Sighted(shooter, a.handAdsMultiplier / std::pow(Clamp(handling.adsZoom, 1, 20), a.zoomExponent));
}

// This shooter's own share of what their level gives, or the middle of it.
float OwnError(const ShooterState& shooter) {
    if (shooter.aimError > 0) return Clamp(shooter.aimError, 0.01f, 100);
    const auto& a = GetTuning().accuracy;
    return (a.aimErrorLow[Index(shooter.skill)] + a.aimErrorHigh[Index(shooter.skill)]) / 2;
}
float OwnTrail(const ShooterState& shooter) {
    return shooter.trail > 0 ? Clamp(shooter.trail, 0, 100) : GetTuning().accuracy.trail[Index(shooter.skill)];
}
float OwnSwing(const ShooterState& shooter) {
    return shooter.swing > 0 ? Clamp(shooter.swing, 0.01f, 100) : GetTuning().accuracy.swing[Index(shooter.skill)];
}

// The aim built up on `part`, 0..1.
float BuiltOn(const ShooterState& shooter, int part) {
    const float built = Clamp01(shooter.aimBuilt);
    return shooter.builtOn < 0 || part < 0 || part == shooter.builtOn ? built : built * Clamp01(shooter.builtKept);
}

bool IsHead(int part) { return part == static_cast<int>(BodyPart::Head); }
// Arms and legs. -1, the plain silhouette, is a body.
bool IsLimb(int part) { return part >= static_cast<int>(BodyPart::LeftArm); }

// What aiming at that part makes of the shooter's own error until aim has built on it.
float OnPart(const ShooterState& shooter, int part, float sigma) {
    const auto& a = GetTuning().accuracy;
    const float missing = 1.0f - BuiltOn(shooter, part);
    if (missing <= 0) return sigma;
    if (IsHead(part)) return std::hypot(sigma, a.headDegrees * missing);
    if (IsLimb(part)) return std::hypot(sigma, a.limbDegrees * missing);
    return sigma * (1.0f + (a.torsoFactor - 1.0f) * missing);
}

// What their state multiplies that by.
float StateFactor(const ShooterState& shooter) {
    const auto& a = GetTuning().accuracy;
    float factor = shooter.stance == Stance::Crouched ? a.crouchMultiplier : 1.0f;
    factor *= LeanMultiplier(a, shooter);
    const float stress = Clamp01(shooter.stress);
    factor *= 1.0f + a.stressFactor * stress * stress;
    return factor * (1.0f + a.injuryFactor * (1.0f - Clamp01(shooter.health)));
}

// Whether the player's weapon has its first-shot flag set for this round.
bool FirstShot(const WeaponHandling& handling, bool first) { return first || handling.firstShotStays; }

// What multiplies all of the game's spread for this shooter right now.
float SpreadFactor(const ShooterState& shooter, bool first) {
    const WeaponProfile& weapon = shooter.weapon;
    const float flagged = Clamp(weapon.handling.firstShotSpreadScale, 0.0f, 4.0f);
    // For an AI the game never clears the flag; and pellets it scatters itself.
    if (weapon.pelletsPerShot > 1) return flagged;
    const float players = FirstShot(weapon.handling, first) ? flagged : 1.0f;
    // What the game has already put on the bullet cannot be taken off again.
    if (!shooter.replacesGameSpread) return std::max(flagged, players);
    return players * Sighted(shooter, Clamp(weapon.adsSpreadMultiplier, 0.0f, 4.0f));
}

float MovingSpread(const ShooterState& shooter) {
    return Clamp(shooter.weapon.handling.velocitySpread, 0, 1) * Clamp(shooter.speed, 0, 3000);
}

// The weapon's own scatter for one projectile, `before` rounds into a spell of firing,
// the last of them `since` seconds ago (negative: unknown, so just now).
Scatter WeaponScatter(const ShooterState& shooter, int before, float since, bool first) {
    const auto& a = GetTuning().accuracy;
    const WeaponProfile& weapon = shooter.weapon;
    const WeaponHandling& h = weapon.handling;
    const float dt = SecondsBetweenRounds(weapon);
    const float fade = Clamp(h.bloomRecoverRate, 0, 1000);
    const int shots = std::clamp(before, 0, static_cast<int>(a.recoilShotCap));
    Scatter out;

    if (!h.gameSpread) {  // a hand-made profile: one bell-shaped cone
        // A zero read from the game means "no data", not a perfect weapon.
        const float ads = Sighted(shooter, weapon.adsSpreadMultiplier > 0
                                               ? Clamp(weapon.adsSpreadMultiplier, 0.05f, 1.0f)
                                               : 0.5f);
        const float bloom = static_cast<float>(shots) * (since > 0 ? std::exp(-fade * since) : 1.0f);
        const float scale = first ? Clamp(h.firstShotSpreadScale, 0.0f, 4.0f) : 1.0f;
        const float cone = (Clamp(weapon.baseSpreadDegrees, 0, 45) * ads + Clamp(weapon.recoilDegrees, 0, 45) * bloom) *
                           scale;
        out.sigmaX = out.sigmaY = std::hypot(cone * a.spreadToSigma, MovingSpread(shooter) * kRootThird);
        return out;
    }

    // Each earlier round left something behind, fading since it was fired. (The game
    // keeps this from AI; the mod adds it, so that they are under the same rules.)
    float squares = 0;
    for (int k = 0; k < shots; ++k) {
        const float age = (since >= 0 ? since : dt) + static_cast<float>(k) * dt;
        const bool flagged = FirstShot(h, k == shots - 1);
        const float share = std::exp(-fade * age) * (flagged ? Clamp(h.firstShotSpreadScale, 0.0f, 4.0f) : 1.0f);
        squares += share * share;
    }
    const float pending = kPendingPerShot * std::sqrt(squares);  // x the pattern's half range

    const float factor = SpreadFactor(shooter, first);
    const float moving = MovingSpread(shooter);
    auto axis = [&](float pattern, float ammo, float& sigma, float& even) {
        pattern = Clamp(pattern, 0, 45);
        ammo = Clamp(ammo, 0, 45);
        // The widest of the three is kept even; the others and the pending spread are
        // folded into the bell-shaped part with the same variance.
        const float widest = std::max({pattern, ammo, moving});
        const float grown = pattern * (1.0f + pending);
        const float rest = pattern * pattern + ammo * ammo + moving * moving - widest * widest;
        even = widest * factor;
        sigma = std::sqrt(std::max(rest + grown * grown - pattern * pattern, 0.0f) / 3.0f) * factor;
    };
    axis(h.spreadYawDegrees, h.ammoYawDegrees, out.sigmaX, out.evenX);
    axis(h.spreadPitchDegrees, h.ammoPitchDegrees, out.sigmaY, out.evenY);
    return out;
}

// Shotguns with no spread data: a cone of pellets around the shot.
bool PlainPellets(const WeaponProfile& weapon) { return weapon.pelletsPerShot > 1 && !weapon.handling.gameSpread; }

float PlainPelletSigma(const WeaponProfile& weapon) {
    const auto& a = GetTuning().accuracy;
    const float cone = weapon.pelletSpreadDegrees > 0 ? weapon.pelletSpreadDegrees : a.pelletSpreadDegrees;
    return std::max(cone * a.spreadToSigma, 0.1f);
}

Scatter ProjectileScatter(const ShooterState& shooter, int before, float since, bool first) {
    if (PlainPellets(shooter.weapon)) {
        const float sigma = PlainPelletSigma(shooter.weapon);
        return {sigma, sigma, 0, 0};
    }
    return WeaponScatter(shooter, before, since, first);
}

// How much of the muzzle's climb this shooter holds down once they have caught up with it.
float Control(const ShooterState& shooter) {
    const auto& r = GetTuning().recoil;
    return Clamp01(r.control[Index(shooter.skill)] * (1.0f - r.stressLoss * Clamp01(shooter.stress)) *
                   (1.0f - Clamp01(shooter.impairment)) * (0.5f + 0.5f * Clamp01(shooter.health)));
}

// What multiplies a kick for this shooter: the sights, movement and stance.
float KickScale(const ShooterState& shooter) {
    const auto& t = GetTuning();
    const WeaponHandling& h = shooter.weapon.handling;
    float scale = 1.0f;
    scale *= Sighted(shooter, Clamp(h.adsClimbScale, 0, 10));
    if (shooter.stance == Stance::Crouched) scale *= t.recoil.crouchClimb;
    // The game kicks less the slower the shooter moves.
    const float pace = Clamp01(shooter.speed / (t.accuracy.fullSpeed * Clamp(h.speedScale, 0.25f, 2.0f)));
    return scale * std::max(pace, Clamp01(h.stillKickScale));
}

// Muzzle movement caused by round number `shot` of a spell of firing, held by nobody.
AimOffset Kick(const ShooterState& shooter, int shot) {
    const WeaponHandling& h = shooter.weapon.handling;
    AimOffset step{0, h.climbDegrees};
    if (h.recoilSteps > 0) step = h.recoil[static_cast<std::size_t>(shot % std::min(h.recoilSteps, kRecoilSteps))];

    float scale = KickScale(shooter);
    if (FirstShot(h, shot == 0) && h.firstShotClimbScale > 0) scale *= Clamp(h.firstShotClimbScale, 0, 10);
    const float n = static_cast<float>(shot);
    return {Clamp(step.yawDegrees * scale * std::max(1.0f + n * h.yawGrowth, 0.0f), -45, 45),
            Clamp(std::fabs(step.pitchDegrees) * scale * std::max(1.0f + n * h.climbGrowth, 0.0f), 0, 45)};
}

// Kick from earlier rounds that the shooter has neither pulled back nor been given back.
AimOffset Leftover(const ShooterState& shooter) {
    const WeaponHandling& h = shooter.weapon.handling;
    const int shots = RecentShots(shooter);
    if (shots == 0) return {};
    float keep = 1.0f;
    const float since = shooter.secondsSinceShot - (2.0f * SecondsBetweenRounds(shooter.weapon) + 0.05f);
    if (since > 0) keep -= Clamp01(h.returnShare) * (1.0f - std::exp(-Clamp(h.returnRate, 0, 1000) * since));
    AimOffset sum;
    for (int shot = 0; shot < shots; ++shot) {
        const AimOffset kick = Kick(shooter, shot);
        sum.yawDegrees += kick.yawDegrees;
        sum.pitchDegrees += kick.pitchDegrees;
    }
    float left = keep * (1.0f - Control(shooter));
    // Given time to see it, the shooter lays the sights back on the target.
    const float idle = shooter.secondsSinceShot - GetTuning().recoil.reactionSeconds;
    if (idle > 0) left *= std::exp(-idle / Clamp(shooter.weapon.settleSeconds, 0.05f, 10));
    return {Clamp(sum.yawDegrees * left, -45, 45), Clamp(sum.pitchDegrees * left, 0, 45)};
}

// Standard deviation per axis of what the game itself adds to an AI's projectile: every
// round counts as a first one, the sights do not narrow it, and nothing builds up.
Scatter GameShare(const ShooterState& shooter) {
    const WeaponHandling& h = shooter.weapon.handling;
    const float moving = MovingSpread(shooter);
    if (!h.gameSpread) return {moving * kRootThird, moving * kRootThird, 0, 0};
    const float factor = Clamp(h.firstShotSpreadScale, 0.0f, 4.0f) * kRootThird;
    return {std::hypot(Clamp(h.spreadYawDegrees, 0, 45), Clamp(h.ammoYawDegrees, 0, 45), moving) * factor,
            std::hypot(Clamp(h.spreadPitchDegrees, 0, 45), Clamp(h.ammoPitchDegrees, 0, 45), moving) * factor, 0, 0};
}

}  // namespace

int Pellets(const WeaponProfile& weapon) { return std::clamp(weapon.pelletsPerShot, 1, 100); }

float SecondsBetweenRounds(const WeaponProfile& weapon) {
    return 60.0f / Clamp(weapon.roundsPerMinute, 30, 3000);
}

float CommonError(const AimError& error) {
    return error.human * std::sqrt(Clamp01(GetTuning().modes.aimCorrelation));
}

Scatter Combined(const AimError& error) {
    return {std::max(std::hypot(error.human, error.weapon.sigmaX), kMinSigma),
            std::max(std::hypot(error.human, error.weapon.sigmaY), kMinSigma), error.weapon.evenX,
            error.weapon.evenY};
}

int PartAimedAt(const ShooterState& shooter, const TargetView& target) {
    // With the aim fully built it makes no difference which.
    if (Clamp01(shooter.aimBuilt) * Clamp01(shooter.builtOn < 0 ? 1.0f : shooter.builtKept) >= 1) return shooter.holdPart;
    return SolveAim(shooter, target).part;
}

AimError SplitAimError(const ShooterState& shooter, const TargetView& target, int part) {
    const auto& t = GetTuning();
    const auto& a = t.accuracy;
    const WeaponProfile& weapon = shooter.weapon;
    const WeaponHandling& handling = weapon.handling;

    const float swing = SwingSeconds(shooter, shooter.acquireDegrees);
    const float onTarget = Clamp(shooter.secondsOnTarget, 0, 1000);
    // Since the weapon arrived, by the shooter's own clock: the practised settle sooner.
    const float settled = std::max(onTarget - swing, 0.0f) / OwnSwing(shooter);
    const float turnRate = Clamp(std::fabs(shooter.turnRate), 0, 1000);

    // The hands: wobble, a weapon floating off the view, a weapon bouncing with each step.
    const float hand = HandError(shooter);

    const float running =
        Clamp01(shooter.speed / (a.fullSpeed * Clamp(handling.speedScale, 0.25f, 2.0f)));
    const float rate = handling.freeAimRate > 0 ? handling.freeAimRate : a.freeAimRate;
    const float adrift = std::max(std::exp(-settled * rate), Clamp01(turnRate / a.freeAimTurnRate));
    // The game has no free aim for someone aiming while leaning.
    const float aimedLimit = shooter.lean != Lean::None ? 0.0f : handling.freeAimAdsDegrees;
    const float freeLimit = handling.freeAimDegrees + (aimedLimit - handling.freeAimDegrees) * SightsUp(shooter);
    const float floating = Clamp(freeLimit, 0, 45) *
                           a.freeAimShare * (a.freeAimRest + (1.0f - a.freeAimRest) * adrift);

    // Moving. One figure for each kind of weapon sets how much it spoils the aim, so that the
    // kinds keep their order (pistol least, machine gun most). The weapon's own heft and drag
    // move it a little either way, never as far as its neighbour.
    const float heft = handling.swayDegrees > 0 && handling.strafeDegrees > 0
                           ? 0.5f * (handling.swayDegrees / std::max(t.handling.swayDegrees, 0.01f) +
                                     handling.strafeDegrees / std::max(t.handling.strafeDegrees, 0.01f))
                           : 1.0f;
    const float moving = Clamp(weapon.movingDegrees, 0, 45) * Clamp(heft, 0.9f, 1.1f) * running *
                         Sighted(shooter, a.swayAdsMultiplier);
    float sigma = std::sqrt(hand * hand + floating * floating + moving * moving) * OwnError(shooter);
    sigma *= StateFactor(shooter);
    sigma *= 1.0f + a.suppressionFactor * Clamp01(shooter.suppression);
    sigma *= 1.0f + a.impairmentFactor * Clamp01(shooter.impairment);

    const float settle = Clamp(weapon.settleSeconds, 0.01f, 10);
    sigma *= 1.0f + a.settleFactor * std::exp(-settled / settle);

    // A long weapon in a tight spot.
    if (shooter.clearanceCm > 0 && handling.reachCm > 0) {
        const float wanted = handling.reachCm + a.wallMargin;
        if (shooter.clearanceCm < wanted) sigma *= 1.0f + a.wallFactor * (1.0f - shooter.clearanceCm / wanted);
    }
    sigma = OnPart(shooter, part, sigma);

    // Tracking error: the sights trail a target that is moving across them, and a heavy
    // weapon trails the shooter's own turning.
    const float distance = Clamp(target.distance, kMinDistance, 1000000);
    const float across = Clamp(std::fabs(target.speedAcross), 0, 3000);
    const float lag = Clamp(handling.lagSeconds, 0, 1);
    const float behind = across * (a.trackingLagSeconds + lag) * OwnTrail(shooter) * OwnError(shooter);  // cm
    const float tracking = std::atan(behind / distance) * kDegreesPerRadian;
    const float turning = turnRate * lag;

    // The weapon has not arrived yet.
    float short_ = 0;
    if (onTarget < swing) {
        const float left = 1.0f - onTarget / swing;
        short_ = Clamp(std::fabs(shooter.acquireDegrees), 0, 180) * left * left;
    }

    AimError error;
    const float unsure = Clamp(shooter.extraErrorDegrees, 0, 90);
    error.human = std::sqrt(sigma * sigma + tracking * tracking + turning * turning + short_ * short_ +
                            unsure * unsure);
    error.weapon = ProjectileScatter(shooter, RecentShots(shooter), shooter.secondsSinceShot, Rested(shooter));
    // Without spread data the cone moves a whole shell, pellets and all.
    if (PlainPellets(weapon)) {
        const Scatter cone = WeaponScatter(shooter, RecentShots(shooter), shooter.secondsSinceShot, Rested(shooter));
        error.human = std::hypot(error.human, cone.sigmaX);
    }
    const AimOffset left = Leftover(shooter);
    error.climbX = left.yawDegrees;
    error.climbY = left.pitchDegrees;
    return error;
}

std::vector<Round> StringRounds(const ShooterState& shooter, const TargetView& target, int rounds, int part) {
    const auto& t = GetTuning();
    const WeaponHandling& handling = shooter.weapon.handling;
    const int n = std::clamp(rounds, 1, kMaxString);

    const AimError error = SplitAimError(shooter, target, part);
    const float common = CommonError(error);
    const float own = std::sqrt(std::max(error.human * error.human - common * common, 0.0f));

    const bool rested = Rested(shooter);
    const int recent = RecentShots(shooter);
    const int before = rested ? 0 : recent;  // where in the recoil pattern this string starts
    const float dt = SecondsBetweenRounds(shooter.weapon);
    const float arrive = handling.kickRate > 0 ? 1.0f - std::exp(-handling.kickRate * dt) : 1.0f;
    const float control = Control(shooter);

    std::vector<Round> out(static_cast<std::size_t>(n));
    AimOffset wanted, risen;  // where the kicks are taking the muzzle, and where it is
    float jolt = 0;
    for (int i = 0; i < n; ++i) {
        // Grip and stance hold from the start; pulling the muzzle down takes a moment.
        const float caught = 1.0f - std::exp(-static_cast<float>(i) * dt / t.recoil.reactionSeconds);
        const float held = control * (t.recoil.gripShare + (1.0f - t.recoil.gripShare) * caught);
        const float side = handling.recoilSteps > 0 ? 0.0f
                                                    : Clamp(handling.sideDegrees, 0, 45) * KickScale(shooter) *
                                                          std::sqrt(static_cast<float>(i)) * (1.0f - 0.5f * held);

        Round& round = out[static_cast<std::size_t>(i)];
        round.scatter = ProjectileScatter(shooter, recent + i, i == 0 ? shooter.secondsSinceShot : dt,
                                          rested && i == 0);
        round.aimY = std::hypot(own, jolt);
        round.aimX = std::hypot(round.aimY, side);
        round.scatter.sigmaX = std::hypot(round.scatter.sigmaX, round.aimX);
        round.scatter.sigmaY = std::hypot(round.scatter.sigmaY, round.aimY);
        // Nothing is so steady that the rounds coincide (this also keeps the sums smooth).
        const float least = std::max(0.3f * common, kMinSigma);
        if (round.scatter.evenX <= 0) round.scatter.sigmaX = std::max(round.scatter.sigmaX, least);
        if (round.scatter.evenY <= 0) round.scatter.sigmaY = std::max(round.scatter.sigmaY, least);
        round.climbX = error.climbX + risen.yawDegrees * (1.0f - held);
        round.climbY = error.climbY + risen.pitchDegrees * (1.0f - held);

        const AimOffset kick = Kick(shooter, before + i);
        wanted.yawDegrees += kick.yawDegrees;
        wanted.pitchDegrees += kick.pitchDegrees;
        risen.yawDegrees += (wanted.yawDegrees - risen.yawDegrees) * arrive;
        risen.pitchDegrees += (wanted.pitchDegrees - risen.pitchDegrees) * arrive;
        jolt = (std::fabs(kick.yawDegrees) + kick.pitchDegrees) * t.recoil.jitter;
    }
    return out;
}

Silhouette Outline(const TargetView& target, float distance) {
    const auto& t = GetTuning();
    Silhouette out;
    const float d = std::max(distance, kMinDistance);
    auto angle = [d](float cm) { return std::atan(cm / d) * kDegreesPerRadian; };
    auto add = [&](float x, float y, float halfWidth, float halfHeight, int part, float weight) {
        if (out.count < kMaxRects) out.rects[static_cast<std::size_t>(out.count++)] =
            {x, y, halfWidth, halfHeight, weight, part};
    };

    const bool crouched = target.stance == Stance::Crouched;
    if (!target.body.measured) {
        // The visible part of the body as a rectangle of the same proportions.
        const float visible = Clamp01(target.visibleFraction);
        if (visible <= 0) return out;
        const float scale = std::sqrt(visible);
        const float height = crouched ? t.accuracy.targetHeightCrouched : t.accuracy.targetHeightStanding;
        add(0, 0, angle(0.5f * t.accuracy.targetWidth * scale), angle(0.5f * height * scale), -1, 1);
        out.solid = out.count;
        return out;
    }

    const auto& b = t.body;
    const float turn = Clamp(target.facingDegrees, -360, 360) / kDegreesPerRadian;
    const float facing = std::cos(turn), side = std::sin(turn);
    // Torso first: at equal odds it is what people aim at.
    constexpr BodyPart kOrder[] = {BodyPart::Torso,    BodyPart::Pelvis,  BodyPart::Head,
                                   BodyPart::LeftArm,  BodyPart::RightArm, BodyPart::LeftLeg,
                                   BodyPart::RightLeg};
    for (const BodyPart part : kOrder) {
        const PartView& view = target.body[part];
        const float visible = Clamp01(view.visible);
        if (visible <= 0) continue;

        const PartSpec* spec = nullptr;
        float across = 0;   // unmeasured: beside the middle, the target's left being our right
        bool flat = false;  // narrower from the side
        switch (part) {
            case BodyPart::Head: spec = crouched ? &b.headCrouched : &b.head; break;
            case BodyPart::Torso: spec = crouched ? &b.torsoCrouched : &b.torso; flat = true; break;
            case BodyPart::Pelvis: spec = crouched ? &b.pelvisCrouched : &b.pelvis; flat = true; break;
            case BodyPart::LeftArm: spec = crouched ? &b.armCrouched : &b.arm; across = 1; break;
            case BodyPart::RightArm: spec = crouched ? &b.armCrouched : &b.arm; across = -1; break;
            case BodyPart::LeftLeg: spec = crouched ? &b.legCrouched : &b.leg; across = 1; break;
            case BodyPart::RightLeg: spec = crouched ? &b.legCrouched : &b.leg; across = -1; break;
        }
        float width = (*spec)[0];
        if (flat) width = std::hypot(width * facing, width * b.sideDepth * side);
        const float scale = std::sqrt(visible);
        const float right = view.placed ? Clamp(view.right, -1000, 1000) : across * (*spec)[3] * facing;
        const float up = view.placed ? Clamp(view.up, -1000, 1000) : (*spec)[2];
        add(angle(right), angle(up), angle(0.5f * std::fabs(width) * scale),
            angle(0.5f * std::fabs((*spec)[1]) * scale), static_cast<int>(part), 1);
    }
    out.solid = out.count;

    // Where two parts cover each other, that area must only count once.
    for (int i = 0; i < out.solid; ++i) {
        for (int j = i + 1; j < out.solid; ++j) {
            const Rect& p = out.rects[static_cast<std::size_t>(i)];
            const Rect& q = out.rects[static_cast<std::size_t>(j)];
            const float left = std::max(p.x - p.halfWidth, q.x - q.halfWidth);
            const float right = std::min(p.x + p.halfWidth, q.x + q.halfWidth);
            const float low = std::max(p.y - p.halfHeight, q.y - q.halfHeight);
            const float high = std::min(p.y + p.halfHeight, q.y + q.halfHeight);
            if (right > left && high > low)
                add((left + right) / 2, (low + high) / 2, (right - left) / 2, (high - low) / 2, -1, -1);
        }
    }
    return out;
}

double ChanceAt(const Silhouette& silhouette, float x, float y, const Scatter& scatter) {
    double chance = 0;
    for (int i = 0; i < silhouette.count; ++i) {
        const Rect& r = silhouette.rects[static_cast<std::size_t>(i)];
        chance += r.weight * Within(r.halfWidth, x - r.x, scatter.sigmaX, scatter.evenX) *
                  Within(r.halfHeight, y - r.y, scatter.sigmaY, scatter.evenY);
    }
    return std::clamp(chance, 0.0, 1.0);
}

void StringChances(const Silhouette& silhouette, float x, float y, float common,
                   std::span<const Round> rounds, int pellets, int nodes, std::span<float> after,
                   std::span<float> each) {
    constexpr double kReach = 4.0;  // standard deviations either side
    const int n = common > 1e-4f ? std::clamp(nodes, 2, kMaxNodes) : 1;
    const int parts = silhouette.count;

    std::array<double, kMaxNodes> weight{}, offset{};
    std::array<double, kMaxNodes * kMaxRects> across{}, up{};
    std::array<double, kMaxNodes * kMaxNodes> miss{};
    double total = 0;
    for (int j = 0; j < n; ++j) {
        const double z = n == 1 ? 0.0 : -kReach + 2 * kReach * j / (n - 1);
        weight[static_cast<std::size_t>(j)] = std::exp(-0.5 * z * z);
        offset[static_cast<std::size_t>(j)] = z * common;
        total += weight[static_cast<std::size_t>(j)];
    }
    miss.fill(1.0);

    for (std::size_t i = 0; i < rounds.size(); ++i) {
        const Round& round = rounds[i];
        // Each rectangle is separable, so the two axes are worked out once per node.
        for (int j = 0; j < n; ++j) {
            for (int k = 0; k < parts; ++k) {
                const Rect& r = silhouette.rects[static_cast<std::size_t>(k)];
                const std::size_t at = static_cast<std::size_t>(j * parts + k);
                const double along = offset[static_cast<std::size_t>(j)];
                across[at] = r.weight * Within(r.halfWidth, x + along + round.climbX - r.x, round.scatter.sigmaX,
                                               round.scatter.evenX);
                up[at] = Within(r.halfHeight, y + along + round.climbY - r.y, round.scatter.sigmaY, round.scatter.evenY);
            }
        }
        double left = 0, alone = 0;
        for (int j = 0; j < n; ++j) {
            for (int k = 0; k < n; ++k) {
                double chance = 0;
                for (int p = 0; p < parts; ++p)
                    chance += across[static_cast<std::size_t>(j * parts + p)] *
                              up[static_cast<std::size_t>(k * parts + p)];
                chance = std::clamp(chance, 0.0, 1.0);
                const double missed = pellets > 1 ? std::pow(1.0 - chance, pellets) : 1.0 - chance;
                const std::size_t cell = static_cast<std::size_t>(j * n + k);
                const double w = weight[static_cast<std::size_t>(j)] * weight[static_cast<std::size_t>(k)];
                miss[cell] *= missed;
                left += w * miss[cell];
                alone += w * (1.0 - missed);
            }
        }
        if (i < after.size()) after[i] = Clamp01(static_cast<float>(1.0 - left / (total * total)));
        if (i < each.size()) each[i] = Clamp01(static_cast<float>(alone / (total * total)));
    }
}

bool Shootable(const ShooterState& shooter, const TargetView& target) {
    if (!(VisibleShare(target) > 0) || !(target.distance >= 0)) return false;
    const float range = shooter.weapon.maxRange;
    if (range > 0 && target.distance > range) return false;
    return !WeaponBlocked(shooter);
}

}  // namespace detail

using detail::Clamp;
using detail::Clamp01;
using detail::kDegreesPerRadian;

float SwingSeconds(const ShooterState& shooter, float degrees) {
    const float angle = Clamp(std::fabs(degrees), 0, 180);
    // A big swing is not proportionally slower: most of the time is starting and stopping.
    return Clamp(shooter.weapon.handling.swingSeconds, 0, 10) * std::sqrt(angle / 90.0f) * detail::OwnSwing(shooter);
}

bool WeaponBlocked(const ShooterState& shooter) {
    return shooter.clearanceCm > 0 && shooter.clearanceCm < shooter.weapon.handling.blockedCm;
}

float VisibleShare(const TargetView& target) {
    if (!target.body.measured) return Clamp01(target.visibleFraction);
    const auto& b = GetTuning().body;
    const bool crouched = target.stance == Stance::Crouched;
    const PartSpec* specs[kBodyParts] = {
        crouched ? &b.headCrouched : &b.head,     crouched ? &b.torsoCrouched : &b.torso,
        crouched ? &b.pelvisCrouched : &b.pelvis, crouched ? &b.armCrouched : &b.arm,
        crouched ? &b.armCrouched : &b.arm,       crouched ? &b.legCrouched : &b.leg,
        crouched ? &b.legCrouched : &b.leg};
    float seen = 0, whole = 0;
    for (int i = 0; i < kBodyParts; ++i) {
        const float area = std::fabs((*specs[i])[0] * (*specs[i])[1]);
        seen += area * Clamp01(target.body.parts[static_cast<std::size_t>(i)].visible);
        whole += area;
    }
    return whole > 0 ? Clamp01(seen / whole) : 0;
}

float AimErrorDegrees(const ShooterState& shooter, const TargetView& target) {
    const detail::AimError e = detail::SplitAimError(shooter, target, detail::PartAimedAt(shooter, target));
    float variance = e.human * e.human;
    if (detail::Pellets(shooter.weapon) == 1) {
        const detail::Scatter& w = e.weapon;
        variance += (w.sigmaX * w.sigmaX + w.sigmaY * w.sigmaY) / 2 + (w.evenX * w.evenX + w.evenY * w.evenY) / 6;
    }
    return Clamp(std::sqrt(variance), detail::kMinSigma, 90.0f);
}

float PlayerPenaltyDegrees(const ShooterState& shooter) {
    const float factor = detail::StateFactor(shooter) *
                         (1.0f + GetTuning().accuracy.suppressionFactor * Clamp01(shooter.suppression));
    return factor > 1.0f ? detail::HandError(shooter) * std::sqrt(factor * factor - 1.0f) : 0.0f;
}

Quat operator*(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

Quat Deflection(const Quat& q, AimOffset by) {
    constexpr double kRadians = 3.14159265358979323846 / 180;
    const double pitch = by.pitchDegrees * kRadians, yaw = by.yawDegrees * kRadians;
    const double angle = std::hypot(pitch, yaw);
    if (!(angle > 0)) return {};
    // The two directions square to what it points along: turning about one raises it,
    // about the other carries it sideways.
    const double right[3] = {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z),
                             2 * (q.y * q.z + q.w * q.x)};
    const double up[3] = {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x),
                          1 - 2 * (q.x * q.x + q.y * q.y)};
    const double scale = std::sin(angle / 2) / angle;
    return {(right[0] * pitch + up[0] * yaw) * scale, (right[1] * pitch + up[1] * yaw) * scale,
            (right[2] * pitch + up[2] * yaw) * scale, std::cos(angle / 2)};
}

float GameSpreadDegrees(const ShooterState& shooter) {
    if (detail::Pellets(shooter.weapon) > 1) return 0;
    const detail::Scatter game = detail::GameShare(shooter);
    return std::sqrt((game.sigmaX * game.sigmaX + game.sigmaY * game.sigmaY) / 2);
}

namespace {

// One round of a string; `addedOnly` leaves out what the game scatters itself.
AimOffset StringShot(const ShooterState& shooter, const TargetView& target, int round,
                     std::uint64_t stringSeed, bool addedOnly) {
    const int index = std::clamp(round, 0, detail::kMaxString - 1);
    const int part = detail::PartAimedAt(shooter, target);
    const detail::Round shot = detail::StringRounds(shooter, target, index + 1, part).back();
    const float common = detail::CommonError(detail::SplitAimError(shooter, target, part));
    const std::uint64_t seed = MixSeed(stringSeed, 1 + static_cast<std::uint64_t>(index));

    const AimOffset shared = SampleAimError(common, MixSeed(stringSeed, 0x73747267));
    const AimOffset own = SampleAimError(1.0f, seed);
    AimOffset out{shared.yawDegrees + shot.climbX, shared.pitchDegrees + shot.climbY};
    const detail::Scatter& s = shot.scatter;
    if (!addedOnly) {
        out.yawDegrees += own.yawDegrees * s.sigmaX + (2 * detail::Uniform(seed, 6) - 1) * s.evenX;
        out.pitchDegrees += own.pitchDegrees * s.sigmaY + (2 * detail::Uniform(seed, 7) - 1) * s.evenY;
    } else if (detail::Pellets(shooter.weapon) > 1) {
        out.yawDegrees += own.yawDegrees * shot.aimX;
        out.pitchDegrees += own.pitchDegrees * shot.aimY;
    } else {
        const detail::Scatter game = detail::GameShare(shooter);
        auto less = [](float sigma, float even, float theirs) {
            return std::sqrt(std::max(sigma * sigma + even * even / 3 - theirs * theirs, 0.0f));
        };
        out.yawDegrees += own.yawDegrees * less(s.sigmaX, s.evenX, game.sigmaX);
        out.pitchDegrees += own.pitchDegrees * less(s.sigmaY, s.evenY, game.sigmaY);
    }
    return out;
}

}  // namespace

AimOffset SampleStringShot(const ShooterState& shooter, const TargetView& target, int round,
                           std::uint64_t stringSeed) {
    return StringShot(shooter, target, round, stringSeed, false);
}

AimOffset SampleAddedError(const ShooterState& shooter, const TargetView& target, int round,
                           std::uint64_t stringSeed) {
    // Pellets are scattered one by one, which only the game can do.
    const bool gameScatters = !shooter.replacesGameSpread || detail::Pellets(shooter.weapon) > 1;
    return StringShot(shooter, target, round, stringSeed, gameScatters);
}

AimSolution SolveAim(const ShooterState& shooter, const TargetView& target) {
    AimSolution aim;
    if (!detail::Shootable(shooter, target)) return aim;
    const float distance = std::max(target.distance, detail::kMinDistance);
    const detail::Silhouette outline = detail::Outline(target, distance);
    if (outline.solid == 0) return aim;

    // Aim that has not been built yet makes some parts harder than others, so the error goes
    // with the part. Worked out once for each that comes up.
    std::array<detail::AimError, kBodyParts + 1> errors;
    std::array<bool, kBodyParts + 1> known{};
    auto errorAt = [&](int part) -> const detail::AimError& {
        const std::size_t slot = static_cast<std::size_t>(std::clamp(part + 1, 0, kBodyParts));
        if (!known[slot]) errors[slot] = detail::SplitAimError(shooter, target, part);
        known[slot] = true;
        return errors[slot];
    };

    // What this attack may be aimed at: the part it is already on, or the one kind of part
    // they have set their mind on, as long as any of it shows.
    auto showing = [&](auto&& wanted) {
        for (int i = 0; i < outline.solid; ++i) {
            if (wanted(outline.rects[static_cast<std::size_t>(i)].part)) return true;
        }
        return false;
    };
    auto held = [&](int part) { return shooter.holdPart >= 0 && part == shooter.holdPart; };
    const bool holding = showing(held);
    const bool head = !holding && shooter.choice == AimChoice::Head && showing(detail::IsHead);
    const bool limb = !holding && shooter.choice == AimChoice::Limb && showing(detail::IsLimb);
    auto allowed = [&](int part) {
        if (holding) return held(part);
        if (head) return detail::IsHead(part);
        return !limb || detail::IsLimb(part);
    };

    // Candidate points: the middle of each visible part and, between two of them, the
    // halfway point if that is not on whatever hides the rest. The choice is about where
    // the shooter means to hit; recoil they have not noticed does not enter into it.
    //
    // With the trunk in view the other parts are weighed as if they were no easier to aim at:
    // a chest does not become the worse mark by having an arm beside it.
    const bool trunk = showing([](int part) { return !detail::IsHead(part) && !detail::IsLimb(part); });
    float x = 0, y = 0;
    double best = -1;
    auto consider = [&](float cx, float cy, int part) {
        detail::AimError error = errorAt(part);
        if (trunk) error.human = std::max(error.human, errorAt(static_cast<int>(BodyPart::Torso)).human);
        const double chance = detail::ChanceAt(outline, cx, cy, detail::Combined(error));
        if (chance > best + 1e-5) {
            best = chance;
            x = cx;
            y = cy;
            aim.part = part;
        }
    };
    for (int i = 0; i < outline.solid; ++i) {
        const detail::Rect& r = outline.rects[static_cast<std::size_t>(i)];
        if (allowed(r.part)) consider(r.x, r.y, r.part);
    }
    for (int i = 0; i < outline.solid && !holding && !head && !limb; ++i) {
        for (int j = i + 1; j < outline.solid; ++j) {
            const detail::Rect& p = outline.rects[static_cast<std::size_t>(i)];
            const detail::Rect& q = outline.rects[static_cast<std::size_t>(j)];
            const float cx = (p.x + q.x) / 2, cy = (p.y + q.y) / 2;
            for (int k = 0; k < outline.solid; ++k) {
                const detail::Rect& r = outline.rects[static_cast<std::size_t>(k)];
                if (std::fabs(cx - r.x) > r.halfWidth || std::fabs(cy - r.y) > r.halfHeight) continue;
                consider(cx, cy, r.part);
                break;
            }
        }
    }

    const detail::AimError& error = errorAt(aim.part);
    if (detail::Pellets(shooter.weapon) > 1) {
        // Where the shot as a whole is pointed is uncertain; each pellet then scatters
        // independently around it.
        const detail::Round shell{error.weapon, 0, 0, error.climbX, error.climbY};
        float chance = 0;
        detail::StringChances(outline, x, y, error.human, {&shell, 1}, detail::Pellets(shooter.weapon),
                              detail::kMaxNodes, {&chance, 1}, {});
        aim.hitChance = chance;
    } else {
        // One projectile against rectangles: each axis on its own, no sampling needed.
        aim.hitChance = Clamp01(static_cast<float>(
            detail::ChanceAt(outline, x + error.climbX, y + error.climbY, detail::Combined(error))));
    }
    aim.yawDegrees = x;
    aim.pitchDegrees = y;
    aim.right = std::tan(x / kDegreesPerRadian) * distance;
    aim.up = std::tan(y / kDegreesPerRadian) * distance;
    return aim;
}

Skill FiringSkill(const ShooterState& shooter) { return shooter.reckless ? Skill::Untrained : shooter.skill; }
float FiringStress(const ShooterState& shooter) { return shooter.reckless ? 1.0f : Clamp01(shooter.stress); }

float TrueHitChance(const ShooterState& shooter, const TargetView& target) {
    return SolveAim(shooter, target).hitChance;
}

int SilhouetteHit(const TargetView& target, AimOffset at) {
    const detail::Silhouette outline = detail::Outline(target, std::max(target.distance, detail::kMinDistance));
    for (int i = 0; i < outline.solid; ++i) {
        const detail::Rect& r = outline.rects[static_cast<std::size_t>(i)];
        if (std::fabs(at.yawDegrees - r.x) <= r.halfWidth && std::fabs(at.pitchDegrees - r.y) <= r.halfHeight) {
            return r.part < 0 ? kBodyParts : r.part;
        }
    }
    return -1;
}

float PerceivedHitChance(float trueChance, Skill skill, float stress, std::uint64_t seed) {
    const auto& p = GetTuning().perception;
    const float chance = Clamp01(trueChance);
    // Nobody is wrong about certainties: an unseen target cannot be hit.
    if (chance <= 0.0f || chance >= 1.0f) return chance;

    // Around the truth, as far to one side as to the other: experience narrows the band,
    // stress widens it, and it never reaches past what there is room for on the nearer end.
    const float band = p.band[detail::Index(skill)] * (1.0f + p.stressWidening * Clamp01(stress));
    const float reach = std::min(band, std::min(chance, 1.0f - chance));
    return Clamp01(chance + reach * (2.0f * detail::Uniform(seed, 1) - 1.0f));
}

std::uint64_t MixSeed(std::uint64_t a, std::uint64_t b) {
    return detail::SplitMix64(detail::SplitMix64(a) ^ b);
}

std::uint64_t BeliefSeed(std::uint64_t shooter) { return MixSeed(shooter, 0xBE11EFull); }

AimOffset SampleAimError(float errorDegrees, std::uint64_t seed) {
    const float sigma = Clamp(errorDegrees, 0, 90);
    // Box-Muller.
    const float radius = sigma * std::sqrt(-2.0f * std::log(detail::Uniform(seed, 3)));
    const float angle = 6.283185307179586f * detail::Uniform(seed, 4);
    return {radius * std::cos(angle), radius * std::sin(angle)};
}

}  // namespace neoai
