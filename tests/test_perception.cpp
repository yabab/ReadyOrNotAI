#include <algorithm>

#include "harness.h"

using namespace neoai;

namespace {

constexpr Skill kSkills[] = {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Professional, Skill::Elite};

struct Spread {
    float low = 1, high = 0, meanError = 0, mean = 0;
    int above = 0, below = 0;
};

Spread Guesses(float truth, Skill skill, float stress = 0, int count = 5000) {
    Spread s;
    for (int i = 0; i < count; ++i) {
        const float p = PerceivedHitChance(truth, skill, stress, MixSeed(i, 1234));
        s.low = std::min(s.low, p);
        s.high = std::max(s.high, p);
        s.meanError += std::fabs(p - truth) / count;
        s.mean += p / count;
        s.above += p > truth;
        s.below += p < truth;
    }
    return s;
}

}  // namespace

// The requirement: what is believed lies around the true chance, as often below it as above,
// in a band that experience narrows.
TEST(perception, around_the_truth_both_ways) {
    for (Skill skill : kSkills) {
        for (const float truth : {0.02f, 0.10f, 0.25f, 0.50f, 0.63f, 0.80f, 0.97f}) {
            const Spread s = Guesses(truth, skill);
            const float band = GetTuning().perception.band[static_cast<std::size_t>(skill)];
            CHECK_OP(s.low, >=, truth - band - 1e-5f);
            CHECK_OP(s.high, <=, truth + band + 1e-5f);
            CHECK_OP(s.above, >, 2350);
            CHECK_OP(s.below, >, 2350);
            CHECK_NEAR(s.mean, truth, 0.01f);
        }
    }
}

// At a true 63%: a soldier within 58..68, a ganger anywhere from 33 to 93, and both ends of
// each band are reached.
TEST(perception, the_bands_at_63_percent) {
    struct Band {
        Skill skill;
        float from, to;
    };
    const Band bands[] = {{Skill::Untrained, 0.33f, 0.93f},
                          {Skill::Amateur, 0.43f, 0.83f},
                          {Skill::Trained, 0.53f, 0.73f},
                          {Skill::Professional, 0.58f, 0.68f},
                          {Skill::Elite, 0.60f, 0.66f}};
    for (const Band& band : bands) {
        const Spread s = Guesses(0.63f, band.skill);
        CHECK_NEAR(s.low, band.from, 0.004f);
        CHECK_NEAR(s.high, band.to, 0.004f);
    }
}

TEST(perception, error_shrinks_with_skill) {
    float previous = 1;
    for (Skill skill : kSkills) {
        const Spread s = Guesses(0.63f, skill);
        CHECK_OP(s.meanError, <, previous);
        previous = s.meanError;
    }
}

// Each one has their own: one green shooter overrates what another underrates, and does so
// whatever they look at.
TEST(perception, each_shooter_draws_their_own) {
    int different = 0, over = 0;
    for (std::uint64_t id = 0; id < 100; ++id) {
        const std::uint64_t seed = BeliefSeed(id);
        const float near = PerceivedHitChance(0.5f, Skill::Untrained, 0, seed);
        different += std::fabs(near - PerceivedHitChance(0.5f, Skill::Untrained, 0, BeliefSeed(id + 1000))) > 0.01f;
        over += near > 0.5f;
        CHECK((near > 0.5f) == (PerceivedHitChance(0.2f, Skill::Untrained, 0, seed) > 0.2f));
    }
    CHECK_OP(different, >, 80);
    CHECK_OP(over, >, 35);
    CHECK_OP(over, <, 65);
}

TEST(perception, stable_for_a_seed_and_rising_with_the_truth) {
    for (std::uint64_t seed = 0; seed < 50; ++seed) {
        for (Skill skill : {Skill::Untrained, Skill::Elite}) {
            CHECK_OP(PerceivedHitChance(0.5f, skill, 0.3f, seed), ==,
                     PerceivedHitChance(0.5f, skill, 0.3f, seed));
            float previous = 0;
            for (int i = 0; i <= 100; ++i) {
                const float p = PerceivedHitChance(i / 100.0f, skill, 0.3f, seed);
                CHECK_OP(p, >=, previous - 1e-6f);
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

// Stress widens the band. It does not tip it.
TEST(perception, stress_clouds_judgement_both_ways) {
    for (Skill skill : kSkills) {
        const Spread calm = Guesses(0.5f, skill, 0), shaken = Guesses(0.5f, skill, 1);
        CHECK_OP(shaken.meanError, >, calm.meanError);
        CHECK_NEAR(shaken.mean, 0.5f, 0.01f);
        CHECK_OP(shaken.below, >, 2350);
    }
}
