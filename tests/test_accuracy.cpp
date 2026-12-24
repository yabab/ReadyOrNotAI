#include <algorithm>
#include <functional>
#include <limits>

#include "harness.h"

using namespace neoai;

namespace {

ShooterState Rifleman() {
    ShooterState s;
    s.aimingDownSights = true;
    s.secondsOnTarget = 5;
    s.weapon.baseSpreadDegrees = 1.0f;
    s.weapon.recoilDegrees = 0.5f;
    return s;
}

ShooterState Ganger() {
    ShooterState s;
    s.skill = Skill::Untrained;
    s.secondsOnTarget = 0.5f;
    s.stress = 0.5f;
    s.weapon.baseSpreadDegrees = 2.0f;
    return s;
}

TargetView At(float metres, float visible = 1.0f) {
    TargetView t;
    t.distance = metres * 100;
    t.visibleFraction = visible;
    return t;
}

// Checks that the chance never moves the wrong way as `set` sweeps 0..count.
void ExpectFalling(const std::function<float(int)>& chance, int count) {
    float previous = chance(0);
    for (int i = 1; i <= count; ++i) {
        const float next = chance(i);
        CHECK_OP(next, <=, previous + 1e-6f);
        previous = next;
    }
    CHECK_OP(chance(count), <, chance(0));
}

// Share of sampled shots that cross the target rectangle; pellets scatter around the aim.
float Simulate(const ShooterState& shooter, const TargetView& target, int shots) {
    const Tuning::Accuracy& a = GetTuning().accuracy;
    const float scale = std::sqrt(target.visibleFraction);
    const float halfWidth =
        std::atan(0.5f * a.targetWidth * scale / target.distance) * 57.29578f;
    const float halfHeight =
        std::atan(0.5f * a.targetHeightStanding * scale / target.distance) * 57.29578f;
    const float sigma = AimErrorDegrees(shooter, target);
    const int pellets = std::max(shooter.weapon.pelletsPerShot, 1);
    const float pelletSigma =
        pellets > 1 ? a.pelletSpreadDegrees * a.spreadToSigma : 0.0f;

    int hits = 0;
    std::uint64_t seed = 1;
    for (int shot = 0; shot < shots; ++shot) {
        const AimOffset aim = SampleAimError(sigma, MixSeed(seed++, 77));
        bool hit = false;
        for (int pellet = 0; pellet < pellets && !hit; ++pellet) {
            const AimOffset scatter = SampleAimError(pelletSigma, MixSeed(seed++, 91));
            hit = std::fabs(aim.yawDegrees + scatter.yawDegrees) <= halfWidth &&
                  std::fabs(aim.pitchDegrees + scatter.pitchDegrees) <= halfHeight;
        }
        hits += hit;
    }
    return static_cast<float>(hits) / static_cast<float>(shots);
}

}  // namespace

TEST(accuracy, stays_within_bounds) {
    for (float metres : {0.0f, 0.1f, 1.0f, 10.0f, 100.0f, 10000.0f}) {
        for (float visible : {-1.0f, 0.0f, 0.05f, 1.0f, 7.0f}) {
            const float p = TrueHitChance(Rifleman(), At(metres, visible));
            CHECK_OP(p, >=, 0.0f);
            CHECK_OP(p, <=, 1.0f);
        }
    }
}

TEST(accuracy, garbage_input_is_safe) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_OP(TrueHitChance(Rifleman(), At(nan)), ==, 0.0f);
    CHECK_OP(TrueHitChance(Rifleman(), At(10, nan)), ==, 0.0f);
    ShooterState s = Rifleman();
    s.speed = s.stress = s.health = s.secondsOnTarget = nan;
    const float p = TrueHitChance(s, At(10));
    CHECK(p >= 0.0f && p <= 1.0f);
}

TEST(accuracy, zero_multipliers_do_not_mean_perfect_aim) {
    ShooterState s = Ganger();
    s.aimingDownSights = true;
    s.speed = 400;
    s.weapon.adsSpreadMultiplier = 0;
    s.weapon.movingDegrees = 0;
    ShooterState still = s;
    still.speed = 0;
    CHECK_OP(AimErrorDegrees(s, At(10)), >=, AimErrorDegrees(still, At(10)));
    CHECK_OP(TrueHitChance(s, At(20)), <, 0.9f);
}

TEST(accuracy, falls_with_distance) {
    for (float across : {0.0f, 300.0f}) {
        ExpectFalling(
            [&](int i) {
                TargetView t = At(1.0f + i);
                t.speedAcross = across;
                return TrueHitChance(Ganger(), t);
            },
            60);
    }
}

TEST(accuracy, rises_with_visible_fraction) {
    float previous = 0;
    for (int i = 0; i <= 20; ++i) {
        const float p = TrueHitChance(Ganger(), At(8, i / 20.0f));
        CHECK_OP(p, >=, previous);
        previous = p;
    }
    CHECK_OP(TrueHitChance(Ganger(), At(8, 0.1f)), <, TrueHitChance(Ganger(), At(8, 1.0f)));
}

TEST(accuracy, falls_with_every_handicap) {
    auto sweep = [](const std::function<void(ShooterState&, float)>& set) {
        ExpectFalling(
            [&](int i) {
                ShooterState s = Rifleman();
                set(s, i / 10.0f);
                return TrueHitChance(s, At(15));
            },
            10);
    };
    sweep([](ShooterState& s, float x) { s.stress = x; });
    sweep([](ShooterState& s, float x) { s.speed = x * 400; });
    sweep([](ShooterState& s, float x) { s.health = 1 - x; });
    sweep([](ShooterState& s, float x) { s.suppression = x; });
    sweep([](ShooterState& s, float x) { s.impairment = x; });
    sweep([](ShooterState& s, float x) { s.recentShots = static_cast<int>(x * 8); });
}

TEST(accuracy, posture_and_patience_help) {
    ShooterState hip = Ganger();
    ShooterState ads = hip;
    ads.aimingDownSights = true;
    CHECK_OP(TrueHitChance(ads, At(10)), >, TrueHitChance(hip, At(10)));

    ShooterState crouched = hip;
    crouched.stance = Stance::Crouched;
    CHECK_OP(TrueHitChance(crouched, At(10)), >, TrueHitChance(hip, At(10)));

    ShooterState settled = hip;
    settled.secondsOnTarget = 3;
    ShooterState snap = hip;
    snap.secondsOnTarget = 0;
    CHECK_OP(TrueHitChance(settled, At(10)), >, TrueHitChance(snap, At(10)));

    ShooterState leaning = hip;
    leaning.lean = Lean::Left;
    ShooterState diagonal = hip;
    diagonal.lean = Lean::DownRight;
    CHECK_OP(TrueHitChance(leaning, At(10)), <, TrueHitChance(hip, At(10)));
    CHECK_OP(TrueHitChance(diagonal, At(10)), <, TrueHitChance(leaning, At(10)));
}

TEST(accuracy, sights_help_only_as_far_as_they_are_raised) {
    ShooterState hip = Ganger();
    ShooterState raising = hip;
    raising.aimingDownSights = true;
    ShooterState up = raising;
    raising.sightsUp = 0;
    CHECK_NEAR(TrueHitChance(raising, At(15)), TrueHitChance(hip, At(15)), 1e-6);
    float previous = TrueHitChance(hip, At(15));
    for (int i = 1; i <= 4; ++i) {
        raising.sightsUp = i / 4.0f;
        const float p = TrueHitChance(raising, At(15));
        CHECK_OP(p, >, previous);
        previous = p;
    }
    CHECK_NEAR(previous, TrueHitChance(up, At(15)), 1e-6);
}

TEST(accuracy, moving_penalty_depends_on_the_weapon) {
    ShooterState pistol = Rifleman();
    pistol.weapon.movingDegrees = 1.2f;
    ShooterState machineGun = Rifleman();
    machineGun.weapon.movingDegrees = 7.0f;
    CHECK_NEAR(TrueHitChance(pistol, At(15)), TrueHitChance(machineGun, At(15)), 1e-6);
    pistol.speed = machineGun.speed = 300;
    CHECK_OP(TrueHitChance(machineGun, At(15)), <, TrueHitChance(pistol, At(15)) - 0.1f);
}

// Pistols and revolvers suffer least from moving, then PDWs, submachine guns, shotguns,
// rifles, battle rifles and machine guns, whatever an individual gun's heft.
TEST(accuracy, moving_spoils_more_the_bigger_the_kind_of_weapon) {
    const float kinds[] = {1.2f, 1.8f, 2.4f, 3.2f, 4.2f, 5.4f, 7.0f};  // the mod's [WeaponClass]
    for (const float speed : {120.0f, 240.0f, 400.0f}) {
        float previousError = 0, previousLoss = 0;
        for (const float degrees : kinds) {
            ShooterState light = Rifleman(), heavy = Rifleman();
            light.weapon.movingDegrees = heavy.weapon.movingDegrees = degrees;
            // The lightest and the heaviest a gun of one kind can be.
            light.weapon.handling.swayDegrees = heavy.weapon.handling.swayDegrees = 0.8f;
            light.weapon.handling.strafeDegrees = heavy.weapon.handling.strafeDegrees = 8.0f;
            light.weapon.handling.swayDegrees = 0.01f;
            light.weapon.handling.strafeDegrees = 0.1f;
            heavy.weapon.handling.swayDegrees = 40.0f;
            heavy.weapon.handling.strafeDegrees = 170.0f;
            const float still = TrueHitChance(Rifleman(), At(12));
            light.speed = heavy.speed = speed;
            const float least = AimErrorDegrees(light, At(12));
            CHECK_OP(least, >, previousError);       // even its lightest is worse than the kind before
            previousError = AimErrorDegrees(heavy, At(12));
            const float loss = still - TrueHitChance(heavy, At(12));
            CHECK_OP(loss, >, previousLoss);
            previousLoss = loss;
        }
    }
}

TEST(accuracy, a_moving_or_crouched_target_is_harder) {
    TargetView still = At(10);
    TargetView running = still;
    running.speedAcross = 400;
    CHECK_OP(TrueHitChance(Rifleman(), running), <, TrueHitChance(Rifleman(), still));
    running.speedAcross = -400;
    CHECK_OP(TrueHitChance(Rifleman(), running), <, TrueHitChance(Rifleman(), still));

    TargetView crouched = At(30);
    crouched.stance = Stance::Crouched;
    CHECK_OP(TrueHitChance(Rifleman(), crouched), <, TrueHitChance(Rifleman(), At(30)));
}

TEST(accuracy, unseen_or_out_of_range_is_zero) {
    CHECK_OP(TrueHitChance(Rifleman(), At(5, 0)), ==, 0.0f);
    ShooterState taser = Rifleman();
    taser.weapon.maxRange = 600;
    CHECK_OP(TrueHitChance(taser, At(5)), >, 0.5f);
    CHECK_OP(TrueHitChance(taser, At(7)), ==, 0.0f);
}

TEST(accuracy, experience_does_not_change_the_true_odds_by_default) {
    ShooterState s = Ganger();
    const float untrained = TrueHitChance(s, At(10));
    s.skill = Skill::Elite;
    CHECK_OP(TrueHitChance(s, At(10)), ==, untrained);
}

TEST(accuracy, sensible_magnitudes) {
    // A settled rifleman rarely misses across a room and often does down a long hall.
    CHECK_OP(TrueHitChance(Rifleman(), At(5)), >, 0.97f);
    CHECK_OP(TrueHitChance(Rifleman(), At(40)), <, 0.6f);
    // A stressed ganger snapping from the hip at 10 m misses most of the time.
    CHECK_OP(TrueHitChance(Ganger(), At(10)), <, 0.5f);
    CHECK_OP(TrueHitChance(Ganger(), At(2)), >, 0.9f);
}

TEST(accuracy, formula_matches_sampled_shots) {
    for (float metres : {5.0f, 12.0f, 30.0f}) {
        TargetView t = At(metres, 0.6f);
        t.speedAcross = 150;
        CHECK_NEAR(Simulate(Ganger(), t, 40000), TrueHitChance(Ganger(), t), 0.012);
    }
}

TEST(accuracy, shotgun_formula_matches_sampled_pellets) {
    ShooterState s = Ganger();
    s.weapon.pelletsPerShot = 9;
    for (float metres : {5.0f, 12.0f, 30.0f}) {
        const TargetView t = At(metres, 0.5f);
        CHECK_NEAR(Simulate(s, t, 40000), TrueHitChance(s, t), 0.012);
    }
}

TEST(accuracy, pellets_beat_a_single_ball) {
    ShooterState slug = Ganger();
    ShooterState buckshot = slug;
    buckshot.weapon.pelletsPerShot = 9;
    CHECK_OP(TrueHitChance(buckshot, At(10)), >, TrueHitChance(slug, At(10)) + 0.15f);
    // Monotonic for pellets too.
    ExpectFalling([&](int i) { return TrueHitChance(buckshot, At(1.0f + i)); }, 50);
}

TEST(accuracy, sampled_error_is_repeatable) {
    const AimOffset a = SampleAimError(2.0f, 42), b = SampleAimError(2.0f, 42);
    CHECK_OP(a.yawDegrees, ==, b.yawDegrees);
    CHECK_OP(a.pitchDegrees, ==, b.pitchDegrees);
    CHECK_OP(SampleAimError(0, 42).yawDegrees, ==, 0.0f);
}
