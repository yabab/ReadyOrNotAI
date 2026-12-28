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
