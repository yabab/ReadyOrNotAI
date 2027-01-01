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

// One who looks at the police, nothing said and nothing done, a tenth of a second at a time.
Glimpse Quiet() {
    Glimpse g;
    g.inSight = true;
    return g;
}

// The same glimpse for `seconds`, the yell and the gun on them getting older; the last thing that changed.
Turn For(Conduct& c, Glimpse g, float seconds, double& now) {
    Turn last = Turn::None;
    for (int i = 0; i < static_cast<int>(seconds * 10 + 0.5f); ++i) {
        now += 0.1;
        g.sinceYell += 0.1f;
        if (g.underGun >= 0) g.underGun += 0.1f;
        const Turn turn = Follow(c, g, 0.1f, now);
        if (turn != Turn::None) last = turn;
    }
    return last;
}

}  // namespace

TEST(roe, a_gun_in_hand_alone_is_not_enough_for_deadly_force) {
    Subject s = Standing();
    CHECK(!LethalForce(s).shoot);
    s.inView = 60;
    s.warned = true;
    CHECK(!LethalForce(s).shoot);
}

TEST(roe, some_things_leave_no_time_to_ask) {
    Subject s = Standing();
    s.fighting = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.holdsHostage = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.advancing = true;
    CHECK(LethalForce(s).shoot);
    s = Standing();
    s.armed = false;
    s.fighting = true;
    s.sinceForce = 1;
    CHECK(LethalForce(s).shoot);
    s.sinceForce = 10;  // fists, and some time ago
    CHECK(!LethalForce(s).shoot);
}

TEST(roe, aiming_and_reaching_wait_for_the_chance_to_give_up) {
    Subject aims = Standing(), reaches = Standing();
    aims.gunOnSomeone = true;
    reaches.armed = false;
    reaches.reaching = true;
    for (Subject* s : {&aims, &reaches}) {
        CHECK(!LethalForce(*s).shoot);
        CHECK(LessLethalForce(*s, false).shoot);  // a taser kills nobody
        s->warned = true;
        CHECK(LethalForce(*s).shoot);
    }
}

TEST(roe, one_who_faked_it_is_a_threat_from_the_moment_it_shows) {
    Subject s = Standing();
    s.warned = s.givenUp = true;  // on their knees, or laying a gun down: as for anybody who means it
    CHECK(!LethalForce(s).shoot);
    s.fighting = s.reaching = true;  // the hand is on its way, and nobody can see it yet
    CHECK(!LethalForce(s).shoot);
    CHECK(!LessLethalForce(s, false).shoot);
    s.givenUp = false;
    CHECK(LethalForce(s).shoot);
    s.fighting = false;
    CHECK(LethalForce(s).shoot);
}

TEST(roe, nobody_is_shot_while_stunned) {
    Subject s = Standing();
    s.gunOnSomeone = s.advancing = s.reaching = s.holdsHostage = s.warned = true;
    CHECK(LethalForce(s).shoot);
    s.stopped = true;
    CHECK(!LethalForce(s).shoot);
    CHECK(!StillThreat(s));
    s.fighting = true;  // only firing all the same keeps that up
    CHECK(LethalForce(s).shoot);
}

TEST(roe, nobody_is_shot_on_the_floor_or_getting_up_whatever_they_have_done) {
    Subject s = Standing();
    s.gunOnSomeone = s.advancing = s.reaching = s.fighting = s.warned = s.holdsHostage = true;
    s.sinceForce = 0;
    s.inView = 60;
    CHECK(LethalForce(s).shoot);
    CHECK(LessLethalForce(s, false).shoot);
    s.floored = true;
    CHECK(!LethalForce(s).shoot);
    CHECK(!LessLethalForce(s, false).shoot);
    CHECK(LessLethalForce(s, true).shoot);  // the player sees through it
}

TEST(roe, nobody_who_has_given_up_is_down_is_a_civilian_or_the_score_protects) {
    Subject s = Standing();
    s.gunOnSomeone = s.fighting = s.warned = true;
    CHECK(LethalForce(s).shoot);
    CHECK(StillThreat(s));
    Subject given = s, down = s, civilian = s, protectedByScore = s;
    given.givenUp = true;
    down.down = true;
    civilian.suspect = false;
    protectedByScore.unjustified = true;
    for (const Subject& one : {given, down, civilian, protectedByScore}) {
        CHECK(!LethalForce(one).shoot);
        CHECK(!StillThreat(one));
    }
}

TEST(roe, a_threat_a_moment_ago_still_is_one_but_not_past_a_hostage) {
    Subject s = Standing();
    CHECK(!StillThreat(s));
    s.warned = true;
    CHECK(StillThreat(s));
    s.holdsHostage = true;
    CHECK(!StillThreat(s));
}

TEST(roe, a_shot_starts_a_fight_and_a_pause_does_not_end_it) {
    Conduct c;
    double now = 100;
    Glimpse shot = Quiet();
    shot.acted = true;
    CHECK(Follow(c, shot, 0.1f, now) == Turn::Fights);
    CHECK(c.fighting);
    CHECK(For(c, Quiet(), 2, now) == Turn::None);
    // The gun still on somebody, coming on, or a new magazine going in: at it still.
    Glimpse aims = Quiet(), comes = Quiet(), loads = Quiet();
    aims.aiming = comes.advancing = loads.reloading = true;
    for (const Glimpse& g : {aims, comes, loads}) CHECK(For(c, g, 20, now) == Turn::None);
    CHECK(c.fighting);
}

TEST(roe, a_fight_broken_off_in_view_is_over_and_starts_afresh) {
    Conduct c;
    double now = 100;
    Attacked(c, now);
    c.warned = true;
    CHECK(For(c, Quiet(), 3.5f, now) == Turn::BreaksOff);
    CHECK(!c.fighting);
    CHECK(!c.warned);
    Glimpse shot = Quiet();
    shot.acted = true;
    CHECK(Follow(c, shot, 0.1f, now) == Turn::Fights);  // and can start again
}

TEST(roe, out_of_view_it_takes_longer) {
    Conduct c;
    double now = 100;
    Attacked(c, now);
    CHECK(For(c, {}, 9, now) == Turn::None);  // behind a corner with a new magazine, for all we know
    CHECK(c.fighting);
    CHECK(For(c, {}, 2, now) == Turn::BreaksOff);
}

TEST(roe, the_chance_is_a_yell_or_a_gun_on_them_for_a_while) {
    double now = 100;
    Conduct nobody;
    CHECK(For(nobody, Quiet(), 60, now) == Turn::None);
    Conduct told;
    Glimpse yell = Quiet();
    yell.sinceYell = 0;
    CHECK(For(told, yell, 0.8f, now) == Turn::None);
    yell.sinceYell = 0;  // yelled at again before that is up: it does not start over
    CHECK(For(told, yell, 0.4f, now) == Turn::Warned);
    Conduct faced;
    Glimpse gun = Quiet();
    gun.underGun = 0;
    CHECK(For(faced, gun, 1.5f, now) == Turn::None);  // suspects make up their own mind at 1.5 s
    gun.underGun = 1.5f;
    CHECK(For(faced, gun, 0.8f, now) == Turn::Warned);
    CHECK(For(faced, gun, 60, now) == Turn::None);  // it stands for as long as they are faced
    CHECK(For(faced, {}, 11, now) == Turn::Over);
    CHECK(!faced.warned);
}

TEST(roe, a_stun_or_the_floor_ends_a_fight_and_what_was_yelled_before) {
    double now = 100;
    for (const bool stun : {true, false}) {
        Conduct c;
        Attacked(c, now);
        Glimpse stopped = Quiet();
        stopped.stopped = stun;
        stopped.floored = !stun;
        stopped.sinceYell = 0;
        CHECK(Follow(c, stopped, 0.1f, now) == Turn::Stopped);
        CHECK(For(c, stopped, 5, now) == Turn::None);
        CHECK(!c.fighting);
        Glimpse up = Quiet();
        up.sinceYell = 5;
        up.underGun = 5;
        CHECK(For(c, up, 1.5f, now) == Turn::None);  // both from before they could do anything about it
        CHECK(For(c, up, 1, now) == Turn::Warned);
    }
    // Firing all the same.
    Conduct c;
    Glimpse wild = Quiet();
    wild.stopped = wild.acted = true;
    CHECK(Follow(c, wild, 0.1f, now) == Turn::Fights);
    Glimpse stunned = Quiet();
    stunned.stopped = true;
    CHECK(For(c, stunned, 1, now) == Turn::None);
    CHECK(c.fighting);
    CHECK(For(c, stunned, 1.5f, now) == Turn::Stopped);
    CHECK(!c.fighting);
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
