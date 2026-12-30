#include <algorithm>
#include <array>
#include <cmath>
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

    // Part of a lean costs part of it, and hardly any of one next to nothing.
    ShooterState half = leaning, hardly = leaning;
    half.leanShare = 0.5f;
    hardly.leanShare = 0;
    CHECK_OP(TrueHitChance(half, At(10)), >, TrueHitChance(leaning, At(10)));
    CHECK_OP(TrueHitChance(half, At(10)), <, TrueHitChance(hip, At(10)));
    CHECK_NEAR(TrueHitChance(hardly, At(10)), TrueHitChance(hip, At(10)), 1e-6);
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

TEST(accuracy, experience_steadies_the_hands_and_nothing_else) {
    float previous = 0;
    for (int k = 0; k < 5; ++k) {
        ShooterState s = Ganger();
        s.skill = static_cast<Skill>(k);
        const float chance = TrueHitChance(s, At(10));
        CHECK_OP(chance, >, previous);
        previous = chance;
        // With the same share of the error the level itself makes no difference.
        s.aimError = s.trail = s.swing = 1;
        ShooterState trained = s;
        trained.skill = Skill::Trained;
        CHECK_OP(TrueHitChance(s, At(10)), ==, TrueHitChance(trained, At(10)));
    }
}

TEST(accuracy, sensible_magnitudes) {
    // A settled rifleman rarely misses across a room and often does down a long hall.
    CHECK_OP(TrueHitChance(Rifleman(), At(5)), >, 0.95f);
    CHECK_OP(TrueHitChance(Rifleman(), At(40)), <, 0.6f);
    // A stressed ganger snapping from the hip at 10 m misses most of the time.
    CHECK_OP(TrueHitChance(Ganger(), At(10)), <, 0.5f);
    CHECK_OP(TrueHitChance(Ganger(), At(2)), >, 0.5f);
    CHECK_OP(TrueHitChance(Ganger(), At(1)), >, 0.8f);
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
    CHECK_OP(TrueHitChance(buckshot, At(5)), >, TrueHitChance(slug, At(5)) + 0.15f);
    // Monotonic for pellets too.
    ExpectFalling([&](int i) { return TrueHitChance(buckshot, At(1.0f + i)); }, 50);
}

TEST(accuracy, the_players_penalty_is_nothing_until_something_is_wrong) {
    ShooterState s = Rifleman();
    CHECK_OP(PlayerPenaltyDegrees(s), ==, 0.0f);
    s.stance = Stance::Crouched;
    CHECK_OP(PlayerPenaltyDegrees(s), ==, 0.0f);
    s.stance = Stance::Standing;
    s.lean = Lean::Left;
    CHECK_OP(PlayerPenaltyDegrees(s), >, 0.0f);
}

TEST(accuracy, the_players_penalty_grows_with_stress_and_injury_and_less_so_crouched) {
    ShooterState s = Rifleman();
    s.aimingDownSights = false;
    float previous = 0;
    for (int i = 1; i <= 10; ++i) {
        s.stress = 0.1f * i;
        const float now = PlayerPenaltyDegrees(s);
        CHECK_OP(now, >, previous);
        previous = now;
    }
    s.health = 0.3f;
    const float hurt = PlayerPenaltyDegrees(s);
    CHECK_OP(hurt, >, previous);
    s.stance = Stance::Crouched;
    CHECK_OP(PlayerPenaltyDegrees(s), <, hurt);
    s.stance = Stance::Standing;
    s.aimingDownSights = true;  // the sights steady the hands, and so what the state adds
    CHECK_OP(PlayerPenaltyDegrees(s), <, hurt);
}

TEST(accuracy, a_deflection_turns_the_way_something_points_by_that_much) {
    const auto forward = [](const Quat& q) {
        return std::array<double, 3>{1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z),
                                     2 * (q.x * q.z - q.w * q.y)};
    };
    // Level, turned a quarter, and tipped and rolled.
    const Quat level;
    const Quat quarter{0, 0, std::sqrt(0.5), std::sqrt(0.5)};
    const Quat askew = quarter * Quat{std::sin(0.4), 0, 0, std::cos(0.4)} * Quat{0, std::sin(0.3), 0, std::cos(0.3)};
    for (const Quat& q : {level, quarter, askew}) {
        for (const AimOffset by : {AimOffset{2, 0}, AimOffset{0, -3}, AimOffset{-1.5f, 2.5f}}) {
            const Quat turn = Deflection(q, by);
            const Quat bent = turn * q;
            const auto a = forward(q), b = forward(bent);
            const double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
            const double degrees = std::acos(std::min(dot, 1.0)) * 180 / 3.14159265358979323846;
            CHECK_NEAR(degrees, std::hypot(by.yawDegrees, by.pitchDegrees), 0.001);
            const Quat back = Conjugate(turn) * bent;
            CHECK_NEAR(back.x, q.x, 1e-9);
            CHECK_NEAR(back.y, q.y, 1e-9);
            CHECK_NEAR(back.z, q.z, 1e-9);
            CHECK_NEAR(back.w, q.w, 1e-9);
        }
    }
    CHECK_OP(Deflection(level, {}).w, ==, 1.0);
}

TEST(accuracy, sampled_error_is_repeatable) {
    const AimOffset a = SampleAimError(2.0f, 42), b = SampleAimError(2.0f, 42);
    CHECK_OP(a.yawDegrees, ==, b.yawDegrees);
    CHECK_OP(a.pitchDegrees, ==, b.pitchDegrees);
    CHECK_OP(SampleAimError(0, 42).yawDegrees, ==, 0.0f);
}
