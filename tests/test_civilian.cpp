// Temperaments, what a civilian does about what they have sensed, and places of refuge.
#include <algorithm>
#include <type_traits>

#include "harness.h"
#include "neoai/civilian.h"

using namespace neoai;

namespace {

CivilianInputs Nothing(Temperament temperament) {
    CivilianInputs in;
    in.temperament = temperament;
    return in;
}

CivilianDecision Fresh(const CivilianInputs& in) { return DecideCivilian(in, {}, 100); }

const Temperament kAll[] = {Temperament::Complier, Temperament::Freezer, Temperament::Hider, Temperament::Runner,
                            Temperament::Defiant};

}  // namespace

TEST(civilian, only_runners_and_fighters_break_out) {
    CHECK(BreaksOut(Temperament::Runner));
    CHECK(BreaksOut(Temperament::Defiant));
    CHECK(!BreaksOut(Temperament::Complier));
    CHECK(!BreaksOut(Temperament::Freezer));
    CHECK(!BreaksOut(Temperament::Hider));
}

TEST(civilian, the_way_out_is_the_nearest_that_leads_away) {
    const Vec3 at{0, 0, 0}, danger{-1000, 0, 0};
    CHECK(ChooseExit(at, danger, {}) == -1);
    CHECK(ChooseExit(at, danger, {{-300, 0, 0}}) == -1);                         // toward it
    CHECK(ChooseExit(at, danger, {{600, 0, 0}, {0, 300, 0}, {-200, 0, 0}}) == 1);  // nearest of those away
}

TEST(civilian, nothing_sensed_nothing_done) {
    for (const Temperament temperament : kAll) {
        const CivilianDecision out = Fresh(Nothing(temperament));
        CHECK(out.state == CivilianState::Stock);
    }
}

TEST(civilian, the_untouchable_are_left_alone) {
    for (const Temperament temperament : kAll) {
        CivilianInputs in = Nothing(temperament);
        in.untouchable = true;
        in.shoutAge = 0;
        in.gunfireAge = 0;
        in.gunfireDistance = 100;
        in.gunmanAge = 0;
        in.gunmanAiming = true;
        CHECK(Fresh(in).state == CivilianState::Stock);
        // Even straight out of a flight.
        CivilianDecision fleeing;
        fleeing.state = CivilianState::Flee;
        fleeing.rule = 5;
        CHECK(DecideCivilian(in, fleeing, 0.1f).state == CivilianState::Stock);
    }
}

TEST(civilian, giving_up_is_for_good) {
    CHECK(!GivenUp(false, false, false, false));
    CHECK(GivenUp(false, true, false, false));  // to a shout, the game's doing
    CHECK(GivenUp(false, false, true, false));  // tied
    CHECK(GivenUp(false, false, false, true));  // told to by NeoAI
    // An order to leave takes the surrender off them in the game's eyes; not in NeoAI's.
    CHECK(GivenUp(true, false, false, false));
}

TEST(civilian, a_police_shout_comes_first) {
    for (const Temperament temperament : kAll) {
        CivilianInputs in = Nothing(temperament);
        in.shoutAge = 0.5f;
        in.policeAge = 0.5f;
        in.policeDistance = 300;
        in.gunfireAge = 0;
        in.gunfireDistance = 100;
        in.gunmanAge = 0;
        in.gunmanAiming = true;
        const CivilianDecision out = Fresh(in);
        CHECK(out.state == CivilianState::Addressed);
        CHECK(!out.mayRun);  // too near
    }
}

TEST(civilian, a_far_runner_may_leave) {
    CivilianInputs runner = Nothing(Temperament::Runner);
    runner.shoutAge = 0;
    runner.policeAge = 0.1f;
    runner.policeDistance = 900;
    CHECK(Fresh(runner).mayRun);
    runner.policeAiming = true;
    CHECK(!Fresh(runner).mayRun);
}

TEST(civilian, police_aiming_near_addresses_them_without_a_shout) {
    CivilianInputs in = Nothing(Temperament::Hider);
    in.policeAge = 0.2f;
    in.policeDistance = 799;
    in.policeAiming = true;
    CHECK(Fresh(in).state == CivilianState::Addressed);
    in.policeDistance = 801;
    CHECK(Fresh(in).state == CivilianState::Watch);
}

TEST(civilian, nobody_gives_up_to_an_officer_they_are_not_looking_at) {
    Confronted c;
    c.pace = {1.0f, 4.0f};
    for (float seconds = 0; seconds < 60; seconds += 0.5f) {
        c.yelled = seconds;  // told to from behind
        c.gun = -1;
        CHECK(Answers(c) == Prompt::None);
        c.yelled = -1;       // a gun at their back
        c.gun = seconds;
        CHECK(Answers(c) == Prompt::None);
        c.yelled = seconds;
        CHECK(Answers(c) == Prompt::None);
    }
}

TEST(civilian, giving_up_takes_them_a_moment_once_they_look) {
    Confronted c;
    c.pace = {1.0f, 4.0f};
    c.yelled = 5;       // told a while ago, and only now round
    c.looking = 0.9f;
    CHECK(Answers(c) == Prompt::None);
    c.looking = 1.0f;
    CHECK(Answers(c) == Prompt::Yell);
    c.looking = 30;     // had been watching them all along
    c.yelled = 0.9f;
    CHECK(Answers(c) == Prompt::None);
    c.yelled = 1.0f;
    CHECK(Answers(c) == Prompt::Yell);
}

TEST(civilian, a_gun_alone_takes_longer_and_counts_once) {
    Confronted c;
    c.pace = {1.0f, 4.0f};
    c.looking = 30;
    CHECK(Answers(c) == Prompt::None);  // an officer in sight is no reason
    c.gun = 3.9f;
    CHECK(Answers(c) == Prompt::None);
    c.gun = 4.0f;
    CHECK(Answers(c) == Prompt::Gun);
    c.thought = true;
    CHECK(Answers(c) == Prompt::None);
    c.yelled = 1.0f;  // a yell asks again
    CHECK(Answers(c) == Prompt::Yell);
}

TEST(civilian, how_long_they_take_is_drawn_and_a_gun_alone_takes_longer) {
    const auto& g = GetTuning().surrender;
    float least = 100, most = 0;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        const GiveUpPace pace = DrawGiveUpPace(MixSeed(seed, 3));
        CHECK(pace.told >= g.toldSeconds[0] && pace.told <= g.toldSeconds[1]);
        CHECK(pace.gun >= g.gunSeconds[0] && pace.gun <= g.gunSeconds[1]);
        CHECK_OP(pace.gun, >, pace.told);
        const float turn = TurnSpeed(MixSeed(seed, 3));
        CHECK(turn >= g.turnSpeed[0] && turn <= g.turnSpeed[1]);
        const float deaf = DeafSeconds(MixSeed(seed, 3));
        CHECK(deaf >= g.againSeconds[0] && deaf <= g.againSeconds[1]);
        least = std::min(least, pace.told);
        most = std::max(most, pace.told);
    }
    CHECK_OP(most - least, >, 0.9f * (g.toldSeconds[1] - g.toldSeconds[0]));
    // A yell from behind still counts by the time the slowest is round and has taken it in.
    CHECK_OP(g.turnSeconds + g.toldSeconds[1], <, GetTuning().civilians.shoutSeconds);
}

TEST(civilian, the_odds_go_by_temperament_and_move_the_right_way) {
    const auto chance = [](Temperament temperament, const auto& change) {
        CivilianDraw draw;
        draw.temperament = temperament;
        change(draw);
        return GiveUpChance(draw);
    };
    const auto calm = [](CivilianDraw&) {};
    CHECK_NEAR(chance(Temperament::Complier, calm), 0.85, 0.001);
    CHECK_NEAR(chance(Temperament::Defiant, calm), 0.12, 0.001);
    for (const Temperament temperament : kAll) {
        const float base = chance(temperament, calm);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.stress = 1; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.health = 0.5f; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.morale = 0; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.officers = 3; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.gunOnThem = true; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.lessLethal = true; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.stunned = 1; }), >,
                 chance(temperament, [](CivilianDraw& d) { d.lessLethal = true; }));
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.blast = 1; }), >, base);
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.refused = 1; }), >, base);
        // A gun and not a word: less likely than told to.
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.gunOnThem = true; d.told = false; }), <, base);
        // Nobody is certain.
        CHECK_OP(chance(temperament, [](CivilianDraw& d) { d.refused = 9; d.stress = 1; d.officers = 9; }), <=,
                 GetTuning().surrender.mostChance);
    }
}

TEST(civilian, the_draw_matches_the_odds) {
    CivilianDraw draw;
    draw.temperament = Temperament::Hider;
    draw.stress = 0.5f;
    int gave = 0;
    for (std::uint64_t seed = 0; seed < 4000; ++seed) {
        CHECK(GivesUp(draw, seed) == GivesUp(draw, seed));
        gave += GivesUp(draw, seed);
    }
    CHECK_NEAR(gave / 4000.0, GiveUpChance(draw), 0.03);
}

TEST(civilian, a_gunman_on_them_freezes_anyone) {
    for (const Temperament temperament : kAll) {
        CivilianInputs in = Nothing(temperament);
        in.gunmanAge = 0.5f;
        in.gunmanDistance = 1200;
        in.gunmanAiming = true;
        CHECK(Fresh(in).state == CivilianState::Freeze);
        in.gunmanAiming = false;
        in.gunmanDistance = 300;
        CHECK(Fresh(in).state == CivilianState::Freeze);
    }
}

TEST(civilian, close_danger_by_temperament) {
    CivilianInputs in = Nothing(Temperament::Complier);
    in.gunfireAge = 1;
    in.gunfireDistance = 500;
    const auto at = [&](Temperament temperament) {
        in.temperament = temperament;
        return Fresh(in);
    };
    CHECK(at(Temperament::Complier).state == CivilianState::Cower);
    CHECK(at(Temperament::Freezer).state == CivilianState::Cower);
    CHECK(at(Temperament::Hider).state == CivilianState::Hide);
    CHECK(at(Temperament::Hider).nearRefuge);
    CHECK(at(Temperament::Runner).state == CivilianState::Flee);
    CHECK(at(Temperament::Defiant).state == CivilianState::Stock);
    in.stress = 0.9f;
    CHECK(at(Temperament::Runner).state == CivilianState::Freeze);
}

TEST(civilian, danger_farther_off_by_temperament) {
    CivilianInputs in = Nothing(Temperament::Complier);
    in.gunfireAge = 1;
    in.gunfireDistance = 1500;
    const auto at = [&](Temperament temperament) {
        in.temperament = temperament;
        return Fresh(in);
    };
    CHECK(at(Temperament::Complier).state == CivilianState::Cower);
    CHECK(at(Temperament::Complier).behind);
    CHECK(at(Temperament::Freezer).state == CivilianState::Alert);
    CHECK(at(Temperament::Hider).state == CivilianState::Hide);
    CHECK(!at(Temperament::Hider).nearRefuge);
    CHECK(at(Temperament::Runner).state == CivilianState::Flee);
    CHECK(at(Temperament::Defiant).state == CivilianState::Stock);
}

TEST(civilian, police_in_sight_and_no_danger) {
    CivilianInputs in = Nothing(Temperament::Runner);
    in.policeAge = 1;
    in.policeDistance = 1000;
    CHECK(Fresh(in).state == CivilianState::Watch);
    in.policeAge = 6;
    CHECK(Fresh(in).state == CivilianState::Stock);
}

TEST(civilian, it_passes) {
    CivilianDecision fleeing;
    fleeing.state = CivilianState::Flee;
    fleeing.rule = 5;
    CivilianInputs in = Nothing(Temperament::Runner);
    in.gunfireAge = 20;  // nothing current, but not long ago
    in.gunfireDistance = 500;
    CHECK(DecideCivilian(in, fleeing, 20).state == CivilianState::Flee);
    in.gunfireAge = 31;
    CivilianDecision shaken = DecideCivilian(in, fleeing, 31);
    CHECK(shaken.state == CivilianState::Shaken);
    in.gunfireAge = 89;
    CHECK(DecideCivilian(in, shaken, 58).state == CivilianState::Shaken);
    in.gunfireAge = 91;
    CHECK(DecideCivilian(in, shaken, 60).state == CivilianState::Stock);
}

TEST(civilian, a_state_is_held_but_worse_news_is_not) {
    CivilianDecision cower;
    cower.state = CivilianState::Cower;
    cower.rule = 5;
    CivilianInputs watching = Nothing(Temperament::Freezer);
    watching.policeAge = 0.1f;
    watching.policeDistance = 1000;
    CHECK(DecideCivilian(watching, cower, 1).state == CivilianState::Cower);
    CHECK(DecideCivilian(watching, cower, 3.1f).state == CivilianState::Watch);
    CivilianInputs gunman = watching;
    gunman.gunmanAge = 0;
    gunman.gunmanDistance = 200;
    CHECK(DecideCivilian(gunman, cower, 0.1f).state == CivilianState::Freeze);
}

TEST(civilian, temperament_is_fixed_and_follows_the_weights) {
    for (std::uint64_t seed = 1; seed < 50; ++seed) {
        CHECK(PickTemperament(false, seed) == PickTemperament(false, seed));
    }
    int common[5] = {}, hostile[5] = {};
    for (std::uint64_t seed = 0; seed < 4000; ++seed) {
        ++common[static_cast<int>(PickTemperament(false, MixSeed(seed, 7)))];
        ++hostile[static_cast<int>(PickTemperament(true, MixSeed(seed, 7)))];
    }
    CHECK_NEAR(common[0] / 4000.0, 0.35, 0.03);
    CHECK_NEAR(common[4] / 4000.0, 0.05, 0.015);
    CHECK_NEAR(hostile[4] / 4000.0, 0.55, 0.03);

    Tuning tuning;
    tuning.civilians.commonWeights = {0, 0, 0, 1, 0};
    harness::DefaultTuningAfter restore;
    SetTuning(tuning);
    CHECK(PickTemperament(false, 12345) == Temperament::Runner);
}

TEST(civilian, refuge_is_away_from_the_danger) {
    const Vec3 danger{0, 0, 0};
    const RefugeLimits flee;  // 6 to 25 m
    const Vec3 start{500, 0, 0};
    CHECK_OP(RefugeScore({start, {1500, 0, 0}}, false, false, danger, flee), >, 0.0f);
    CHECK_OP(RefugeScore({start, {-600, 0, 0}}, false, false, danger, flee), <, 0.0f);  // past it
    CHECK_OP(RefugeScore({start, {0, 900, 0}, {1400, 900, 0}}, false, false, danger, flee), >, 0.0f);
    // Ends farther off, but by way of the danger.
    CHECK_OP(RefugeScore({start, {100, 0, 0}, {100, 900, 0}}, false, false, danger, flee), <, 0.0f);
    CHECK_OP(RefugeScore({start, {300, 0, 0}}, false, false, danger, flee), <, 0.0f);    // no farther
    CHECK_OP(RefugeScore({start, {900, 0, 0}}, false, false, danger, flee), <, 0.0f);    // too short
    CHECK_OP(RefugeScore({start, {3100, 0, 0}}, false, false, danger, flee), <, 0.0f);   // too long
    CHECK_OP(RefugeScore({start, {1500, 0, 0}}, false, true, danger, flee), <, 0.0f);    // taken
    CHECK_OP(RefugeScore({start}, false, false, danger, flee), <, 0.0f);
    // Out of sight is worth more.
    CHECK_OP(RefugeScore({start, {1500, 0, 0}}, true, false, danger, flee), >,
             RefugeScore({start, {1500, 0, 0}}, false, false, danger, flee));
}

TEST(civilian, a_refused_spot_says_why) {
    const Vec3 danger{0, 0, 0}, start{500, 0, 0};
    const RefugeLimits flee;
    RefugeLimits hide;
    hide.mustHide = true;
    const auto why = [&](const std::vector<Vec3>& path, bool hidden, bool taken, const RefugeLimits& limits) {
        RefugeRefusal refused = RefugeRefusal::None;
        const float score = RefugeScore(path, hidden, taken, danger, limits, &refused);
        CHECK((score < 0) == (refused != RefugeRefusal::None));
        return refused;
    };
    CHECK(why({start, {1500, 0, 0}}, false, false, flee) == RefugeRefusal::None);
    CHECK(why({start}, false, false, flee) == RefugeRefusal::NoWay);
    CHECK(why({start, {1500, 0, 0}}, false, true, flee) == RefugeRefusal::Taken);
    CHECK(why({start, {1500, 0, 0}}, false, false, hide) == RefugeRefusal::InSight);
    CHECK(why({start, {900, 0, 0}}, false, false, flee) == RefugeRefusal::TooNear);
    CHECK(why({start, {3100, 0, 0}}, false, false, flee) == RefugeRefusal::TooFar);
    CHECK(why({start, {500, 100, 0}, {300, 800, 0}, {600, 100, 0}}, false, false, flee) == RefugeRefusal::None);
    CHECK(why({start, {500, 800, 0}, {450, 20, 0}}, false, false, flee) == RefugeRefusal::NoFarther);
    CHECK(why({start, {100, 0, 0}, {100, 900, 0}}, false, false, flee) == RefugeRefusal::PastDanger);
    for (int i = 0; i < kRefugeRefusals; ++i) {
        CHECK(std::string(RefugeRefusalName(static_cast<RefugeRefusal>(i))) != "?");
    }
}

TEST(civilian, a_hiding_place_must_hide) {
    CivilianDecision hide;
    hide.state = CivilianState::Hide;
    hide.nearRefuge = true;
    const RefugeLimits near = RefugeFor(hide);
    CHECK(near.mustHide);
    CHECK_OP(near.maxWalk, ==, 600.0f);
    const Vec3 danger{0, 0, 0}, start{500, 0, 0};
    CHECK_OP(RefugeScore({start, {700, 200, 0}}, false, false, danger, near), <, 0.0f);
    CHECK_OP(RefugeScore({start, {700, 200, 0}}, true, false, danger, near), >, 0.0f);
    CHECK_OP(RefugeScore({start, {200, 0, 0}}, true, false, danger, near), <, 0.0f);  // towards it
    // Start within 3 m of it: still never more than 1 m nearer than that.
    const Vec3 close{200, 0, 0};
    CHECK_OP(RefugeScore({close, {20, 60, 0}, {250, 250, 0}}, true, false, danger, near), <, 0.0f);
    CHECK_OP(RefugeScore({close, {250, 200, 0}, {250, 250, 0}}, true, false, danger, near), >, 0.0f);
}

TEST(civilian, the_way_out_may_start_towards_the_danger) {
    const Vec3 danger{0, 0, 0}, start{1300, 0, 0};
    RefugeLimits flee;
    // Out by a door 2 m nearer the shot, then away: the only way out of many a room.
    const std::vector<Vec3> out{start, {1100, 0, 0}, {1100, 900, 0}, {2000, 900, 0}};
    CHECK_OP(RefugeScore(out, false, false, danger, flee), >, 0.0f);
    // Not to within 5 m of it, though.
    CHECK_OP(RefugeScore({start, {450, 0, 0}, {1300, 300, 0}}, false, false, danger, flee), <, 0.0f);
    // The setting: far enough and it is the old rule, no more than 1 m nearer than the start;
    flee.keepOff = 100000.0f;
    CHECK_OP(RefugeScore(out, false, false, danger, flee), <, 0.0f);
    // and however low, never within 3 m.
    flee.keepOff = 0.0f;
    CHECK_OP(RefugeScore({start, {250, 0, 0}, {1300, 300, 0}}, false, false, danger, flee), <, 0.0f);
}

TEST(civilian, a_way_that_keeps_off_the_danger_wins) {
    const Vec3 danger{0, 0, 0}, start{1300, 0, 0};
    const RefugeLimits flee;
    // The same length, the same end: one bends towards the danger, one away from it.
    CHECK_OP(RefugeScore({start, {1600, 300, 0}, {1300, 600, 0}}, false, false, danger, flee), >,
             RefugeScore({start, {1000, 300, 0}, {1300, 600, 0}}, false, false, danger, flee));
}

TEST(civilian, a_stalled_walk_goes_on_while_it_gets_somewhere) {
    int told = 0;
    CHECK(WalkOn(told, 0));      // stopped where they set off: told once more
    CHECK(!WalkOn(told, 20));    // still there: the spot is given up
    CHECK(WalkOn(told, 160));    // they got somewhere (a door took the move off them)
    CHECK(!WalkOn(told, 40));
    CHECK(WalkOn(told, 400));
}

TEST(civilian, the_search_goes_on_while_nothing_will_do) {
    CHECK(!RefugeSearchDone(15, 16, true));
    CHECK(RefugeSearchDone(16, 16, true));
    CHECK(!RefugeSearchDone(16, 16, false));
    CHECK(!RefugeSearchDone(47, 16, false));
    CHECK(RefugeSearchDone(48, 16, false));
}

TEST(civilian, deciding_takes_no_positions) {
    // What a civilian knows reaches the decision only as ages and distances to where they
    // sensed it: there is nowhere to put a true position.
    static_assert(std::is_standard_layout_v<CivilianInputs>);
    static_assert(sizeof(CivilianInputs) <= 56);  // just what it is: no room for one more
    CHECK(true);
}

// What those do who will not: every one of the ways, for every temperament, however it is played.
TEST(civilian, a_refusal_is_drawn_and_never_all_one_thing) {
    for (int i = 0; i < kTemperaments; ++i) {
        for (const bool played : {false, true}) {
            CivilianDraw draw;
            draw.temperament = static_cast<Temperament>(i);
            if (played) {
                draw.officers = 4;
                draw.gunOnThem = draw.lessLethal = true;
                draw.distance = 150;
            }
            const auto shares = RefusalShares(draw);
            std::array<int, kRefusals> seen{};
            constexpr int kDraws = 20000;
            for (int k = 0; k < kDraws; ++k) {
                ++seen[static_cast<std::size_t>(Refuse(draw, MixSeed(static_cast<std::uint64_t>(k), 5)))];
            }
            float total = 0;
            for (int r = 0; r < kRefusals; ++r) {
                const auto at = static_cast<std::size_t>(r);
                total += shares[at];
                CHECK_OP(shares[at], >, 0.0f);
                CHECK_OP(seen[at], >, 0);
                CHECK_NEAR(100.0 * seen[at] / kDraws, shares[at], 1.5);
            }
            CHECK_NEAR(total, 100.0f, 0.01f);
        }
    }
}

TEST(civilian, the_better_you_have_them_the_fewer_argue_or_run) {
    const auto wild = [](auto change) {
        CivilianDraw draw;
        draw.temperament = Temperament::Runner;
        change(draw);
        const auto shares = RefusalShares(draw);
        return shares[static_cast<std::size_t>(Refusal::Argue)] + shares[static_cast<std::size_t>(Refusal::Bolt)];
    };
    const float plain = wild([](CivilianDraw&) {});
    const float gun = wild([](CivilianDraw& d) { d.gunOnThem = true; });
    CHECK_OP(gun, <, plain);
    CHECK_OP(wild([](CivilianDraw& d) { d.gunOnThem = true; d.officers = 2; }), <, gun);
    CHECK_OP(wild([](CivilianDraw& d) { d.gunOnThem = true; d.distance = 200; }), <, gun);
    CHECK_OP(wild([](CivilianDraw& d) { d.lessLethal = true; }), <, plain);
    CHECK_NEAR(wild([](CivilianDraw& d) { d.gunOnThem = d.lessLethal = true; d.officers = 9; d.distance = 100; }),
               plain * GetTuning().surrender.holdLeast, 0.01);
}

TEST(civilian, cornered_they_neither_back_away_nor_run) {
    CivilianDraw draw;
    draw.temperament = Temperament::Runner;
    draw.canLeave = false;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        const Refusal what = Refuse(draw, seed);
        CHECK(what == Refusal::Hesitate || what == Refusal::Argue);
    }
}

TEST(civilian, come_up_on_from_behind_more_give_up) {
    CivilianDraw front, behind;
    behind.behind = true;
    CHECK_OP(GiveUpChance(behind), >, GiveUpChance(front));
}

TEST(civilian, one_who_bolts_runs_whatever_is_shouted_after_them) {
    CivilianInputs in;
    in.temperament = Temperament::Complier;
    in.bolting = true;
    in.shoutAge = 0.1f;
    in.policeAge = 0;
    in.policeDistance = 300;
    in.policeAiming = true;
    CivilianDecision told;
    told.state = CivilianState::Addressed;
    told.rule = 2;
    CHECK(DecideCivilian(in, told, 0.1f).state == CivilianState::Flee);
    // Into a suspect's arms, though, is as far as it goes.
    in.gunmanAge = 0;
    in.gunmanDistance = 200;
    in.gunmanAiming = true;
    CHECK(DecideCivilian(in, {}, 0).state != CivilianState::Flee);
    in.untouchable = true;
    CHECK(DecideCivilian(in, {}, 0).state == CivilianState::Stock);
}

TEST(civilian, how_long_a_refusal_lasts_goes_by_its_kind) {
    const auto& g = GetTuning().surrender;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const float bolt = RefusalSeconds(Refusal::Bolt, seed), back = RefusalSeconds(Refusal::BackAway, seed);
        CHECK(bolt >= g.boltSeconds[0] && bolt <= g.boltSeconds[1]);
        CHECK(back >= g.backSeconds[0] && back <= g.backSeconds[1]);
        CHECK_OP(RefusalSeconds(Refusal::Argue, seed), ==, DeafSeconds(seed));
    }
}

TEST(civilian, gas_drives_out_everyone_once_they_have_had_enough) {
    for (const Temperament temperament : kAll) {
        CivilianInputs in = Nothing(temperament);
        in.gasPatience = 1.2f;
        in.gassed = 1.1f;
        CHECK(Fresh(in).state == CivilianState::Stock);
        in.gassed = 1.3f;
        CHECK(Fresh(in).state == CivilianState::Flee);
        CHECK(Fresh(in).rule == kOutOfGas);
        // Whatever they were at, and however short a time: yelled at, or down before gunfire.
        in.shoutAge = 0;
        in.policeAge = 0;
        in.policeDistance = 300;
        in.policeAiming = true;
        in.gunfireAge = 0.5f;
        in.gunfireDistance = 200;
        in.stress = 1;
        CivilianDecision addressed;
        addressed.state = CivilianState::Addressed;
        addressed.rule = 2;
        CHECK(DecideCivilian(in, addressed, 0.1f).rule == kOutOfGas);
        // Not one whose part is written, nor one with a gunman's gun on them.
        CivilianInputs held = in;
        held.gunmanAge = 0;
        held.gunmanDistance = 200;
        held.gunmanAiming = true;
        CHECK(DecideCivilian(held, {}, 0).rule != kOutOfGas);
        in.untouchable = true;
        CHECK(Fresh(in).state == CivilianState::Stock);
    }
}

TEST(civilian, out_of_the_gas_the_officer_has_their_attention_again) {
    CivilianInputs in = Nothing(Temperament::Complier);
    in.shoutAge = 1;
    in.policeAge = 0;
    in.policeDistance = 300;
    CivilianDecision running;
    running.state = CivilianState::Flee;
    running.rule = kOutOfGas;
    const float hold = GetTuning().civilians.holdSeconds;
    CHECK(DecideCivilian(in, running, hold - 0.1f).state == CivilianState::Flee);
    CHECK(DecideCivilian(in, running, hold + 0.1f).state == CivilianState::Addressed);
}

TEST(civilian, running_from_gas_is_another_course_than_running_from_shots) {
    CivilianDecision shots, gas, down;
    shots.state = gas.state = CivilianState::Flee;
    shots.rule = 5;
    gas.rule = kOutOfGas;
    down.state = CivilianState::Cower;
    down.rule = 5;
    CHECK(NewCourse(shots, gas));
    CHECK(NewCourse(gas, shots));
    CHECK(NewCourse(down, gas));
    CHECK(!NewCourse(gas, gas));
    shots.rule = 6;
    CivilianDecision near = shots;
    near.rule = 5;
    CHECK(!NewCourse(shots, near));
}

TEST(civilian, how_long_they_stand_gas_differs) {
    const auto& range = GetTuning().civilians.gasSeconds;
    float least = 100, most = 0;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        const float s = GasPatience(seed);
        CHECK(s >= range[0] && s <= range[1]);
        least = std::min(least, s);
        most = std::max(most, s);
    }
    CHECK_OP(most - least, >, (range[1] - range[0]) * 0.9f);
}

TEST(civilian, the_way_out_of_gas_ends_clear_of_it) {
    GasCloud cloud;
    cloud.patches = {{0, 0, 100}, {150, 0, 100}, {300, 0, 100}};
    const float clear = GetTuning().civilians.gasClearCm;
    CHECK(InGas(cloud, {60, 60, 0}));
    CHECK(!InGas(cloud, {300 + cloud.reach + 1, 0, 0}));
    CHECK(InGas(cloud, {300 + cloud.reach + 1, 0, 0}, 10));
    CHECK(!InGas(cloud, {0, 0, 100 + cloud.height + 1}));  // the floor above

    CivilianDecision gas;
    gas.state = CivilianState::Flee;
    gas.rule = kOutOfGas;
    const RefugeLimits limits = RefugeFor(gas);
    RefugeRefusal why;
    const auto worth = [&](std::vector<Vec3> path, bool taken = false) {
        return WayOutScore(path, taken, cloud, limits, &why);
    };
    const float edge = 300 + cloud.reach + clear;
    CHECK_OP(worth({{300, 0, 0}, {edge - 5, 0, 0}}), <, 0);
    CHECK(why == RefugeRefusal::InGas);
    CHECK_OP(worth({{300, 0, 0}, {edge + 5, 0, 0}}), >, 0);  // nearer than anyone runs from shots
    CHECK(why == RefugeRefusal::None);
    CHECK_OP(worth({{300, 0, 0}, {edge + 5, 0, 0}}, true), <, 0);
    CHECK(why == RefugeRefusal::Taken);
    CHECK_OP(worth({{300, 0, 0}}), <, 0);
    CHECK_OP(worth({{300, 0, 0}, {300 + limits.maxWalk + 10, 0, 0}}), <, 0);
    CHECK(why == RefugeRefusal::TooFar);

    // Through the whole of it, when that is where the door is; but sooner the way that is not.
    const float across = worth({{300, 0, 0}, {-600, 0, 0}});
    const float around = worth({{300, 0, 0}, {300, 900, 0}});
    CHECK_OP(across, >, 0);
    CHECK_OP(around, >, across);
    CHECK_OP(worth({{300, 0, 0}, {300, 1500, 0}}), <, around);
    CHECK_NEAR(ThroughGas({{0, 0, 0}, {0, 1000, 0}}, cloud), cloud.reach, 50.0);
    CHECK_NEAR(ThroughGas({{0, 5000, 0}, {0, 6000, 0}}, cloud), 0, 0.01);
}
