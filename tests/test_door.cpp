#include "harness.h"

#include <algorithm>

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

TEST(door, only_those_on_the_side_it_comes_to_are_in_the_leafs_way) {
    const Leaf leaf = Single({50, 60, 0}).front();
    CHECK(Beside(leaf, {50, 60, 0}, kRoom));
    CHECK(Beside(leaf, {0, 130, 0}, kRoom));    // where it ends up
    CHECK(!Beside(leaf, {50, -30, 0}, kRoom));  // in the room behind it
    CHECK(!Beside(leaf, {50, 200, 0}, kRoom));  // too far off
    CHECK(!Beside(Leaf{}, {50, 60, 0}, kRoom));
}

namespace {

float ShareThatPull(Choice c) {
    int pulls = 0;
    for (int i = 0; i < 4000; ++i) {
        c.seed = MixSeed(77, static_cast<std::uint64_t>(i));
        pulls += Pulls(c);
    }
    return pulls / 4000.0f;
}

}  // namespace

TEST(door, the_practised_pull_more_often_and_nobody_always) {
    for (const bool ajar : {true, false}) {
        float last = 0;
        for (int i = 0; i < 5; ++i) {
            Choice c;
            c.skill = static_cast<Skill>(i);
            c.ajar = ajar;
            const float share = ShareThatPull(c);
            CHECK(share > last);
            CHECK(share < 0.75f);
            last = share;
        }
    }
}

TEST(door, a_door_held_shut_is_pulled_or_kicked_and_the_other_tried_next) {
    int kicks = 0;
    for (int i = 0; i < 4000; ++i) {
        Blocked b;
        b.skill = Skill::Trained;
        b.canPull = b.canKick = true;
        b.seed = MixSeed(5, static_cast<std::uint64_t>(i));
        const Answer first = AnswerTo(b);
        CHECK(first != Answer::Push);
        kicks += first == Answer::Kick;
        b.tries = 1;
        CHECK(AnswerTo(b) != first);
        CHECK(AnswerTo(b) != Answer::Push);
        b.tries = 2;
        CHECK(AnswerTo(b) == first);
        const float seconds = AnswerSeconds(b.skill, b.seed);
        CHECK(seconds > 0.4f && seconds < 1.2f);
    }
    CHECK(kicks > 1200 && kicks < 2400);  // both are seen
}

TEST(door, who_can_only_pull_or_only_kick_does_that) {
    Blocked b;
    CHECK(AnswerTo(b) == Answer::Push);
    b.canPull = true;
    CHECK(AnswerTo(b) == Answer::Pull);
    b.tries = 1;
    CHECK(AnswerTo(b) == Answer::Pull);
    b.canPull = false;
    b.canKick = true;
    CHECK(AnswerTo(b) == Answer::Kick);
}

TEST(door, a_kicked_door_strikes_whoever_is_behind_it) {
    const float radius = 34;
    const Leaf flies = Reversed(Single({50, 60, 0}).front());  // the kicker on +y, so towards -y
    float least = 100, most = 0;
    for (int i = 0; i < 2000; ++i) {
        // Leaning on it, at its middle.
        const Blow blow = Struck(flies, {50, -35, 0}, radius, 90, MixSeed(9, static_cast<std::uint64_t>(i)));
        CHECK(blow.hit);
        CHECK(blow.shove > 0);
        least = std::min(least, blow.seconds);
        most = std::max(most, blow.seconds);
    }
    CHECK(least >= 0.4f && most <= 2.2f);
    CHECK(most > least * 1.5f);  // not the same every time
    // Harder at the free edge than by the hinge.
    CHECK(Struck(flies, {95, -30, 0}, radius, 90, 3).seconds > Struck(flies, {20, -20, 0}, radius, 90, 3).seconds);
    CHECK(!Struck(flies, {50, 60, 0}, radius, 90, 3).hit);    // the kicker's side
    CHECK(!Struck(flies, {50, -200, 0}, radius, 90, 3).hit);  // out of its reach
    CHECK(!Struck(flies, {220, -20, 0}, radius, 90, 3).hit);  // beside the doorway
}

TEST(door, a_one_way_frame_is_never_pulled) {
    Choice c;
    c.skill = Skill::Elite;
    c.ajar = c.oneWay = true;
    CHECK(ShareThatPull(c) == 0);
}

TEST(door, the_practised_push_when_a_friend_is_in_the_leafs_way) {
    Choice alone, crowded;
    crowded.crowded = true;
    alone.ajar = crowded.ajar = true;
    alone.skill = crowded.skill = Skill::Elite;
    CHECK(ShareThatPull(crowded) < 0.05f);
    alone.skill = crowded.skill = Skill::Untrained;
    CHECK(ShareThatPull(crowded) > ShareThatPull(alone) * 0.7f);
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

TEST(door, their_own_trap_is_gone_round_unless_they_mean_to_go_through) {
    Trapped t;
    t.skill = Skill::Trained;
    t.drive = 1;
    CHECK_OP(TrapToll(t), <, 0.0f);  // following or giving ground: never through it
    t.pressing = true;
    const auto willing = [&](float drive) {
        t.drive = drive;
        int through = 0;
        for (int i = 0; i < 4000; ++i) {
            t.seed = MixSeed(91, static_cast<std::uint64_t>(i));
            through += TrapToll(t) >= 0;
        }
        return through / 4000.0f;
    };
    CHECK_NEAR(willing(0.0f), 0.25, 0.03);
    CHECK_NEAR(willing(1.0f), 0.85, 0.03);
    CHECK_NEAR(willing(5.0f), 0.85, 0.03);  // no more than all of it
    t.locked = true;
    CHECK_NEAR(willing(1.0f), 0.0, 0.0001);
}

TEST(door, the_practised_go_further_round_and_work_faster) {
    Trapped t;
    t.pressing = true;
    t.drive = 1;
    float before = 0, pace = 0;
    for (const Skill skill : {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Professional, Skill::Elite}) {
        t.skill = skill;
        float sum = 0, least = 1e9f, most = 0, work = 0;
        int count = 0;
        for (int i = 0; i < 4000; ++i) {
            t.seed = MixSeed(17, static_cast<std::uint64_t>(i));
            const float toll = TrapToll(t);
            CHECK_NEAR(toll, TrapToll(t), 0.0001);  // of one mind about one door
            work += DisarmPace(skill, t.seed);
            if (toll < 0) continue;
            sum += toll;
            least = std::min(least, toll);
            most = std::max(most, toll);
            ++count;
        }
        CHECK_OP(sum / count, >, before);
        CHECK_OP(most, >, least * 1.5f);  // a range, not a figure
        CHECK_OP(work, >, pace);
        before = sum / count;
        pace = work;
    }
}
