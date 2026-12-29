#include "harness.h"

#include <neoai/stacking.h>

using neoai::stacking::kLeft;
using neoai::stacking::kRight;
using neoai::stacking::Seat;
using neoai::stacking::Spot;

namespace {

constexpr int kAuto = 0, kSplit = 1;

// Three places each side of a doorway seen from its front: left (area 2) then right (area 1),
// the right ones nearer to the officer.
std::vector<Spot> Door() {
    return {{2, 0, false, 300}, {2, 1, false, 380}, {2, 2, false, 460},
            {1, 0, false, 200}, {1, 1, false, 280}, {1, 2, false, 360}};
}

// "area:place" of the spot taken.
std::string At(const std::vector<Spot>& spots, int index) {
    return index < 0 ? "none" : std::to_string(spots[index].area) + ":" + std::to_string(spots[index].place);
}

std::string Sent(const std::vector<Spot>& spots, int style, int had = 0, bool front = true) {
    return At(spots, Seat(spots, front, style, had));
}

}  // namespace

TEST(stacking, the_second_sent_to_a_side_stands_behind_the_first) {
    std::vector<Spot> door = Door();
    CHECK(Sent(door, kLeft) == "2:0");
    door[0].taken = true;
    CHECK(Sent(door, kLeft) == "2:1");
    door[1].taken = true;
    CHECK(Sent(door, kLeft) == "2:2");
}

TEST(stacking, a_place_left_free_in_front_is_taken_first) {
    std::vector<Spot> door = Door();
    door[1].taken = true;
    CHECK(Sent(door, kLeft) == "2:0");
}

TEST(stacking, those_on_the_other_side_do_not_push_them_back) {
    std::vector<Spot> door = Door();
    door[3].taken = door[4].taken = true;
    CHECK(Sent(door, kLeft) == "2:0");
}

TEST(stacking, a_full_side_sends_them_to_the_other) {
    std::vector<Spot> door = Door();
    door[0].taken = door[1].taken = door[2].taken = true;
    CHECK(Sent(door, kLeft) == "1:0");
    door[3].taken = door[4].taken = door[5].taken = true;
    CHECK(Sent(door, kLeft) == "none");
}

TEST(stacking, with_no_side_named_they_take_the_emptier_one) {
    std::vector<Spot> door = Door();
    door[3].taken = true;
    CHECK(Sent(door, kAuto) == "2:0");
    CHECK(Sent(door, kSplit) == "2:0");
    door[0].taken = door[1].taken = true;
    CHECK(Sent(door, kSplit) == "1:1");
}

TEST(stacking, equal_sides_keep_the_one_they_had_else_the_nearer) {
    std::vector<Spot> door = Door();
    CHECK(Sent(door, kSplit) == "1:0");
    CHECK(Sent(door, kSplit, 2) == "2:0");
}

TEST(stacking, left_and_right_are_the_order_givers_from_either_side_of_the_door) {
    const std::vector<Spot> back{{3, 0, false, 100}, {4, 0, false, 100}};
    CHECK(Sent(back, kLeft, 0, false) == "3:0");
    CHECK(Sent(back, kRight, 0, false) == "4:0");
    CHECK(Sent(Door(), kRight) == "1:0");
}
