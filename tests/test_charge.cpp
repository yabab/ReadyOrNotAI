// Whom a C2 charge on a door hurts besides those the game's own blast found.
#include <cmath>
#include <vector>

#include "harness.h"
#include "neoai/charge.h"
#include "neoai/tuning.h"

using namespace neoai;
using namespace neoai::charge;

namespace {

// A door in the wall along y, its leaf from the hinge at 0,0 to 100 cm along y and 210 cm high. The
// team and the charge are at -x, the room is at +x.
const Vec3 kTeam{-1, 0, 0};
const Vec3 kMiddle{0, 50, 105};
const Face kShut{{0, 0, 0}, kTeam};

// Somebody in the open 1.4 m behind the door whom the blast missed.
Person Missed() {
    Person person;
    person.beyond = 140;
    person.distance = 143;
    person.clear = 5;
    return person;
}

Body Standing(float x, float y, float height = 170) {
    return {{x, y, height}, {x, y, height * 0.55f}, {x, y, 0}};
}

// Head, chest, hips and both upper arms of somebody facing the door.
std::vector<Part> PartsOf(float x, float y, float height = 170) {
    return {{{x, y, height}}, {{x, y, height * 0.75f}}, {{x, y, height * 0.55f}},
            {{x, y - 20, height * 0.78f}}, {{x, y + 20, height * 0.78f}}};
}

// The leaf swung `degrees` into the room, about the hinge, with the charge on the face that was the
// team's when it was shut.
Face Open(float degrees) {
    const float turn = degrees / 57.29578f;
    return {{0, 0, 0}, {-std::cos(turn), std::sin(turn), 0}};
}

// A low box before somebody, `high` cm: whether the line passes through it.
bool Through(const Vec3& from, const Vec3& to, float x, float high) {
    const float share = (x - from.x) / (to.x - from.x);
    return share > 0 && share < 1 && from.z + (to.z - from.z) * share < high;
}

}  // namespace

// Throttle, 2026-12-31: a suspect 1.4 m behind the door the officers blew got up again.
TEST(charge, whoever_it_missed_in_the_open_is_hit) {
    CHECK(Judge(Missed(), true) == Outcome::Hit);
}

TEST(charge, nobody_is_hit_twice) {
    Person person = Missed();
    person.reached = true;
    for (const Role role : {Role::Suspect, Role::Civilian, Role::Swat, Role::Player}) {
        person.role = role;
        CHECK(Judge(person, true) == Outcome::Reached);
        CHECK(Judge(person, false) == Outcome::Reached);
    }
}

TEST(charge, everybody_counts_and_one_line_spares_civilians) {
    Person person = Missed();
    for (const Role role : {Role::Suspect, Role::Civilian, Role::Swat, Role::Player}) {
        person.role = role;
        CHECK(Judge(person, true) == Outcome::Hit);
        CHECK(Judge(person, false) == (role == Role::Civilian ? Outcome::Spared : Outcome::Hit));
    }
}

TEST(charge, those_already_down_or_beyond_harm_are_left_alone) {
    Person person = Missed();
    person.down = true;
    CHECK(Judge(person, true) == Outcome::Down);
    person = Missed();
    person.immune = true;
    CHECK(Judge(person, true) == Outcome::Immune);
}

TEST(charge, the_teams_side_is_never_touched) {
    Person person = Missed();
    person.beyond = -20;
    CHECK(Judge(person, true) == Outcome::TeamSide);
    person.beyond = 0;
    CHECK(Judge(person, true) == Outcome::TeamSide);
}

TEST(charge, it_reaches_three_metres) {
    Person person = Missed();
    person.distance = 299;
    CHECK(Judge(person, true) == Outcome::Hit);
    person.distance = 301;
    CHECK(Judge(person, true) == Outcome::TooFar);
}

TEST(charge, one_arm_in_the_open_is_not_enough) {
    Person person = Missed();
    person.clear = 1;
    CHECK(Judge(person, true) == Outcome::Shielded);
    person.clear = 2;
    CHECK(Judge(person, true) == Outcome::Hit);
}

TEST(charge, the_lines_start_at_chest_height_off_the_far_face) {
    const Vec3 start = Start(kMiddle, 0, kTeam);
    CHECK_NEAR(start.x, 20, 0.01f);
    CHECK_NEAR(start.y, 50, 0.01f);
    CHECK_NEAR(start.z, 130, 0.01f);
    // On an upper floor.
    CHECK_NEAR(Start({0, 50, 415}, 310, kTeam).z, 440, 0.01f);
    // A hatch a metre high: still inside the opening.
    CHECK_NEAR(Start({0, 50, 50}, 0, kTeam).z, 75, 0.01f);
}

// What the game's line from 5 cm off the floor does not pass, and this one does.
TEST(charge, a_low_thing_shields_nobody_and_a_tall_one_does) {
    const Vec3 start = Start(kMiddle, 0, kTeam);
    const Vec3 games{10, 60, 5};
    const auto count = [&](float high) {
        std::vector<Part> parts = PartsOf(140, 50);
        for (Part& part : parts) part.solid = Through(start, part.at, 80, high);
        return Clear(start, parts, {});
    };
    CHECK(Through(games, {140, 50, 90}, 80, 60));
    CHECK(count(60) == 5);
    CHECK(count(200) == 0);  // a cupboard
    // A counter as high as the chest: the head over it is one part, the arms two more.
    CHECK(count(125) >= 2);
}

TEST(charge, somebody_in_front_takes_it_for_whoever_is_behind) {
    const Vec3 start = Start(kMiddle, 0, kTeam);
    const std::vector<Part> parts = PartsOf(220, 50);
    CHECK(Clear(start, parts, {}) == 5);
    CHECK(Clear(start, parts, std::vector<Body>{Standing(120, 50)}) < 2);
    // ...but not if they are beside or behind them,
    CHECK(Clear(start, parts, std::vector<Body>{Standing(200, 130), Standing(280, 50)}) == 5);
    // ...or lie on the floor between the door and them.
    CHECK(Clear(start, parts, std::vector<Body>{Body{{120, -30, 10}, {120, 40, 10}, {120, 120, 10}}}) == 5);
    // Shoulder to shoulder, both are hit.
    CHECK(Clear(start, parts, std::vector<Body>{Standing(220, 100)}) >= 2);
}

TEST(charge, something_solid_covers_only_the_parts_behind_it) {
    const Vec3 start = Start(kMiddle, 0, kTeam);
    std::vector<Part> parts = PartsOf(150, 50);
    parts[0].solid = parts[1].solid = parts[2].solid = true;  // a pillar: both arms show
    CHECK(Clear(start, parts, {}) == 2);
    parts[3].solid = true;
    CHECK(Clear(start, parts, {}) == 1);
}

TEST(charge, past_a_shut_door_is_the_other_side_of_it) {
    CHECK_NEAR(Beyond({140, 50, 90}, kShut, kShut), 140, 0.01f);
    CHECK_NEAR(Beyond({-60, 50, 90}, kShut, kShut), -60, 0.01f);
    CHECK_NEAR(Beyond({140, 400, 0}, kShut, kShut), 140, 0.01f);  // to the side, the other leaf's too
}

TEST(charge, an_open_door_never_puts_the_team_on_the_far_side) {
    for (const float degrees : {5.0f, 20.0f, 45.0f, 70.0f, 90.0f}) {
        // Stacked along the wall on the hinge side: past the plane of a leaf that hangs into the room.
        for (const float y : {-60.0f, -120.0f, -180.0f, -240.0f}) {
            CHECK(Beyond({-40, y, 90}, Open(degrees), kShut) < 0);
        }
        // ...and on the other side of the doorway.
        CHECK(Beyond({-40, 160, 90}, Open(degrees), kShut) < 0);
    }
    // Behind the leaf, in the room, is past both.
    CHECK(Beyond({100, -30, 90}, Open(70), kShut) > 0);
    // In the room, but before the leaf: the charge faces them, and the game's blast spares them too.
    CHECK(Beyond({60, 120, 90}, Open(90), kShut) < 0);
}

TEST(charge, the_settings_are_followed) {
    const harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.charge.reachCm = 100;
    tuning.charge.parts = 4;
    SetTuning(tuning);
    Person person = Missed();
    CHECK(Judge(person, true) == Outcome::TooFar);
    person.distance = 90;
    person.clear = 3;
    CHECK(Judge(person, true) == Outcome::Shielded);
}
