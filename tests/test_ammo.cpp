#include "harness.h"

#include <neoai/ammo.h>

using namespace neoai::ammo;

TEST(ammo, the_magazine_in_the_gun_is_not_a_spare) {
    const int rounds[] = {12, 30, 30, 30};
    const Count c = Magazines(rounds, 4, 0);
    CHECK(c.loaded == 12);
    CHECK(c.total == 102);
    CHECK(c.spares == 3);
}

TEST(ammo, an_empty_magazine_is_nothing_to_reload_with) {
    const int rounds[] = {0, 17, 0};
    const Count c = Magazines(rounds, 3, 1);
    CHECK(c.loaded == 17);
    CHECK(c.spares == 0);
    CHECK(c.total == 17);
}

TEST(ammo, a_gun_with_no_magazine_in_it_is_empty) {
    const int rounds[] = {30};
    CHECK(Magazines(rounds, 1, -1).loaded == 0);
    CHECK(Magazines(rounds, 1, 5).loaded == 0);
    CHECK(Magazines(nullptr, 0, 0).total == 0);
}

// An officer's B1301: seven shells in the gun and one slot of seven carried.
TEST(ammo, a_shotguns_carried_shells_are_spares_not_the_ones_in_the_gun) {
    const int slots[] = {7};
    const Count c = Shells(7, slots, 1);
    CHECK(c.loaded == 7);
    CHECK(c.spares == 1);
    CHECK(c.total == 14);
}

TEST(ammo, a_shotgun_fired_dry_with_no_slots_left) {
    const Count c = Shells(0, nullptr, 0);
    CHECK(c.loaded == 0);
    CHECK(c.spares == 0);
    CHECK(c.total == 0);
}

TEST(ammo, the_games_rows_fall_into_varieties) {
    for (const char* row : {"556x45FMJ", "9x19FMJ", "12gaSlug", "762x51fmj", "556x45AP"}) {
        CHECK(VarietyOf(row) == Variety::Piercing);
    }
    for (const char* row : {"556x45JHP", "45JHP_S", "12gaBuck", "12gaBuckSawnoff"}) {
        CHECK(VarietyOf(row) == Variety::Expanding);
    }
    for (const char* row : {"12gaBeanbag", "12gaBreach", "PepperballAmmo", "TaserAmmo", "40MM_Gas", "Default", ""}) {
        CHECK(VarietyOf(row) == Variety::Other);
    }
}

TEST(ammo, another_calibre_answers_with_the_same_variety) {
    CHECK(Answer("556x45JHP", {{"9x19FMJ", 60}, {"9x19JHP", 30}}) == 1);
    CHECK(Answer("556x45FMJ", {{"9x19FMJ", 60}, {"9x19JHP", 30}}) == 0);
    CHECK(Answer("556x45FMJ", {{"12gaBuck", 14}, {"12gaSlug", 7}}) == 1);
    CHECK(Answer("12gaBuck", {{"45FMJ", 14}, {"45JHP", 7}}) == 1);
}

TEST(ammo, the_very_same_type_comes_before_one_like_it) {
    CHECK(Answer("45JHP", {{"45JHP_S", 90}, {"45JHP", 10}}) == 1);
    CHECK(Answer("45jhp", {{"45FMJ", 90}, {"45JHP", 10}}) == 1);
}

TEST(ammo, nobody_answers_with_what_they_do_not_carry) {
    CHECK(Answer("556x45JHP", {{"556x45FMJ", 120}, {"556x45JHP", 0}}) == -1);
    CHECK(Answer("556x45JHP", {}) == -1);
    CHECK(Answer("12gaBuck", {{"12gaBuckSawnoff", 0}, {"12gaBuck", 0}, {"12gaSlug", 7}}) == -1);
}

TEST(ammo, a_special_round_is_answered_only_by_itself) {
    CHECK(Answer("12gaBeanbag", {{"PepperballAmmo", 200}, {"TaserAmmo", 2}}) == -1);
    CHECK(Answer("12gaBeanbag", {{"12gaBuck", 7}, {"12gaBeanbag", 7}}) == 1);
}

TEST(ammo, of_two_alike_the_one_there_is_more_of) {
    CHECK(Answer("556x45JHP", {{"12gaBuckSawnoff", 4}, {"12gaBuck", 14}}) == 1);
}

// The game puts a shell in under the one in the chamber.
TEST(ammo, the_last_shell_loaded_is_under_the_one_in_the_chamber) {
    const int shells[] = {0, 0, 1, 0};
    CHECK(LastLoaded(shells, 4) == 1);
    CHECK(LastLoaded(shells, 1) == 0);
    CHECK(LastLoaded(nullptr, 0) == -1);
}
