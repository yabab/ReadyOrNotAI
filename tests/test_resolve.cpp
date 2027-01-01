#include <algorithm>

#include "harness.h"
#include "neoai/resolve.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

constexpr Difficulty kLevels[] = {Difficulty::Casual, Difficulty::Standard, Difficulty::Hard};

// A suspect with a gun, calm, yelled at by one officer in front of them.
DrawInput Told(Difficulty difficulty = Difficulty::Hard) {
    DrawInput in;
    in.difficulty = difficulty;
    return in;
}

struct Tally {
    int yield = 0, stall = 0, retreat = 0, fight = 0, fake = 0, grab = 0;
    int refused() const { return stall + retreat + fight + fake + grab; }
};

Tally Over(const DrawInput& input, int suspects = 4000) {
    Tally t;
    for (int i = 0; i < suspects; ++i) {
        switch (Confront(input, MixSeed(static_cast<std::uint64_t>(i), 1)).what) {
            case Defiance::Yield: ++t.yield; break;
            case Defiance::Stall: ++t.stall; break;
            case Defiance::Retreat: ++t.retreat; break;
            case Defiance::Fight: ++t.fight; break;
            case Defiance::Fake: ++t.fake; break;
            case Defiance::Grab: ++t.grab; break;
        }
    }
    return t;
}

// Percent of the suspects of this will who give up, over the range of firmness the will gives.
double Share(DrawInput in, int will) {
    const auto& r = GetTuning().resolve;
    const std::size_t w = static_cast<std::size_t>(will);
    double sum = 0;
    for (int i = 0; i < 200; ++i) {
        in.standsFirm = r.firmLow[w] + (r.firmHigh[w] - r.firmLow[w]) * (static_cast<float>(i) + 0.5f) / 200.0f;
        sum += GiveUpChance(in);
    }
    return sum / 2.0;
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

// The table of docs/design-surrender.md, section 3.
TEST(resolve, hard_gives_the_odds_of_the_design) {
    struct Row {
        double percent[5];  // very low, low, medium, high, fanatical will
        void (*change)(DrawInput&);
    };
    const Row rows[] = {
        {{60, 40, 25, 15, 6}, [](DrawInput&) {}},
        {{31, 17, 9, 5, 2}, [](DrawInput& in) { in.friends = 2; }},
        {{73, 55, 38, 24, 11}, [](DrawInput& in) { in.officers = 3; }},
        {{80, 64, 47, 32, 16}, [](DrawInput& in) { in.stress = 0.66f; }},                         // door breached
        {{87, 76, 60, 45, 24}, [](DrawInput& in) { in.stress = 0.935f; in.morale = 0.9f; }},      // flashbanged
        {{90, 81, 67, 53, 30}, [](DrawInput& in) { in.stress = 0.44f; in.from = From::Behind; }},  // and unaware
        {{94, 89, 80, 69, 46}, [](DrawInput& in) { in.stress = 1.0f; in.morale = 0.3f; }},  // wounded, two friends down
        {{36, 20, 11, 6, 3}, [](DrawInput& in) { in.told = false; }},
        {{73, 55, 38, 24, 11}, [](DrawInput& in) { in.refused = 1; }},
        {{83, 69, 52, 37, 19}, [](DrawInput& in) { in.refused = 2; }},
    };
    for (const Row& row : rows) {
        DrawInput in = Told();
        row.change(in);
        for (int will = 0; will < 5; ++will) CHECK_NEAR(Share(in, will), row.percent[will], 1.5);
    }
}

TEST(resolve, the_softer_the_difficulty_the_more_give_up) {
    const Tally casual = Over(Told(Difficulty::Casual)), standard = Over(Told(Difficulty::Standard)),
                hard = Over(Told());
    CHECK_OP(casual.yield, >, standard.yield);
    CHECK_OP(standard.yield, >, hard.yield);
    CHECK_OP(casual.refused(), >, 600);  // nobody can count on it
    CHECK_OP(hard.yield, >, 600);
    // And the fewer of those who will not turn on you.
    CHECK_OP(casual.fight, <, standard.fight);
    CHECK_OP(standard.fight, <, hard.fight);
}

TEST(resolve, the_side_goes_by_the_way_they_are_looking) {
    CHECK(FromOf(0) == From::Front);
    CHECK(FromOf(60) == From::Front);
    CHECK(FromOf(61) == From::Side);
    CHECK(FromOf(110) == From::Side);
    CHECK(FromOf(111) == From::Behind);
    CHECK(FromOf(180) == From::Behind);
}

TEST(resolve, the_officer_behind_has_precedence) {
    for (const From other : {From::Front, From::Side, From::Behind}) {
        CHECK(Worse(From::Behind, other) == From::Behind);
        CHECK(Worse(other, From::Behind) == From::Behind);
    }
    CHECK(Worse(From::Front, From::Side) == From::Side);
    CHECK(Worse(From::Side, From::Front) == From::Side);
    for (const Difficulty level : kLevels) {
        // One in front as well only adds to the one behind.
        DrawInput front = Told(level), behind = front, both = front;
        behind.from = From::Behind;
        both.from = Worse(From::Front, From::Behind);
        both.officers = 2;
        CHECK_OP(GiveUpChance(behind), >, GiveUpChance(front));
        CHECK_OP(GiveUpChance(both), >, GiveUpChance(behind));
    }
}

TEST(resolve, everything_against_them_tells) {
    const float plain = GiveUpChance(Told());
    auto with = [](auto change) {
        DrawInput in = Told();
        change(in);
        return GiveUpChance(in);
    };
    CHECK_OP(with([](DrawInput& in) { in.from = From::Side; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.stress = 0.5f; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.morale = 0.3f; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.officers = 2; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.armed = false; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.negotiator = true; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.lessLethal = true; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.refused = 1; }), >, plain);
    CHECK_OP(with([](DrawInput& in) { in.friends = 1; }), <, plain);
    CHECK_OP(with([](DrawInput& in) { in.told = false; }), <, plain);
    CHECK_OP(with([](DrawInput& in) { in.drugged = true; }), <, plain);
}

TEST(resolve, nothing_makes_it_certain) {
    DrawInput all = Told(Difficulty::Casual);
    all.from = From::Behind;
    all.officers = 5;
    all.stress = 1;
    all.morale = 0;
    all.armed = false;
    all.negotiator = all.lessLethal = true;
    all.refused = 10;
    all.standsFirm = 0;
    CHECK_NEAR(GiveUpChance(all), 0.95, 1e-4);
    CHECK_OP(Over(all).refused(), >, 0);
    DrawInput none = Told();
    none.standsFirm = 1;
    none.friends = 3;
    none.told = false;
    CHECK_NEAR(GiveUpChance(none), 0.02, 1e-4);
    CHECK_OP(Over(none).yield, >, 0);
}

TEST(resolve, the_same_seed_and_situation_give_the_same_answer) {
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const Stand first = Confront(Told(), seed), again = Confront(Told(), seed);
        CHECK(first.what == again.what && first.seconds == again.seconds);
        // Whoever gives up to one officer in front gives up to one behind them too.
        DrawInput behind = Told();
        behind.from = From::Behind;
        if (first.what == Defiance::Yield) CHECK(Confront(behind, seed).what == Defiance::Yield);
        CHECK(Respond(Told(), seed).what != Defiance::Yield);
    }
}

TEST(resolve, fake_surrenders_are_the_factions_share_of_the_refusals) {
    for (const Difficulty level : kLevels) {
        DrawInput in = Told(level);
        in.fakes = 15;
        const Tally t = Over(in, 20000);
        const double part = level == Difficulty::Hard ? 0.15 : level == Difficulty::Standard ? 0.075 : 0.0375;
        CHECK_NEAR(static_cast<double>(t.fake) / t.refused(), part, 0.012);
        in.canFake = false;
        CHECK_OP(Over(in).fake, ==, 0);
    }
    // Every faction has a share of its own.
    DrawInput mobster = Told(), addict = Told();
    SetCharacter(mobster, DrawTraits(Faction::Mobsters, Skill::Trained, 1));
    SetCharacter(addict, DrawTraits(Faction::Meth, Skill::Trained, 1));
    CHECK_OP(mobster.fakes, >, addict.fakes);
    CHECK_OP(addict.fakes, >, 0.0f);
}

TEST(resolve, nobody_is_given_a_way_they_do_not_have) {
    DrawInput bare = Told();
    bare.armed = false;
    CHECK_OP(Over(bare).fight, ==, 0);
    CHECK_OP(Over(bare).refused(), >, 0);
    DrawInput cornered = Told();
    cornered.canRetreat = false;
    CHECK_OP(Over(cornered).retreat, ==, 0);
    cornered.canRetreat = true;
    cornered.from = From::Behind;
    CHECK_OP(Over(cornered).retreat, ==, 0);
}

// A disguised one: no gun to be seen, and one up their shirt.
TEST(resolve, a_gun_tucked_away_is_a_gun) {
    DrawInput open = Told(), hidden = open, bare = open;
    hidden.armed = bare.armed = false;
    hidden.concealed = true;
    CHECK_OP(GiveUpChance(hidden), ==, GiveUpChance(open));
    CHECK_OP(GiveUpChance(bare), >, GiveUpChance(hidden));
    CHECK_OP(Over(hidden).fight, ==, Over(open).fight);
    CHECK_OP(Over(hidden).fight, >, 0);
    // Yelled at by nobody they can see, they go on passing for a civilian.
    for (std::uint64_t seed = 0; seed < 500; ++seed) CHECK(Overlooked(hidden, seed) != Unseen::Cover);
}

TEST(resolve, a_hostage_is_the_factions_share_of_the_refusals_with_one_in_reach) {
    for (const Difficulty level : kLevels) {
        DrawInput in = Told(level);
        in.grabs = 20;
        CHECK_OP(Over(in).grab, ==, 0);  // nobody to grab
        in.canGrab = true;
        const Tally t = Over(in, 20000);
        const double part = level == Difficulty::Hard ? 0.20 : level == Difficulty::Standard ? 0.10 : 0.05;
        CHECK_NEAR(static_cast<double>(t.grab) / t.refused(), part, 0.012);
        // It takes from the ways of refusing, not from giving up.
        DrawInput without = in;
        without.canGrab = false;
        CHECK_OP(t.yield, ==, Over(without, 20000).yield);
        CHECK(Overlooked(in, 3) == Overlooked(without, 3));
    }
    DrawInput zealot = Told(), kid = Told();
    SetCharacter(zealot, DrawTraits(Faction::Terrorists, Skill::Trained, 1));
    SetCharacter(kid, DrawTraits(Faction::Young, Skill::Trained, 1));
    CHECK_OP(zealot.grabs, >, kid.grabs);
    CHECK_OP(kid.grabs, >, 0.0f);
}

// Whatever they are up against, and however well it is played, each way out is still there.
TEST(resolve, every_way_out_stays_open) {
    for (const Difficulty level : kLevels) {
        DrawInput in = Told(level);
        SetCharacter(in, DrawTraits(Faction::Cartel, Skill::Trained, 1));
        in.canGrab = true;
        in.officers = 4;
        in.stress = 0.9f;
        in.morale = 0.2f;
        in.lessLethal = true;
        const Tally t = Over(in, 40000);
        for (const int n : {t.yield, t.stall, t.retreat, t.fight, t.fake, t.grab}) CHECK_OP(n, >, 0);
        CHECK_OP(t.yield, >, t.refused());
    }
}

TEST(resolve, some_play_dead_when_hit_from_far_enough_off) {
    const auto& r = GetTuning().resolve;
    DrawInput in = Told();
    in.playsDead = 10;
    // The faction's share, fewer of them the harder it is.
    CHECK_NEAR(PlayDeadChance(in, 2000), 0.10f * r.feign[2], 0.001);
    float last = 1;
    for (const Difficulty level : kLevels) {
        in.difficulty = level;
        const float chance = PlayDeadChance(in, 2000);
        CHECK(chance < last && chance > 0);
        last = chance;
        int did = 0;
        for (std::uint64_t i = 0; i < 4000; ++i) did += PlaysDead(in, 2000, MixSeed(i, 3));
        CHECK_NEAR(did / 4000.0f, chance, 0.03);
    }
    // Close by it fools nobody.
    CHECK(PlayDeadChance(in, r.feignCm - 1) == 0);
    CHECK(PlayDeadChance(in, r.feignCm) > 0);
    // It has nothing to do with faking a surrender.
    in.fakes = 100;
    CHECK_NEAR(PlayDeadChance(in, 2000), 0.10f * r.feign[2], 0.001);
    in.playsDead = 0;
    CHECK(PlayDeadChance(in, 2000) == 0);
    for (std::uint64_t i = 0; i < 200; ++i) CHECK(!PlaysDead(in, 2000, i));
}

TEST(resolve, amateurs_play_dead_more_than_the_hardened_and_all_between_3_and_10_percent) {
    auto chance = [](Faction faction, Difficulty level, bool drugged = false) {
        Traits traits;
        traits.faction = faction;
        traits.drugged = drugged;
        DrawInput in = Told();
        in.difficulty = level;
        SetCharacter(in, traits);
        return PlayDeadChance(in, 2000);
    };
    float least = 1, most = 0;
    for (const Difficulty level : kLevels) {
        for (int i = 0; i < kFactions; ++i) {
            const float one = chance(static_cast<Faction>(i), level);
            CHECK(one > 0.0299f && one < 0.1001f);
            CHECK(chance(static_cast<Faction>(i), level, true) == one);
            least = std::min(least, one);
            most = std::max(most, one);
        }
        // From the least hardened to the most.
        const Faction order[] = {Faction::Meth, Faction::Cultists, Faction::Thugs, Faction::Bikers, Faction::Cartel,
                                 Faction::Terrorists, Faction::Security, Faction::Veterans, Faction::Mlo};
        for (std::size_t i = 1; i < std::size(order); ++i) CHECK(chance(order[i], level) < chance(order[i - 1], level));
    }
    CHECK_NEAR(least, 0.03, 0.0001);
    CHECK_NEAR(most, 0.10, 0.0001);
}

TEST(resolve, some_who_get_away_lie_in_wait) {
    int lurk = 0;
    for (std::uint64_t i = 0; i < 4000; ++i) lurk += LiesInWait(MixSeed(i, 1));
    CHECK_NEAR(lurk / 4000.0, GetTuning().resolve.lurk, 0.03);
}

TEST(resolve, yelled_at_unseen_the_scared_hide_and_nobody_gives_up) {
    DrawInput in = Told();
    in.fakes = 100;  // there is nobody to fool
    int hide = 0, retreat = 0, stay = 0, cover = 0;
    for (std::uint64_t i = 0; i < 4000; ++i) {
        const std::uint64_t seed = MixSeed(i, 1);
        DrawInput caught = in;
        caught.canFake = false;
        const Unseen what = Overlooked(in, seed);
        // Those who would have given up to an officer are the ones who hide.
        CHECK((what == Unseen::Hide) == (Confront(caught, seed).what == Defiance::Yield));
        hide += what == Unseen::Hide;
        retreat += what == Unseen::Retreat;
        stay += what == Unseen::Stay;
        cover += what == Unseen::Cover;
    }
    CHECK_OP(hide, >, 600);
    CHECK_OP(retreat, >, 300);
    CHECK_OP(stay, >, 300);
    CHECK_OP(cover, >, 300);
    // How many officers there are, and where, they cannot tell.
    DrawInput many = in;
    many.officers = 4;
    many.from = From::Behind;
    for (std::uint64_t seed = 0; seed < 200; ++seed) CHECK(Overlooked(many, seed) == Overlooked(in, seed));
}

TEST(resolve, a_stun_breaks_most_but_not_everybody) {
    // The suspects of a played mission, shaken and flashed on HARD: high will gave up in 39 to 73%.
    const auto chance = [](float firm, float stress, float morale, float stunned) {
        DrawInput in = Told();
        in.standsFirm = firm;
        in.stress = stress;
        in.morale = morale;
        in.stunned = stunned;
        return GiveUpChance(in);
    };
    CHECK_OP(chance(0.85f, 0.6f, 0.75f, 1), >, 0.8f);
    CHECK_OP(chance(0.85f, 0.6f, 0.75f, 0), <, 0.45f);
    CHECK_OP(chance(0.5f, 0.6f, 0.75f, 1), >, 0.93f);
    const float fanatic = chance(0.95f, 0.6f, 0.75f, 1);  // some never will
    CHECK_OP(fanatic, >, 0.5f);
    CHECK_OP(fanatic, <, 0.8f);
    CHECK_OP(chance(0.0f, 1, 0, 1), <=, GetTuning().resolve.mostChance);
}

TEST(resolve, a_beanbag_does_less_than_a_flash_and_they_do_not_add_up) {
    DrawInput plain = Told(), bean = plain, flash = plain, both = plain, door = plain, far = plain;
    bean.lessLethal = both.lessLethal = true;
    flash.stunned = both.stunned = 1;
    door.blast = 1;
    far.blast = 0.3f;
    CHECK_OP(GiveUpChance(bean), >, GiveUpChance(plain));
    CHECK_OP(GiveUpChance(door), >, GiveUpChance(bean));
    CHECK_OP(GiveUpChance(flash), >, GiveUpChance(door));
    CHECK_NEAR(GiveUpChance(both), GiveUpChance(flash), 1e-5f);
    CHECK_OP(GiveUpChance(far), >, GiveUpChance(plain));
    CHECK_OP(GiveUpChance(far), <, GiveUpChance(door));
}

TEST(resolve, stunned_few_of_those_who_refuse_turn_on_anybody) {
    DrawInput in = Told();
    in.standsFirm = 0.97f;
    in.fakes = 20;
    in.canGrab = true;
    in.grabs = 20;
    const Tally before = Over(in);
    in.stunned = 1;
    const Tally after = Over(in);
    const auto share = [](int some, const Tally& t) { return static_cast<float>(some) / static_cast<float>(t.refused()); };
    CHECK_OP(share(after.fight, after), <, 0.6f * share(before.fight, before));
    CHECK_OP(share(after.fake, after), <, 0.6f * share(before.fake, before));
    CHECK_OP(share(after.grab, after), <, 0.6f * share(before.grab, before));
    CHECK_OP(after.fight, >, 0);
    CHECK_OP(share(after.stall, after), >, share(before.stall, before));
}

TEST(resolve, finding_their_feet_takes_a_while_and_the_practised_less) {
    CHECK_NEAR(Daze(0, 2.5f), 1.0f, 1e-5f);
    CHECK_NEAR(Daze(1.25f, 2.5f), 0.5f, 1e-5f);
    CHECK_NEAR(Daze(2.5f, 2.5f), 0.0f, 1e-5f);
    CHECK_NEAR(Daze(0.1f, 0), 0.0f, 1e-5f);
    float least = 100, most = 0, untrained = 0, elite = 0;
    for (std::uint64_t i = 0; i < 500; ++i) {
        const float one = RecoverSeconds(Skill::Trained, MixSeed(i, 3));
        least = std::min(least, one);
        most = std::max(most, one);
        untrained += RecoverSeconds(Skill::Untrained, MixSeed(i, 3)) / 500;
        elite += RecoverSeconds(Skill::Elite, MixSeed(i, 3)) / 500;
    }
    CHECK_OP(most - least, >, 1.0f);  // never the same
    CHECK_OP(untrained, >, elite + 1);
}

TEST(resolve, a_charge_on_a_door_is_felt_close_by) {
    CHECK_NEAR(BlastFelt(100), 1.0f, 1e-5f);
    CHECK_NEAR(BlastFelt(750), 0.5f, 1e-3f);
    CHECK_NEAR(BlastFelt(5000), 0.0f, 1e-5f);
}

TEST(resolve, the_numbers_are_settings) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    CHECK(ParseTuning("[resolve]\nfirm = 2, 2, 2\nfight = 1, 1, 1\nleast_chance = 0\nbehind = 0\n"
                      "[factions]\nmeth_fakes = 40",
                      t));
    SetTuning(t);
    DrawInput in = Told();
    CHECK_OP(GiveUpChance(in), <, 0.01f);
    DrawInput behind = in;
    behind.from = From::Behind;
    CHECK_OP(GiveUpChance(behind), ==, GiveUpChance(in));
    in.canFake = false;
    in.refusing = {0, 1, 0};
    CHECK(Respond(in, 7).what == Defiance::Retreat);
    in.refusing = {0, 0, 1};
    CHECK(Respond(in, 7).what == Defiance::Fight);
    SetCharacter(in, DrawTraits(Faction::Meth, Skill::Trained, 1));
    CHECK_OP(in.fakes, ==, 40.0f);
}

// ---- How the gun is given up ------------------------------------------------------------------

namespace {

// Of those who give up in this situation, the share who lay the gun down.
double Laid(const DrawInput& in, float shock, int suspects = 20000) {
    int gave = 0, laid = 0;
    for (int i = 0; i < suspects; ++i) {
        const Stand stand = Confront(in, MixSeed(static_cast<std::uint64_t>(i), 1));
        if (stand.what != Defiance::Yield) continue;
        ++gave;
        PlanInput plan;
        plan.margin = stand.margin;
        plan.shock = shock;
        laid += PlanSurrender(plan, MixSeed(static_cast<std::uint64_t>(i), 2)).how == Handover::Place;
    }
    return gave ? static_cast<double>(laid) / gave : -1;
}

}  // namespace

TEST(resolve, the_margin_says_how_far_past_giving_up_they_are) {
    // Whether they give up is the draw it always was: under the chance, they do.
    const DrawInput in = Told();
    const float chance = GiveUpChance(in);
    int gave = 0;
    for (int i = 0; i < 20000; ++i) {
        const Stand stand = Confront(in, MixSeed(static_cast<std::uint64_t>(i), 1));
        gave += stand.what == Defiance::Yield;
        CHECK_OP(stand.margin, >=, 0.0f);
    }
    CHECK_NEAR(gave / 20000.0, chance, 0.012);
}

TEST(resolve, near_the_threshold_the_gun_is_laid_down) {
    CHECK_NEAR(PlaceChance(0, 0), 0.95, 1e-4);
    CHECK_NEAR(PlaceChance(2.5f, 0), 0.25, 1e-4);
    CHECK_NEAR(PlaceChance(50, 0), 0.25, 1e-4);
    float last = 1;
    for (float margin = 0; margin < 4; margin += 0.25f) {
        CHECK_OP(PlaceChance(margin, 0), <=, last);
        CHECK_OP(PlaceChance(margin, 1), <, PlaceChance(margin, 0));
        last = PlaceChance(margin, 0);
    }
    // Hard to talk into it: nearly all of those who do had to be pushed over the edge.
    DrawInput firm = Told();
    firm.standsFirm = GetTuning().resolve.firmHigh[2];
    DrawInput broken = firm;
    broken.stunned = 1;
    broken.lessLethal = true;
    broken.stress = 1;
    broken.morale = 0;
    broken.officers = 4;
    CHECK_OP(GiveUpChance(broken), >, GiveUpChance(firm));
    CHECK_OP(Laid(firm, 0), >, 0.55);
    CHECK_OP(Laid(broken, 1), <, 0.3);
    CHECK_OP(Laid(broken, 1), >, 0.02);  // never for certain
}

TEST(resolve, nothing_to_lay_down_is_never_laid_down) {
    PlanInput bare;
    bare.canPlace = false;
    for (std::uint64_t i = 0; i < 500; ++i) {
        CHECK(PlanSurrender(bare, i).how == Handover::Toss);
        CHECK(PlanSurrender(bare, i).ruse == Ruse::None);
        CHECK(PlanFake(bare, i).ruse == Ruse::None);  // nor can they fake it
    }
}

TEST(resolve, a_gun_that_is_tossed_never_comes_back_up) {
    int breaks = 0, sidearms = 0, tossed = 0;
    for (std::uint64_t i = 0; i < 20000; ++i) {
        PlanInput in;
        in.margin = static_cast<float>(i % 40) / 10.0f;
        in.shock = i % 3 ? 0.0f : 1.0f;
        in.canPlace = i % 7 != 0;
        in.sidearm = i % 2 != 0;
        in.latest = 1.9f;
        const Plan plan = PlanFake(in, MixSeed(i, 5));
        if (plan.ruse == Ruse::BreakOff) {
            CHECK(plan.how == Handover::Place);
            CHECK(in.canPlace);
            CHECK_OP(plan.breakSeconds * plan.speed, <=, in.latest + 0.001f);
            CHECK_OP(plan.breakSeconds, >, 0.5f);
            ++breaks;
        }
        if (plan.ruse == Ruse::Sidearm) {
            CHECK(in.sidearm);
            tossed += plan.how == Handover::Toss;
            ++sidearms;
        }
        if (in.canPlace || in.sidearm) CHECK(plan.ruse != Ruse::None);
    }
    CHECK_OP(breaks, >, 1000);
    CHECK_OP(sidearms, >, 1000);
    CHECK_OP(tossed, >, 500);  // both ways of it
}

TEST(resolve, a_fake_looks_like_the_real_thing_to_begin_with) {
    // With a sidearm, the same share lays the gun down and at the same speed.
    PlanInput in;
    in.margin = 1;
    in.sidearm = true;
    int real = 0, fake = 0;
    for (std::uint64_t i = 0; i < 20000; ++i) {
        const Plan meant = PlanSurrender(in, MixSeed(i, 6)), not_meant = PlanFake(in, MixSeed(i, 6));
        real += meant.how == Handover::Place;
        fake += not_meant.how == Handover::Place;
        CHECK_NEAR(meant.speed, not_meant.speed, 1e-6);
    }
    CHECK_OP(real, ==, fake);
}

TEST(resolve, they_reach_when_nobody_covers_them) {
    Kneeling at;
    at.skill = Skill::Professional;
    at.nearestCm = 600;
    const float alone = ReachPerSecond(at);
    at.guns = 1;
    const float watched = ReachPerSecond(at);
    at.guns = 3;
    CHECK_OP(alone, >, watched);
    CHECK_OP(watched, >, ReachPerSecond(at));
    CHECK_OP(ReachPerSecond(at), >, 0.0f);  // never safe to count on
    at.nearestCm = 100;
    CHECK_NEAR(ReachPerSecond(at), 0, 1e-6);
    CHECK(!Reaches(at, 1000, 3));

    // The trained wait for the moment; the untrained cannot.
    Kneeling green, elite;
    green.skill = Skill::Untrained;
    elite.skill = Skill::Elite;
    CHECK_OP(ReachPerSecond(elite), >, ReachPerSecond(green));
    green.guns = elite.guns = 1;
    CHECK_OP(ReachPerSecond(elite), <, ReachPerSecond(green));

    // It comes to the same however often they are asked.
    at = {};
    at.guns = 1;
    at.nearestCm = 600;
    int once = 0, often = 0;
    for (std::uint64_t i = 0; i < 8000; ++i) {
        once += Reaches(at, 2, MixSeed(i, 7));
        bool did = false;
        for (std::uint64_t k = 0; k < 10; ++k) did = did || Reaches(at, 0.2f, MixSeed(i * 10 + k, 8));
        often += did;
    }
    CHECK_NEAR(once / 8000.0, often / 8000.0, 0.03);
}

TEST(resolve, a_yell_or_a_stun_talks_some_of_them_out_of_it) {
    int yelled = 0, stunned = 0;
    for (std::uint64_t i = 0; i < 20000; ++i) {
        yelled += ThinksBetter(false, MixSeed(i, 9));
        stunned += ThinksBetter(true, MixSeed(i, 9));
    }
    CHECK_NEAR(yelled / 20000.0, GetTuning().resolve.reachYelled, 0.012);
    CHECK_NEAR(stunned / 20000.0, 1 - GetTuning().resolve.stunnedFight, 0.012);
}
