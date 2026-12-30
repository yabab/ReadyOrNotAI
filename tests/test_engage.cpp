// Reaction, aim coming on, what is aimed at, dodging: the numbers of docs/design-factions.md.
#include <algorithm>
#include <array>
#include <cmath>

#include "neoai/engage.h"
#include "scenes.h"

using namespace neoai;
using namespace scenes;

namespace {

std::uint64_t Seed(int i) { return MixSeed(static_cast<std::uint64_t>(i), 91); }

// The design's test rifle: single shots, no lasting recoil.
WeaponData TestRifle() {
    WeaponData d = Carbine();
    d.recoilPattern = {{0.3f, 0.8f}};
    d.fireModes = kSingleFire;
    return d;
}

ShooterState Settled(Skill skill, float built) {
    ShooterState s = Shooter(TestRifle(), skill);
    s.aimBuilt = built;
    return s;
}

struct Range {
    float low = 1000, high = 0;
    void Add(float value) {
        low = std::min(low, value);
        high = std::max(high, value);
    }
};

}  // namespace

TEST(engage, a_still_head_as_the_design_has_it) {
    const float metres[] = {3, 5, 10};
    const float bare[5][3] = {{65, 32, 10}, {73, 40, 12}, {83, 50, 16}, {88, 56, 19}, {91, 61, 22}};
    const float built[5][3] = {{77, 43, 14}, {88, 57, 20}, {97, 78, 34}, {100, 90, 48}, {100, 98, 66}};
    for (int k = 0; k < 5; ++k) {
        for (int m = 0; m < 3; ++m) {
            const TargetView head = Parts(metres[m], {BodyPart::Head});
            CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(k), 0), head), bare[k][m], 3);
            CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(k), 1), head), built[k][m], 3);
        }
    }
}

TEST(engage, a_body_in_full_view_at_ten_metres) {
    const float bare[] = {38, 49, 70, 85, 97}, built[] = {59, 72, 89, 96, 99};
    for (int k = 0; k < 5; ++k) {
        CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(k), 0), WholeBody(10)), bare[k], 3);
        CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(k), 1), WholeBody(10)), built[k], 3);
    }
}

TEST(engage, a_target_changing_lean_or_walking_throws_the_unskilled_off) {
    const int skill[] = {0, 2, 4};
    const float lean[] = {3, 17, 76}, walk[] = {10, 37, 95};
    for (int i = 0; i < 3; ++i) {
        TargetView head = Parts(5, {BodyPart::Head}), body = WholeBody(5);
        head.speedAcross = 130;
        body.speedAcross = 240;
        CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(skill[i]), 1), head), lean[i], 3);
        CHECK_NEAR(100 * TrueHitChance(Settled(static_cast<Skill>(skill[i]), 1), body), walk[i], 3);
    }
}

TEST(engage, aim_comes_on_with_time) {
    const float full[] = {4, 3, 2, 1.5f, 1};
    for (int k = 0; k < 5; ++k) {
        Traits t;
        t.skill = static_cast<Skill>(k);
        t.buildSeconds = GetTuning().aim.buildSeconds[static_cast<std::size_t>(k)];
        t.keep = GetTuning().aim.keep[static_cast<std::size_t>(k)];
        CHECK_NEAR(t.buildSeconds, full[k], 1e-5);
        AimBuild aim;
        BuildAim(aim, 7, 0, 0, full[k] * 0.5f, t);
        CHECK_NEAR(aim.built, 0.5f, 1e-4);
        // A brisk lean halves it, and nothing turns it back.
        AimBuild leaning = aim;
        BuildAim(aim, 7, 0, 0, full[k] * 0.25f, t);
        BuildAim(leaning, 7, 0, 130, full[k] * 0.25f, t);
        CHECK_NEAR(aim.built, 0.75f, 1e-4);
        CHECK_NEAR(leaning.built, 0.625f, 1e-4);
        BuildAim(leaning, 7, 0, 100000, full[k], t);
        CHECK_OP(leaning.built, >=, 0.625f);
        // Another part keeps a share, another person nothing.
        BuildAim(aim, 7, 0, 0, full[k], t);
        CHECK_OP(aim.built, ==, 1.0f);
        AimBuild person = aim;
        BuildAim(aim, 7, 1, 0, 0, t);
        CHECK_NEAR(aim.built, t.keep, 1e-5);
        BuildAim(person, 8, 0, 0, 0, t);
        CHECK_OP(person.built, ==, 0.0f);
    }
    AimBuild away{7, 0, 1};
    LoseAim(away, 1);
    CHECK_NEAR(away.built, 0.5f, 1e-5);
    LoseAim(away, 5);
    CHECK_OP(away.built, ==, 0.0f);
}

TEST(engage, the_aim_built_on_one_part_is_not_all_there_for_another) {
    Traits t = DrawTraits(Faction::Mlo, Skill::Trained, 3);
    ShooterState s = Shooter(TestRifle(), Skill::Trained);
    const AimBuild aim{7, static_cast<int>(BodyPart::Torso), 1};
    ApplyAim(s, aim, 7, t);
    CHECK_OP(s.aimBuilt, ==, 1.0f);
    const TargetView head = Parts(6, {BodyPart::Head});
    ShooterState onHead = s, fresh = s;
    onHead.builtOn = static_cast<int>(BodyPart::Head);
    ApplyAim(fresh, aim, 8, t);  // somebody else
    CHECK_OP(TrueHitChance(s, head), <, TrueHitChance(onHead, head));
    CHECK_OP(TrueHitChance(s, head), >, TrueHitChance(fresh, head));
}

TEST(engage, what_is_aimed_at) {
    const float best[] = {50, 65, 80, 95, 100}, head[] = {20, 15, 10, 5, 0};
    constexpr int kMany = 20000;
    for (int k = 0; k < 5; ++k) {
        Traits t;
        t.skill = static_cast<Skill>(k);
        std::array<int, 3> n{}, high{};
        for (int i = 0; i < kMany; ++i) ++n[static_cast<std::size_t>(ChooseTarget(t, Seed(i)))];
        CHECK_NEAR(100.0 * n[0] / kMany, best[k], 1.2);
        CHECK_NEAR(100.0 * n[1] / kMany, head[k], 1.2);
        t.drugged = true;
        for (int i = 0; i < kMany; ++i) ++high[static_cast<std::size_t>(ChooseTarget(t, Seed(i)))];
        CHECK_NEAR(100.0 * high[0] / kMany, best[0], 1.2);
    }

    ShooterState s = Settled(Skill::Amateur, 0.5f);
    s.choice = AimChoice::Head;
    CHECK_OP(SolveAim(s, WholeBody(6)).part, ==, static_cast<int>(BodyPart::Head));
    s.choice = AimChoice::Limb;
    CHECK_OP(SolveAim(s, WholeBody(6)).part, >=, static_cast<int>(BodyPart::LeftArm));
    // None showing: the best there is.
    CHECK_OP(SolveAim(s, Parts(6, {BodyPart::Head})).part, ==, static_cast<int>(BodyPart::Head));
    s.choice = AimChoice::Best;
    const int usual = SolveAim(s, WholeBody(6)).part;
    CHECK_OP(usual, !=, static_cast<int>(BodyPart::Head));
    // A burst stays where it began while that shows.
    s.holdPart = static_cast<int>(BodyPart::Head);
    CHECK_OP(SolveAim(s, WholeBody(6)).part, ==, static_cast<int>(BodyPart::Head));
    CHECK_OP(SolveAim(s, Parts(6, {BodyPart::Torso})).part, ==, static_cast<int>(BodyPart::Torso));
}

TEST(engage, reaction_by_level_and_difficulty) {
    const float low[] = {0.70f, 0.50f, 0.35f, 0.25f, 0.18f}, high[] = {1.10f, 0.75f, 0.55f, 0.40f, 0.30f};
    for (int k = 0; k < 5; ++k) {
        Range hard, standard, casual;
        for (int i = 0; i < 4000; ++i) {
            Sighting s;
            s.skill = static_cast<Skill>(k);
            hard.Add(ReactionDelay(s, Seed(i)));
            s.difficulty = Difficulty::Standard;
            standard.Add(ReactionDelay(s, Seed(i)));
            s.difficulty = Difficulty::Casual;
            casual.Add(ReactionDelay(s, Seed(i)));
        }
        CHECK_NEAR(hard.low, low[k], 0.01);
        CHECK_NEAR(hard.high, high[k], 0.01);
        CHECK_NEAR(standard.high, high[k] * 1.5f, 0.02);
        CHECK_NEAR(casual.low, low[k] * 2.5f, 0.02);
    }
}

TEST(engage, what_slows_and_quickens_a_reaction) {
    Sighting plain;
    plain.skill = Skill::Elite;
    const float usual = ReactionDelay(plain, 5);
    auto with = [&](auto change) {
        Sighting s = plain;
        change(s);
        return ReactionDelay(s, 5);
    };
    CHECK_NEAR(with([](Sighting& s) { s.surprise = 1; }), 2.5f * usual, 1e-4);
    CHECK_NEAR(with([](Sighting& s) { s.shown = 0.05f; }), 1.5f * usual, 1e-4);
    CHECK_NEAR(with([](Sighting& s) { s.shown = 0.6f; }), usual, 1e-5);
    CHECK_OP(with([](Sighting& s) { s.stress = 1; }), >, usual);
    CHECK_OP(with([](Sighting& s) { s.ready = true; }), <, usual);
    // Whatever helps them, nobody is quicker than a person can be.
    Range ready, drugged;
    for (int i = 0; i < 4000; ++i) {
        Sighting s = plain;
        s.ready = true;
        ready.Add(ReactionDelay(s, Seed(i)));
        s.drugged = true;
        drugged.Add(ReactionDelay(s, Seed(i)));
    }
    CHECK_OP(ready.low, >=, 0.17f);
    CHECK_OP(drugged.low, >=, 0.17f);
    CHECK_OP(drugged.high, >, 1.6f * ready.high);
}

TEST(engage, dodging) {
    GunOnMe gun{true, 0.4f, 0.3f, 0};
    CHECK(ShouldDodge(gun));
    gun.shot = 0.8f;  // a good shot of their own is taken first
    CHECK(!ShouldDodge(gun));
    gun.shot = 0.2f;
    CHECK(ShouldDodge(gun));
    gun.seconds = 0.2f;  // no time to take it in
    CHECK(!ShouldDodge(gun));
    gun.seconds = 5;
    gun.seen = false;
    CHECK(!ShouldDodge(gun));

    const float chance[] = {15, 30, 55, 80, 95};
    const float low[] = {3.0f, 2.5f, 1.5f, 0.7f, 0.4f}, high[] = {5.0f, 4.0f, 2.5f, 1.3f, 0.9f};
    constexpr int kMany = 20000;
    for (int k = 0; k < 5; ++k) {
        const Skill skill = static_cast<Skill>(k);
        int dodged = 0;
        Range pause, casual;
        for (int i = 0; i < kMany; ++i) {
            dodged += WillDodge(skill, Seed(i));
            pause.Add(DodgePause(Difficulty::Hard, skill, Seed(i)));
            casual.Add(DodgePause(Difficulty::Casual, skill, Seed(i)));
        }
        CHECK_NEAR(100.0 * dodged / kMany, chance[k], 1.2);
        CHECK_NEAR(pause.low, low[k], 0.01);
        CHECK_NEAR(pause.high, high[k], 0.01);
        CHECK_NEAR(casual.high, high[k] * 2.5f, 0.02);
    }
    CHECK(ChooseDodge(true, true, true, true, 1) == DodgeWay::Duck);
    CHECK(ChooseDodge(false, false, true, true, 1) == DodgeWay::Lean);
    CHECK(ChooseDodge(false, false, false, true, 1) == DodgeWay::Step);
    CHECK(ChooseDodge(false, true, true, false, 1) == DodgeWay::Lean);
    CHECK(ChooseDodge(false, true, false, false, 1) == DodgeWay::None);
    // In the open, one or the other, about as often.
    int steps = 0;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        steps += ChooseDodge(false, true, true, true, seed) == DodgeWay::Step;
    }
    CHECK(steps > 900 && steps < 1100);
}

TEST(engage, the_skilled_lean_no_further_than_it_takes) {
    // A corner half a lean away, 50 cm of the head's way in all.
    constexpr float kEnough = 0.5f, kTravel = 50.0f;
    constexpr int kMany = 20000;
    const auto evenly = [&](float share) { return share * kTravel; };
    const float judged[] = {10, 40, 75, 95, 100};
    float past[5], close[5], byLuck[5];
    for (int k = 0; k < 5; ++k) {
        const Traits traits = DrawTraits(Faction::Cartel, static_cast<Skill>(k), 7);
        int judges = 0, good = 0, lucky = 0;
        double sum = 0;
        Range all;
        for (int i = 0; i < kMany; ++i) {
            const LeanDraw draw = DrawLean(traits, Seed(i));
            const float share = draw.judges ? LeanTo(draw, kEnough, evenly) : draw.guess;
            const float cm = (share - kEnough) * kTravel;
            judges += draw.judges;
            sum += std::fabs(cm);
            all.Add(share);
            if (std::fabs(cm) > 4) continue;
            ++good;
            lucky += !draw.judges;
        }
        CHECK_NEAR(100.0 * judges / kMany, judged[k], 1.2);
        past[k] = static_cast<float>(sum / kMany);
        close[k] = 100.0f * good / kMany;
        byLuck[k] = good ? 100.0f * lucky / good : 0;
        if (k == 4) {
            // An elite always sees, and never shows more than a couple of cm for it.
            CHECK_OP(all.low, >=, kEnough);
            CHECK_OP(all.high, <=, kEnough + 2.01f / kTravel);
        }
        if (k == 0) {
            CHECK_OP(all.low, <, 0.32f);
            CHECK_OP(all.high, >, 0.98f);
        }
    }
    for (int k = 1; k < 5; ++k) {
        CHECK_OP(past[k], <, past[k - 1]);
        CHECK_OP(close[k], >, close[k - 1]);
    }
    CHECK_OP(close[4], ==, 100.0f);
    // The untrained are seldom right, and then mostly by accident.
    CHECK_OP(close[0], <, 30.0f);
    CHECK_OP(byLuck[0], >, 85.0f);
}

TEST(engage, a_lean_stays_between_hidden_and_all_the_way) {
    const auto evenly = [](float share) { return share * 50; };
    LeanDraw draw;
    draw.pastCm = 30;
    CHECK_OP(LeanTo(draw, 0.9f, evenly), ==, 1.0f);
    draw.pastCm = -30;
    CHECK_OP(LeanTo(draw, 0.1f, evenly), ==, 0.0f);
    draw.pastCm = 5;
    CHECK_NEAR(LeanTo(draw, 0.4f, evenly), 0.5f, 2e-3);
    CHECK_OP(LeanTo(draw, 0.4f, [](float) { return 0.0f; }), <=, 1.0f);  // no way to go at all

    // The same draw follows what it takes as that changes.
    CHECK_OP(LeanTo(draw, 0.6f, evenly), >, LeanTo(draw, 0.5f, evenly));

    // A body that does not lean evenly: nothing for the first quarter, then 60 cm. What counts is
    // the cm, not the share of the lean.
    const auto late = [](float share) { return share < 0.25f ? 0.0f : (share - 0.25f) * 80; };
    CHECK_NEAR(late(LeanTo(draw, 0.5f, late)) - late(0.5f), 5.0f, 0.2);
    CHECK_NEAR(late(LeanTo(draw, 0.1f, late)), 5.0f, 0.2);
    draw.pastCm = -5;
    CHECK_NEAR(late(0.5f) - late(LeanTo(draw, 0.5f, late)), 5.0f, 0.2);
    draw.pastCm = 0;
    CHECK_OP(LeanTo(draw, 0.5f, late), ==, 0.5f);

    Range dodge;
    for (int i = 0; i < 4000; ++i) dodge.Add(DodgeLean(Seed(i)));
    CHECK_NEAR(dodge.low, 0.5f, 0.01);
    CHECK_NEAR(dodge.high, 1.0f, 0.01);

    // The skilled are also quicker to see that it no longer does.
    float before = 100;
    for (int k = 0; k < 5; ++k) {
        const float seconds = DrawTraits(Faction::Cartel, static_cast<Skill>(k), 7).adjustSeconds;
        CHECK_OP(seconds, <, before);
        before = seconds;
    }
}
