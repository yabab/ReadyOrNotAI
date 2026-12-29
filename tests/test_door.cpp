#include "harness.h"

#include <neoai/door.h>

using namespace neoai;
using namespace neoai::door;

namespace {

constexpr float kRoom = 43.0f;  // a capsule and a little

// A 100 cm leaf hinged at the origin, lying along +x, the player on the +y side.
std::vector<Leaf> Single(const Vec3& player) { return {MakeLeaf({0, 0, 0}, {50, 0, 0}, player)}; }

Vec3 Moved(const Vec3& at, const Vec3& step) { return {at.x + step.x, at.y + step.y, at.z}; }

Offering Ordinary() {
    Offering o;
    o.enabled = true;
    o.pressOpens = true;
    return o;
}

}  // namespace

TEST(door, hold_is_offered_only_where_the_key_is_free_and_the_door_can_come) {
    CHECK(Offered(Ordinary()));
    CHECK(!Offered(Offering{}));
    Offering o = Ordinary();
    o.enabled = false;
    CHECK(!Offered(o));
    o = Ordinary();
    o.pressOpens = false;  // the prompt is Close
    CHECK(!Offered(o));
    o = Ordinary();
    o.oneWay = true;
    CHECK(!Offered(o));
    o = Ordinary();
    o.bandageDue = true;
    CHECK(!Offered(o));
}

TEST(door, a_door_pulled_ajar_keeps_the_hold_and_goes_on_the_same_way) {
    Offering o = Ordinary();
    o.pressOpens = false;  // the prompt is Close
    o.pulledAjar = true;
    CHECK(Offered(o));
    o.enabled = false;
    CHECK(!Offered(o));

    CHECK(Onward(15, 90, 90) == 90);
    CHECK(Onward(-15, 90, 90) == -90);
    CHECK(Onward(15, 90, 40) == 40);  // as far as leaves the player clear
    CHECK(Onward(15, 90, 5) == 15);   // never back towards shut
    CHECK(Onward(0, 90, 90) == 0);    // the other leaf of a pair, never pulled
}

TEST(door, a_door_ajar_away_offers_the_hold_that_closes_it) {
    Offering o = Ordinary();  // the prompt is Open
    o.pushedAjar = true;
    CHECK(Offered(o));
    o.oneWay = true;  // no pull there, but it closes all the same
    CHECK(Offered(o));
    o.bandageDue = true;
    CHECK(!Offered(o));
    o.bandageDue = false;
    o.enabled = false;
    CHECK(!Offered(o));
}

namespace {

// One step of a stroke taken afresh, where a double tap means nothing.
Use Plain(bool keyDown, bool stillThere, float held) {
    Stroke stroke;
    return StrokeStep(stroke, keyDown, stillThere, held, 10.0, {0.45f, 0});
}

constexpr StrokeTimes kTaps{0.45f, 0.25f};

}  // namespace

TEST(door, press_on_release_hold_when_long_enough) {
    CHECK(Plain(true, true, 0.0f) == Use::Waiting);
    CHECK(Plain(true, true, 0.44f) == Use::Waiting);
    CHECK(Plain(true, true, 0.45f) == Use::Hold);
    CHECK(Plain(false, true, 0.1f) == Use::Press);
    CHECK(Plain(false, false, 0.1f) == Use::Press);  // a flick of the view as it comes up
    CHECK(Plain(true, false, 0.2f) == Use::Dropped);
    CHECK(Plain(true, false, 0.9f) == Use::Dropped);
}

TEST(door, where_a_double_tap_counts_a_press_waits_for_a_second) {
    Stroke s;
    CHECK(StrokeStep(s, true, true, 0.05f, 1.00, kTaps) == Use::Waiting);
    CHECK(StrokeStep(s, false, true, 0.0f, 1.10, kTaps) == Use::Waiting);  // up: the wait begins
    CHECK(StrokeStep(s, false, true, 0.0f, 1.34, kTaps) == Use::Waiting);
    CHECK(StrokeStep(s, false, true, 0.0f, 1.36, kTaps) == Use::Press);
    // Looked away while waiting: still the press it was.
    Stroke away;
    StrokeStep(away, false, true, 0.0f, 1.00, kTaps);
    CHECK(StrokeStep(away, false, false, 0.0f, 1.10, kTaps) == Use::Waiting);
    CHECK(StrokeStep(away, false, false, 0.0f, 1.30, kTaps) == Use::Press);
}

TEST(door, a_second_press_in_time_is_a_double_tap_and_no_press) {
    Stroke s;
    CHECK(StrokeStep(s, false, true, 0.0f, 1.00, kTaps) == Use::Waiting);
    CHECK(StrokeStep(s, true, true, 0.0f, 1.20, kTaps) == Use::Waiting);  // second down
    CHECK(StrokeStep(s, true, true, 0.08f, 1.28, kTaps) == Use::Waiting);
    CHECK(StrokeStep(s, false, true, 0.0f, 1.30, kTaps) == Use::DoubleTap);  // done as it comes up
    // Kept down, it is still the double tap: never the hold.
    Stroke kept;
    StrokeStep(kept, false, true, 0.0f, 1.00, kTaps);
    StrokeStep(kept, true, true, 0.0f, 1.10, kTaps);
    CHECK(StrokeStep(kept, true, true, 0.45f, 1.55, kTaps) == Use::DoubleTap);
    // Pressed again at something else: the first press is done, and no double tap.
    Stroke other;
    StrokeStep(other, false, true, 0.0f, 1.00, kTaps);
    CHECK(StrokeStep(other, true, false, 0.0f, 1.10, kTaps) == Use::Press);
}

TEST(door, a_hold_stays_a_hold_where_a_double_tap_counts) {
    Stroke s;
    CHECK(StrokeStep(s, true, true, 0.2f, 1.00, kTaps) == Use::Waiting);
    CHECK(StrokeStep(s, true, true, 0.45f, 1.25, kTaps) == Use::Hold);
}

TEST(door, target_is_turned_only_when_the_game_opened) {
    CHECK_NEAR(Towards(0, 100), -100, 0);
    CHECK_NEAR(Towards(0, -15), 15, 0);
    CHECK_NEAR(Towards(15, 100), -100, 0);  // from peeked away to pulled open
    CHECK_NEAR(Towards(100, 100), 100, 0);  // left alone
    CHECK_NEAR(Towards(15, 0), 0, 0);       // closing
    CHECK_NEAR(Towards(0, 0), 0, 0);        // locked: nothing moved
}

TEST(door, leaf_faces_the_player) {
    const Leaf near = MakeLeaf({10, 10, 0}, {10, 60, 0}, {80, 40, 0});
    CHECK_NEAR(near.width, 100, 0.01);
    CHECK_NEAR(near.along.y, 1, 0.001);
    CHECK_NEAR(near.toward.x, 1, 0.001);
    const Leaf far = MakeLeaf({10, 10, 0}, {10, 60, 0}, {-80, 40, 0});
    CHECK_NEAR(far.toward.x, -1, 0.001);
    CHECK_NEAR(MakeLeaf({0, 0, 0}, {0, 0, 50}, {0, 50, 0}).width, 0, 0);
}

TEST(door, clearance_is_from_the_swept_sector) {
    const std::vector<Leaf> leaves = Single({50, 60, 0});
    CHECK_NEAR(Clearance(leaves, {50, 60, 0}, 0), 60, 0.1);    // square to the closed door
    CHECK_NEAR(Clearance(leaves, {50, 60, 0}, 90), 0, 0.1);    // in the way
    CHECK_NEAR(Clearance(leaves, {120, 160, 0}, 90), 100, 0.1);  // beyond its reach
    CHECK_NEAR(Clearance(leaves, {-40, 60, 0}, 90), 40, 0.1);    // beside the open leaf
    // A peek of 15 degrees: the leaf is still well short of them.
    CHECK(Clearance(leaves, {50, 75, 0}, 15) > kRoom);
}

TEST(door, step_takes_the_player_out_of_the_way) {
    for (const Vec3 at : {Vec3{50, 60, 0}, Vec3{90, 45, 0}, Vec3{20, 80, 0}, Vec3{100, 100, 0}, Vec3{-20, 70, 0}}) {
        const std::vector<Leaf> leaves = Single(at);
        for (const float degrees : {15.0f, 90.0f, 110.0f}) {
            const Vec3 step = StepClear(leaves, at, degrees, kRoom, 200);
            CHECK(Clearance(leaves, Moved(at, step), degrees) >= kRoom - 0.01f);
            CHECK(Moved(at, step).y >= kRoom - 0.01f);  // and never through the doorway
        }
    }
    const std::vector<Leaf> leaves = Single({50, 75, 0});
    const Vec3 none = StepClear(leaves, {50, 75, 0}, 15, kRoom, 200);
    CHECK_NEAR(std::hypot(none.x, none.y), 0, 0);
}

TEST(door, step_does_not_go_behind_the_open_leaf) {
    // Near the hinge, the short way out would be round behind the door.
    const Vec3 at{10, 60, 0};
    const Vec3 to = Moved(at, StepClear(Single(at), at, 100, kRoom, 200));
    CHECK(std::hypot(to.x, to.y) >= 100 + kRoom - 0.01f);
}

TEST(door, two_leaves_are_both_kept_clear_of) {
    const Vec3 at{100, 60, 0};
    const std::vector<Leaf> leaves{MakeLeaf({0, 0, 0}, {50, 0, 0}, at), MakeLeaf({200, 0, 0}, {150, 0, 0}, at)};
    const Vec3 step = StepClear(leaves, at, 90, kRoom, 200);
    CHECK(Clearance(leaves, Moved(at, step), 90) >= kRoom - 0.01f);
}

TEST(door, a_boxed_in_player_leaves_the_door_room_to_swing) {
    const Vec3 at{50, 60, 0};
    const std::vector<Leaf> leaves = Single(at);
    const float open = RoomToSwing(leaves, at, 100, kRoom);
    CHECK(open > 0 && open < 100);
    CHECK(Clearance(leaves, at, open) >= kRoom - 0.01f);
    CHECK(Clearance(leaves, at, open + 1) < kRoom);
    CHECK_NEAR(RoomToSwing(leaves, {120, 160, 0}, 100, kRoom), 100, 0);
    // Nowhere to go: the step found still gets further from the sweep.
    const Vec3 step = StepClear(leaves, at, 100, kRoom, 30);
    CHECK(Clearance(leaves, Moved(at, step), 100) >= Clearance(leaves, at, 100));
}
