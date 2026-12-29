#include "harness.h"
#include "neoai/ambush.h"

using namespace neoai;

namespace {

AmbushInput Elsewhere(Skill skill, std::uint64_t seed = 1) {
    AmbushInput in;
    in.skill = skill;
    in.seed = seed;
    in.distance = 2500;
    return in;
}

float JoinShare(Skill skill) {
    int joined = 0;
    for (int i = 0; i < 4000; ++i) joined += DecideAmbush(Elsewhere(skill, MixSeed(i, 5))).join;
    return joined / 4000.0f;
}

AmbushSpot Behind(float shown) {
    AmbushSpot spot;
    spot.distance = 500;
    spot.offAxis = 40;
    spot.shown = shown;
    spot.walk = 400;
    spot.sees = true;
    return spot;
}

}  // namespace

TEST(ambush, noise_carries_by_what_it_is_and_less_through_walls) {
    CHECK(HearsCommotion(Commotion::Gunshot, 4000, true));
    CHECK(!HearsCommotion(Commotion::Gunshot, 4500, false));
    CHECK(HearsCommotion(Commotion::Gunshot, 3900, false));
    CHECK(HearsCommotion(Commotion::Explosion, 7000, true));
    CHECK(!HearsCommotion(Commotion::Suppressed, 2000, true));
    CHECK(!HearsCommotion(Commotion::Shout, 3000, true));
    CHECK_OP(CommotionRange(Commotion::Explosion), >, CommotionRange(Commotion::Gunshot));
    CHECK_OP(CommotionRange(Commotion::Gunshot), >, CommotionRange(Commotion::Suppressed));
}

TEST(ambush, one_episode_until_it_has_been_quiet) {
    Trouble t;
    CHECK(NoteTrouble(t, {1, 0, 0}, 10));
    CHECK(!NoteTrouble(t, {2, 0, 0}, 12));
    CHECK_OP(t.episode, ==, 1);
    CHECK_OP(t.where.x, ==, 2.0f);
    CHECK_OP(t.since, ==, 10.0);
    CHECK(!NoteTrouble(t, {3, 0, 0}, 131));   // 119 s of quiet
    CHECK(NoteTrouble(t, {4, 0, 0}, 260));    // 129 s
    CHECK_OP(t.episode, ==, 2);
    CHECK(NoteTrouble(t, {5, 0, 0}, 5));      // a new mission's clock
}

TEST(ambush, only_those_elsewhere_and_free_go) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.ambush.joinChance = {1, 1, 1, 1, 1};
    SetTuning(tuning);
    AmbushInput in = Elsewhere(Skill::Trained);
    CHECK(DecideAmbush(in).join);
    CHECK_OP(DecideAmbush(in).delay, >=, 1.0f);
    CHECK_OP(DecideAmbush(in).delay, <=, 8.0f);
    in.distance = 700;
    CHECK(!DecideAmbush(in).join);
    in = Elsewhere(Skill::Trained);
    in.sameRoom = true;
    CHECK(!DecideAmbush(in).join);
    in = Elsewhere(Skill::Trained);
    in.fighting = true;
    CHECK(!DecideAmbush(in).join);
    in = Elsewhere(Skill::Trained);
    in.armed = false;
    CHECK(!DecideAmbush(in).join);
}

TEST(ambush, a_chance_by_skill_drawn_once_an_episode) {
    CHECK_NEAR(JoinShare(Skill::Untrained), 0.3f, 0.03f);
    CHECK_NEAR(JoinShare(Skill::Elite), 0.7f, 0.03f);
    AmbushInput in = Elsewhere(Skill::Trained, 77);
    const AmbushPlan first = DecideAmbush(in);
    CHECK(DecideAmbush(in).join == first.join);  // the same episode, the same mind
    bool changed = false;
    for (int episode = 2; episode < 40; ++episode) {
        in.episode = episode;
        changed = changed || DecideAmbush(in).join != first.join;
    }
    CHECK(changed);
}

TEST(ambush, watches_the_way_in_and_spreads_out) {
    std::vector<Choke> chokes{{800, 1500, false, 0}, {900, 1500, true, 0}};
    for (std::uint64_t seed = 0; seed < 50; ++seed) CHECK_OP(ChooseChoke(chokes, seed), ==, 1);
    chokes[1].claimed = 2;  // taken: someone watches the other way
    for (std::uint64_t seed = 0; seed < 50; ++seed) CHECK_OP(ChooseChoke(chokes, seed), ==, 0);
    chokes = {{5000, 1500, true, 0}, {500, 100, true, 0}};
    CHECK_OP(ChooseChoke(chokes, 1), ==, -1);  // too far to walk, and already lost
    CHECK_OP(ChooseChoke({}, 1), ==, -1);
    // Of two alike, not always the same one.
    chokes = {{800, 1500, true, 0}, {800, 1500, true, 0}};
    int first = 0;
    for (std::uint64_t seed = 0; seed < 200; ++seed) first += ChooseChoke(chokes, MixSeed(seed, 3)) == 0;
    CHECK_OP(first, >, 50);
    CHECK_OP(first, <, 150);
}

TEST(ambush, a_protected_spot_off_the_line_of_the_door) {
    CHECK_OP(AmbushSpotScore(Behind(0.2f)), >, AmbushSpotScore(Behind(0.6f)));
    AmbushSpot square = Behind(0.4f), side = Behind(0.4f);
    square.offAxis = 0;
    CHECK_OP(AmbushSpotScore(side), >, AmbushSpotScore(square));
    AmbushSpot bad = Behind(0.2f);
    bad.sees = false;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    bad = Behind(0.9f);
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);  // in full view
    bad = Behind(0.2f);
    bad.inDoorway = true;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    bad = Behind(0.2f);
    bad.taken = true;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    bad = Behind(0.2f);
    bad.cramped = true;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);  // nowhere to hold the gun
    bad = Behind(0.2f);
    bad.distance = 150;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    bad.distance = 1500;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    bad = Behind(0.2f);
    bad.walk = 5000;
    CHECK_OP(AmbushSpotScore(bad), <, 0.0f);
    CHECK_OP(AmbushSpotScore(Behind(0.75f)), >=, 0.0f);
}

TEST(ambush, waits_long_then_gives_up) {
    Trouble t;
    NoteTrouble(t, {}, 100);
    CHECK(!AmbushStale(t, 110, 340));
    CHECK(AmbushStale(t, 110, 360));
    NoteTrouble(t, {}, 200);  // still going on elsewhere: they stay
    CHECK(!AmbushStale(t, 110, 430));
}

TEST(ambush, the_harder_the_game_the_sooner_they_open_fire) {
    float most[3] = {}, mean[3] = {};
    int quickCasual = 0;
    for (int i = 0; i < 4000; ++i) {
        const float casual = OpeningDelay(Difficulty::Casual, MixSeed(i, 5), 1);
        const float standard = OpeningDelay(Difficulty::Standard, MixSeed(i, 5), 1);
        const float hard = OpeningDelay(Difficulty::Hard, MixSeed(i, 5), 1);
        CHECK_OP(hard, <=, standard);  // the same suspect, never slower on a harder game
        CHECK_OP(standard, <=, casual);
        CHECK_OP(hard, >=, 0.2f);
        quickCasual += casual <= 1.9f;
        const float waits[3] = {casual, standard, hard};
        for (int level = 0; level < 3; ++level) {
            most[level] = std::max(most[level], waits[level]);
            mean[level] += waits[level] / 4000;
        }
    }
    CHECK_OP(most[0], >, 7.0f);   // CASUAL is as lax as the game's own AI: now and then long
    CHECK_OP(most[1], <=, 4.0f);  // "up to 3-4 seconds"
    CHECK_OP(most[2], <=, 1.5f);  // "a second, maybe a second and a half"
    CHECK_OP(mean[0] - mean[1], >, 0.3f);
    CHECK_OP(mean[1] - mean[2], >, 0.3f);
    CHECK_OP(quickCasual, >, 3000);  // and four times in five quick, as the game's is
    CHECK_OP(quickCasual, <, 3400);
}

TEST(ambush, running_close_by_braces_them_more_often_the_harder_the_game) {
    const auto share = [](Difficulty difficulty) {
        int braced = 0;
        for (int i = 0; i < 4000; ++i) braced += BracesForRunner(difficulty, MixSeed(i, 9), 1);
        return braced / 4000.0f;
    };
    CHECK_OP(share(Difficulty::Casual), <, 0.2f);
    CHECK_OP(share(Difficulty::Casual), >, 0.1f);
    CHECK_OP(share(Difficulty::Standard), >, 0.45f);
    CHECK_OP(share(Difficulty::Standard), <, 0.55f);
    CHECK_OP(share(Difficulty::Hard), >, 0.92f);
}

TEST(ambush, running_is_one_time_until_it_has_been_quiet) {
    Trouble t;
    CHECK(NoteTrouble(t, {1, 0, 0}, 10, 15));
    CHECK(!NoteTrouble(t, {2, 0, 0}, 20, 15));
    CHECK(NoteTrouble(t, {3, 0, 0}, 36, 15));  // 16 s of quiet
    CHECK_OP(t.episode, ==, 2);
}
