#include <algorithm>

#include "harness.h"

using namespace neoai;

namespace {

struct Spread {
    float low = 1, high = 0, meanError = 0;
    int above = 0, below = 0;
};

Spread Guesses(float truth, Skill skill, float stress = 0, int count = 5000) {
    Spread s;
    for (int i = 0; i < count; ++i) {
        const float p = PerceivedHitChance(truth, skill, stress, MixSeed(i, 1234));
        s.low = std::min(s.low, p);
        s.high = std::max(s.high, p);
        s.meanError += std::fabs(p - truth) / count;
        (p > truth ? s.above : s.below)++;
    }
    return s;
}

}  // namespace

// The requirement's example: at a true 63%, a soldier sees roughly 58-66% while an
// untrained ganger might see 89-92% or 31-44%.
TEST(perception, a_soldier_is_nearly_right) {
    for (Skill skill : {Skill::Professional, Skill::Elite}) {
        const Spread s = Guesses(0.63f, skill);
        CHECK_OP(s.low, >=, 0.57f);
        CHECK_OP(s.high, <=, 0.69f);
    }
}

TEST(perception, a_ganger_is_wildly_wrong_either_way) {
    int high = 0, low = 0, close = 0;
    for (int i = 0; i < 5000; ++i) {
        const float p = PerceivedHitChance(0.63f, Skill::Untrained, 0, MixSeed(i, 99));
        high += p >= 0.89f && p <= 0.92f;
        low += p >= 0.31f && p <= 0.44f;
        close += p >= 0.58f && p <= 0.66f;
    }
    CHECK_OP(high, >, 50);
    CHECK_OP(low, >, 200);
    CHECK_OP(close, ==, 0);
}

// What the offsets actually give at that same 63%, unstressed: the lowest and highest guess
// among those who guess low, and among those who guess high.
TEST(perception, guesses_at_63_percent_fall_in_these_ranges) {
    struct Band {
        Skill skill;
        float lowFrom, lowTo, highFrom, highTo;
    };
    const Band bands[] = {{Skill::Untrained, 0.296f, 0.558f, 0.884f, 0.996f},
                          {Skill::Amateur, 0.409f, 0.582f, 0.756f, 0.966f},
                          {Skill::Trained, 0.521f, 0.606f, 0.664f, 0.791f},
                          {Skill::Professional, 0.582f, 0.630f, 0.630f, 0.675f},
                          {Skill::Elite, 0.606f, 0.630f, 0.630f, 0.653f}};
    for (const Band& band : bands) {
        float lowFrom = 1, lowTo = 0, highFrom = 1, highTo = 0;
        for (int i = 0; i < 5000; ++i) {
            const float p = PerceivedHitChance(0.63f, band.skill, 0, MixSeed(i, 99));
            float& from = p < 0.63f ? lowFrom : highFrom;
            float& to = p < 0.63f ? lowTo : highTo;
            from = std::min(from, p);
            to = std::max(to, p);
        }
        CHECK_NEAR(lowFrom, band.lowFrom, 0.004f);
        CHECK_NEAR(lowTo, band.lowTo, 0.004f);
        CHECK_NEAR(highFrom, band.highFrom, 0.004f);
        CHECK_NEAR(highTo, band.highTo, 0.004f);
    }
}

TEST(perception, error_shrinks_with_skill) {
    float previous = 1;
    for (Skill skill : {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Professional,
                        Skill::Elite}) {
        const Spread s = Guesses(0.63f, skill);
        CHECK_OP(s.meanError, <, previous);
        CHECK_OP(s.above, >, 2000);
        CHECK_OP(s.below, >, 500);
        previous = s.meanError;
    }
}

// Green fighters think a poor shot is a good one, many of them a sure thing. The practised
// are not fooled.
TEST(perception, the_green_think_a_poor_shot_is_a_good_one) {
    auto share = [](float truth, Skill skill, float atLeast) {
        int count = 0;
        for (int i = 0; i < 5000; ++i)
            count += PerceivedHitChance(truth, skill, 0, MixSeed(i, 7)) >= atLeast;
        return count / 5000.0f;
    };
    CHECK_OP(share(0.10f, Skill::Untrained, 0.50f), >, 0.5f);   // one in two calls a 10% shot even odds or better
    CHECK_OP(share(0.10f, Skill::Untrained, 0.80f), >, 0.15f);  // and many a near certainty
    CHECK_OP(share(0.20f, Skill::Untrained, 0.80f), >, 0.3f);
    CHECK_OP(share(0.10f, Skill::Amateur, 0.50f), >, 0.1f);
    CHECK_OP(share(0.10f, Skill::Trained, 0.25f), ==, 0.0f);
    CHECK_OP(share(0.10f, Skill::Professional, 0.15f), ==, 0.0f);
}

TEST(perception, stable_for_a_seed_and_rising_with_the_truth) {
    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        for (Skill skill : {Skill::Untrained, Skill::Elite}) {
            CHECK_OP(PerceivedHitChance(0.5f, skill, 0.3f, seed), ==,
                     PerceivedHitChance(0.5f, skill, 0.3f, seed));
            float previous = 0;
            for (int i = 0; i <= 100; ++i) {
                const float p = PerceivedHitChance(i / 100.0f, skill, 0.3f, seed);
                CHECK_OP(p, >=, previous);
                CHECK_OP(p, <=, 1.0f);
                previous = p;
            }
        }
    }
}

TEST(perception, certainties_are_not_misjudged) {
    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        CHECK_OP(PerceivedHitChance(0, Skill::Untrained, 1, seed), ==, 0.0f);
        CHECK_OP(PerceivedHitChance(1, Skill::Untrained, 1, seed), ==, 1.0f);
    }
}

TEST(perception, stress_clouds_judgement) {
    CHECK_OP(Guesses(0.5f, Skill::Trained, 1).meanError, >,
             Guesses(0.5f, Skill::Trained, 0).meanError);
}

TEST(perception, stress_never_makes_a_shot_look_worse) {
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        for (Skill skill : {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Professional, Skill::Elite}) {
            float previous = 0;
            for (int i = 0; i <= 10; ++i) {
                const float p = PerceivedHitChance(0.15f, skill, i / 10.0f, seed);
                CHECK_OP(p, >=, previous);
                previous = p;
            }
        }
    }
}
