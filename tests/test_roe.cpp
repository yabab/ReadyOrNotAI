#include "harness.h"
#include "neoai/roe.h"

using namespace neoai;

namespace {

Subject Standing() {  // a suspect with a gun, who has not used it and points it at no one
    Subject s;
    s.suspect = true;
    s.armed = true;
    return s;
}

}  // namespace

TEST(roe, a_gun_in_hand_alone_is_not_enough_for_deadly_force) {
    Subject s = Standing();
    CHECK(!LethalForce(s).shoot);
    s.inView = 60;
    CHECK(!LethalForce(s).shoot);
}

TEST(roe, a_threat_to_life_is) {
    Subject s = Standing();
    s.gunOnSomeone = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.hasFired = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.holdsHostage = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.armed = false;
    s.reaching = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.armed = false;
    s.sinceForce = 1;
    CHECK(LethalForce(s).shoot);
}

TEST(roe, coming_at_us_with_a_gun_up_is_a_threat) {
    Subject s = Standing();
    s.advancing = true;
    CHECK(LethalForce(s).shoot);
    CHECK(LessLethalForce(s, false).shoot);  // no shout first
    s.armed = false;
    CHECK(!LethalForce(s).shoot);
    s.armed = true;
    s.givenUp = true;
    CHECK(!LethalForce(s).shoot);
    s.givenUp = false;
    s.unjustified = true;
    CHECK(!LethalForce(s).shoot);
}

TEST(roe, coming_at_someone_is_towards_them_and_more_than_a_shuffle) {
    const Vec3 from{0, 0, 0}, officer{1000, 0, 0};
    CHECK(ComingAt(from, {200, 0, 0}, officer));
    CHECK(ComingAt(from, {200, 150, 0}, officer));    // 37 degrees off
    CHECK(!ComingAt(from, {150, 200, 0}, officer));   // 53: across
    CHECK(!ComingAt(from, {-200, 0, 0}, officer));    // away
    CHECK(!ComingAt(from, {30, 0, 0}, officer));      // a shuffle
    CHECK(!ComingAt(from, {0, 0, 0}, officer));
    CHECK(ComingAt(from, {200, 0, 100}, {1000, 0, 300}));  // up the stairs
    CHECK(ComingAt(from, {200, 0, 0}, {8000, 0, 0}));      // any distance
    CHECK(!ComingAt(from, {200, 0, 0}, {0, 0, 300}));      // right overhead
}

TEST(roe, nobody_who_has_given_up_is_down_is_a_civilian_or_the_score_protects) {
    Subject s = Standing();
    s.gunOnSomeone = s.hasFired = true;
    CHECK(LethalForce(s).shoot);
    Subject given = s, down = s, civilian = s, protectedByScore = s;
    given.givenUp = true;
    down.down = true;
    civilian.suspect = false;
    protectedByScore.unjustified = true;
    CHECK(!LethalForce(given).shoot);
    CHECK(!LethalForce(down).shoot);
    CHECK(!LethalForce(civilian).shoot);
    CHECK(!LethalForce(protectedByScore).shoot);
}

TEST(roe, nobody_is_shot_on_the_floor_or_getting_up_whatever_they_have_done) {
    Subject s = Standing();
    s.gunOnSomeone = s.advancing = s.reaching = s.hasFired = s.hurtUs = s.holdsHostage = true;
    s.sinceForce = 0;
    s.inView = 60;
    CHECK(LethalForce(s).shoot);
    CHECK(LessLethalForce(s, false).shoot);
    s.floored = true;
    CHECK(!LethalForce(s).shoot);
    CHECK(!LessLethalForce(s, false).shoot);
    CHECK(LessLethalForce(s, true).shoot);  // the player sees through it
}

TEST(roe, up_again_it_takes_something_new) {
    Subject before = Standing();
    before.hasFired = before.hurtUs = true;
    before.sinceForce = 3;
    CHECK(LethalForce(before).shoot);
    Subject s = before;
    StartAfresh(s, 0.0f, 8.0f);  // on their feet this moment, gun in hand
    CHECK(!LethalForce(s).shoot);
    s = before;
    s.sinceForce = 8;
    StartAfresh(s, 5.0f, 10.0f);  // and still doing nothing with it
    CHECK(!LethalForce(s).shoot);
    s.gunOnSomeone = true;
    CHECK(LethalForce(s).shoot);
    s = before;
    StartAfresh(s, 5.0f, 1.0f);  // has fired again
    CHECK(LethalForce(s).shoot);
    s = before;
    s.sinceForce = 1;
    StartAfresh(s, 5.0f, 10.0f);  // has gone for somebody with a blade
    CHECK(LethalForce(s).shoot);
}

TEST(roe, less_lethal_waits_for_the_shout_and_no_longer) {
    Subject s = Standing();
    s.inView = 0.5f;
    CHECK(!LessLethalForce(s, false).shoot);
    s.inView = 2.0f;
    CHECK(LessLethalForce(s, false).shoot);
    s.stunned = true;
    CHECK(!LessLethalForce(s, false).shoot);
    s.stunned = false;
    s.givenUp = true;
    CHECK(!LessLethalForce(s, true).shoot);
}

TEST(roe, less_lethal_at_a_civilian_is_the_players_order_only) {
    Subject civilian;
    civilian.inView = 10;
    CHECK(!LessLethalForce(civilian, false).shoot);
    CHECK(LessLethalForce(civilian, true).shoot);
}
