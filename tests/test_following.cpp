#include "harness.h"

#include <neoai/following.h>

using neoai::Following;

namespace {

constexpr int kMoveAndClear = 37, kFallIn = 2, kSearchRoomOwn = 36, kMoveHere = 91, kFocus = 96;

std::string Names(const std::vector<Following::Officer>& officers) {
    std::string out;
    for (const Following::Officer officer : officers) out += std::to_string(officer);
    return out;
}

const std::vector<Following::Officer> kSquad{1, 2, 3, 4};

}  // namespace

TEST(following, team_orders_follow_up_with_the_whole_squad) {
    Following orders;
    orders.Team(kSquad, kMoveAndClear);
    CHECK(Names(orders.Choose(1, kSquad)) == "1234");
}

TEST(following, one_officers_clear_takes_nobody_else) {
    Following orders;
    orders.One(3, true, kMoveAndClear);
    CHECK(Names(orders.Choose(3, kSquad)) == "3");
}

TEST(following, whoever_has_their_own_order_is_left_out_of_the_teams) {
    Following orders;
    orders.Team(kSquad, kMoveAndClear);
    orders.One(2, true, kFallIn);
    CHECK(Names(orders.Choose(1, kSquad)) == "134");
}

TEST(following, a_team_order_brings_them_back) {
    Following orders;
    orders.One(2, true, kMoveAndClear);
    orders.One(4, false, kMoveHere);
    orders.Team({1, 2}, kFallIn);  // the red team only
    CHECK(!orders.Alone(2));
    CHECK(orders.Alone(4));
    CHECK(Names(orders.Choose(1, kSquad)) == "123");
}

TEST(following, their_own_menu_takes_them_off_only_when_it_moves_them) {
    Following orders;
    orders.One(2, false, kFocus);
    CHECK(!orders.Alone(2));
    orders.One(2, false, kSearchRoomOwn);
    CHECK(orders.Alone(2));
}

TEST(following, a_focus_given_to_one_officer_is_not_a_team_order) {
    Following orders;
    orders.One(2, true, kMoveAndClear);
    orders.Team(kSquad, kFocus);
    CHECK(orders.Alone(2));
}

TEST(following, an_owner_who_is_gone_is_not_followed_up) {
    Following orders;
    orders.One(9, true, kMoveAndClear);
    CHECK(Names(orders.Choose(9, kSquad)) == "1234");
}
