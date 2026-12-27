#include <functional>

#include "harness.h"
#include "scenes.h"

using namespace neoai;
using namespace scenes;

namespace {

SurrenderInput Confronted(Skill skill = Skill::Amateur) {
    SurrenderInput in;
    in.skill = skill;
    in.visibleThreats = 1;
    in.aimedAt = true;
    return in;
}

SurrenderInput Ambushed(Skill skill) {
    SurrenderInput in = Confronted(skill);
    in.surprise = 1;
    in.threatBehind = true;
    in.stress = 0.3f;
    return in;
}

FireInput Shot(float perceived, float metres = 10) {
    FireInput in;
    in.shooter.aimingDownSights = true;
    in.shooter.secondsOnTarget = 5;
    in.shooter.skill = Skill::Trained;
    in.target.distance = metres * 100;
    in.perceivedChance = perceived;
    return in;
}

PeekOption Spot(float visible, float exposed, Lean lean = Lean::None, float travel = 0) {
    PeekOption o;
    o.targetVisible = visible;
    o.selfExposed = exposed;
    o.lean = lean;
    o.travelDistance = travel;
    return o;
}

}  // namespace

// ---- Surrender ---------------------------------------------------------------

TEST(decisions, caught_from_behind_suspects_want_to_give_up) {
    CHECK_OP(SurrenderChance(Ambushed(Skill::Untrained)), >, 0.95f);
    CHECK_OP(SurrenderChance(Ambushed(Skill::Amateur)), >, 0.9f);
    CHECK_OP(SurrenderChance(Ambushed(Skill::Trained)), >, 0.85f);
    CHECK_OP(SurrenderChance(Ambushed(Skill::Elite)), >, 0.5f);

    SurrenderInput facing = Confronted();
    facing.nearbyAllies = 2;
    CHECK_OP(SurrenderChance(facing), <, 0.1f);
}

TEST(decisions, surprise_computed_from_memory_drives_surrender) {
    Memory m;
    Stimulus seen;
    seen.source = 1;
    seen.location = {-300, 0, 0};
    seen.time = 5;
    m.Observe(seen);
    SurrenderInput in = Confronted();
    in.surprise = m.Surprise(1, {0, 0, 0}, {1, 0, 0}, {-300, 0, 0}, 5);
    in.threatBehind = true;
    CHECK_OP(SurrenderChance(in), >, 0.9f);
}

TEST(decisions, surrender_moves_the_right_way) {
    const float base = SurrenderChance(Confronted());
    auto with = [](const std::function<void(SurrenderInput&)>& change) {
        SurrenderInput in = Confronted();
        change(in);
        return SurrenderChance(in);
    };
    CHECK_OP(with([](auto& in) { in.surprise = 0.5f; }), >, base);
    CHECK_OP(with([](auto& in) { in.threatBehind = true; }), >, base);
    CHECK_OP(with([](auto& in) { in.stress = 0.5f; }), >, base);
    CHECK_OP(with([](auto& in) { in.health = 0.5f; }), >, base);
    CHECK_OP(with([](auto& in) { in.morale = 0.3f; }), >, base);
    CHECK_OP(with([](auto& in) { in.visibleThreats = 4; }), >, base);
    CHECK_OP(with([](auto& in) { in.outOfAmmo = true; }), >, base);
    CHECK_OP(with([](auto& in) { in.nearbyAllies = 2; }), <, base);
    CHECK_OP(with([](auto& in) { in.skill = Skill::Professional; }), <, base);
    CHECK_OP(with([](auto& in) { in.role = Role::Civilian; }), >, 0.75f);
    CHECK_OP(with([](auto& in) { in.role = Role::Swat; }), ==, 0.0f);
    CHECK_OP(with([](auto& in) { in.role = Role::Player; }), ==, 0.0f);
}

TEST(decisions, nobody_surrenders_to_an_empty_room) {
    SurrenderInput in;
    in.stress = 1;
    in.health = 0.1f;
    CHECK_OP(SurrenderChance(in), ==, 0.0f);
    CHECK(!WouldSurrender(in, 3));
}

TEST(decisions, surrender_is_stable_per_actor_and_matches_the_chance) {
    SurrenderInput in = Confronted();
    in.stress = 0.8f;
    const float chance = SurrenderChance(in);
    int gaveUp = 0;
    for (std::uint64_t seed = 0; seed < 4000; ++seed) {
        const bool first = WouldSurrender(in, seed);
        CHECK(first == WouldSurrender(in, seed));
        gaveUp += first;
        // Whoever gives up at these odds also gives up when things get worse.
        SurrenderInput worse = in;
        worse.threatBehind = true;
        CHECK(!first || WouldSurrender(worse, seed));
    }
    CHECK_NEAR(gaveUp / 4000.0, chance, 0.03);
}

// ---- Fire --------------------------------------------------------------------

TEST(decisions, an_empty_weapon_is_reloaded_not_fired) {
    FireInput in = Shot(0.9f);
    in.shooter.roundsInMagazine = 0;
    CHECK(DecideFire(in) == FireDecision::Reload);
    in.shooter.spareMagazines = 0;
    CHECK(DecideFire(in) == FireDecision::Hold);
}

TEST(decisions, only_likely_shots_are_taken) {
    CHECK(DecideFire(Shot(0.9f)) == FireDecision::Fire);
    CHECK(DecideFire(Shot(0.05f, 80)) == FireDecision::Hold);
}

TEST(decisions, a_poor_shot_is_improved_first) {
    FireInput in = Shot(0.2f, 15);
    in.shooter.aimingDownSights = false;
    in.shooter.secondsOnTarget = 0.1f;
    in.shooter.speed = 300;
    CHECK(DecideFire(in) == FireDecision::ImproveAim);
    // Once nothing is left to improve, it holds instead.
    CHECK(DecideFire(Shot(0.1f, 80)) == FireDecision::Hold);
}

TEST(decisions, a_marginal_shot_waits_when_waiting_pays) {
    FireInput in = Shot(0.45f, 15);
    in.shooter.aimingDownSights = false;
    in.shooter.secondsOnTarget = 0.1f;
    CHECK(DecideFire(in) == FireDecision::ImproveAim);
    in.underFire = true;
    CHECK(DecideFire(in) == FireDecision::Fire);
}

TEST(decisions, scarce_ammunition_is_saved) {
    FireInput in = Shot(0.45f);
    CHECK(DecideFire(in) == FireDecision::Fire);
    in.shooter.roundsInMagazine = 3;
    in.shooter.spareMagazines = 0;
    CHECK(DecideFire(in) == FireDecision::Hold);
}

TEST(decisions, suppressive_fire_only_with_ammunition_to_spare) {
    FireInput in = Shot(0.15f, 30);
    CHECK(DecideFire(in) != FireDecision::Fire);
    in.underFire = true;
    CHECK(DecideFire(in) == FireDecision::Fire);
    in.shooter.roundsInMagazine = 10;
    in.shooter.spareMagazines = 0;
    CHECK(DecideFire(in) != FireDecision::Fire);
}

TEST(decisions, panic_lowers_the_bar_for_the_untrained) {
    FireInput in = Shot(0.18f, 30);
    in.shooter.skill = Skill::Untrained;
    in.shooter.stress = 0.9f;
    CHECK(DecideFire(in) == FireDecision::Fire);
    in.shooter.skill = Skill::Elite;
    CHECK(DecideFire(in) != FireDecision::Fire);
}

// The same poor shot is taken more often the more stressed the shooter is, at every level
// of experience, and nobody who took it calm holds it back stressed.
TEST(decisions, stress_makes_poor_shots_likelier) {
    for (Skill skill : {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Professional, Skill::Elite}) {
        for (const float truth : {0.08f, 0.15f, 0.25f}) {
            int calm = 0, shaken = 0, panicked = 0;
            for (std::uint64_t seed = 0; seed < 2000; ++seed) {
                auto fires = [&](float stress) {
                    FireInput in = Shot(0, 20);
                    in.shooter.skill = skill;
                    in.shooter.stress = stress;
                    in.shooter.secondsOnTarget = 10;  // nothing left to gain by waiting
                    in.perceivedChance = PerceivedHitChance(truth, skill, stress, seed);
                    return DecideFire(in) == FireDecision::Fire;
                };
                const bool a = fires(0), b = fires(0.5f), c = fires(1);
                CHECK(!a || b);
                CHECK(!b || c);
                calm += a;
                shaken += b;
                panicked += c;
            }
            CHECK_OP(panicked, >=, shaken);
            CHECK_OP(shaken, >=, calm);
        }
    }
    // And over the three together it shows even in the best.
    for (Skill skill : {Skill::Untrained, Skill::Trained, Skill::Elite}) {
        int calm = 0, panicked = 0;
        for (std::uint64_t seed = 0; seed < 2000; ++seed) {
            for (const float truth : {0.15f, 0.25f, 0.38f}) {  // all poor shots
                for (const float stress : {0.0f, 1.0f}) {
                    FireInput in = Shot(0, 20);
                    in.shooter.skill = skill;
                    in.shooter.stress = stress;
                    in.shooter.secondsOnTarget = 10;
                    in.perceivedChance = PerceivedHitChance(truth, skill, stress, seed);
                    (stress > 0 ? panicked : calm) += DecideFire(in) == FireDecision::Fire;
                }
            }
        }
        CHECK_OP(panicked, >, calm);
    }
}

// At a range where stress costs most of the accuracy, the stressed still fire more often than
// the calm, at poorer true odds: they judge the shot as if their hands were steadier.
TEST(decisions, stress_makes_long_pistol_shots_likelier) {
    for (const float metres : {25.0f, 36.0f}) {
        const TargetView target = WholeBody(metres);
        int calm = 0, stressed = 0;
        float calmTruth = 0, stressedTruth = 0;
        for (std::uint64_t seed = 0; seed < 2000; ++seed) {
            for (const float stress : {0.0f, 0.95f}) {
                FireInput in;
                in.shooter = Shooter(Pistol(), Skill::Trained);
                in.shooter.stress = stress;
                in.target = target;
                in.perceivedChance =
                    PerceivedHitChance(JudgedHitChance(in.shooter, target), Skill::Trained, stress, seed);
                if (DecideFire(in) != FireDecision::Fire) continue;
                (stress > 0 ? stressed : calm) += 1;
                (stress > 0 ? stressedTruth : calmTruth) += TrueHitChance(in.shooter, target);
            }
        }
        CHECK_OP(stressed, >, calm);
        if (calm) CHECK_OP(stressedTruth / stressed, <, calmTruth / calm);
    }
}

TEST(decisions, nothing_to_shoot_means_hold_or_top_up) {
    FireInput in = Shot(0);
    in.target.visibleFraction = 0;
    CHECK(DecideFire(in) == FireDecision::Hold);
    in.shooter.roundsInMagazine = 5;
    CHECK(DecideFire(in) == FireDecision::Reload);
    in.underFire = true;
    CHECK(DecideFire(in) == FireDecision::Hold);
}

TEST(decisions, holds_fire_for_friendlies_and_out_of_range) {
    FireInput in = Shot(0.9f);
    in.friendlyInLine = true;
    CHECK(DecideFire(in) == FireDecision::Hold);
    in.shooter.skill = Skill::Untrained;
    CHECK(DecideFire(in) == FireDecision::Fire);

    FireInput taser = Shot(0.9f, 12);
    taser.shooter.weapon.lethal = false;
    taser.shooter.weapon.maxRange = 700;
    CHECK(DecideFire(taser) == FireDecision::Hold);
}

// ---- Peek --------------------------------------------------------------------

TEST(decisions, leaning_round_cover_beats_standing_in_the_open) {
    ShooterState shooter;
    shooter.skill = Skill::Trained;
    const std::vector<PeekOption> options{
        Spot(1.0f, 1.0f),                     // where we are: in the open
        Spot(0.8f, 0.2f, Lean::Left, 100),    // lean round the frame
        Spot(0.0f, 0.0f, Lean::None, 100),    // hide
    };
    CHECK_OP(ChoosePeek(options, shooter), ==, 1);
}

TEST(decisions, a_lean_is_preferred_all_else_equal) {
    const std::vector<PeekOption> options{Spot(0.7f, 0.3f, Lean::None, 100),
                                          Spot(0.7f, 0.3f, Lean::DownLeft, 100)};
    CHECK_OP(ChoosePeek(options, ShooterState{}), ==, 1);
}

TEST(decisions, stays_when_nothing_is_better) {
    ShooterState shooter;
    shooter.lean = Lean::Right;
    const std::vector<PeekOption> options{
        Spot(0.8f, 0.2f, Lean::Right),        // current
        Spot(0.8f, 0.2f, Lean::Left, 300),
        Spot(0.82f, 0.2f, Lean::Right, 50),   // too small a gain to bother
    };
    CHECK_OP(ChoosePeek(options, shooter), ==, -1);
    CHECK_OP(ChoosePeek({}, shooter), ==, -1);
    CHECK_OP(ChoosePeek(options, shooter, Spot(0.8f, 0.2f, Lean::Right)), ==, -1);
    CHECK_OP(ChoosePeek(options, shooter, Spot(0.5f, 1.0f)), ==, 0);
}

TEST(decisions, an_empty_magazine_or_suppression_sends_them_to_cover) {
    const std::vector<PeekOption> options{
        Spot(0.9f, 0.6f),                     // current: a good but exposed angle
        Spot(0.0f, 0.0f, Lean::None, 200),    // full cover
    };
    ShooterState shooter;
    shooter.skill = Skill::Untrained;
    CHECK_OP(ChoosePeek(options, shooter), ==, -1);
    shooter.roundsInMagazine = 0;
    CHECK_OP(ChoosePeek(options, shooter), ==, 1);

    ShooterState pinned;
    pinned.skill = Skill::Elite;
    pinned.suppression = 1;
    pinned.stress = 1;
    pinned.health = 0.3f;
    CHECK_OP(ChoosePeek(options, pinned), ==, 1);
}

TEST(decisions, leaning_in_the_open_is_worth_nothing) {
    const std::vector<PeekOption> options{Spot(0.9f, 1.0f),  // current
                                          Spot(0.9f, 1.0f, Lean::Left), Spot(0.9f, 0.95f, Lean::Right)};
    CHECK_OP(ChoosePeek(options, ShooterState{}), ==, -1);
}

TEST(decisions, a_blocked_muzzle_makes_a_pose_one_to_look_from_only) {
    PeekOption eyesOnly = Spot(0.6f, 0.3f, Lean::Up);
    eyesOnly.muzzleBlocked = true;
    const std::vector<PeekOption> options{
        Spot(0.0f, 0.0f),                   // current: hidden
        eyesOnly,                           // sees over the top, cannot shoot
        Spot(0.4f, 0.3f, Lean::Right),      // sees less, can shoot
    };
    CHECK_OP(ChoosePeek(options, ShooterState{}), ==, 2);
}

TEST(decisions, a_civilian_takes_a_glimpse_at_little_risk_over_a_good_view) {
    ShooterState civilian;
    civilian.skill = Skill::Untrained;
    civilian.lookOnly = true;
    civilian.roundsInMagazine = 0;  // unarmed: looking does not need ammunition
    const std::vector<PeekOption> options{
        Spot(0.0f, 0.0f),                   // current: hidden
        Spot(0.9f, 0.7f, Lean::Left),       // a long look
        Spot(0.3f, 0.15f, Lean::Right),     // a glimpse
    };
    CHECK_OP(ChoosePeek(options, civilian), ==, 2);
    civilian.suppression = 1;
    civilian.stress = 1;
    CHECK_OP(ChoosePeek(options, civilian), ==, 2);
    // ...and nothing is worth standing out in the open for.
    CHECK_OP(ChoosePeek({Spot(0.0f, 0.0f), Spot(1.0f, 1.0f, Lean::Left)}, civilian), ==, -1);
}

