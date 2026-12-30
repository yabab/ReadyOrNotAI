// Bursts and automatic fire: the odds of a string, and who chooses one.
#include "scenes.h"

using namespace neoai;
using namespace scenes;

namespace {

// A trained shooter, weapon up but not on the sights, a moment after finding the target.
FireInput Engaging(float metres, Skill skill = Skill::Trained, const WeaponData& weapon = Carbine()) {
    FireInput in;
    in.shooter = Shooter(weapon, skill, false, 0.4f);
    in.target = WholeBody(metres);
    in.perceivedChance = TrueHitChance(in.shooter, in.target);  // judged correctly
    return in;
}

// The same with hands as steady as the next one's, for what is about the string and not about
// how well its shooter aims.
FireInput Steady(float metres, Skill skill = Skill::Trained, const WeaponData& weapon = Carbine()) {
    FireInput in = Engaging(metres, skill, weapon);
    in.shooter.aimError = in.shooter.trail = in.shooter.swing = 1;
    in.perceivedChance = TrueHitChance(in.shooter, in.target);
    return in;
}

// Share of sampled strings in which at least one round lands.
float Simulate(const ShooterState& s, const TargetView& t, int rounds, int strings) {
    const AimSolution aim = SolveAim(s, t);
    const std::vector<Box> boxes = Boxes(t);
    int hits = 0;
    for (int i = 0; i < strings; ++i) {
        bool hit = false;
        for (int round = 0; round < rounds && !hit; ++round) {
            const AimOffset off = SampleStringShot(s, t, round, MixSeed(static_cast<std::uint64_t>(i), 99));
            hit = AnyHolds(boxes, aim.yawDegrees + off.yawDegrees, aim.pitchDegrees + off.pitchDegrees);
        }
        hits += hit;
    }
    return static_cast<float>(hits) / static_cast<float>(strings);
}

}  // namespace

TEST(volley, a_string_of_one_is_a_single_shot) {
    for (const float metres : {3.0f, 12.0f, 40.0f}) {
        const FireInput in = Engaging(metres);
        const StringOdds one = FireStringOdds(in.shooter, in.target, 1);
        CHECK_NEAR(one.hitChance, TrueHitChance(in.shooter, in.target), 1e-5);
        CHECK_NEAR(one.expectedHits, one.hitChance, 1e-5);
        CHECK_OP(one.seconds, ==, 0.0f);
    }
}

TEST(volley, more_rounds_help_but_far_less_than_if_each_were_fresh) {
    const FireInput in = Engaging(15);
    const float one = TrueHitChance(in.shooter, in.target);
    float chance = 0, hits = 0;
    for (int rounds = 1; rounds <= 15; ++rounds) {
        const StringOdds odds = FireStringOdds(in.shooter, in.target, rounds);
        CHECK_OP(odds.hitChance, >=, chance - 1e-5f);
        CHECK_OP(odds.expectedHits, >=, hits);
        CHECK_OP(odds.expectedHits, <=, rounds * 1.0f);
        CHECK_OP(odds.hitChance, <=, odds.expectedHits + 2e-3f);
        if (rounds >= 3) CHECK_OP(odds.hitChance, <, 1 - std::pow(1 - one, static_cast<float>(rounds)) - 0.05f);
        CHECK_NEAR(odds.seconds, (rounds - 1) * 0.08, 1e-5);
        chance = odds.hitChance;
        hits = odds.expectedHits;
    }
}

TEST(volley, the_formula_matches_sampled_strings) {
    for (const float metres : {6.0f, 12.0f, 25.0f}) {
        const FireInput in = Engaging(metres, Skill::Amateur);
        for (const int rounds : {3, 8}) {
            CHECK_NEAR(Simulate(in.shooter, in.target, rounds, 20000),
                       FireStringOdds(in.shooter, in.target, rounds).hitChance, 0.015);
        }
    }
    FireInput head = Engaging(7);
    head.target = Parts(7, {BodyPart::Head, BodyPart::LeftArm});
    CHECK_NEAR(Simulate(head.shooter, head.target, 5, 20000),
               FireStringOdds(head.shooter, head.target, 5).hitChance, 0.015);
}

// Every round's odds against the share of sampled rounds that cross the body, over still
// and moving, calm and stressed, near and far, whole and part bodies, three guns. This is
// the number the mod calls the true chance, against what its own shots then do.
TEST(volley, every_round_lands_as_often_as_predicted) {
    const WeaponData guns[] = {Carbine(), Pistol(), MachineGun()};
    float worst = 0;
    double predicted = 0, landed = 0;
    int cases = 0;
    for (const WeaponData& gun : guns) {
        for (const float metres : {4.0f, 9.0f, 16.0f, 28.0f}) {
            for (const float speed : {0.0f, 150.0f, 400.0f}) {
                for (const float stress : {0.0f, 0.8f}) {
                    for (int shown = 0; shown < 2; ++shown) {
                        ShooterState s = Shooter(gun, Skill::Amateur, true, 1.0f);
                        s.speed = speed;
                        s.stress = stress;
                        const TargetView t = shown ? Parts(metres, {BodyPart::Head, BodyPart::Torso, BodyPart::LeftArm})
                                                   : WholeBody(metres);
                        const AimSolution aim = SolveAim(s, t);
                        const std::vector<Box> boxes = Boxes(t);
                        for (const int round : {0, 1, 4}) {
                            if (round > 0 && gun.fireModes == kSingleFire) continue;
                            const float odds = RoundHitChance(s, t, round);
                            int hits = 0;
                            constexpr int kShots = 6000;
                            for (int i = 0; i < kShots; ++i) {
                                const AimOffset off = SampleStringShot(s, t, round, MixSeed(static_cast<std::uint64_t>(i), 31));
                                hits += AnyHolds(boxes, aim.yawDegrees + off.yawDegrees, aim.pitchDegrees + off.pitchDegrees);
                            }
                            const float rate = static_cast<float>(hits) / kShots;
                            worst = std::max(worst, std::fabs(rate - odds));
                            predicted += odds;
                            landed += rate;
                            ++cases;
                        }
                    }
                }
            }
        }
    }
    std::printf("    %d cases: predicted %.2f%% on average, landed %.2f%%, worst case %.2f points out\n", cases,
                100 * predicted / cases, 100 * landed / cases, 100 * worst);
    CHECK_OP(worst, <, 0.03f);
    CHECK_NEAR(landed / cases, predicted / cases, 0.005);
}

TEST(volley, the_muzzle_climbs_unless_held_down) {
    const FireInput in = Engaging(10, Skill::Amateur);
    const std::uint64_t seed = 7;
    float first = 0, later = 0;
    for (std::uint64_t i = 0; i < 2000; ++i) {
        first += SampleStringShot(in.shooter, in.target, 0, MixSeed(seed, i)).pitchDegrees;
        later += SampleStringShot(in.shooter, in.target, 6, MixSeed(seed, i)).pitchDegrees;
    }
    CHECK_NEAR(first / 2000, 0.0, 0.1);
    CHECK_OP(later / 2000, >, 1.0f);
}

TEST(volley, the_skilled_hold_the_muzzle_down) {
    WeaponData kicks = Carbine();
    kicks.recoilPattern = {{0.4f, 1.8f}};
    FireInput in = Steady(12, Skill::Untrained, kicks);
    const StringOdds untrained = FireStringOdds(in.shooter, in.target, 8);
    in.shooter.skill = Skill::Elite;
    const StringOdds elite = FireStringOdds(in.shooter, in.target, 8);
    CHECK_OP(elite.expectedHits, >, untrained.expectedHits * 1.3f);
    CHECK_OP(elite.hitChance, >, untrained.hitChance);
    // ...while for one round hands as steady are as good.
    const float one = TrueHitChance(in.shooter, in.target);
    in.shooter.skill = Skill::Untrained;
    CHECK_OP(TrueHitChance(in.shooter, in.target), ==, one);

    in.shooter.stress = 0;
    const float calm = FireStringOdds(in.shooter, in.target, 8).expectedHits;
    in.shooter.stress = 0.8f;
    CHECK_OP(FireStringOdds(in.shooter, in.target, 8).expectedHits, <, calm);
}

TEST(volley, burst_beats_single_up_close_and_not_at_long_range) {
    const WeaponData burstRifle = [] {
        WeaponData d = Carbine();
        d.fireModes = kSingleFire | kBurstFire;
        return d;
    }();
    // Across a room: three rounds add a real chance of landing one, so they are sent.
    const FireInput near = Steady(8, Skill::Trained, burstRifle);
    const float nearSingle = TrueHitChance(near.shooter, near.target);
    const float nearBurst = FireStringOdds(near.shooter, near.target, 3).hitChance;
    CHECK_OP(nearBurst, >, nearSingle + 0.1f);
    const FirePlan close = PlanFire(near);
    CHECK(close.mode == FireMode::Burst);
    CHECK_OP(close.rounds, ==, 3);
    CHECK_NEAR(close.hitChance, nearBurst, 1e-5);
    CHECK_OP(close.expectedHits, >, nearSingle);
    CHECK(DecideEngagement(near).plan.mode == FireMode::Burst);

    // Down a long hall the extra rounds buy next to nothing: one at a time.
    FireInput far = Steady(60, Skill::Trained, burstRifle);
    far.shooter.aimingDownSights = true;
    far.perceivedChance = TrueHitChance(far.shooter, far.target);
    const float farSingle = TrueHitChance(far.shooter, far.target);
    const float farBurst = FireStringOdds(far.shooter, far.target, 3).hitChance;
    // The share of the single shot's misses that the burst turns into hits.
    const float nearGain = (nearBurst - nearSingle) / (1 - nearSingle);
    const float farGain = (farBurst - farSingle) / (1 - farSingle);
    CHECK_OP(nearGain, >, 0.35f);
    CHECK_OP(farGain, <, 0.2f);
    CHECK_OP(farBurst, <, 1 - std::pow(1 - farSingle, 3.0f) - 0.05f);  // three aimed shots do better
    const FirePlan distant = PlanFire(far);
    CHECK(distant.mode == FireMode::Single);
    CHECK_OP(distant.rounds, ==, 1);
}

TEST(volley, only_what_the_selector_and_magazine_allow) {
    WeaponData single = Carbine();
    single.fireModes = kSingleFire;
    CHECK_OP(PlanFire(Engaging(8, Skill::Untrained, single)).rounds, ==, 1);
    CHECK(PlanFire(Engaging(8, Skill::Untrained, single)).mode == FireMode::Single);

    WeaponData autoOnly = Carbine();
    autoOnly.fireModes = kAutoFire;
    CHECK(PlanFire(Engaging(8, Skill::Trained, autoOnly)).mode == FireMode::Auto);
    CHECK_OP(PlanFire(Engaging(60, Skill::Trained, autoOnly)).rounds, ==, 1);  // a tap

    FireInput in = Engaging(8);
    CHECK_OP(PlanFire(in).rounds, >, 2);
    in.shooter.roundsInMagazine = 2;
    CHECK_OP(PlanFire(in).rounds, <=, 2);
    in.shooter.roundsInMagazine = 0;
    CHECK_OP(PlanFire(in).hitChance, ==, 0.0f);
}

TEST(volley, short_of_ammunition_they_fire_fewer) {
    const harness::DefaultTuningAfter restore;
    for (const float metres : {6.0f, 10.0f, 14.0f}) {
        FireInput flush = Engaging(metres), scarce = flush;
        scarce.shooter.roundsInMagazine = 8;
        scarce.shooter.spareMagazines = 0;
        CHECK_OP(PlanFire(scarce).rounds, <=, PlanFire(flush).rounds);
    }
    FireInput flush = Engaging(13), scarce = flush;
    scarce.shooter.roundsInMagazine = 8;
    scarce.shooter.spareMagazines = 0;
    CHECK_OP(PlanFire(scarce).rounds, <, PlanFire(flush).rounds);
}

TEST(volley, the_untrained_spray_where_the_trained_do_not) {
    // Judged truthfully: it is nerve and schooling that keep the finger off the trigger.
    const FireInput wild = Steady(22, Skill::Untrained), drilled = Steady(22, Skill::Trained);
    CHECK_OP(PlanFire(wild).rounds, >=, 5);
    CHECK_OP(PlanFire(drilled).rounds, ==, 1);
    // A string is believed as near its true chance as one shot is.
    CHECK_NEAR(PlanFire(wild).perceivedChance, PlanFire(wild).hitChance, 1e-4f);
    FireInput hopeful = wild, doubtful = wild;
    hopeful.perceivedChance += 0.1f;
    doubtful.perceivedChance -= 0.1f;
    CHECK_OP(PlanFire(hopeful).perceivedChance, >, PlanFire(hopeful).hitChance);
    CHECK_OP(PlanFire(doubtful).perceivedChance, <, PlanFire(doubtful).hitChance);
    // Fright makes the difference smaller between a round spent and a round saved.
    FireInput calm = Steady(15, Skill::Amateur), panicked = calm;
    panicked.shooter.stress = 0.9f;
    panicked.perceivedChance = TrueHitChance(panicked.shooter, panicked.target);
    CHECK_OP(PlanFire(panicked).rounds, >=, PlanFire(calm).rounds);
    // With hands of their own they still do up close, where it buys them something.
    CHECK_OP(PlanFire(Engaging(15, Skill::Untrained)).rounds, >, PlanFire(Engaging(15, Skill::Trained)).rounds);
    CHECK_OP(PlanFire(Engaging(5, Skill::Untrained)).rounds, >=, 4);
}

TEST(volley, a_bystander_near_the_line_is_in_more_danger_from_a_longer_string) {
    const FireInput in = Engaging(12, Skill::Amateur);
    const Bystander beside{3.0f, 0, 900}, clear{35.0f, 0, 900};
    CHECK_OP(BystanderRisk(in.shooter, in.target, clear, 10), <, 1e-4f);
    float previous = 0;
    for (int rounds = 1; rounds <= 10; ++rounds) {
        const float risk = BystanderRisk(in.shooter, in.target, beside, rounds);
        CHECK_OP(risk, >=, previous - 1e-5f);
        previous = risk;
    }
    CHECK_OP(previous, >, BystanderRisk(in.shooter, in.target, beside, 1));
    CHECK_OP(BystanderRisk(in.shooter, in.target, {1.5f, 0, 900}, 5), >,
             BystanderRisk(in.shooter, in.target, beside, 5));
}

TEST(volley, civilians_near_the_line_shorten_or_stop_the_string) {
    const FireInput open = Steady(9, Skill::Trained);
    const int free = PlanFire(open).rounds;
    CHECK_OP(free, >, 1);

    FireInput crowded = open;
    crowded.bystanders = {{4.5f, 0, 700}};
    const FirePlan careful = PlanFire(crowded);
    CHECK_OP(careful.rounds, <, free);
    CHECK_OP(careful.bystanderRisk, <=, GetTuning().modes.maxRisk[2]);

    crowded.bystanders = {{1.0f, 0, 700}};
    CHECK(DecideFire(crowded) == FireDecision::Hold);
    crowded.shooter.skill = Skill::Untrained;
    CHECK(DecideFire(crowded) == FireDecision::Fire);

    FireInput far = open;
    far.bystanders = {{-60, 0, 500}};
    CHECK_OP(PlanFire(far).rounds, ==, free);
}

TEST(volley, the_games_own_scatter_is_left_out_of_the_added_error) {
    FireInput in = Engaging(10);
    in.shooter.speed = 100;
    const AimOffset a = SampleStringShot(in.shooter, in.target, 2, 11);
    const AimOffset b = SampleStringShot(in.shooter, in.target, 2, 11);
    CHECK_OP(a.yawDegrees, ==, b.yawDegrees);
    double with = 0, without = 0;
    for (std::uint64_t i = 0; i < 20000; ++i) {
        const float x = SampleStringShot(in.shooter, in.target, 0, i).yawDegrees;
        const float y = SampleAddedError(in.shooter, in.target, 0, i).yawDegrees;
        without += x * x;
        with += y * y;
    }
    const float game = GameSpreadDegrees(in.shooter);
    CHECK_OP(game, >, 0.3f);
    CHECK_NEAR((without - with) / 20000, game * game, 0.05);
}

TEST(volley, the_mod_adds_the_recoil_the_game_leaves_out) {
    // FirstShotSpread 0: the game puts nothing at all on an AI's bullet, and no kick.
    WeaponData d = Carbine();
    d.firstShotSpread = 0;
    d.firstShotResetTime = 0.2f;
    d.recoilPattern = {{0, 1.5f}};
    FireInput in = Engaging(10, Skill::Amateur, d);
    CHECK_OP(GameSpreadDegrees(in.shooter), ==, 0.0f);
    double first = 0, fifth = 0;
    for (std::uint64_t i = 0; i < 2000; ++i) {
        const AimOffset a = SampleAddedError(in.shooter, in.target, 0, i);
        CHECK_NEAR(a.pitchDegrees, SampleStringShot(in.shooter, in.target, 0, i).pitchDegrees, 1e-5);
        first += a.pitchDegrees;
        fifth += SampleAddedError(in.shooter, in.target, 4, i).pitchDegrees;
    }
    CHECK_OP((fifth - first) / 2000, >, 0.5);
}

TEST(volley, pellet_scatter_is_always_left_to_the_game) {
    WeaponData d = Carbine();
    d.projectiles = 8;
    d.ammoSpread = {3, 3};
    FireInput in = Engaging(8, Skill::Trained, d);
    ShooterState replaced = in.shooter;
    replaced.replacesGameSpread = true;
    for (std::uint64_t i = 0; i < 20; ++i)
        CHECK_NEAR(SampleAddedError(replaced, in.target, 0, i).yawDegrees,
                   SampleAddedError(in.shooter, in.target, 0, i).yawDegrees, 1e-5);
}

TEST(volley, a_plan_says_how_long_to_wait_before_the_next_pull) {
    const FirePlan rifle = PlanFire(Engaging(8, Skill::Trained));
    CHECK_OP(rifle.pauseSeconds, >, 0.3f);
    CHECK_OP(rifle.pauseSeconds, <, 2.0f);
    CHECK_OP(PlanFire(Engaging(8, Skill::Trained, Pistol())).pauseSeconds, <, rifle.pauseSeconds);
}

TEST(volley, added_error_plus_the_games_spread_gives_the_odds) {
    FireInput in = Engaging(12, Skill::Amateur);
    in.shooter.speed = 150;  // enough for the game's movement spread to matter
    const AimSolution aim = SolveAim(in.shooter, in.target);
    const std::vector<Box> boxes = Boxes(in.target);
    const WeaponHandling& h = in.shooter.weapon.handling;
    const float moving = h.velocitySpread * in.shooter.speed;
    CHECK_OP(moving, >, 1.0f);
    std::uint64_t seed = 1;
    auto even = [&] { return static_cast<float>(MixSeed(seed++, 6) >> 40) / 8388608.0f - 1.0f; };
    int hits = 0;
    constexpr int kStrings = 20000;
    for (int i = 0; i < kStrings; ++i) {
        bool hit = false;
        for (int round = 0; round < 3 && !hit; ++round) {
            const AimOffset off = SampleAddedError(in.shooter, in.target, round, MixSeed(static_cast<std::uint64_t>(i), 4));
            const float x = even() * h.spreadYawDegrees + even() * moving;
            const float y = even() * h.spreadPitchDegrees + even() * moving;
            hit = AnyHolds(boxes, aim.yawDegrees + off.yawDegrees + x, aim.pitchDegrees + off.pitchDegrees + y);
        }
        hits += hit;
    }
    CHECK_NEAR(static_cast<float>(hits) / kStrings, FireStringOdds(in.shooter, in.target, 3).hitChance, 0.025);
}

TEST(volley, each_rounds_own_odds_match_sampled_strings) {
    // What the shot telemetry compares hit rates against, round by round.
    ShooterState s = Shooter(Carbine(), Skill::Amateur, false, 0.4f);
    const TargetView t = WholeBody(14);
    CHECK_NEAR(RoundHitChance(s, t, 0), TrueHitChance(s, t), 1e-5);
    const AimSolution aim = SolveAim(s, t);
    const std::vector<Box> boxes = Boxes(t);
    float expected = 0;
    for (int round = 0; round < 6; ++round) {
        int hits = 0;
        constexpr int kStrings = 30000;
        for (int i = 0; i < kStrings; ++i) {
            const AimOffset off = SampleStringShot(s, t, round, MixSeed(static_cast<std::uint64_t>(i), 17));
            hits += AnyHolds(boxes, aim.yawDegrees + off.yawDegrees, aim.pitchDegrees + off.pitchDegrees);
        }
        CHECK_NEAR(static_cast<float>(hits) / kStrings, RoundHitChance(s, t, round), 0.015);
        expected += RoundHitChance(s, t, round);
    }
    // The rounds' own odds add up to the string's expected hits.
    CHECK_NEAR(expected, FireStringOdds(s, t, 6).expectedHits, 1e-3);
}
