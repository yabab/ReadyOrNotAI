#include "harness.h"
#include "neoai/resolve.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

// A suspect with a gun, fresh, told by one officer in front of them.
DefianceInput Told(Difficulty difficulty) {
    DefianceInput in;
    in.difficulty = difficulty;
    return in;
}

struct Tally {
    int yield = 0, stall = 0, retreat = 0, fight = 0;
    int stood() const { return stall + retreat + fight; }
};

Tally Over(const DefianceInput& input, int suspects = 4000) {
    Tally t;
    for (int i = 0; i < suspects; ++i) {
        switch (Confront(input, MixSeed(static_cast<std::uint64_t>(i), 1)).what) {
            case Defiance::Yield: ++t.yield; break;
            case Defiance::Stall: ++t.stall; break;
            case Defiance::Retreat: ++t.retreat; break;
            case Defiance::Fight: ++t.fight; break;
        }
    }
    return t;
}

}  // namespace

TEST(resolve, the_games_three_difficulties_are_told_apart) {
    bool known = false;
    CHECK(DifficultyFromTag("Difficulty.Standard.Casual", &known) == Difficulty::Casual && known);
    CHECK(DifficultyFromTag("Difficulty.Standard", &known) == Difficulty::Standard && known);
    CHECK(DifficultyFromTag("Difficulty.Standard.Hard", &known) == Difficulty::Hard && known);
    CHECK(DifficultyFromTag("casual", &known) == Difficulty::Casual && known);
    // Anything else is the game's default, and said to be unknown.
    CHECK(DifficultyFromTag("Difficulty.Ironman", &known) == Difficulty::Standard && !known);
    CHECK(DifficultyFromTag("", &known) == Difficulty::Standard && !known);
}

TEST(resolve, casual_suspects_mostly_give_in) {
    CHECK_OP(SurprisePenalty(Difficulty::Casual), ==, 0.0f);
    const Tally casual = Over(Told(Difficulty::Casual));
    CHECK_OP(casual.stood(), >, 600);   // about a quarter hold out
    CHECK_OP(casual.stood(), <, 1400);
    CHECK_OP(casual.fight, <, 150);     // and hardly any turn on you
}

TEST(resolve, standard_stands_firm_more_and_hard_much_more) {
    const Tally standard = Over(Told(Difficulty::Standard)), hard = Over(Told(Difficulty::Hard));
    CHECK_OP(standard.stood(), >, 1400);  // about 45 in a hundred
    CHECK_OP(standard.stood(), <, 2200);
    CHECK_OP(hard.stood(), >, 2800);      // about 75
    CHECK_OP(SurprisePenalty(Difficulty::Hard), >, SurprisePenalty(Difficulty::Standard));
    // Each does something other than just staying put, and turning on the officer is far
    // more HARD's way than STANDARD's.
    CHECK_OP(standard.retreat, >, 0);
    CHECK_OP(standard.fight, >, 0);
    CHECK_OP(hard.retreat, >, standard.retreat);
    CHECK_OP(hard.fight, >, 3 * standard.fight);
    CHECK_OP(Confront(Told(Difficulty::Hard), 1).seconds, >=, 0.0f);
}

TEST(resolve, surprise_still_works_on_every_difficulty) {
    for (const Difficulty difficulty : {Difficulty::Standard, Difficulty::Hard}) {
        DefianceInput caught = Told(difficulty);
        caught.surprise = 1;
        CHECK_OP(DefianceChance(caught), <, 0.35f * DefianceChance(Told(difficulty)));
        caught.behind = true;
        CHECK_OP(DefianceChance(caught), <, 0.15f);
        // NeoAI's own surprise surrender loses some odds, not all.
        SurrenderInput ambushed;
        ambushed.skill = Skill::Amateur;
        ambushed.visibleThreats = 1;
        ambushed.aimedAt = ambushed.threatBehind = true;
        ambushed.surprise = 1;
        const float casual = SurrenderChance(ambushed);
        ambushed.penalty = SurprisePenalty(difficulty);
        CHECK_OP(SurrenderChance(ambushed), <, casual);
        CHECK_OP(SurrenderChance(ambushed), >, 0.7f);
    }
}

TEST(resolve, being_told_again_wears_them_down) {
    DefianceInput again = Told(Difficulty::Hard);
    float last = DefianceChance(again);
    for (again.stood = 1; again.stood < 6; ++again.stood) {
        CHECK_OP(DefianceChance(again), <, last);
        last = DefianceChance(again);
    }
    CHECK_OP(last, <, 0.3f);
}

TEST(resolve, what_is_against_them_tells) {
    const DefianceInput base = Told(Difficulty::Hard);
    auto with = [&](auto change) {
        DefianceInput in = base;
        change(in);
        return DefianceChance(in);
    };
    const float plain = DefianceChance(base);
    CHECK_OP(with([](DefianceInput& in) { in.health = 0.3f; }), <, plain);
    CHECK_OP(with([](DefianceInput& in) { in.morale = 0.3f; }), <, plain);
    CHECK_OP(with([](DefianceInput& in) { in.armed = false; }), <, plain);
    CHECK_OP(with([](DefianceInput& in) { in.officers = 4; }), <, plain);
    CHECK_OP(with([](DefianceInput& in) { in.friends = 2; }), >, plain);
}

TEST(resolve, nobody_is_given_a_way_they_do_not_have) {
    DefianceInput bare = Told(Difficulty::Hard);
    bare.armed = false;
    const Tally unarmed = Over(bare);
    CHECK_OP(unarmed.fight, ==, 0);
    CHECK_OP(unarmed.stood(), >, 0);
    DefianceInput cornered = Told(Difficulty::Hard);
    cornered.canRetreat = false;
    CHECK_OP(Over(cornered).retreat, ==, 0);
    cornered.canRetreat = true;
    cornered.behind = true;
    CHECK_OP(Over(cornered).retreat, ==, 0);
}

TEST(resolve, the_numbers_are_settings) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    CHECK(ParseTuning("[resolve]\nfirm = 2, 2, 2\nfight = 1, 1, 1", t));
    SetTuning(t);
    DefianceInput in = Told(Difficulty::Hard);
    in.refusing = {0, 1, 0};
    CHECK(Respond(in, 7).what == Defiance::Retreat);
    in.refusing = {0, 0, 1};
    CHECK(Respond(in, 7).what == Defiance::Fight);
    CHECK_OP(DefianceChance(in), >, 0.95f);
}
